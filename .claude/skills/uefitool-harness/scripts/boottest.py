"""Boots images UEFIBuilder saved, in QEMU and with the firmware that comes with it. harness.py boot-test calls
this. A changed text on the serial console shows that the new bytes run, and the firmware's shell that the rest
still works. A file with a wrong header checksum keeps the firmware from booting. The same file boots when the
builder put it in, so the checksum is right for the firmware as well, and not only for the parser.

Other images get items of other sizes: a larger shell, a new driver and a new PEI module that write a line to the
console, a driver less, and a PEI module so much larger that the ones behind it move and have to be linked for
their new places. The same moved modules with their old bytes must not boot.

Firmware that unpacks its PEI modules to memory links them itself when it loads them, which would hide what the
builder did. Modules that have to show it say that they have no relocations, so the firmware takes them as they
are.

Three more images only fit with a step that the builder takes when it lacks room: a larger window for packed data,
a packed file that passes one that has to stay, and drivers in another order. Each is prepared so that the steps
before it don't make enough room, and the prepared image has to boot too.

The images that must not boot are none that UEFIBuilder saves, so they come from the snapshot tool. So does the one
with a file whose header checksum the builder has to correct, as UEFIBuilder turns down such a file.
"""
import collections
import hashlib
import lzma
import os
import re
import shutil
import struct
import subprocess
import tempfile
import time
import uuid
from concurrent.futures import ThreadPoolExecutor

import bootcode
import snapread

# The snapshot tool, and UEFIBuilder
Tools = collections.namedtuple('Tools', 'snapshot builder')

MARKER = b'UEFITOOL-BOOT-OK'
OLD_TEXT, NEW_TEXT = b'UEFI firmware (version ', b'UEFITool test (version '
# What the shell shows when it starts. It lies in a packed volume
OLD_PACKED_TEXT, NEW_PACKED_TEXT = 'Mapping table', 'UEFITool test'
BOOT_SECONDS = 120
TESTS_AT_ONCE = 4  # For each machine
# How much longer than a good boot to wait for one that must not come
PATIENCE = 2
# How much the packed shell grows, and a PEI module: more than the pad files behind it hold, so the modules behind
# it move
SHELL_GROWTH, MODULE_GROWTH = 0x1000, 0x3000
# Drivers that the shell can do without
NOT_NEEDED = ('RamDiskDxe', 'VirtioScsiDxe', 'UdfDxe')
FFS_ATTRIBUTES, FFS_FIXED = 0x13, 0x04  # The firmware finds a file with that mark at its place
RAW_SECTION = 0x19
PE_OFFSET, CHARACTERISTICS_OFFSET = 0x3C, 22  # In the DOS header, and in the PE header it leads to
LZMA_DATA_OFFSET, LZMA_SIZE_OFFSET = 0x14, 5  # In the header of a GUIDed section, and in that of LZMA data
# What UEFIBuilder asks about. Firmware in QEMU verifies nothing, so every answer is yes
RISKS = ('broken-hash', 'unverified-hash', 'recovery', 'moved-target', 'wrong-checksum', 'own-file',
         'start-order')
REFUSED = 3  # Its exit code for changes that nothing allows
# The file that lists the drivers to start first, which firmware looks up by its name
DXE_APRIORI = uuid.UUID('fc510ee7-ffdc-11d4-bd41-0080c73c8881').bytes_le
# How a build ends that takes the steps for more room, by the lines of its log
STEP = re.compile(r'Step (\d), [^\n]*: (?:lacks ([0-9A-F]+)h bytes, ([0-9A-F]+)h before'
                  r'|fits, ([0-9A-F]+)h bytes were lacking)')
