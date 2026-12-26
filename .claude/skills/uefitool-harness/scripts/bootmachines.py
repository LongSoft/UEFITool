"""The machines boottest.py boots its images on: QEMU's for AArch64 and x86-64, and VMware Fusion's for AArch64.
Each has firmware of its own, and shows by its shell on the serial console that it booted. QEMU also runs coreboot,
with an image that the user names, as none comes with it. Its payload only gets to its boot manager. And it runs
its own firmware from an ELF file whose segments have hashes, which a loader of ours checks first.
"""
import os
import re
import shutil
import subprocess
import time

import bootcode
import elfimages
import elfread
import verifier

MARKER = b'UEFITOOL-BOOT-OK'  # What the shell writes in QEMU, from a script on a disk
PROMPT = b'Shell> '  # What it shows without a disk
# What the UEFI payload of coreboot shows last, on a machine with no disk either
NOTHING_TO_BOOT = b'BdsDxe: No bootable option or device was found.'
COREBOOT_IMAGE = 'UEFITOOL_COREBOOT_IMAGE'  # The variable with the path of an image for QEMU's machine q35
FOUR_GB = 1 << 32
PAGE = 0x1000
ARM_FLASH = 0x200000  # AArch64 firmware has nothing behind it, and gives drivers no access to the rest
FUSION_LIBRARY = '/Applications/VMware Fusion.app/Contents/Library'
STOP_SECONDS = 60
# Where the loader of elfloader.c and the ELF file lie in RAM, and what the loader is compiled and linked with
LOADER_ADDRESS, ELF_ADDRESS, SEGMENT_START = 0x4F000000, 0x50000000, 0x10000
COMPILER = ['clang', '--target=aarch64-none-elf', '-std=c99', '-O2', '-ffreestanding', '-fno-builtin',
            '-fno-stack-protector', '-mgeneral-regs-only', '-mstrict-align', '-c']
LINKER = 'ld.lld'
LAYOUT = 'SECTIONS { . = 0x%X; .all : { *(.text.start) *(.text*) *(.rodata*) } }' % LOADER_ADDRESS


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


def run_until(marker, command, console, work, seconds):
    """Runs QEMU until the console shows the marker: (whether it does, the seconds it took, the text)"""
    start = time.time()
    with open(os.path.join(work, 'qemu.log'), 'wb') as log:
        process = subprocess.Popen(command, stdout=log, stderr=log)
        try:
            while time.time() - start < seconds and process.poll() is None and marker not in shown(console):
                time.sleep(0.2)
        finally:
            process.kill()
            process.wait()
    text = shown(console)
    return marker in text, time.time() - start, text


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
        return self.boot_in(work, code, seconds)

    def boot_in(self, work, code, seconds, more=()):
        """Boots with more arguments, in a folder that is there"""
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
                   '-drive', 'if=none,id=esp,format=raw,file=fat:rw:' + disk, *more]
        return run_until(MARKER, command, console, work, seconds)


def flash_of(image, size):
    """A flash of this size with the segments of an ELF file at their addresses"""
    file, flash = elfread.read(image, 0), bytearray(size)
    for s in file.segments:
        if s.kind == 0 and s.address + s.size <= size:
            flash[s.address:s.address + s.size] = image[s.offset:s.offset + s.size]
    return bytes(flash)


class SignedElf(Qemu):
    """QEMU's firmware for AArch64 in an ELF file. The loader runs before it, finds the file in RAM, and compares
    the segments in the flash with their hashes"""
    def firmware(self):
        return super().firmware() if shutil.which(COMPILER[0]) and self.linker() else None

    @staticmethod
    def linker():
        """The one in the PATH, or the one beside the linker that the verifier uses"""
        other = os.path.join(os.path.dirname(verifier.linker() or ''), LINKER)
        return shutil.which(LINKER) or (other if os.path.exists(other) else None)

    def elf_file(self):
        with open(self.firmware(), 'rb') as f:
            code = f.read(ARM_FLASH)
        return elfimages.signed_image(others=((0, code, SEGMENT_START, 0), ))

    def loader(self, work):
        """The path of the compiled loader"""
        source = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'elfloader.c')
        layout, compiled, linked = (os.path.join(work, name) for name in ('loader.ld', 'loader.o', 'loader.bin'))
        with open(layout, 'w') as f:
            f.write(LAYOUT)
        subprocess.run([*COMPILER, source, '-o', compiled], check=True)
        subprocess.run([self.linker(), '--oformat=binary', '-T', layout, compiled, '-o', linked], check=True)
        return linked

    def boot(self, code, work, seconds):
        new_folder(work)
        flash = os.path.join(work, 'flash.fd')
        with open(code, 'rb') as f, open(flash, 'wb') as out:
            out.write(flash_of(f.read(), os.path.getsize(self.firmware())))
        in_ram = 'loader,force-raw=on,file=%s,addr=0x%X'
        return self.boot_in(work, flash, seconds, [
            '-device', in_ram % (code, ELF_ADDRESS),
            '-device', in_ram % (self.loader(work), LOADER_ADDRESS) + ',cpu-num=0'])


class Coreboot:
    """A machine whose whole flash is an image of coreboot. The payload keeps its variables there too"""
    number, port = bootcode.X64, bootcode.QEMU_PORT

    def __init__(self, program='qemu-system-x86_64'):
        self.program = program

    def firmware(self):
        """The path of the image, None without QEMU or without an image from the user"""
        return os.environ.get(COREBOOT_IMAGE) or None if shutil.which(self.program) else None

    def boot(self, code, work, seconds):
        """(whether the boot manager ran, the seconds it took, the text of the console)"""
        new_folder(work)
        flash, console = os.path.join(work, 'flash.rom'), os.path.join(work, 'console.log')
        shutil.copyfile(code, flash)
        command = [self.program, '-machine', 'q35,smm=on', '-m', '1024', '-display', 'none', '-no-reboot',
                   '-monitor', 'none', '-net', 'none', '-serial', 'file:' + console,
                   '-drive', 'if=pflash,format=raw,file=' + flash]
        return run_until(NOTHING_TO_BOOT, command, console, work, seconds)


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
SIGNED_ELF = SignedElf(ARM.program, ARM.code, ARM.variables, ARM.arguments, ARM.number)
FUSION = Fusion()
COREBOOT = Coreboot()
