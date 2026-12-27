"""Boots images UEFIBuilder saved, in QEMU and VMware Fusion and with the firmware that comes with them. harness.py
boot-test calls this. A changed text on the serial console shows that the new bytes run, and the firmware's shell
that the rest still works. A file with a wrong header checksum keeps the firmware from booting. The same file boots
when the builder put it in, so the checksum is right for the firmware as well, and not only for the parser.

Other images get items of other sizes: a larger shell, a new driver and a new PEI module that write a line to the
console, a driver less, and a PEI module so much larger that the ones behind it move and have to be linked for
their new places. The same moved modules with their old bytes must not boot.

Firmware that unpacks its PEI modules to memory links them itself when it loads them, which would hide what the
builder did. Modules that have to show it say that they have no relocations, so the firmware takes them as they
are.

Three more images only fit with a step that the builder takes when it lacks room: a packed file that passes one
that has to stay, drivers in another order, and a larger window for packed data. Each is prepared so that the steps
before it don't make enough room, and the prepared image has to boot too.

An image of coreboot gets a new driver in its packed payload, once a small one and once one so large that the
payload has to move to another place of the file system. The moved payload must not start with a wrong byte in its
stream. The same payload is started packed with LZ4 as well, as it is, with a new driver and with a wrong byte.

QEMU's firmware also starts from an ELF file with the hashes of its segments, through a loader that starts nothing
with a wrong one. It has to run with a new driver, whose segment gets a new hash, and must not with the old hash.

A file of zeros makes the packed volume of the drivers larger than 16 MB, once the volume in flash has version 3
of the file system. Drivers have to start from it, also a new one. With version 2 in flash it must not boot.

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
import bootmachines
import cbfsimage
import elfread
import hashimages
import manifests
import snapread
import verifier

# The snapshot tool, and UEFIBuilder
Tools = collections.namedtuple('Tools', 'snapshot builder')

OLD_TEXT, NEW_TEXT = b'UEFI firmware (version ', b'UEFITool test (version '
# What the shell shows when it starts. It lies in a packed volume
OLD_PACKED_TEXT, NEW_PACKED_TEXT = 'Mapping table', 'UEFITool test'
BOOT_SECONDS = 120
TESTS_AT_ONCE = 4  # For each machine
# How much longer than a good boot to wait for one that must not come
PATIENCE = 2
# Firmware can crash in only some of its starts when a driver comes before one that it needs
STARTS_OF_ANOTHER_ORDER = 10
# How much the packed shell grows, and a PEI module: more than the pad files behind it hold, so the modules behind
# it move
SHELL_GROWTH, MODULE_GROWTH = 0x1000, 0x3000
# What a new driver has behind it so that the payload of coreboot needs more room than it has, and where its stream
# gets a wrong byte
MOVING_NOISE, BROKEN_BYTE = 0x10000, 0x1000
# The largest block of an LZ4 frame and the start of a frame with such blocks. A repeat of one byte that is worth a
# match, and how far before the end of a block the last match has to end
LZ4_BLOCK, LZ4_START = 0x400000, cbfsimage.LZ4_SIGNATURE + b'\x60\x70\x73'
REPEAT, LZ4_LAST_BYTES = re.compile(rb'(.)\1{11,}', re.DOTALL), 12
EMPTY_FILE_HEADER = 28  # With the name, which is empty
WRONG_SEGMENT = b'[wrong hash of a segment]'  # What our loader shows, before it turns the machine off
COREBOOT_SECONDS = 60  # How long a good start of coreboot takes at most, with other machines beside it
# Drivers that the shell can do without
NOT_NEEDED = ('RamDiskDxe', 'VirtioScsiDxe', 'UdfDxe', 'EbcDxe')
FFS_ATTRIBUTES, FFS_FIXED = 0x13, 0x04  # The firmware finds a file with that mark at its place
RAW_SECTION = 0x19
HASH_VOLUME_SIZE = 0x10000
# The file systems of volumes. Only version 3 has headers for LARGE_SIZE and more, and a packed volume gets
# OVER_LIMIT bytes over that
FFS_V2 = hashimages.VOLUME_GUID.bytes_le
FFS_V3 = uuid.UUID('5473c07a-3dcb-4dca-bd6f-1e9689e7349a').bytes_le
GUID_OFFSET = 0x10  # In the header of a volume
LARGE_SIZE, OVER_LIMIT, LARGE_FILE_BYTE = 0x1000000, 0x10000, 0x60
OLD_VERSION_TEXT = b'non-FFS3 formatted FV'  # What firmware says about a large section in a volume of version 2
PE_OFFSET, CHARACTERISTICS_OFFSET = 0x3C, 22  # In the DOS header, and in the PE header it leads to
LZMA_DATA_OFFSET, LZMA_SIZE_OFFSET = 0x14, 5  # In the header of a GUIDed section, and in that of LZMA data
# What UEFIBuilder asks about. The firmware here verifies nothing, so every answer is yes
HASH_RISKS = ('broken-hash', 'unverified-hash')
RISKS = (*HASH_RISKS, 'recovery', 'moved-target', 'wrong-checksum', 'own-file', 'start-order',
         'volume-version', 'larger-window')
REFUSED, OPEN_QUESTIONS = 3, 4  # Its exit codes for changes that nothing allows, and for those a yes allows
# How UEFIBuilder names the hashes that the verifier finds, and the questions about them, answered or not
HASH_NAMES = {'ami-v2': 'AMI v2 protected range hash', 'ami-v3': 'AMI v3 protected range hash',
              'dell-volume-hash': 'Dell volume hash', 'insyde': 'Insyde flash map hash',
              'phoenix': 'Phoenix protected range hash', 'lenovo-obb-digest': 'Lenovo OBB digest',
              'boot-guard-ibb': 'Boot Guard IBB hash',
              'key-manifest-signature': 'Boot Guard key manifest signature',
              'boot-policy-signature': 'Boot Guard boot policy signature'}
# How many of them the manifests of signed_images() have. The initial boot block has a hash for each algorithm
SIGNED_HASHES = {'boot-guard-ibb': 3, 'key-manifest-signature': 1, 'boot-policy-key': 1,
                 'boot-policy-signature': 1}
DELL_DIGESTS = 4  # Of each volume, one for each algorithm. The verifier says one word on all of them
RENEWED = re.compile(r'^ +\[[^\n]*: ([^:\n]+): calculated anew,', re.M)  # A line of UEFIBuilder's log
ASKED = re.compile(r'^( *)(?:Question|Allowed) (\S+): .*\n((?:\1 +.*\n)*)', re.M)
# The file that lists the drivers to start first, which firmware looks up by its name
DXE_APRIORI = uuid.UUID('fc510ee7-ffdc-11d4-bd41-0080c73c8881').bytes_le
# The protocols of the CPU, the timer, and interrupts. Firmware crashes in some of its starts when drivers that
# need them and don't state it come in another order, as the timer can run before anything handles interrupts
INTERRUPT_PROTOCOLS = [uuid.UUID(guid).bytes_le for guid in (
    '26baccb1-6f42-11d4-bce7-0080c73c8881', '26baccb3-6f42-11d4-bce7-0080c73c8881',
    '2890b3ea-053d-1643-ad0c-d64808da3ff1', '32898322-2da1-474a-baaa-f3f7cf569470',
    '38321dba-4fe0-4e17-8aec-413055eaedc1')]
# How a build ends that takes the steps for more room, by the lines of its log
STEP = re.compile(r'Step (\d), [^\n]*: (?:lacks ([0-9A-F]+)h bytes, ([0-9A-F]+)h before'
                  r'|fits, ([0-9A-F]+)h bytes were lacking)')
PASSING_STEP, ORDER_STEP, WINDOW_STEP = 1, 2, 3
SMALL_WINDOW, LARGE_WINDOW = 0x100000, 0x1000000
# Bytes that don't pack: in a new driver, about as many as a driver of twice the size takes, and in a file that
# has to stay behind the packed one
FOREIGN_SIZE, WALL_SIZE = 0x4000, 0x1000
PROBE_SIZE = 0x20000  # Of such bytes in a driver that is too large for any step
# Drivers that a shell on a machine without a network can do without. The data packs shorter by far without them
NETWORK = ('TlsDxe', 'TlsAuthConfigDxe', 'HttpDxe', 'HttpBootDxe', 'HttpUtilitiesDxe', 'IScsiDxe')
FILE_ALIGNMENT = 8
# The module that sets up the memory, without which no firmware gets to its shell
NEEDED_MODULE = 'PlatformPei'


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


def packed_text(firmware):
    """(the item with the text of the shell, that text and the new one as the firmware stores them). Some shells
    have two bytes for a character and some have one"""
    for encoding in ('utf-16-le', 'latin-1'):
        old = OLD_PACKED_TEXT.encode(encoding)
        if any(old in data for data in firmware.unpacked.values()):
            item = packed_item_at(firmware.items, firmware.unpacked, old)
            return item, old, NEW_PACKED_TEXT.encode(encoding)
    raise ValueError('the text of the shell is not in packed data')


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


def with_version(image, volume, guid):
    """An image with a volume of another file system, by its GUID alone, and with the right checksum for that"""
    start = volume['base']
    length = struct.unpack_from('<H', image, start + hashimages.VOLUME_HEADER_LENGTH)[0]
    header = bytearray(image[start:start + length])
    header[GUID_OFFSET:GUID_OFFSET + len(guid)] = guid
    struct.pack_into('<H', header, hashimages.VOLUME_SUM, 0)
    rest = -sum(struct.unpack('<%dH' % (length // 2), header)) % 0x10000
    struct.pack_into('<H', header, hashimages.VOLUME_SUM, rest)
    return hashimages.with_bytes(image, start, bytes(header))


def file_over_limit(firmware, volume):
    """A file of zeros for a volume in a section, which makes the section larger than 16 MB"""
    section = next(i for i in firmware.items if i['path'] == volume['path'].rpartition('.')[0])
    free = sum(snapread.size(i) for i in firmware.items if i['type'] == 'Free space'
               and i['path'].rpartition('.')[0] == volume['path'])
    return bootcode.empty_data_file(LARGE_FILE_BYTE, free + LARGE_SIZE - snapread.size(section) + OVER_LIMIT)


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


def lacking_before(lacking, step):
    """How many bytes were lacking at best before this step"""
    before = [missing for number, missing in lacking.items() if number < step]
    if step not in lacking or not before:
        raise ValueError('the build took no step %d: %s' % (step, lacking))
    return min(before)


def room_to_leave(lacking, step):
    """The free space with which a change fits with this step, and not with those before it"""
    before = lacking_before(lacking, step)
    rest = lacking[step] + -lacking[step] % FILE_ALIGNMENT
    if rest >= before:
        raise ValueError('step %d gains too little to be tested: %s' % (step, lacking))
    return rest


def size_for_step(lacking, step, size):
    """How many bytes that don't pack a new driver can have to fit with this step, and not with those before it,
    from what was lacking with too many of them. It is halfway between both, as the drivers around them pack to
    another size too"""
    before = lacking_before(lacking, step)
    too_many = (lacking[step] + before) // 2
    if lacking[step] >= before or too_many >= size:
        raise ValueError('step %d gains too little to be tested: %s' % (step, lacking))
    return size - too_many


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


def hides_interrupt_need(firmware, file):
    """Whether a driver names one of these protocols and doesn't state that it needs it. One without dependencies
    starts when all of them are there"""
    stated = b''.join(firmware.body(i) for i in firmware.items if i['path'].rpartition('.')[0] == file['path']
                      and i['subtype'] in ('DXE dependency', 'MM dependency'))
    whole = firmware.whole(file)
    return bool(stated) and any(guid in whole and guid not in stated for guid in INTERRUPT_PROTOCOLS)


def scattered(firmware, volume):
    """The files of a volume that can change places, in an order that has nothing to do with their contents"""
    files = [i for i in files_in(firmware, volume) if i['subtype'] in ('DXE driver', 'Application', 'Freeform')
             and firmware.whole(i)[:16] != DXE_APRIORI
             and not hides_interrupt_need(firmware, i)]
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
    def __init__(self, tools, machine, work, path=None):
        self.tools, self.machine, self.work = tools, machine, work
        super().__init__(tools, path or machine.firmware(), work)

    def driver(self, noise_size=0):
        """A new driver for this machine"""
        return bootcode.driver(self.machine.number, noise_size, self.machine.port)

    def run_builder(self, name, lines, firmware=None, options=(), risks=RISKS):
        """UEFIBuilder's run with a list of these lines, for this image or another, and a yes to these questions"""
        firmware = firmware or self
        text = ['image ' + hashlib.sha256(firmware.image).hexdigest(), *lines]
        with open(os.path.join(self.work, name + '.txt'), 'w') as f:
            f.write('\n'.join(text) + '\n')
        allowed = [word for risk in risks for word in ('--allow', risk)]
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

    def saved(self, name, image):
        with open(self.image_path(name), 'wb') as f:
            f.write(image)
        return self.image_path(name)

    def written(self, name, offset, content):
        """The path of an image with other bytes and nothing corrected"""
        return self.saved(name, hashimages.with_bytes(self.image, offset, content))

    def boot(self, name, code, seconds=BOOT_SECONDS):
        return self.machine.boot(code, os.path.join(self.work, name), seconds)