WINDOW_STEP, PASSING_STEP, ORDER_STEP = 1, 2, 3
SMALL_WINDOW, LARGE_WINDOW = 0x100000, 0x1000000
# Bytes that don't pack: in a new driver, about as many as a driver of twice the size takes, and in a file that
# has to stay behind the packed one
FOREIGN_SIZE, WALL_SIZE = 0x4000, 0x1000
# Drivers that a shell on a machine without a network can do without. The data packs shorter by far without them
NETWORK = ('TlsDxe', 'TlsAuthConfigDxe', 'HttpDxe', 'HttpBootDxe', 'HttpUtilitiesDxe', 'IScsiDxe')
FILE_ALIGNMENT = 8
# The module that sets up the memory, without which no firmware gets to its shell
NEEDED_MODULE = 'PlatformPei'

ARM = dict(
    program='qemu-system-aarch64', code='edk2-aarch64-code.fd', variables='edk2-arm-vars.fd',
    arguments=['-machine', 'virt', '-cpu', 'cortex-a72', '-device', 'virtio-blk-device,drive=esp'])
X64 = dict(
    program='qemu-system-x86_64', code='edk2-x86_64-code.fd', variables='edk2-i386-vars.fd',
    arguments=['-machine', 'q35', '-device', 'ide-hd,drive=esp'])


def firmware_folder(program, names):
    """The folder of QEMU's data that has all of these files, None without QEMU or without them"""
    if not shutil.which(program):
        return None
    r = subprocess.run([program, '-L', 'help'], stdout=subprocess.PIPE, text=True)
    return next((folder for folder in r.stdout.split('\n')
                 if folder and all(os.path.exists(os.path.join(folder, name)) for name in names)), None)


def console_text(data):
    """What a serial console shows, without the sequences that move the cursor and set colours"""
    return re.sub(rb'\x1b\[[0-9;=]*[A-Za-z]', b'', data.replace(b'\0', b''))


def boot(machine, code, variables, work, seconds):
    """(whether the shell ran its script, the seconds it took, the text of the console)"""
    shutil.rmtree(work, ignore_errors=True)
    disk = os.path.join(work, 'disk')
    os.makedirs(disk)
    shutil.copyfile(variables, os.path.join(work, 'variables.fd'))
    with open(os.path.join(disk, 'startup.nsh'), 'wb') as f:
        f.write(b'echo ' + MARKER + b'\r\nreset -s\r\n')
    console = os.path.join(work, 'console.log')
    command = [machine['program'], '-m', '512', '-display', 'none', '-no-reboot', '-monitor', 'none',
               '-net', 'none', '-serial', 'file:' + console, *machine['arguments'],
               '-drive', 'if=pflash,format=raw,readonly=on,file=' + code,
               '-drive', 'if=pflash,format=raw,file=' + os.path.join(work, 'variables.fd'),
               '-drive', 'if=none,id=esp,format=raw,file=fat:rw:' + disk]

    def text():
        if not os.path.exists(console):
            return b''
        with open(console, 'rb') as f:
            return console_text(f.read())

    start = time.time()
    with open(os.path.join(work, 'qemu.log'), 'wb') as log:
        process = subprocess.Popen(command, stdout=log, stderr=log)
        try:
            while time.time() - start < seconds and process.poll() is None and MARKER not in text():
                time.sleep(0.2)
        finally:
            process.kill()
            process.wait()
    return MARKER in text(), time.time() - start, text()


def item_at(items, image, position):
    """The innermost item that holds a byte of the image"""
    return snapread.covering(items, position)[-1]


def with_other_text(body, old, new):
    """The body of an item with the new text in place of the old one"""
    if len(old) != len(new) or body.count(old) != 1:
        raise ValueError('the text to change is not there once')
    return body.replace(old, new)


def packed_item_at(items, unpacked, text):
    """The innermost item with a text in the unpacked data of another one, {path: data}"""
    for path, data in sorted(unpacked.items()):
        if text in data:
            parent = next(i for i in items if i['path'] == path)
            return snapread.covering_unpacked(items, parent, data.index(text))[-1]
    raise ValueError('the text to change is not in packed data')


def with_other_guid(image, item):
    """A file with another byte in its GUID, which leaves its header checksum wrong"""
    start = item['base']
    return bytes([image[start] ^ 0xFF]) + image[start + 1:start + snapread.size(item)]


