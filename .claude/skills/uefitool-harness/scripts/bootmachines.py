"""The machines boottest.py boots its images on: QEMU's for AArch64 and x86-64, and VMware Fusion's for AArch64.
Each has firmware of its own, and shows by its shell on the serial console that it booted.
"""
import os
import re
import shutil
import subprocess
import time

import bootcode

MARKER = b'UEFITOOL-BOOT-OK'  # What the shell writes in QEMU, from a script on a disk
PROMPT = b'Shell> '  # What it shows without a disk
FOUR_GB = 1 << 32
PAGE = 0x1000
ARM_FLASH = 0x200000  # AArch64 firmware has nothing behind it, and gives drivers no access to the rest
FUSION_LIBRARY = '/Applications/VMware Fusion.app/Contents/Library'
STOP_SECONDS = 60


def console_text(data):
    """What a serial console shows, without the sequences that move the cursor and set colours"""
    return re.sub(rb'\x1b\[[0-9;=]*[A-Za-z]', b'', data.replace(b'\0', b''))


def shown(console):
    if not os.path.exists(console):
        return b''
    with open(console, 'rb') as f:
        return console_text(f.read())


def new_folder(path):
    shutil.rmtree(path, ignore_errors=True)
    os.makedirs(path)


class Qemu:
    """The variables start empty in each boot, as they are in the file that comes with QEMU"""
    port = bootcode.QEMU_PORT

    def __init__(self, program, code, variables, arguments, number):
        self.program, self.code, self.variables, self.arguments = program, code, variables, arguments
        self.number = number
        self.is_below_4_gb = number == bootcode.X64

    def readable(self, size):
        """The address and the size of what a driver can read of a firmware with this size. The one at 0 leaves its
        first page out, so that a pointer to nothing leads nowhere"""
        if self.is_below_4_gb:
            return FOUR_GB - size, size
        return PAGE, ARM_FLASH - PAGE

    def folder(self):
        """The folder of QEMU's data that has both files of the firmware, None without QEMU or without them"""
        if not shutil.which(self.program):
            return None
        r = subprocess.run([self.program, '-L', 'help'], stdout=subprocess.PIPE, text=True)
        names = (self.code, self.variables)
        return next((folder for folder in r.stdout.split('\n')
                     if folder and all(os.path.exists(os.path.join(folder, name)) for name in names)), None)

    def firmware(self):
        folder = self.folder()
        return os.path.join(folder, self.code) if folder else None

    def boot(self, code, work, seconds):
        """(whether the shell ran its script, the seconds it took, the text of the console)"""
        new_folder(work)
        disk = os.path.join(work, 'disk')
        os.makedirs(disk)
        shutil.copyfile(os.path.join(self.folder(), self.variables), os.path.join(work, 'variables.fd'))
        with open(os.path.join(disk, 'startup.nsh'), 'wb') as f:
            f.write(b'echo ' + MARKER + b'\r\nreset -s\r\n')
        console = os.path.join(work, 'console.log')
        command = [self.program, '-m', '512', '-display', 'none', '-no-reboot', '-monitor', 'none',
                   '-net', 'none', '-serial', 'file:' + console, *self.arguments,
                   '-drive', 'if=pflash,format=raw,readonly=on,file=' + code,
                   '-drive', 'if=pflash,format=raw,file=' + os.path.join(work, 'variables.fd'),
                   '-drive', 'if=none,id=esp,format=raw,file=fat:rw:' + disk]
        start = time.time()
        with open(os.path.join(work, 'qemu.log'), 'wb') as log:
            process = subprocess.Popen(command, stdout=log, stderr=log)
            try:
                while (time.time() - start < seconds and process.poll() is None
                       and MARKER not in shown(console)):
                    time.sleep(0.2)
            finally:
                process.kill()
                process.wait()
        return MARKER in shown(console), time.time() - start, shown(console)


class Fusion:
    """A machine without a disk, a network or a window. Other machines may run in Fusion at the same time, so this
    one is started and stopped by the path of its settings, and nothing else is touched"""
    number, port = bootcode.ARM64, bootcode.FUSION_PORT

    def __init__(self, library=FUSION_LIBRARY):
        self.vmrun = os.path.join(library, 'vmrun')
        self.rom = os.path.join(library, 'roms', 'arm64', 'EFIAARCH64.ROM')

    def firmware(self):
        """None without Fusion, and on a Mac whose processor can't run it"""
        return self.rom if os.path.exists(self.vmrun) and os.path.exists(self.rom) else None

    @staticmethod
    def settings(code, console):
        values = [('.encoding', 'UTF-8'), ('config.version', '8'), ('virtualHW.version', '21'),
                  ('guestOS', 'arm-other-64'), ('displayName', 'uefitool-boot-test'), ('firmware', 'efi'),
                  ('memsize', '512'), ('numvcpus', '1'), ('efiaarch64.filename', code),
                  ('efi.serialconsole.enabled', 'TRUE'), ('efi.shell.activeByDefault', 'TRUE'),
                  ('serial0.present', 'TRUE'), ('serial0.fileType', 'file'), ('serial0.fileName', console),
                  ('sound.present', 'FALSE'), ('usb.present', 'FALSE'),
                  ('msg.autoAnswer', 'TRUE')]  # A question would wait for somebody in front of a window
        return ''.join('%s = "%s"\n' % pair for pair in values)

    @staticmethod
    def has_shell(text):
        return PROMPT in text

    def boot(self, code, work, seconds):
        """(whether the shell shows its prompt, the seconds it took, the text of the console)"""
        new_folder(work)
        settings, console = os.path.join(work, 'test.vmx'), os.path.join(work, 'console.log')
        with open(settings, 'w') as f:
            f.write(self.settings(code, console))
        start = time.time()
        with open(os.path.join(work, 'vmrun.log'), 'wb') as log:
            process = subprocess.Popen([self.vmrun, '-T', 'fusion', 'start', settings, 'nogui'], stdout=log,
                                       stderr=log)
            try:
                while time.time() - start < seconds and not self.has_shell(shown(console)):
                    time.sleep(0.2)
                took = time.time() - start
            finally:
                self.stop(process, settings, log)
        return self.has_shell(shown(console)), took, shown(console)

    def stop(self, process, settings, log):
        """The machine isn't a child of the program that starts it, so killing that one would leave it running"""
        try:
            process.wait(STOP_SECONDS)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
        subprocess.run([self.vmrun, '-T', 'fusion', 'stop', settings, 'hard'], stdout=log, stderr=log,
                       timeout=STOP_SECONDS)


ARM = Qemu('qemu-system-aarch64', 'edk2-aarch64-code.fd', 'edk2-arm-vars.fd',
           ['-machine', 'virt', '-cpu', 'cortex-a72', '-device', 'virtio-blk-device,drive=esp'], bootcode.ARM64)
X64 = Qemu('qemu-system-x86_64', 'edk2-x86_64-code.fd', 'edk2-i386-vars.fd',
           ['-machine', 'q35', '-device', 'ide-hd,drive=esp'], bootcode.X64)
FUSION = Fusion()