REPORTED = []  # Whether each result of this run was right


def report(name, passed, seconds, text):
    """One call to print for all of it, as the machines run at the same time"""
    REPORTED.append(passed)
    result = '%-56s %s (%.1f s)' % (name, 'ok' if passed else 'FAILED', seconds)
    if not passed:
        result += '\n  ' + text[-600:].decode('latin-1').replace('\n', '\n  ')
    print(result, flush=True)
    return passed


def boot_with_packed_text(images, machine):
    """Whether the shell shows another text when the volume it is in had to be packed again"""
    item, old, new = packed_text(images)
    content = with_other_text(images.body(item), old, new)
    booted, seconds, text = images.boot('packed', images.replaced('packed', item, content, 'body '))
    shows_new = NEW_PACKED_TEXT.encode() in text and OLD_PACKED_TEXT.encode() not in text
    return report(machine + ', another text in packed data', booted and shows_new, seconds, text)


def boot_larger(images, machine):
    """Whether the shell shows another text when it is larger, and the volume it is in had to be packed again"""
    item, old, new = packed_text(images)
    while item['type'] != 'Section':
        item = next(i for i in images.items if i['path'] == item['path'].rsplit('.', 1)[0])
    content = with_other_text(images.body(item), old, new) + b'\x5A' * SHELL_GROWTH
    booted, seconds, text = images.boot('larger', images.replaced('larger', item, content, 'body '))
    shows_new = NEW_PACKED_TEXT.encode() in text and OLD_PACKED_TEXT.encode() not in text
    return report(machine + ', a larger shell in packed data', booted and shows_new, seconds, text)