def without_fixed_mark(file):
    """An FFS file that may move, with its header checksum left as it is"""
    data = bytearray(file)
    data[FFS_ATTRIBUTES] &= ~FFS_FIXED
    return bytes(data)


def grown(file, growth):
    """A file with a raw section of so many bytes behind its sections, and with its header left as it is"""
    section = (4 + growth).to_bytes(3, 'little') + bytes([RAW_SECTION]) + b'\x5A' * growth
    return file + b'\0' * (-len(file) % 4) + section


def without_relocations(file):
    """A file whose PE32 image says that it has no relocations, so firmware can only run it where it is linked"""
    data = bytearray(file)
    start = data.find(b'MZ')
    if start == -1 or len(data) < start + PE_OFFSET + 4:
        raise ValueError('the file has no PE32 image')
    header = start + struct.unpack_from('<I', data, start + PE_OFFSET)[0]
    if data[header:header + 4] != b'PE\0\0':
        raise ValueError('the file has no PE32 image')
    data[header + CHARACTERISTICS_OFFSET] |= bootcode.HAS_NO_RELOCATIONS
    return bytes(data)


def with_files(volume, files):
    """The bytes of a volume with other files of the same sizes, {offset: bytes}"""
    data = bytearray(volume)
    for offset, file in files.items():
        data[offset:offset + len(file)] = file
    return bytes(data)


def pei_volume(firmware):
    """(the first volume with PEI modules, these modules)"""
    modules = [i for i in firmware.items if (i['type'], i['subtype']) == ('File', 'PEI module')]
    path = modules[0]['path'].rsplit('.', 1)[0]
    return firmware.at(path), [m for m in modules if m['path'].rsplit('.', 1)[0] == path]


def moved_modules(old, new):
    """The PEI modules that have another offset in the new firmware, as they were in the old one"""
    return [m for m in pei_volume(old)[1] if new.at(m['path'])['offset'] != m['offset']]


def has_to_be_linked_before(volume, module):
    """Whether a module would show nothing about the builder, as firmware could link it itself in memory, and the
    firmware can't do without it"""
    return volume['base'] is None and module['name'].endswith(NEEDED_MODULE)


def room_lacking(log):
    """How many bytes were lacking without any step (0) and with the best build of each one, by the log of a build.
    A step without a number gained nothing, or wasn't taken"""
    lacking = {}
    for step, missing, before, fitted in STEP.findall(log):
        lacking.setdefault(0, int(before or fitted, 16))
        number = int(missing or '0', 16)
        lacking[int(step)] = min(number, lacking.get(int(step), number))
    return lacking


def room_to_leave(lacking, step):
    """The free space with which a change fits with this step, and not with those before it"""
    before = [missing for number, missing in lacking.items() if number < step]
    if step not in lacking or not before:
        raise ValueError('the build took no step %d: %s' % (step, lacking))
    rest = lacking[step] + -lacking[step] % FILE_ALIGNMENT
    if rest >= min(before):
        raise ValueError('step %d gains too little to be tested: %s' % (step, lacking))
    return rest


def packed_anew(section, data, window):
    """A section with LZMA data from another packer, which holds the same data and refers back only so far. The
    builder never takes more bits of context than the old stream has, as an unpacker needs more memory for them.
    With none, it can't pack the same data much shorter than here"""
    head = struct.unpack_from('<H', section, LZMA_DATA_OFFSET)[0]
    filters = [dict(id=lzma.FILTER_LZMA1, preset=9, dict_size=window, lc=0, lp=0, pb=2, nice_len=273)]
    stream = lzma.compress(data, format=lzma.FORMAT_ALONE, filters=filters)
    # Python doesn't know the size when it writes the header, and firmware reads it from there
    stream = stream[:LZMA_SIZE_OFFSET] + struct.pack('<Q', len(data)) + stream[LZMA_SIZE_OFFSET + 8:]
    return (head + len(stream)).to_bytes(3, 'little') + section[3:head] + stream


