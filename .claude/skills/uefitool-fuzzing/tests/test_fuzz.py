"""Tests of fuzz.py's split, triage signatures and status. Run: harness.py selftest (uefitool-harness)"""
import argparse
import contextlib
import io
import os
import shutil
import sys
import tempfile
import unittest

FUZZ = tempfile.mkdtemp()
os.environ['UEFITOOL_FUZZ'] = FUZZ  # fuzz.py reads its folder from the environment when it is imported
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import fuzz  # noqa: E402


class Split(unittest.TestCase):
    def test_split_keeps_its_order(self):
        self.assertEqual(list(fuzz.parse_split('amd=5,image=2').items()), [('amd', 5), ('image', 2)])

    def test_unknown_target_or_count_is_an_error(self):
        for bad in ('bios=2', 'image', 'image=0', 'image=two'):
            with self.assertRaises(ValueError, msg=bad):
                fuzz.parse_split(bad)


class Signature(unittest.TestCase):
    def test_kinds_of_failure(self):
        cases = [
            ('PARSER INVARIANT VIOLATED: R2 gap at 1F00h', 'PARSER INVARIANT VIOLATED: R2'),
            ('==1==ERROR\nSUMMARY: AddressSanitizer: heap-buffer-overflow ffsparser.cpp:12 in f',
             'SUMMARY: AddressSanitizer: heap-buffer-overflow ffsparser.cpp:12'),
            ('x.cpp:3:5: runtime error: shift exponent 40 is too large', 'runtime error: shift exponent'),
            ('==1== ERROR: libFuzzer: out-of-memory (used: 5000Mb)', 'ERROR: libFuzzer: out-of-memory'),
        ]
        for out, start in cases:
            self.assertTrue(fuzz.signature(out, 1, 60).startswith(start), out)

    def test_addresses_and_offsets_are_masked(self):
        a = fuzz.signature('PARSER INVARIANT VIOLATED: R4 at 1234h 0xdeadbeef', 1, 60)
        b = fuzz.signature('PARSER INVARIANT VIOLATED: R4 at 99h 0x1', 1, 60)
        self.assertEqual(a, b)

    def test_timeout_and_ok(self):
        self.assertEqual(fuzz.signature('', 60, 60), 'timeout')
        self.assertEqual(fuzz.signature('Done 1 runs', 1, 60), 'ok')


class Status(unittest.TestCase):
    def tearDown(self):
        for name in os.listdir(FUZZ):
            shutil.rmtree(os.path.join(FUZZ, name))

    def test_target_of_an_artifact(self):
        self.assertEqual(fuzz.target_of(os.path.join(FUZZ, 'nvram', 'artifacts3', 'crash-1')), 'nvram')
        self.assertEqual(fuzz.target_of(os.path.join(FUZZ, 'artifacts3', 'crash-1')), 'image')

    def test_status_from_logs_and_artifacts(self):
        os.makedirs(os.path.join(FUZZ, 'logs'))
        with open(os.path.join(FUZZ, 'logs', 'run7-image.log'), 'w') as f:
            f.write('INFO: seed\n#100 NEW cov: 10 ft: 20 corp: 5/1Kb exec/s: 9\n'
                    '#200 pulse cov: 15 ft: 25 corp: 8/2Kb exec/s: 12\n')
        artifacts = os.path.join(FUZZ, 'artifacts7')
        os.makedirs(artifacts)
        for name in ('crash-' + 'a' * 40, 'crash-' + 'b' * 40, 'timeout-' + 'c' * 40):
            open(os.path.join(artifacts, name), 'w').close()
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            fuzz.cmd_status(argparse.Namespace(n='7'))
        self.assertIn('no state file', out.getvalue())
        self.assertIn('cov 15', out.getvalue())
        self.assertIn('crash 2, timeout 1', out.getvalue())


if __name__ == '__main__':
    unittest.main()