def boot_inserted(images, machine):
    """Whether a new driver in the volume of the others runs"""
    drivers = [i for i in images.items if i['subtype'] == 'DXE driver']
    volume = drivers[0]['path'].rsplit('.', 1)[0]
    images.new_bytes('driver', images.driver())
    path = images.changed('driver', ['insert into item %s driver.bin' % volume])
    booted, seconds, text = images.boot('driver', path)
    return report(machine + ', a new driver', booted and bootcode.DRIVER_LINE in text, seconds, text)


def boot_new_module(images, machine):
    """Whether a new PEI module behind the last one runs, which finds its line by an address the builder links"""
    results = []
    last = [i for i in images.items if (i['type'], i['subtype']) == ('File', 'PEI module')][-1]
    line = 'insert after item %s module.bin' % last['path']
    for name, relocations in (('a new PEI module', True), ('that module without relocations', False)):
        module = images.new_bytes('module', bootcode.pei_module(images.machine.number, relocations))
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


def boot_step(images, name, prepared, step, lines, words, starts=1):
    """Whether a new driver runs in each of so many starts that only fits with this step for more room, which the
    tool tells the user in these words, and whether the prepared firmware boots without the driver too. The name is
    that of the machine and of the test"""
    file = '%s-%d' % (packed_volume(prepared)[0]['path'], step)
    r = images.run_builder(file, lines, prepared, ['--log'])
    out = r.stdout + r.stderr
    if r.returncode or room_lacking(out).get(step) != 0 or words not in out:
        return report(name, False, 0, out.encode())
    booted, seconds, text = images.boot(file + '-prepared', prepared.path)
    if not booted:
        return report(name + ', before it', False, seconds, text)
    total = 0
    for start in range(1, starts + 1):
        booted, seconds, text = images.boot(file, images.image_path(file))
        total += seconds
        if not booted or bootcode.DRIVER_LINE not in text:
            which = ', start %d of %d' % (start, starts) if starts > 1 else ''
            return report(name + which, False, seconds, text)
    return report(name, True, total, text)