def files_in(firmware, volume):
    return [i for i in firmware.items if i['type'] == 'File' and i['path'].rpartition('.')[0] == volume]


def scattered(firmware, volume):
    """The files of a volume that can change places, in an order that has nothing to do with their contents"""
    files = [i for i in files_in(firmware, volume) if i['subtype'] in ('DXE driver', 'Application', 'Freeform')
             and firmware.whole(i)[:16] != DXE_APRIORI]
    return sorted(files, key=lambda i: hashlib.sha256(firmware.whole(i)[:16]).digest())


def filler(free_space, volume_base, rest):
    """A file that takes the free space of a volume but for so many bytes"""
    place = free_space['base'] - volume_base
    size = free_space['body'] - -place % FILE_ALIGNMENT - rest
    return bootcode.data_file(0x60, bootcode.FREEFORM_TYPE, size)


class Firmware:
    """An image, and what the parser finds in it"""
    def __init__(self, tools, path, work):
        self.path = path
        with open(path, 'rb') as f:
            self.image = f.read()
        folder = tempfile.mkdtemp(dir=work)
        snapshot, data = os.path.join(folder, 'tree.snap'), os.path.join(folder, 'unpacked')
        os.mkdir(data)
        subprocess.run([tools.snapshot, '--unpacked', data, '-o', snapshot, path], check=True)
        self.items = snapread.parse(snapread.read(snapshot))
        self.unpacked = {}
        for name in os.listdir(data):
            with open(os.path.join(data, name), 'rb') as f:
                self.unpacked[os.path.splitext(name)[0]] = f.read()

    def at(self, path):
        return next(i for i in self.items if i['path'] == path)

    def body(self, item):
        return snapread.item_bytes(self.items, item, self.image, self.unpacked.get)

    def whole(self, item):
        return snapread.item_bytes(self.items, item, self.image, self.unpacked.get, 'whole')


class Images(Firmware):
    """The firmware of one machine, and the images made of it"""
    def __init__(self, tools, machine, work):
        self.tools, self.machine, self.work = tools, machine, work
        self.folder = firmware_folder(machine['program'], (machine['code'], machine['variables']))
        if not self.folder:
            return
        super().__init__(tools, os.path.join(self.folder, machine['code']), work)

    def run_builder(self, name, lines, firmware=None, options=()):
        """UEFIBuilder's run with a list of these lines, for this image or another"""
        firmware = firmware or self
        text = ['image ' + hashlib.sha256(firmware.image).hexdigest(), *lines]
        with open(os.path.join(self.work, name + '.txt'), 'w') as f:
            f.write('\n'.join(text) + '\n')
        allowed = [word for risk in RISKS for word in ('--allow', risk)]
        command = [self.tools.builder, firmware.path, f.name, '-o', self.image_path(name), *allowed, *options]
        return subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding='utf-8')

    def changed(self, name, lines, firmware=None):
        """The path of the image UEFIBuilder saved"""
        r = self.run_builder(name, lines, firmware)
        if r.returncode:
            raise RuntimeError('UEFIBuilder ended with %d:\n%s%s' % (r.returncode, r.stdout, r.stderr))
        return self.image_path(name)

    def is_refused(self, name, lines):
        return self.run_builder(name, lines).returncode == REFUSED

    def with_file(self, name, item, content):
        """The path of the image with another file, whose checksums the builder corrects"""
        return self.built(name, ['--replace-item', item['path'], self.new_bytes(name, content)])

    def replaced(self, name, item, content, part=''):
        """The path of the image with other bytes for an item, or with the part 'body ' only behind its header"""
        self.new_bytes(name, content)
        return self.changed(name, ['replace item %s %s%s.bin' % (item['path'], part, name)])

    def image_path(self, name):
        return os.path.join(self.work, name + '.fd')

    def new_bytes(self, name, content):
        """The path of a file with these bytes, which a list in the same folder can name without it"""
        path = os.path.join(self.work, name + '.bin')
        with open(path, 'wb') as f:
            f.write(content)
        return path

    def built(self, name, options, image=None):
        """The path of an image the snapshot tool made of this one or another, whatever stands against it"""
        command = [self.tools.snapshot, *options, '-o', self.image_path(name), image or self.path]
        subprocess.run(command, check=True, stdout=subprocess.PIPE)
        return self.image_path(name)

    def with_other_files(self, name, firmware, volume, files):
        """The path of a firmware with other files in a volume, which the builder leaves as they are"""
        content = self.new_bytes(name + '-volume', with_files(firmware.whole(volume), files))
        return self.built(name, ['--replace-item', volume['path'], content], firmware.path)

    def written(self, name, offset, content):
        """The path of an image with other bytes and nothing corrected"""
        with open(self.image_path(name), 'wb') as f:
            f.write(self.image[:offset] + content + self.image[offset + len(content):])
        return self.image_path(name)

    def boot(self, name, code, seconds=BOOT_SECONDS):
        return boot(self.machine, code, os.path.join(self.folder, self.machine['variables']),
                    os.path.join(self.work, name), seconds)


