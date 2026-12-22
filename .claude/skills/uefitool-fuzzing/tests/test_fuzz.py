"""Tests of fuzz.py's split, triage signatures and status. Run: harness.py selftest (uefitool-harness)"""
import argparse
import contextlib
import io
import os
import re
import shutil
import sys
import tempfile
import unittest
from unittest import mock

FUZZ = tempfile.mkdtemp()
os.environ['UEFITOOL_FUZZ'] = FUZZ  # fuzz.py reads its folder from the environment when it is imported
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import fuzz  # noqa: E402


class Targets(unittest.TestCase):
    def test_every_target_is_built_and_every_image_target_replayed(self):
        # A target missing from the build or the replay test passes every other check: its campaigns can't
        # start, or its regression images are never run through it again
        cmake = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..', 'tests',
                             'CMakeLists.txt')
        with open(cmake) as f:
            text = f.read()
        wrapped = re.search(r'FOREACH\(WRAPPED ([a-z0-9 ]+)\)', text).group(1).split()
        for name, (binary, _, _, _) in fuzz.TARGETS.items():
            if name in wrapped:
                self.assertEqual(binary, 'uefitool_%s_fuzzer' % name)
                continue
            if name == 'changelist':  # Reads a text, so it has no images to replay
                self.assertRegex(text, r'ADD_EXECUTABLE\(%s fuzz/changelist_fuzzer\.cpp ' % binary)
                continue
            self.assertRegex(text, r'ADD_EXECUTABLE\(%s fuzz/treecheck_fuzzer\.cpp\)' % binary, name)
            self.assertRegex(text, r'replay\.py\s+\$<TARGET_FILE:%s>' % binary, name)


class Split(unittest.TestCase):
    def test_split_keeps_its_order(self):
        self.assertEqual(list(fuzz.parse_split('amd=5,image=2').items()), [('amd', 5), ('image', 2)])

    def test_unknown_target_or_count_is_an_error(self):
        for bad in ('bios=2', 'image', 'image=0', 'image=two'):
            with self.assertRaises(ValueError, msg=bad):
                fuzz.parse_split(bad)


class DefaultSplit(unittest.TestCase):
    def test_every_core_but_two_shared_evenly_the_rest_to_image(self):
        self.assertEqual(dict(fuzz.default_split(14)),
                         dict(image=4, bruteforce=1, nvram=1, me=1, fit=1, amd=1, splitcode=1, pkcs7=1,
                              changelist=1))
        self.assertEqual(dict(fuzz.default_split(4)),
                         dict(image=1, bruteforce=1, nvram=1, me=1, fit=1, amd=1, splitcode=1, pkcs7=1,
                              changelist=1))
        self.assertEqual(dict(fuzz.default_split(20)),
                         dict(image=2, bruteforce=2, nvram=2, me=2, fit=2, amd=2, splitcode=2, pkcs7=2,
                              changelist=2))


class Start(unittest.TestCase):
    def tearDown(self):
        for folder in ('logs', 'changelist'):
            shutil.rmtree(os.path.join(FUZZ, folder))
        os.remove(fuzz.state_path('7'))

    def test_a_target_without_folders_gets_them(self):
        # libFuzzer stops at once when a folder isn't there, and the campaign looks started all the same
        out = io.StringIO()
        with contextlib.redirect_stdout(out), mock.patch.object(fuzz.subprocess, 'Popen') as popen:
            popen.return_value.pid = 1
            fuzz.cmd_start(argparse.Namespace(n='7', hours=0.1, split='changelist=1'))
        folders = [arg for arg in popen.call_args[0][0] if arg.startswith(os.path.join(FUZZ, 'changelist'))]
        self.assertEqual([os.path.basename(f) for f in folders], ['corpus', 'seeds'])
        for folder in folders:
            self.assertTrue(os.path.isdir(folder), folder)


class Verify(unittest.TestCase):
    def test_brute_force_images_run_with_the_search_on(self):
        old, new = fuzz.verify_commands('/x/bruteforce-crash-1')
        self.assertTrue(old[0].endswith('uefitool_bruteforce_fuzzer'))
        self.assertEqual(new[1:], ['--brute-force', '/x/bruteforce-crash-1'])
        old, new = fuzz.verify_commands('/x/fit-crash-1')
        self.assertTrue(old[0].endswith('uefitool_treecheck_fuzzer'))
        self.assertEqual(new[1:], ['/x/fit-crash-1'])
        self.assertEqual(fuzz.verify_commands('/x/crash-1', 'OLD', 'NEW'), (['OLD', '-timeout=120', '/x/crash-1'],
                                                                           ['NEW', '/x/crash-1']))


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

    def test_a_deadly_signal_is_told_apart_by_its_project_frames(self):
        trace = ('''==1== ERROR: libFuzzer: deadly signal
    #0 0x1001 in __sanitizer_print_stack_trace+0x28 (libclang_rt.asan_osx_dynamic.dylib:arm64+0x5c)
    #1 0x1002 in fuzzer::PrintStackTrace()+0x30 (fuzzer:arm64+0x10)
    #2 0x1003 in _sigtramp+0x38 (libsystem_platform.dylib:arm64+0x3)
    #3 0x1004 in std::__1::basic_streambuf<char>::setg(char*, char*, char*) streambuf:2
    #4 0x1005 in UByteArray::at(unsigned int) const ubytearray.h:76
    #5 0x1006 in ByteReader::read(unsigned long long) bytereader.h:40
    #6 0x1007 in %s(unsigned int) ffsparser.cpp:100
    #7 0x1008 in LLVMFuzzerTestOneInput treecheck_fuzzer.cpp:20
''')
        a = fuzz.signature(trace % 'FfsParser::parseRawArea', 1, 60)
        self.assertEqual(a, 'ERROR: libFuzzer: deadly in UByteArray::at <- ByteReader::read')
        self.assertEqual(fuzz.project_frames(trace % 'FfsParser::parseRawArea')[2], 'FfsParser::parseRawArea')
        self.assertEqual(fuzz.signature('==1== ERROR: libFuzzer: deadly signal', 1, 60),
                         'ERROR: libFuzzer: deadly')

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