def lines_of_driver(images, name, firmware, size=FOREIGN_SIZE):
    """The lines of a list that put a driver with so many bytes that don't pack to the others"""
    images.new_bytes(name, images.driver(size))
    return ['insert into item %s %s.bin' % (packed_volume(firmware)[0]['path'], name)]


def boot_wider(images, machine):
    """Whether packed data runs that got a larger window, in a volume without any free space"""
    lines = [with_packed(images, 'narrow', images, SMALL_WINDOW)]
    narrow = Firmware(images.tools, images.changed('narrow', lines), images.work)
    prepared = filled_up(images, 'narrow-filled', narrow, 0)
    # Another order of the drivers gains some room before that, on some machines enough for a small driver
    r = images.run_builder('probe', lines_of_driver(images, 'probe', prepared, PROBE_SIZE), prepared, ['--log'])
    size = size_for_step(room_lacking(r.stdout + r.stderr), WINDOW_STEP, PROBE_SIZE)
    lines = lines_of_driver(images, 'wider', prepared, size)
    return boot_step(images, machine + ', a new driver with a larger window', prepared, WINDOW_STEP, lines,
                     'Packed with a window of 16 MB instead of 1 MB')


def boot_passed(images, machine):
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
    lines = ['keep item ' + wall['path'], *lines_of_driver(images, 'passed', prepared)]
    return boot_step(images, machine + ', a packed file behind one that stays', prepared, PASSING_STEP, lines,
                     'which has to stay, as there was too little room')


def boot_reordered(images, machine):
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
    lines = lines_of_driver(images, 'reordered', full)
    r = images.run_builder('reordered', lines, full, ['--log'])
    rest = room_to_leave(room_lacking(r.stdout + r.stderr), ORDER_STEP)
    prepared = filled_up(images, 'scattered-filled', mixed, rest)
    return boot_step(images, machine + ', drivers in another order', prepared, ORDER_STEP, lines,
                     'Drivers start in another order than before', STARTS_OF_ANOTHER_ORDER)


def boot_large(images, machine):
    """Whether drivers start from a volume of more than 16 MB, and only where the one around it has version 3"""
    volume, _, _, outer = packed_volume(images)
    images.new_bytes('zeros', file_over_limit(images, volume))
    line = 'insert into item %s zeros.bin' % volume['path']
    start = time.time()
    # The volume in flash holds the PEI core, so it can't become one of version 3
    refused = images.is_refused('large-refused', [line])
    results = [report(machine + ', the tool refuses 16 MB in version 2', refused, time.time() - start, b'')]
    path = images.saved('version3', with_version(images.image, outer, FFS_V3))
    path = images.changed('large', [line], Firmware(images.tools, path, images.work))
    booted, seconds, text = images.boot('large', path)
    results.append(report(machine + ', a volume of more than 16 MB', booted, seconds, text))
    large = Firmware(images.tools, path, images.work)
    path = images.saved('large-old', with_version(large.image, outer, FFS_V2))
    old, waited, text = images.boot('large-old', path, max(seconds * PATIENCE, 10))
    results.append(report(machine + ', that volume in one of version 2', not old and OLD_VERSION_TEXT in text,
                          waited, text))
    images.new_bytes('large-driver', images.driver())
    path = images.changed('large-driver', ['insert into item %s large-driver.bin' % volume['path']], large)
    booted, seconds, text = images.boot('large-driver', path)
    results.append(report(machine + ', a new driver in that volume', booted and bootcode.DRIVER_LINE in text,
                          seconds, text))
    return all(results)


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


def without_raising(name, test, *args):
    """What a test returns, or a failure with its name if it raises. The builder's tools end with SystemExit"""
    try:
        return test(*args)
    except (Exception, SystemExit) as e:  # noqa: BLE001
        REPORTED.append(False)
        print('%s: FAILED, %s: %s' % (name, type(e).__name__, e), flush=True)
        return False


def name_of(test, images, machine='', *_):
    """The machine and the name of a function of this file, such as boot_large_volume"""
    name = test.__name__.replace('boot_', '').replace('_', ' ')
    return '%s, %s' % (machine, name) if machine else name


def side_by_side(tests):
    """Whether all tests of a machine pass. Each has files of its own, and most of its time one program runs"""
    with ThreadPoolExecutor(TESTS_AT_ONCE) as pool:
        runs = [pool.submit(without_raising, name_of(*test), *test) for test in tests]
        return all([r.result() for r in runs])


def boot_wrong_checksum(images, machine):
    """Whether the firmware boots as it is, and doesn't when the header checksum of its packed file is wrong"""
    booted, seconds, text = images.boot('as-it-is', images.path)
    results = [report(machine + ', as it is', booted, seconds, text)]
    file = packed_volume(images)[2]
    broken = images.written('broken', file['base'], with_other_guid(images.image, file))
    booted, waited, text = images.boot('broken', broken, max(seconds * PATIENCE, 10))
    results.append(report(machine + ', a packed file with a wrong checksum', not booted, waited, text))
    return all(results)


def disagreements(verdicts, output):
    """A line for each hash that is wrong in the running machine though UEFIBuilder didn't ask about it, and for
    each it asked about that isn't wrong"""
    if verdicts is None:
        return ['the verifier did not come to its end']
    asked = ''.join(items for _, risk, items in ASKED.findall(output) if risk in HASH_RISKS)
    lines = []
    for mechanism, name in HASH_NAMES.items():
        found = [v.is_right for v in verdicts if v.mechanism == mechanism]
        if not all(found) and name not in asked:
            lines.append(name + ' is wrong, and UEFIBuilder did not ask about it')
        elif name in asked and not found:
            lines.append('UEFIBuilder asked about the %s, which the verifier has not found' % name)
        elif name in asked and all(found):
            lines.append('UEFIBuilder asked about the %s, which is right' % name)
    return lines


