"""Tests of scripts/boottest.py. Run: python3 tests/test_boottest.py"""
import contextlib
import io
import os
import shutil
import sys
import tempfile
import textwrap
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import boottest  # noqa: E402

ITEM = {'path': '0.1', 'base': 4, 'header': 2, 'body': 40, 'tail': 0}


class NewBytes(unittest.TestCase):
    def test_only_the_text_changes_in_the_body(self):
        image = b'....HH' + (boottest.OLD_TEXT + b'1.0)').ljust(40) + b'....'
        body = boottest.with_other_text(image, ITEM)
        self.assertEqual(body, (boottest.NEW_TEXT + b'1.0)').ljust(40))

    def test_a_text_that_is_not_there_once_is_refused(self):
        for text in (b'', boottest.OLD_TEXT * 2):
            with self.assertRaises(ValueError):
                boottest.with_other_text(b'....HH' + text.ljust(60) + b'....', dict(ITEM, body=60))

    def test_a_file_gets_another_first_byte_and_nothing_else(self):
        image = bytes(range(50))
        self.assertEqual(boottest.with_other_guid(image, ITEM), b'\xFB' + image[5:46])


class Boots(unittest.TestCase):
    """With a program in the place of QEMU"""
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        self.variables = os.path.join(self.dir, 'variables.fd')
        with open(self.variables, 'w') as f:
            f.write('variables')

    def machine(self, body):
        program = os.path.join(self.dir, 'qemu')
        with open(program, 'w') as f:
            f.write('#!%s\nimport sys, time\n' % sys.executable + textwrap.dedent(body))
        os.chmod(program, 0o755)
        return dict(program=program, code='variables.fd', variables='variables.fd', arguments=[])

    def boot(self, body, seconds):
        work = os.path.join(self.dir, 'work')
        return boottest.boot(self.machine(body), 'code.fd', self.variables, work, seconds)

    def test_the_marker_on_the_console_ends_the_wait(self):
        booted, seconds, text = self.boot('''
            console = next(a for a in sys.argv if a.startswith('file:'))[5:]
            with open(console, 'wb') as f:
                f.write(b'\\x1b[2J' + b'UEFITOOL-\\x1b[0mBOOT-OK')
            time.sleep(60)
            ''', 30)
        self.assertTrue(booted)
        self.assertLess(seconds, 30)
        self.assertEqual(text, boottest.MARKER)

    def test_a_machine_that_stops_or_hangs_did_not_boot(self):
        for body in ('sys.exit(1)', 'time.sleep(60)'):
            booted, seconds, text = self.boot(body, 1)
            self.assertFalse(booted)
            self.assertLess(seconds, 30)
            self.assertEqual(text, b'')

    def test_the_folder_has_to_hold_all_files_of_the_firmware(self):
        names = ('variables.fd', 'code.fd')
        program = self.machine('print("/nowhere"); print(%r)' % self.dir)['program']
        self.assertIsNone(boottest.firmware_folder(program, names))
        with open(os.path.join(self.dir, 'code.fd'), 'w') as f:
            f.write('code')
        self.assertEqual(boottest.firmware_folder(program, names), self.dir)
        self.assertIsNone(boottest.firmware_folder(os.path.join(self.dir, 'no-qemu'), names))


class Results(unittest.TestCase):
    def run_with(self, arm, x64):
        saved = boottest.boot_arm, boottest.boot_x64
        boottest.boot_arm, boottest.boot_x64 = lambda tool, work: arm, lambda tool, work: x64
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out):
                return boottest.run('tool'), out.getvalue()
        finally:
            boottest.boot_arm, boottest.boot_x64 = saved

    def test_one_failure_fails_the_run_and_a_missing_machine_is_named(self):
        self.assertEqual(self.run_with(True, True), (True, ''))
        self.assertFalse(self.run_with(False, True)[0])
        self.assertFalse(self.run_with(True, False)[0])
        passed, out = self.run_with(None, True)
        self.assertTrue(passed)
        self.assertIn('AArch64: skipped', out)


if __name__ == '__main__':
    unittest.main()