def report(name, passed, seconds, text):
    """One call to print for all of it, as the machines run at the same time"""
    result = '%-56s %s (%.1f s)' % (name, 'ok' if passed else 'FAILED', seconds)
    if not passed:
        result += '\n  ' + text[-600:].decode('latin-1').replace('\n', '\n  ')
    print(result, flush=True)
    return passed


def boot_with_packed_text(images, machine):
    """Whether the shell shows another text when the volume it is in had to be packed again"""
    old, new = (text.encode('utf-16-le') for text in (OLD_PACKED_TEXT, NEW_PACKED_TEXT))
    item = packed_item_at(images.items, images.unpacked, old)
    content = with_other_text(images.body(item), old, new)
    booted, seconds, text = images.boot('packed', images.replaced('packed', item, content, 'body '))
    shows_new = NEW_PACKED_TEXT.encode() in text and OLD_PACKED_TEXT.encode() not in text
    return report(machine + ', another text in packed data', booted and shows_new, seconds, text)


def boot_larger(images, machine):
    """Whether the shell shows another text when it is larger, and the volume it is in had to be packed again"""
    old, new = (text.encode('utf-16-le') for text in (OLD_PACKED_TEXT, NEW_PACKED_TEXT))
    item = packed_item_at(images.items, images.unpacked, old)
    while item['type'] != 'Section':
        item = next(i for i in images.items if i['path'] == item['path'].rsplit('.', 1)[0])
    content = with_other_text(images.body(item), old, new) + b'\x5A' * SHELL_GROWTH
    booted, seconds, text = images.boot('larger', images.replaced('larger', item, content, 'body '))
    shows_new = NEW_PACKED_TEXT.encode() in text and OLD_PACKED_TEXT.encode() not in text
    return report(machine + ', a larger shell in packed data', booted and shows_new, seconds, text)


def boot_inserted(images, machine, number):
    """Whether a new driver in the volume of the others runs, and a new PEI module behind the last one, which
    finds its line by an address the builder links"""
    drivers = [i for i in images.items if i['subtype'] == 'DXE driver']
    volume = drivers[0]['path'].rsplit('.', 1)[0]
    images.new_bytes('driver', bootcode.driver(number))
    path = images.changed('driver', ['insert into item %s driver.bin' % volume])
    booted, seconds, text = images.boot('driver', path)
    results = [report(machine + ', a new driver', booted and bootcode.DRIVER_LINE in text, seconds, text)]
    last = [i for i in images.items if (i['type'], i['subtype']) == ('File', 'PEI module')][-1]
    line = 'insert after item %s module.bin' % last['path']
    for name, relocations in (('a new PEI module', True), ('that module without relocations', False)):
        module = images.new_bytes('module', bootcode.pei_module(number, relocations))
        if relocations:
            path = images.changed('module', [line])
        else:
            start = time.time()
            refused = images.is_refused('refused', [line])
            results.append(report(machine + ', the tool refuses ' + name, refused, time.time() - start, b''))
            path = images.built('module', ['--insert-behind', last['path'], module])
        firmware = Firmware(images.tools, path, images.work)
        new = next(m for m in pei_volume(firmware)[1] if bootcode.MODULE_LINE in firmware.whole(m))
        locked = {new['offset']: without_relocations(firmware.whole(new))}
        path = images.with_other_files('locked', firmware, pei_volume(firmware)[0], locked)
        booted, seconds, text = images.boot('module', path)
        # Without relocations the builder can't link it, and it reads other bytes than its line
        shows_line = bootcode.MODULE_LINE in text
        results.append(report(machine + ', ' + name, booted and shows_line == relocations, seconds, text))
    return all(results)