def not_noticed(verdicts, old, new):
    """A line for each hash that the verifier should call wrong and doesn't, or the other way round. The old and
    the new hashes are in the order of the verdicts, and one that didn't change is still right"""
    if verdicts is None:
        return ['the verifier did not come to its end']
    lines = ['the old hash is right for ' + str(v) if v.is_right else 'an unchanged hash is wrong for ' + str(v)
             for v, before, after in zip(verdicts, old, new) if bool(v.is_right) != (before == after)]
    changed = {mechanism for (mechanism, before), (_, after) in zip(old, new) if before != after}
    return lines + ['the change left the hashes of %s as they were' % m for m in {m for m, _ in new} - changed]


def unlike(verdicts, mechanisms):
    """A line for each kind of hash that is wrong and not among these, and for each of these that is right"""
    if verdicts is None:
        return ['the verifier did not come to its end']
    wrong = {v.mechanism for v in verdicts if not v.is_right}
    return ['the %s is %s' % (HASH_NAMES.get(m, m), 'wrong' if m in wrong else 'still right')
            for m in sorted(wrong ^ mechanisms)]


def miscounted(verdicts, expected):
    """A line for each kind of hash that the verifier found more or less often than in {mechanism: count}"""
    if verdicts is None:
        return ['the verifier did not come to its end']
    found = collections.Counter(v.mechanism for v in verdicts)
    wanted = collections.Counter(expected)
    return ['the verifier found the %s %d times instead of %d' % (HASH_NAMES.get(m, m), found[m], wanted[m])
            for m in sorted(set(found) | set(wanted)) if found[m] != wanted[m]]


def not_stated(log, old, new):
    """A line for each kind of hash that changed more or less often than UEFIBuilder's log says. The old and the
    new hashes are in the same order"""
    changed = collections.Counter(HASH_NAMES[m] for (m, before), (_, after) in zip(old, new) if before != after
                                  for _ in range(DELL_DIGESTS if m == 'dell-volume-hash' else 1))
    stated = collections.Counter(RENEWED.findall(log))
    return ['UEFIBuilder stated %d new %s instead of %d' % (stated[name], name, changed[name])
            for name in sorted(set(changed) | set(stated)) if stated[name] != changed[name]]


def with_verifier(images):
    """The firmware with the verifier among its drivers and a gap behind the volume that holds them, None without
    the programs that build it"""
    machine = images.machine
    code = verifier.driver(machine.number, machine.port, *machine.readable(len(images.image)), images.work)
    if code is None:
        return None
    section = bootcode.section(bootcode.PE32_SECTION, code)
    images.new_bytes('verifier', bootcode.ffs_file(0x40, bootcode.DRIVER_TYPE, section))
    volume, _, _, flash = packed_volume(images)
    gap = images.saved('gap', hashimages.with_gap(images.image, flash['base'], HASH_VOLUME_SIZE))
    line = 'insert into item %s verifier.bin' % volume['path']
    path = images.changed('verifier', [line], Firmware(images.tools, gap, images.work))
    return Firmware(images.tools, path, images.work)


def with_hash_files(images, name, firmware):
    """A firmware with hash files over the volume that holds its drivers, and these files. They go into the last
    volume, which starts the machine, and Insyde's map into the gap in front of it. Firmware with one volume gets
    a second one in that gap, as no hash can cover itself, and None if drivers can't read that far"""
    flash = packed_volume(firmware)[3]
    covered = flash['base'], snapread.size(flash)
    if not images.machine.is_below_4_gb:
        start, size = images.machine.readable(len(firmware.image))
        if sum(covered) + HASH_VOLUME_SIZE > start + size:
            return None, None
        files = hashimages.hash_files(firmware.image, covered, None)
        volume = hashimages.volume_with([f.content for f in files], HASH_VOLUME_SIZE)
        image = hashimages.with_bytes(firmware.image, sum(covered), volume)
        return Firmware(images.tools, images.saved(name, image), images.work), files
    address = bootmachines.FOUR_GB - len(firmware.image)
    files = hashimages.hash_files(firmware.image, covered, address)
    flash_map = hashimages.insyde_map(firmware.image, covered, address)
    path = images.saved(name + '-map', hashimages.with_bytes(firmware.image, sum(covered), flash_map.content))
    last = last_volume(Firmware(images.tools, path, images.work))
    path = with_inserted(images, name, path, last, [f.content for f in files])
    return Firmware(images.tools, path, images.work), [*files, flash_map]


def last_volume(firmware):
    return [i for i in firmware.items if i['type'] == 'Volume' and i['base'] is not None][-1]


def with_inserted(images, name, path, volume, files):
    """The path of an image with more files in a volume"""
    for n, content in enumerate(files):
        file = images.new_bytes('%s%d' % (name, n), content)
        path = images.built('%s%d' % (name, n), ['--insert-into', volume['path'], file], path)
    return path


def signed_images(images, prepared, files):
    """Two firmwares with a FIT and signed manifests in the last volume. The initial boot block of the open one is
    what that volume has in the machine's own firmware, and a data file. In the sealed one the hash files belong to
    it too"""
    path = with_inserted(images, 'rooms', prepared.path, last_volume(prepared), hashimages.rooms())
    roomy = Firmware(images.tools, path, images.work)
    start = last_volume(images)['path'] + '.'
    names = {i['name'] for i in images.items
             if i['path'].startswith(start) and i['type'] == 'File' and i['subtype'] != 'Pad'}
    block = [(i['base'], snapread.size(i)) for i in roomy.items if i['type'] == 'File' and i['name'] in names]
    address = bootmachines.FOUR_GB - len(roomy.image)
    signed = []
    with manifests.new_key(images.work) as key:
        for name, covered in (('open', block), ('sealed', block + hashimages.ranges(roomy.image, files))):
            image = hashimages.with_manifests(roomy.image, covered, address, key)
            signed.append(Firmware(images.tools, images.saved(name, image), images.work))
    return signed


