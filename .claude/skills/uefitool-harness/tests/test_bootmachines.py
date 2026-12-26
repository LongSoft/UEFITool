"""Tests of scripts/bootmachines.py. Run: python3 tests/test_bootmachines.py"""
import os
import shutil
import sys
import tempfile
import textwrap
import unittest
from unittest import mock

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import bootcode  # noqa: E402
import bootmachines  # noqa: E402
import elfimages  # noqa: E402
import elfread  # noqa: E402


class WithPrograms(unittest.TestCase):
    """With a program of Python in the place of the one that runs the machine"""
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)

    def file(self, name, content=''):
        path = os.path.join(self.dir, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write(content)
        return path

    def program(self, name, body):
        path = self.file(name, '#!%s\nimport os, re, sys, time\n' % sys.executable + textwrap.dedent(body))
        os.chmod(path, 0o755)
        return path

    def read(self, name):
        with open(os.path.join(self.dir, name)) as f:
            return f.read()


class Flash(unittest.TestCase):
    def test_firmware_that_ends_at_4_gb(self):
        self.assertEqual(bootmachines.X64.readable(0x37C000), (0xFFC84000, 0x37C000))

    def test_firmware_at_0(self):
        """Its first page isn't there, so that a pointer to nothing leads nowhere, nor is what no volume uses"""
        self.assertEqual(bootmachines.ARM.readable(0x4000000), (0x1000, 0x1FF000))


class Qemu(WithPrograms):
    def machine(self, body):
        """One whose firmware lies in the folder that the program names as its own"""
        listed = "if sys.argv[1:] == ['-L', 'help']:\n    print('/nowhere')\n    print(%r)\n    sys.exit()\n"
        program = self.program('qemu', listed % self.dir + textwrap.dedent(body))
        return bootmachines.Qemu(program, 'code.fd', 'variables.fd', [], bootcode.X64)

    def boot(self, body, seconds):
        self.file('variables.fd', 'variables')
        code = self.file('code.fd')
        return self.machine(body).boot(code, os.path.join(self.dir, 'work'), seconds)

    def test_the_marker_on_the_console_ends_the_wait(self):
        booted, seconds, text = self.boot('''
            console = next(a for a in sys.argv if a.startswith('file:'))[5:]
            with open(console, 'wb') as f:
                f.write(b'\\x1b[2J' + b'UEFITOOL-\\x1b[0mBOOT-OK')
            time.sleep(60)
            ''', 30)
        self.assertTrue(booted)
        self.assertLess(seconds, 30)
        self.assertEqual(text, bootmachines.MARKER)

    def test_a_machine_that_stops_or_hangs_did_not_boot(self):
        for body in ('sys.exit(1)', 'time.sleep(60)'):
            booted, seconds, text = self.boot(body, 1)
            self.assertFalse(booted)
            self.assertLess(seconds, 30)
            self.assertEqual(text, b'')

    def test_the_folder_has_to_hold_all_files_of_the_firmware(self):
        machine = self.machine('')
        self.file('variables.fd')
        self.assertIsNone(machine.firmware())
        code = self.file('code.fd')
        self.assertEqual(machine.firmware(), code)
        missing = bootmachines.Qemu(os.path.join(self.dir, 'no-qemu'), 'code.fd', 'variables.fd', [], bootcode.X64)
        self.assertIsNone(missing.firmware())


class Coreboot(WithPrograms):
    def setUp(self):
        super().setUp()
        patch = mock.patch.dict(os.environ)
        patch.start()
        self.addCleanup(patch.stop)
        os.environ.pop(bootmachines.COREBOOT_IMAGE, None)

    def machine(self, body=''):
        return bootmachines.Coreboot(self.program('qemu', body))

    def test_it_runs_a_copy_until_the_boot_manager_finds_nothing(self):
        image = self.file('coreboot.rom', 'flash')
        booted, seconds, text = self.machine('''
            code, console = (next(a for a in sys.argv if name in a).split(name)[1] for name in (',file=', 'file:'))
            with open(code) as f:
                flash = f.read()
            with open(code, 'w') as f:
                f.write('variables')
            with open(console, 'w') as f:
                f.write(flash + ' BdsDxe: No bootable option or device was found.')
            time.sleep(60)
            ''').boot(image, os.path.join(self.dir, 'work'), 30)
        self.assertTrue(booted)
        self.assertLess(seconds, 30)
        self.assertEqual(text, b'flash ' + bootmachines.NOTHING_TO_BOOT)
        self.assertEqual(self.read('coreboot.rom'), 'flash')

    def test_one_that_stops_or_hangs_did_not_start(self):
        image = self.file('coreboot.rom')
        for body in ('sys.exit(1)', 'time.sleep(60)'):
            booted, seconds, _ = self.machine(body).boot(image, os.path.join(self.dir, 'work'), 1)
            self.assertFalse(booted)
            self.assertLess(seconds, 30)

    def test_the_image_is_the_one_that_the_user_names(self):
        self.assertIsNone(self.machine().firmware())
        os.environ[bootmachines.COREBOOT_IMAGE] = 'coreboot.rom'
        self.assertEqual(self.machine().firmware(), 'coreboot.rom')
        self.assertIsNone(bootmachines.Coreboot(os.path.join(self.dir, 'no-qemu')).firmware())


class Fusion(WithPrograms):
    """The program writes down what it is told, and shows on the console what the test wants"""
    TOLD = """
        with open(%r, 'a') as f:
            f.write(' '.join(sys.argv[1:]) + '\\n')
        with open(sys.argv[4]) as f:
            settings = dict(re.findall('(.*) = "(.*)"', f.read()))
        if sys.argv[3] == 'start':
            with open(settings['serial0.fileName'], 'w') as f:
                f.write(settings['efiaarch64.filename'] + %r)
        """

    def machine(self, shown=''):
        self.program('vmrun', textwrap.dedent(self.TOLD) % (os.path.join(self.dir, 'told'), shown))
        return bootmachines.Fusion(self.dir)

    def test_the_prompt_of_the_shell_ends_the_wait(self):
        work = os.path.join(self.dir, 'work')
        booted, seconds, text = self.machine('\x1b[1mShell> ').boot('new.fd', work, 30)
        self.assertTrue(booted)
        self.assertLess(seconds, 30)
        self.assertEqual(text, b'new.fdShell> ')

    def test_only_the_machine_of_the_test_is_stopped_whether_it_booted_or_not(self):
        for name, shown in (('good', 'Shell> '), ('bad', 'nothing')):
            work = os.path.join(self.dir, name)
            self.assertEqual(self.machine(shown).boot('new.fd', work, 1)[0], name == 'good')
            settings = os.path.join(work, 'test.vmx')
            self.assertEqual(self.read('told'), '-T fusion start %s nogui\n-T fusion stop %s hard\n' % (
                settings, settings))
            os.remove(os.path.join(self.dir, 'told'))

    def test_a_machine_is_stopped_when_the_wait_is_broken_off(self):
        machine = self.machine()
        machine.has_shell = lambda text: 1 / 0
        with self.assertRaises(ZeroDivisionError):
            machine.boot('new.fd', os.path.join(self.dir, 'work'), 30)
        self.assertIn(' stop ', self.read('told'))

    def test_the_firmware_is_there_only_with_the_program(self):
        machine = bootmachines.Fusion(self.dir)
        code = self.file('roms/arm64/EFIAARCH64.ROM')
        self.assertIsNone(machine.firmware())
        self.program('vmrun', '')
        self.assertEqual(machine.firmware(), code)
        os.remove(code)
        self.assertIsNone(machine.firmware())


class SerialPorts(unittest.TestCase):
    def test_a_driver_writes_to_the_port_of_its_machine(self):
        for machine in (bootmachines.ARM, bootmachines.FUSION):
            code = bootcode.driver(machine.number, port=machine.port)[0x18 + 4 + bootcode.SECTION_SIZE:]
            low, high = (int.from_bytes(code[n:n + 4], 'little') for n in (0, 4))
            self.assertEqual((low & 0xFFE0001F, high & 0xFFE0001F), (0xD2800009, 0xF2A00009))  # movz, movk to x9
            self.assertEqual((high >> 5 & 0xFFFF) << 16 | low >> 5 & 0xFFFF, machine.port)
        self.assertNotEqual(bootmachines.ARM.port, bootmachines.FUSION.port)


class SignedElf(unittest.TestCase):
    def test_segments_lie_at_their_addresses_in_the_flash(self):
        image = elfimages.signed_image(others=((0, b'first', None, 0x100), (0, b'second', 0x1000, 0)))
        self.assertEqual(bootmachines.flash_of(image, 0x108), b'second'.ljust(0x100, b'\0') + b'first\0\0\0')
        table = elfread.files(image)[0].hashes(image)
        self.assertEqual(set(table.results.values()), {True})

    def test_a_segment_behind_the_flash_is_none_of_it(self):
        image = elfimages.signed_image(others=((0, b'first', None, 0x100), (0, b'far', None, 0x40000000)))
        self.assertEqual(bootmachines.flash_of(image, 0x108)[0x100:], b'first\0\0\0')


if __name__ == '__main__':
    unittest.main()
