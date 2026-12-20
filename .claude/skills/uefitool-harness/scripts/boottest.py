"""Boots images the builder changed, in QEMU and with the firmware that comes with it. harness.py boot-test calls
this. A changed text on the serial console shows that the new bytes run, and the firmware's shell that the rest
still works. A file with a wrong header checksum keeps the firmware from booting. The same file boots when the
builder put it in, so the checksum is right for the firmware as well, and not only for the parser.
"""
import os
import re
import shutil
import subprocess
import tempfile
import time

import snapread

MARKER = b'UEFITOOL-BOOT-OK'
OLD_TEXT, NEW_TEXT = b'UEFI firmware (version ', b'UEFITool test (version '
BOOT_SECONDS = 120
# How much longer than a good boot to wait for one that must not come
PATIENCE = 2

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


def with_other_text(image, item):
    """The body of an item with the new text in place of the old one"""
    start = item['base'] + item['header']
    body = image[start:start + item['body']]
    if len(OLD_TEXT) != len(NEW_TEXT) or body.count(OLD_TEXT) != 1:
        raise ValueError('the text to change is not there once')
    return body.replace(OLD_TEXT, NEW_TEXT)


def with_other_guid(image, item):
    """A file with another byte in its GUID, which leaves its header checksum wrong"""
    start = item['base']
    return bytes([image[start] ^ 0xFF]) + image[start + 1:start + snapread.size(item)]


class Images:
    """The firmware of one machine, and the images made of it"""
    def __init__(self, tool, machine, work):
        self.tool, self.machine, self.work = tool, machine, work
        self.folder = firmware_folder(machine['program'], (machine['code'], machine['variables']))
        if not self.folder:
            return
        self.path = os.path.join(self.folder, machine['code'])
        with open(self.path, 'rb') as f:
            self.image = f.read()
        snapshot = os.path.join(work, 'tree.snap')
        subprocess.run([tool, '-o', snapshot, self.path], check=True)
        self.items = snapread.parse(snapread.read(snapshot))

    def replaced(self, name, option, item, content):
        """The path of an image the builder made"""
        path, new = os.path.join(self.work, name + '.fd'), os.path.join(self.work, name + '.bin')
        with open(new, 'wb') as f:
            f.write(content)
        subprocess.run([self.tool, option, item['path'], new, '-o', path, self.path], check=True,
                       stdout=subprocess.DEVNULL)
        return path

    def written(self, name, offset, content):
        """The path of an image with other bytes and nothing corrected"""
        path = os.path.join(self.work, name + '.fd')
        with open(path, 'wb') as f:
            f.write(self.image[:offset] + content + self.image[offset + len(content):])
        return path

    def boot(self, name, code, seconds=BOOT_SECONDS):
        return boot(self.machine, code, os.path.join(self.folder, self.machine['variables']),
                    os.path.join(self.work, name), seconds)


def report(name, passed, seconds, text):
    print('%-44s %s (%.1f s)' % (name, 'ok' if passed else 'FAILED', seconds))
    if not passed:
        print('  ' + text[-600:].decode('latin-1').replace('\n', '\n  '))
    return passed


def boot_arm(tool, work):
    """None without QEMU for this machine, else whether all images did what they should"""
    images = Images(tool, ARM, work)
    if not images.folder:
        return None
    text_item = item_at(images.items, images.image, images.image.index(OLD_TEXT))
    changed = images.replaced('text', '--replace-body', text_item, with_other_text(images.image, text_item))
    booted, seconds, text = images.boot('text', changed)
    results = [report('AArch64, another text in an item', booted and NEW_TEXT in text and OLD_TEXT not in text,
                      seconds, text)]

    module = next(i for i in images.items if (i['type'], i['subtype']) == ('File', 'PEI module'))
    content = with_other_guid(images.image, module)
    booted, seconds, text = images.boot('file', images.replaced('file', '--replace-item', module, content))
    results.append(report('AArch64, another file', booted, seconds, text))
    broken = images.written('broken', module['base'], content)
    booted, waited, text = images.boot('broken', broken, max(seconds * PATIENCE, 10))
    results.append(report('AArch64, that file with a wrong checksum', not booted, waited, text))
    return all(results)


def boot_x64(tool, work):
    images = Images(tool, X64, work)
    if not images.folder:
        return None
    core = next(i for i in images.items if (i['type'], i['subtype']) == ('File', 'SEC core'))
    content = with_other_guid(images.image, core)
    booted, seconds, text = images.boot('file', images.replaced('file', '--replace-item', core, content))
    return report('x86-64, another file with the SEC core', booted, seconds, text)


def run(tool):
    """Boots all images, and returns whether none failed"""
    results = []
    for name, test in (('AArch64', boot_arm), ('x86-64', boot_x64)):
        work = tempfile.mkdtemp(prefix='boot-test-')
        try:
            result = test(tool, work)
        finally:
            shutil.rmtree(work, ignore_errors=True)
        if result is None:
            print('%s: skipped, as QEMU or its firmware is not installed' % name)
        results.append(result)
    return False not in results