def boot_verified(images, name, path, findings):
    """Whether an image starts and this function finds nothing in the verdicts of the verifier in it"""
    booted, seconds, text = images.boot(os.path.basename(path)[:-3], path)
    wrong = findings(verifier.verdicts(text.decode('latin-1')))
    if wrong:
        text += '\n'.join(['', *wrong]).encode()
    return report(name, booted and not wrong, seconds, text)


def with_new_driver(firmware):
    """The line of a list that puts another driver among the packed ones"""
    return 'insert into item %s driver.bin' % packed_volume(firmware)[0]['path']


def hashes_of(files):
    """{mechanism: how many hashes of it these files hold}"""
    return collections.Counter(one.mechanism for file in files for one in file.hashes)


def boot_new_hashes(images, machine, prepared, files, others):
    """Whether hashes that UEFIBuilder calculates anew are right in the running machine, and the old ones wrong.
    The firmware has other hashes too, which stay right, {mechanism: count}"""
    run = images.run_builder('new-hashes', [with_new_driver(prepared)], prepared,
                             risks=[r for r in RISKS if r not in HASH_RISKS])
    if run.returncode:
        return report(machine + ', hashes after a change', False, 0, (run.stdout + run.stderr).encode())
    with open(images.image_path('new-hashes'), 'rb') as f:
        changed = f.read()
    stale = images.saved('old-hashes', hashimages.with_old_hashes(changed, prepared.image, files))
    old, new = ([(p.mechanism, image[p.offset:p.offset + p.size])
                 for p in hashimages.places(prepared.image, files)] for image in (prepared.image, changed))
    in_files = hashes_of(files)
    expected = {**in_files, **others}
    with open(images.image_path('new-hashes') + '.log', encoding='utf-8') as f:
        log = f.read()

    def all_right(verdicts):
        return miscounted(verdicts, expected) or unlike(verdicts, set())

    def new_are_right(verdicts):
        return disagreements(verdicts, run.stdout) or all_right(verdicts) or not_stated(log, old, new)

    def old_are_wrong(verdicts):
        of_files = [v for v in verdicts or () if v.mechanism in in_files]
        return miscounted(verdicts, expected) or unlike(verdicts, set(in_files)) or not_noticed(of_files, old, new)

    return all([boot_verified(images, machine + ', ' + name, path, findings) for name, path, findings in (
        ('hashes as prepared', prepared.path, all_right),
        ('hashes after a change', images.image_path('new-hashes'), new_are_right),
        ('hashes left as they were', stale, old_are_wrong))])


def boot_sealed(images, machine, sealed, files):
    """Whether UEFIBuilder asks about each hash and signature that a change breaks in signed data, or under a hash
    in them, and the running machine finds those wrong and no others"""
    images.new_bytes('data', hashimages.data_room(b'changed'))
    images.new_bytes('key-manifest', hashimages.next_key_manifest(sealed.image))
    in_files = hashes_of(files)
    expected = {**in_files, **SIGNED_HASHES}
    results = []
    for name, lines, broken in (
            ('a change in signed data', ['replace %s body data.bin' % hashimages.DATA_FILE,
                                         'replace %s body key-manifest.bin' % hashimages.KEY_MANIFEST_FILE],
             {'boot-guard-ibb', 'key-manifest-signature'}),
            ('a change under a signed hash', [with_new_driver(sealed)], set(in_files))):
        file, title = name.replace(' ', '-'), '%s, %s' % (machine, name)
        refused = images.run_builder(file, lines, sealed, risks=[r for r in RISKS if r != 'broken-hash'])
        run = images.run_builder(file, lines, sealed)
        if refused.returncode != OPEN_QUESTIONS or run.returncode:
            results.append(report(title, False, 0, ''.join(
                [refused.stdout, refused.stderr, run.stdout, run.stderr]).encode()))
            continue

        def findings(verdicts, output=run.stdout, kinds=broken):
            return miscounted(verdicts, expected) or disagreements(verdicts, output) or unlike(verdicts, kinds)

        results.append(boot_verified(images, title, images.image_path(file), findings))
    return all(results)


def boot_hashes(images, machine):
    """Hashes and signatures before and after a change, as a driver in the running machine sees them"""
    firmware = with_verifier(images)
    if firmware is None:
        print('%s, hashes: skipped, as clang or lld-link is not installed' % machine, flush=True)
        return True
    images.new_bytes('driver', images.driver())
    prepared, files = with_hash_files(images, 'hashes', firmware)
    if prepared is None:
        print('%s, hashes: skipped, as drivers can not read all of this firmware' % machine, flush=True)
        return True
    if not images.machine.is_below_4_gb:
        return boot_new_hashes(images, machine, prepared, files, {})
    if not manifests.has_openssl():
        print('%s, signed images: skipped, as openssl is not installed' % machine, flush=True)
        return boot_new_hashes(images, machine, prepared, files, {})
    signed, sealed = signed_images(images, prepared, files)
    return side_by_side([(boot_new_hashes, images, machine, signed, files, SIGNED_HASHES),
                         (boot_sealed, images, machine, sealed, files)])


def payload_of(image):
    """The file with the first payload of a coreboot image"""
    return next(f for system in cbfsimage.file_systems(image) for f in system.files if f.type == cbfsimage.PAYLOAD)