def boot_removed(images, machine):
    """Whether the shell starts without a driver it doesn't need"""
    driver = next(i for i in images.items if i['subtype'] == 'DXE driver' and i['name'].endswith(NOT_NEEDED))
    booted, seconds, text = images.boot('removed', images.changed('removed', ['remove item ' + driver['path']]))
    return report(machine + ', without ' + driver['name'].rsplit(' ', 1)[-1], booted, seconds, text)


def boot_moved(images, machine):
    """Whether PEI modules that run in place still run when they moved, as the builder linked them for their new
    places, and keep the firmware from booting with their old bytes there. Some are marked fixed, so a build
    without that mark comes first"""
    lines = []
    for n, module in enumerate(pei_volume(images)[1]):
        file = images.whole(module)
        if without_fixed_mark(file) != file:
            images.new_bytes('free%d' % n, bootcode.finished(without_fixed_mark(file)))
            lines.append('replace item %s free%d.bin' % (module['path'], n))
    free = images
    if lines:
        free = Firmware(images.tools, images.changed('free', lines), images.work)
    first = pei_volume(free)[1][0]
    images.new_bytes('grown', bootcode.finished(grown(free.whole(first), MODULE_GROWTH)))
    path = images.changed('grown', ['replace item %s grown.bin' % first['path']], free)
    moved = Firmware(images.tools, path, images.work)
    modules = moved_modules(free, moved)
    volume = pei_volume(moved)[0]
    linked, unlinked = {}, {}
    for module in modules:
        new = moved.at(module['path'])
        linked[new['offset']], unlinked[new['offset']] = moved.whole(new), free.whole(module)
        if has_to_be_linked_before(volume, module):
            linked[new['offset']] = without_relocations(moved.whole(new))
            unlinked[new['offset']] = without_relocations(free.whole(module))
    booted, seconds, text = images.boot('moved', images.with_other_files('moved', moved, volume, linked))
    name = '%s, %d modules moved' % (machine, len(modules))
    results = [report(name, booted and len(modules) > 0, seconds, text)]
    control = images.with_other_files('unlinked', moved, volume, unlinked)
    booted, waited, text = images.boot('unlinked', control, max(seconds * PATIENCE, 10))
    results.append(report(machine + ', those modules without linking', not booted, waited, text))
    return all(results)


def packed_volume(firmware):
    """(the volume with the DXE core, the packed section around it, the file with that, the volume in flash)"""
    core = next(i for i in firmware.items if (i['type'], i['subtype']) == ('File', 'DXE core'))
    around = [firmware.at(core['path'][:n]) for n, c in enumerate(core['path']) if c == '.']
    section = next(i for i in around if i['path'] in firmware.unpacked)
    file = firmware.at(section['path'].rpartition('.')[0])
    return around[-1], section, file, firmware.at(file['path'].rpartition('.')[0])


def with_packed(images, name, firmware, window):
    """The line of a list that packs the drivers of a firmware by another packer"""
    section = packed_volume(firmware)[1]
    new = packed_anew(firmware.whole(section), firmware.unpacked[section['path']], window)
    images.new_bytes(name, new)
    return 'replace item %s %s.bin' % (section['path'], name)