def lz4_length(length):
    """What follows the token for a length that its four bits don't hold"""
    return b'' if length < 15 else b'\xff' * ((length - 15) // 255) + bytes([(length - 15) % 255])


def lz4_block(data):
    """A block in which only the repeats of one byte are packed"""
    out, at = [], 0
    for repeat in REPEAT.finditer(data, 0, max(len(data) - LZ4_LAST_BYTES, 0)):
        text, match = data[at:repeat.start() + 1], repeat.end() - repeat.start() - 1 - 4
        out += [bytes([min(len(text), 15) << 4 | min(match, 15)]), lz4_length(len(text)), text, b'\1\0',
                lz4_length(match)]
        at = repeat.end()
    text = data[at:]
    return b''.join([*out, bytes([min(len(text), 15) << 4]), lz4_length(len(text)), text])


def lz4_of_repeats(data):
    """An LZ4 frame from the simplest packer there is, so that the image doesn't depend on that of the builder"""
    blocks = [lz4_block(data[at:at + LZ4_BLOCK]) for at in range(0, len(data), LZ4_BLOCK)]
    return b''.join([LZ4_START, *(struct.pack('<I', len(block)) + block for block in blocks), bytes(4)])


def lz4_segments(image, payload):
    """The data of a payload with all its segments packed with LZ4"""
    first = min(start for _, start, *_ in cbfsimage.streams_of(image, payload)) - payload.data
    table, frames = bytearray(image[payload.data:payload.data + first]), b''
    for entry in range(0, first, struct.calcsize(cbfsimage.SEGMENT)):
        kind, method, offset, address, size, memory = struct.unpack_from(cbfsimage.SEGMENT, table, entry)
        if kind == cbfsimage.LAST_SEGMENT:
            break
        if size:
            stream = image[payload.data + offset:payload.data + offset + size]
            frame = lz4_of_repeats(cbfsimage.UNPACKERS.get(method, bytes)(stream))
            struct.pack_into(cbfsimage.SEGMENT, table, entry, kind, cbfsimage.LZ4, first + len(frames), address,
                             len(frame), memory)
            frames += frame
    return bytes(table) + frames


def empty_file(size):
    """A file of coreboot for free space, or nothing for no space"""
    if not size:
        return b''
    header = cbfsimage.MAGIC + struct.pack(cbfsimage.HEADER, size - EMPTY_FILE_HEADER, cbfsimage.EMPTY[1], 0,
                                           EMPTY_FILE_HEADER)
    return header.ljust(EMPTY_FILE_HEADER, b'\0').ljust(size, b'\xff')


def with_lz4_payload(image):
    """A coreboot image with its payload packed with LZ4 at the start of the largest empty file, and an empty file
    in its old place. None if it doesn't fit there"""
    payload = payload_of(image)
    system = next(s for s in cbfsimage.file_systems(image) if payload in s.files)
    empty = [f for f in system.files if f.type in cbfsimage.EMPTY]
    if not empty:
        return None
    room = max(empty, key=lambda f: f.end - f.start)
    data = lz4_segments(image, payload)
    header = bytearray(image[payload.start:payload.data])
    struct.pack_into('>I', header, len(cbfsimage.MAGIC), len(data))
    file = bytes(header) + data
    file += b'\xff' * (-len(file) % cbfsimage.ALIGNMENT)
    left = room.end - room.start - len(file)
    if left < 0 or 0 < left < EMPTY_FILE_HEADER:
        return None
    behind = min([f.start for f in system.files if f.start > payload.start], default=system.end)
    image = hashimages.with_bytes(image, room.start, file + empty_file(left))
    return hashimages.with_bytes(image, payload.start, empty_file(behind - payload.start))


def with_driver_in_payload(images, name, noise_size):
    """(the path of a coreboot image with a new driver in its payload, whether the payload moved for it)"""
    drivers = [i for i in images.items if i['subtype'] == 'DXE driver']
    images.new_bytes(name, images.driver(noise_size))
    path = images.changed(name, ['insert into item %s %s.bin' % (drivers[0]['path'].rsplit('.', 1)[0], name)])
    with open(path, 'rb') as f:
        return path, payload_of(f.read()).start != payload_of(images.image).start


def boot_unchanged(images, title):
    """Whether the image starts at all"""
    return report(title + ', as it is', *images.boot('unchanged', images.path))


def boot_payload(images, title, moves):
    """Whether a new driver in the packed payload runs, with the payload in its place or in another one"""
    name = 'moved-driver' if moves else 'driver'
    path, has_moved = with_driver_in_payload(images, name, MOVING_NOISE if moves else 0)
    booted, seconds, text = images.boot(name, path)
    passed = booted and bootcode.DRIVER_LINE in text and has_moved == moves
    if has_moved != moves:
        text += b'\nThe payload has moved' if has_moved else b'\nThe payload has not moved'
    what = '%s, a new driver in %s payload' % (title, 'a moved' if moves else 'the')
    return report(what, passed, seconds, text)


def wrong_place(method, size):
    """Where in a stream a wrong byte spoils all that is unpacked behind it. In a text of LZ4, which is stored as
    it is, it would only be one wrong byte of code, so it has to be the first token there"""
    if method == cbfsimage.LZ4:
        return cbfsimage.LZ4_HEADER_SIZE + struct.calcsize('<I')
    return min(BROKEN_BYTE, size // 2)


def boot_broken_payload(images, title):
    """Whether a wrong byte in the stream of a payload with a new driver shows"""
    path, _ = with_driver_in_payload(images, 'broken-driver', MOVING_NOISE)
    with open(path, 'rb') as f:
        image = bytearray(f.read())
    method, start, end, *_ = cbfsimage.streams_of(image, payload_of(image))[0]
    image[start + wrong_place(method, end - start)] ^= 0xFF
    booted, seconds, text = images.boot('broken', images.saved('broken', image), COREBOOT_SECONDS * PATIENCE)
    return report(title + ', a wrong byte in the payload does not start', not booted, seconds, text)


def boot_old_hash(images, title):
    """Whether the loader turns an image with a new driver down that has the old hash of its segment"""
    images.new_bytes('old-hash-driver', images.driver())
    volume = next(i for i in images.items if i['subtype'] == 'DXE driver')['path'].rsplit('.', 1)[0]
    path = images.changed('old-hash', ['insert into item %s old-hash-driver.bin' % volume])
    with open(path, 'rb') as f:
        image = bytearray(f.read())
    renewed = [place for place in elfread.files(images.image)[0].hashes(images.image).places.values()
               if image[slice(*place)] != images.image[slice(*place)]]
    for place in renewed:
        image[slice(*place)] = images.image[slice(*place)]
    booted, seconds, text = images.boot('old-hash', images.saved('old-hash', image))
    passed = len(renewed) == 1 and not booted and WRONG_SEGMENT in text
    return report(title + ', a new driver with the old hash does not start', passed, seconds, text)


def common_tests(images, machine):
    """What all machines boot, those that take longest first"""
    return [(test, images, machine) for test in (boot_reordered, boot_wider, boot_inserted, boot_with_packed_text,
                                                 boot_larger, boot_removed)]


def tests_of_modules(images, machine):
    """What only firmware with PEI modules can boot"""
    return [(boot_new_module, images, machine), (boot_moved, images, machine), (boot_hashes, images, machine)]


def boot_arm(tools, work):
    """None without QEMU for this machine, else whether all images did what they should"""
    if not bootmachines.ARM.firmware():
        return None
    images = Images(tools, bootmachines.ARM, work)
    return side_by_side([*common_tests(images, 'AArch64'), *tests_of_modules(images, 'AArch64'),
                         (boot_large, images, 'AArch64'), (boot_other_files, images)])


def boot_x64(tools, work):
    if not bootmachines.X64.firmware():
        return None
    images = Images(tools, bootmachines.X64, work)
    # The volumes in flash of the other machines hold a PEI core or a SEC core, and no file passes another
    # one there
    return side_by_side([(boot_passed, images, 'x86-64'), *common_tests(images, 'x86-64'),
                         *tests_of_modules(images, 'x86-64'), (boot_other_core, images)])


def boot_fusion(tools, work):
    """Its firmware starts the DXE core from a SEC core, without any PEI modules"""
    if not bootmachines.FUSION.firmware():
        return None
    images, name = Images(tools, bootmachines.FUSION, work), 'AArch64 in Fusion'
    return side_by_side([*common_tests(images, name), (boot_wrong_checksum, images, name)])


def boot_coreboot(tools, work):
    if not bootmachines.COREBOOT.firmware():
        return None
    images, title = Images(tools, bootmachines.COREBOOT, work), 'coreboot'
    tests = [(boot_unchanged, images, title), (boot_payload, images, title, False),
             (boot_payload, images, title, True), (boot_broken_payload, images, title)]
    packed, title = with_lz4_payload(images.image), 'coreboot with LZ4'
    if packed is None:
        print('%s: skipped, as the payload lacks the room for that' % title, flush=True)
        return side_by_side(tests)
    # The builder packs better than this image is packed, so the payload stays where it is with any new driver
    folder = os.path.join(work, 'lz4')
    os.mkdir(folder)
    images = Images(tools, bootmachines.COREBOOT, folder, images.saved('with-lz4', packed))
    return side_by_side([*tests, (boot_unchanged, images, title), (boot_payload, images, title, False),
                         (boot_broken_payload, images, title)])


def boot_elf(tools, work):
    machine = bootmachines.SIGNED_ELF
    if not machine.firmware():
        return None
    path = os.path.join(work, 'firmware.elf')
    with open(path, 'wb') as f:
        f.write(machine.elf_file())
    images, title = Images(tools, machine, work, path), 'AArch64 in an ELF file'
    return side_by_side([(boot_unchanged, images, title), (boot_inserted, images, title),
                         (boot_old_hash, images, title)])


def run_machine(tools, name, test, missing):
    """The images and the output of a machine with a failure stay, to look at them"""
    work = tempfile.mkdtemp(prefix='boot-test-')
    result = without_raising(name, test, tools, work)
    if result is False:
        print('%s: its files are in %s' % (name, work), flush=True)
    else:
        shutil.rmtree(work, ignore_errors=True)
    if result is None:
        print('%s: skipped, as %s' % (name, missing), flush=True)
    return result


def run(tools):
    """Boots all images, those of all machines at the same time, and returns whether none failed"""
    missing = 'the program that runs it or its firmware is not installed'
    machines = (('AArch64', boot_arm, missing), ('x86-64', boot_x64, missing),
                ('AArch64 in Fusion', boot_fusion, missing),
                ('AArch64 in an ELF file', boot_elf, missing + ', or clang or ld.lld is not'),
                ('coreboot', boot_coreboot, 'QEMU is not installed or %s names no image' %
                 bootmachines.COREBOOT_IMAGE))
    REPORTED.clear()
    with ThreadPoolExecutor(len(machines)) as pool:
        runs = [pool.submit(run_machine, tools, *machine) for machine in machines]
        results = [r.result() for r in runs]
    skipped = [machine[0] for machine, result in zip(machines, results) if result is None]
    print('boot-test: %d results, %d failed%s' % (len(REPORTED), REPORTED.count(False),
                                                  ', left out: ' + ', '.join(skipped) if skipped else ''))
    return False not in results