def filled_up(images, name, firmware, rest):
    """A firmware whose volume in flash has only so many bytes of free space"""
    volume = packed_volume(firmware)[3]
    free = next(i for i in firmware.items if i['type'] == 'Free space'
                and i['path'].rpartition('.')[0] == volume['path'])
    images.new_bytes(name, filler(free, volume['base'], rest))
    path = images.changed(name, ['insert into item %s %s.bin' % (volume['path'], name)], firmware)
    return Firmware(images.tools, path, images.work)


def boot_step(images, name, prepared, step, lines, words):
    """Whether a new driver runs that only fits with this step for more room, which the tool tells the user in
    these words, and whether the prepared firmware boots without the driver too. The name is that of the machine
    and of the test"""
    file = '%s-%d' % (packed_volume(prepared)[0]['path'], step)
    r = images.run_builder(file, lines, prepared, ['--log'])
    out = r.stdout + r.stderr
    if r.returncode or room_lacking(out).get(step) != 0 or words not in out:
        return report(name, False, 0, out.encode())
    booted, seconds, text = images.boot(file + '-prepared', prepared.path)
    if not booted:
        return report(name + ', before it', False, seconds, text)
    booted, seconds, text = images.boot(file, images.image_path(file))
    return report(name, booted and bootcode.DRIVER_LINE in text, seconds, text)


def lines_of_driver(images, name, number, firmware):
    """The lines of a list that put a driver with bytes that don't pack to the others"""
    images.new_bytes(name, bootcode.driver(number, FOREIGN_SIZE))
    return ['insert into item %s %s.bin' % (packed_volume(firmware)[0]['path'], name)]


def boot_wider(images, machine, number):
    """Whether packed data runs that got a larger window, in a volume without any free space"""
    lines = [with_packed(images, 'narrow', images, SMALL_WINDOW)]
    narrow = Firmware(images.tools, images.changed('narrow', lines), images.work)
    prepared = filled_up(images, 'narrow-filled', narrow, 0)
    lines = lines_of_driver(images, 'wider', number, prepared)
    return boot_step(images, machine + ', a new driver with a larger window', prepared, WINDOW_STEP, lines,
                     'Packed with a window of 16 MB instead of 1 MB, as there was too little room')


def boot_passed(images, machine, number):
    """Whether firmware finds its packed file behind one that has to stay, where it didn't fit in front of it"""
    volume = packed_volume(images)[0]
    lines = ['remove item ' + i['path'] for i in files_in(images, volume['path']) if i['name'].endswith(NETWORK)]
    fewer = Firmware(images.tools, images.changed('fewer', lines), images.work)
    file = packed_volume(fewer)[2]
    # A packed file never gets shorter when it is packed again, so its section is replaced
    images.new_bytes('wall', bootcode.data_file(0x80, bootcode.RAW_TYPE, WALL_SIZE))
    lines = [with_packed(images, 'shorter', fewer, LARGE_WINDOW), 'insert after item %s wall.bin' % file['path']]
    prepared = Firmware(images.tools, images.changed('shorter', lines, fewer), images.work)
    wall = next(i for i in files_in(prepared, packed_volume(prepared)[3]['path']) if i['subtype'] == 'Raw')
    lines = ['keep item ' + wall['path'], *lines_of_driver(images, 'passed', number, prepared)]
    return boot_step(images, machine + ', a packed file behind one that stays', prepared, PASSING_STEP, lines,
                     'which has to stay, as there was too little room')


def boot_reordered(images, machine, number):
    """Whether drivers run in another order than before, which packs shorter than the one they had"""
    volume = packed_volume(images)[0]
    removed, inserted = [], []
    for n, file in enumerate(scattered(images, volume['path'])):
        images.new_bytes('scattered%d' % n, images.whole(file))
        removed.append('remove item ' + file['path'])
        inserted.append('insert into item %s scattered%d.bin' % (volume['path'], n))
    mixed = Firmware(images.tools, images.changed('mixed', removed + inserted), images.work)
    lines = [with_packed(images, 'scattered', mixed, LARGE_WINDOW)]
    mixed = Firmware(images.tools, images.changed('scattered', lines, mixed), images.work)
    full = filled_up(images, 'scattered-full', mixed, 0)
    lines = lines_of_driver(images, 'reordered', number, full)
    r = images.run_builder('reordered', lines, full, ['--log'])
    rest = room_to_leave(room_lacking(r.stdout + r.stderr), ORDER_STEP)
    prepared = filled_up(images, 'scattered-filled', mixed, rest)
    return boot_step(images, machine + ', drivers in another order', prepared, ORDER_STEP, lines,
                     'Drivers start in another order than before')


def boot_other_files(images):
    """Whether AArch64 shows another text, boots with another file, and doesn't when its checksum is wrong"""
    text_item = item_at(images.items, images.image, images.image.index(OLD_TEXT))
    content = with_other_text(images.body(text_item), OLD_TEXT, NEW_TEXT)
    changed = images.replaced('text', text_item, content, 'body ')
    booted, seconds, text = images.boot('text', changed)
    results = [report('AArch64, another text in an item', booted and NEW_TEXT in text and OLD_TEXT not in text,
                      seconds, text)]
    module = next(i for i in images.items if (i['type'], i['subtype']) == ('File', 'PEI module'))
    content = with_other_guid(images.image, module)
    booted, seconds, text = images.boot('file', images.with_file('file', module, content))
    results.append(report('AArch64, another file', booted, seconds, text))
    broken = images.written('broken', module['base'], content)
    booted, waited, text = images.boot('broken', broken, max(seconds * PATIENCE, 10))
    results.append(report('AArch64, that file with a wrong checksum', not booted, waited, text))
    return all(results)


def boot_other_core(images):
    """Whether x86-64 boots with another file that holds its SEC core"""
    core = next(i for i in images.items if (i['type'], i['subtype']) == ('File', 'SEC core'))
    content = with_other_guid(images.image, core)
    booted, seconds, text = images.boot('file', images.with_file('file', core, content))
    return report('x86-64, another file with the SEC core', booted, seconds, text)


def side_by_side(tests):
    """Whether all tests of a machine pass. Each has files of its own, and most of its time one program runs"""
    with ThreadPoolExecutor(TESTS_AT_ONCE) as pool:
        runs = [pool.submit(*test) for test in tests]
        return all([r.result() for r in runs])


def common_tests(images, machine, number):
    """What both machines boot, those that take longest first"""
    return [(boot_reordered, images, machine, number), (boot_wider, images, machine, number),
            (boot_inserted, images, machine, number), (boot_moved, images, machine),
            (boot_with_packed_text, images, machine), (boot_larger, images, machine),
            (boot_removed, images, machine)]


def boot_arm(tools, work):
    """None without QEMU for this machine, else whether all images did what they should"""
    images = Images(tools, ARM, work)
    if not images.folder:
        return None
    return side_by_side([*common_tests(images, 'AArch64', bootcode.ARM64), (boot_other_files, images)])


def boot_x64(tools, work):
    images = Images(tools, X64, work)
    if not images.folder:
        return None
    # The volume in flash of the other machine holds the PEI core, and no file passes another one there
    return side_by_side([(boot_passed, images, 'x86-64', bootcode.X64),
                         *common_tests(images, 'x86-64', bootcode.X64), (boot_other_core, images)])


def run_machine(tools, name, test):
    work = tempfile.mkdtemp(prefix='boot-test-')
    try:
        result = test(tools, work)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    if result is None:
        print('%s: skipped, as QEMU or its firmware is not installed' % name)
    return result


def run(tools):
    """Boots all images, those of both machines at the same time, and returns whether none failed"""
    machines = (('AArch64', boot_arm), ('x86-64', boot_x64))
    with ThreadPoolExecutor(len(machines)) as pool:
        runs = [pool.submit(run_machine, tools, name, test) for name, test in machines]
        return False not in [r.result() for r in runs]
