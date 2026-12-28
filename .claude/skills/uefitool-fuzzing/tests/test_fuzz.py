"""Tests of fuzz.py's split, triage signatures and status. Run: harness.py selftest (uefitool-harness)"""
import argparse
import contextlib
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

# fuzz.py reads its folders from the environment when it is imported
FUZZ, BUILDS = tempfile.mkdtemp(), tempfile.mkdtemp()
LONGEST_START = 30  # Seconds until a test fails whose program did nothing
os.environ['UEFITOOL_FUZZ'], os.environ['UEFITOOL_BUILDS'] = FUZZ, BUILDS
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import fuzz, reach  # noqa: E402


def run_quietly(command, a):
    """(what a command prints, why it stopped, or None)"""
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        try:
            command(a)
        except SystemExit as e:
            return out.getvalue(), str(e)
    return out.getvalue(), None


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


class Dictionaries(unittest.TestCase):
    LONGEST_WORD = 64  # libFuzzer drops a longer one without a message

    def test_every_word_reaches_the_fuzzer(self):
        names = [name for name in sorted(os.listdir(fuzz.DICTS)) if name.endswith('.dict')]
        self.assertGreaterEqual(set(names), {dictionary for _, _, dictionary, _ in fuzz.TARGETS.values()})
        for name in names:
            with open(os.path.join(fuzz.DICTS, name)) as f:
                lines = [line for line in f.read().splitlines() if line and line[0] != '#']
            self.assertTrue(lines, name)
            for line in lines:
                word = line[line.index('"') + 1:line.rindex('"')]
                size = len(re.sub(r'\\(x[0-9A-Fa-f]{2}|.)', '.', word))
                self.assertIn(size, range(1, self.LONGEST_WORD + 1), '%s: %s' % (name, line))


class Replay(unittest.TestCase):
    def test_a_replay_of_nothing_is_no_pass(self):
        with tempfile.TemporaryDirectory() as folder:
            command = [sys.executable, '-I', os.path.join(fuzz.DICTS, 'replay.py'), 'true', folder]
            self.assertEqual(subprocess.run(command, capture_output=True).returncode, 1)
            open(os.path.join(folder, 'input'), 'w').close()
            self.assertEqual(subprocess.run(command, capture_output=True).returncode, 0)


class Split(unittest.TestCase):
    def test_split_keeps_its_order(self):
        self.assertEqual(list(fuzz.parse_split('amd=5,image=2').items()), [('amd', 5), ('image', 2)])

    def test_unknown_target_or_count_is_an_error(self):
        for bad in ('bios=2', 'image', 'image=0', 'image=two'):
            with self.assertRaises(ValueError, msg=bad):
                fuzz.parse_split(bad)


class DefaultSplit(unittest.TestCase):
    def test_every_core_but_two_shared_evenly_the_rest_to_image(self):
        self.assertEqual(dict(fuzz.default_split(17)),
                         dict(image=2, bruteforce=1, nvram=1, me=1, fit=1, amd=1, splitcode=1, pkcs7=1,
                              deflate=1, lz4=1, zstd=1, jpeg=1, pictures=1, changelist=1))
        self.assertEqual(dict(fuzz.default_split(4)),
                         dict(image=1, bruteforce=1, nvram=1, me=1, fit=1, amd=1, splitcode=1, pkcs7=1,
                              deflate=1, lz4=1, zstd=1, jpeg=1, pictures=1, changelist=1))
        self.assertEqual(dict(fuzz.default_split(31)),
                         dict(image=3, bruteforce=2, nvram=2, me=2, fit=2, amd=2, splitcode=2, pkcs7=2,
                              deflate=2, lz4=2, zstd=2, jpeg=2, pictures=2, changelist=2))


class Start(unittest.TestCase):
    """Campaigns of small scripts in place of the fuzzers, which start and stop as those do"""

    def setUp(self):
        self.build = os.path.join(BUILDS, 'fuzz')
        os.makedirs(self.build)
        fuzz.buildstate.write(self.build, fuzz.buildstate.source_hash(fuzz.REPO), 'c0')
        self.ending, check = set(), fuzz.check_settled

        def check_started(n, pids):
            self.wait_for(pids)
            check(n, pids)
        for name, value in (('SETTLE_SECONDS', 0), ('check_settled', check_started)):
            patch = mock.patch.object(fuzz, name, value)
            patch.start()
            self.addCleanup(patch.stop)

    def wait_for(self, pids):
        """Waits until each program has started, or has ended if it is one that does. A busy system can take a
        second to start a script that was just written, so no fixed time is right"""
        def is_done(target):
            return not fuzz.alive(pids[target]) if target in self.ending else os.path.exists(self.mark(target))
        end = time.monotonic() + LONGEST_START
        while not all(map(is_done, pids)):
            self.assertLess(time.monotonic(), end, 'a program did nothing')
            time.sleep(0.01)

    def mark(self, target):
        return os.path.join(FUZZ, 'started-' + target)

    def tearDown(self):
        for n in ('7', '8'):
            if os.path.exists(fuzz.state_path(n)):
                run_quietly(fuzz.cmd_stop, argparse.Namespace(n=n))
        shutil.rmtree(self.build)
        for name in os.listdir(FUZZ):
            path = os.path.join(FUZZ, name)
            shutil.rmtree(path) if os.path.isdir(path) else os.remove(path)

    def program(self, target, text='echo "$@" > arguments', ends=False):
        path = os.path.join(self.build, fuzz.TARGETS[target][0])
        with open(path, 'w') as f:
            f.write('#!/bin/sh\n%s\n%s\n' % (text, 'exit 1' if ends else ': > %s; exec sleep 30'
                                             % self.mark(target)))
        os.chmod(path, 0o755)
        if ends:
            self.ending.add(target)

    def start(self, split, n='7', as_built=False):
        """(what it prints, why it stopped, or None)"""
        return run_quietly(fuzz.cmd_start, argparse.Namespace(n=n, hours=0.1, split=split, as_built=as_built))

    def test_a_target_without_folders_gets_them(self):
        # libFuzzer stops at once when a folder isn't there
        self.program('changelist')
        self.assertIsNone(self.start('changelist=1')[1])
        with open(os.path.join(FUZZ, 'changelist', 'arguments')) as f:
            folders = [arg for arg in f.read().split() if arg.startswith(os.path.join(FUZZ, 'changelist'))]
        self.assertEqual([os.path.basename(f) for f in folders], ['corpus', 'seeds'])
        for folder in folders:
            self.assertTrue(os.path.isdir(folder), folder)

    def test_nothing_starts_when_a_program_is_missing(self):
        self.program('fit')
        _, why = self.start('fit=1,changelist=1')
        self.assertIn('uefitool_changelist_fuzzer', why)
        self.assertEqual(os.listdir(FUZZ), [])

    def test_a_build_of_other_sources_needs_a_word(self):
        self.program('fit')
        fuzz.buildstate.write(self.build, 'others', 'c0ffee00')
        self.assertIn('c0ffee00', self.start('fit=1')[1])
        self.assertEqual(os.listdir(FUZZ), [])
        self.assertIsNone(self.start('fit=1', as_built=True)[1])

    def test_a_campaign_runs_copies_so_the_build_can_change(self):
        self.program('fit')
        self.start('fit=1')
        self.program('fit', ends=True)
        with open(os.path.join(FUZZ, 'programs', fuzz.TARGETS['fit'][0])) as f:
            self.assertIn('sleep', f.read())

    def test_the_programs_of_a_running_campaign_stay(self):
        self.program('fit')
        self.start('fit=1')
        self.assertIn('campaign 7 still runs', self.start('fit=1', n='8')[1])
        run_quietly(fuzz.cmd_stop, argparse.Namespace(n='7'))
        self.assertIsNone(self.start('fit=1', n='8')[1])

    def test_a_program_that_ends_at_once_ends_the_campaign(self):
        self.program('fit', 'echo $$ > %s' % os.path.join(FUZZ, 'pid-fit'))
        self.program('changelist', 'echo unknown option', ends=True)
        _, why = self.start('fit=1,changelist=1')
        self.assertIn('changelist ended at once', why)
        self.assertIn('unknown option', why)
        self.assertFalse(os.path.exists(fuzz.state_path('7')))
        with self.assertRaises(ProcessLookupError):
            os.kill(self.pid_of('fit'), 0)

    def pid_of(self, target):
        with open(os.path.join(FUZZ, 'pid-' + target)) as f:
            return int(f.read())


class UnitSeeds(unittest.TestCase):
    """The images that the unit tests make become seeds, if they reach code that no seed reaches yet"""
    def test_the_parser_has_the_place_where_images_are_saved(self):
        with open(os.path.join(fuzz.REPO, fuzz.PARSER)) as f:
            text = f.read()
        changed = fuzz.with_saved_images(text)
        self.assertEqual(changed.count('saveSeed(buffer);'), 1)
        self.assertEqual(changed.replace(fuzz.SAVE_SEED, '').replace(fuzz.SAVE_CALL, ''), text)
        with self.assertRaises(SystemExit):
            fuzz.with_saved_images('int main() {}')

    def run_tests(self, test_code=0):
        """What the command prints, the commands it runs, and the images that the fuzzer gets"""
        commands, images = [], []

        def run(cmd, **kw):
            commands.append([os.path.basename(cmd[0])] + cmd[1:])
            if cmd[0].endswith('unit_tests'):
                for n, data in enumerate((b'one', b'two', b'one')):
                    with open(os.path.join(kw['env']['UEFITOOL_SEEDS'], '%d' % n), 'wb') as f:
                        f.write(data)
                return subprocess.CompletedProcess(cmd, test_code, b'', b'')
            if cmd[0].endswith('fuzzer'):
                for name in sorted(os.listdir(cmd[-1])):
                    with open(os.path.join(cmd[-1], name), 'rb') as f:
                        images.append(f.read())
                shutil.copy(os.path.join(cmd[-1], name), cmd[-2])
            return subprocess.CompletedProcess(cmd, 0, b'', b'')
        fuzzer = os.path.join(BUILDS, 'fuzz', 'uefitool_treecheck_fuzzer')
        os.makedirs(os.path.dirname(fuzzer), exist_ok=True)
        open(fuzzer, 'w').close()
        self.addCleanup(os.remove, fuzzer)
        with mock.patch.object(fuzz.steps, 'copy_sources'), mock.patch.object(fuzz.subprocess, 'run', run), \
                mock.patch.object(fuzz, 'save_images_in'):
            out, stopped = run_quietly(fuzz.cmd_unit_seeds, argparse.Namespace(target='image', test=['PFR*']))
        return out, stopped, commands, images

    def test_each_image_is_offered_once_and_only_the_new_ones_stay(self):
        out, stopped, commands, images = self.run_tests()
        self.assertIsNone(stopped)
        self.assertEqual(sorted(images), [b'one', b'two'])
        self.assertIn(['uefitool_unit_tests', '-tc=PFR*'], commands)
        self.assertIn('-merge=1', commands[-1])
        self.assertIn('2 images of the unit tests, 1 of them new seeds', out)

    def test_failed_tests_give_no_seeds(self):
        _, stopped, commands, _ = self.run_tests(test_code=1)
        self.assertIn('the unit tests fail', stopped)
        self.assertEqual(commands[-1][0], 'uefitool_unit_tests')


class FitSeeds(unittest.TestCase):
    """The target puts its input 60h bytes behind the start of the last 512 KB below 4 GB, with the FIT in front"""
    def image(self, size):
        fit = bytearray(32)
        fit[0:8], fit[8:12], fit[12:14] = b'_FIT_   ', (2).to_bytes(4, 'little'), b'\x00\x01'
        fit[16:20], fit[30] = (0xFFFFF000).to_bytes(4, 'little'), 1
        image = bytearray(b'\x11' * size)
        image[-0x800:-0x800 + 32] = fit
        image[-0x40:-0x3C] = (0x100000000 - 0x800).to_bytes(4, 'little')
        return bytes(image), bytes(fit)

    def test_the_table_comes_first_and_every_address_still_leads_to_its_data(self):
        for size in (0x10000, 0x80000, 0x100000):
            image, fit = self.image(size)
            data = fuzz.fit_input(image)
            self.assertEqual(len(data), 0x80000 - 2 * 0x60)
            self.assertEqual(data[:32], fit)
            # What is at an address of the image is in the target's volume at the same one
            self.assertEqual(data[0x80000 - 0x1000 - 0x60:][:16], image[-0x1000:][:16])
            self.assertEqual(data[0x80000 - 0x800 - 0x60:][:32], fit)

    def test_an_image_without_a_table_gives_no_input(self):
        self.assertIsNone(fuzz.fit_input(b'\x11' * 0x10000))
        self.assertIsNone(fuzz.fit_input(b''))


class Reach(unittest.TestCase):
    LOG = '\n'.join(['INFO: seed corpus: files: 3',
                     'COVERED_FUNC: hits: 5 edges: 3/6 parseOne(UByteArray const&) /r/common/one.cpp:10',
                     '  UNCOVERED_PC: /r/common/one.cpp:12', '  UNCOVERED_PC: /r/common/one.cpp:14',
                     'UNCOVERED_FUNC: hits: 0 edges: 0/4 parseTwo(int) /r/common/one.cpp:20',
                     'COVERED_FUNC: hits: 1 edges: 1/1 other() /r/common/other.cpp:1'])

    def test_the_changed_lines_that_no_input_reaches_are_found(self):
        functions = reach.functions_of(self.LOG)
        self.assertEqual([(f.name, f.line, f.covered, sorted(f.missing)) for f in functions],
                         [('parseOne', 10, True, [12, 14]), ('parseTwo', 20, False, []), ('other', 1, True, [])])
        found = reach.changed_functions([functions], {'common/one.cpp': {11, 12, 21}})
        self.assertEqual(found, [('common/one.cpp', 'parseOne', 10, True, [12]),
                                 ('common/one.cpp', 'parseTwo', 20, False, [21])])

    def test_a_list_that_names_files_without_their_folders_is_read_too(self):
        # libFuzzer does so on some systems. No changed file was found then, and "0 of 0 reached" looked fine
        functions = reach.functions_of(self.LOG.replace('/r/common/', ''))
        found = reach.changed_functions([functions], {'common/one.cpp': {12, 21}})
        self.assertEqual([(f[1], f[3]) for f in found], [('parseOne', True), ('parseTwo', False)])

    def test_no_changed_function_in_the_list_is_no_pass(self):
        with self.assertRaisesRegex(ValueError, 'none of the changed.*common/three.cpp'):
            reach.changed_functions([reach.functions_of(self.LOG)], {'common/three.cpp': {1}})

    def test_a_line_that_one_part_of_the_inputs_reaches_counts(self):
        further = self.LOG.replace('  UNCOVERED_PC: /r/common/one.cpp:12\n', '')
        further = further.replace('UNCOVERED_FUNC: hits: 0 edges: 0/4', 'COVERED_FUNC: hits: 1 edges: 1/4')
        parts = [reach.functions_of(self.LOG), reach.functions_of(further)]
        found = reach.changed_functions(parts, {'common/one.cpp': {12, 21}})
        self.assertEqual(found, [('common/one.cpp', 'parseOne', 10, True, []),
                                 ('common/one.cpp', 'parseTwo', 20, True, [])])

    def test_a_list_without_a_covered_function_means_that_the_names_are_missing(self):
        with self.assertRaisesRegex(ValueError, 'no function'):
            reach.changed_functions([[]], {'common/one.cpp': {12}})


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
        self.assertEqual(fuzz.signature('Executed crash-1 in 1 ms', 1, 60), 'ok')

    def test_an_input_that_was_not_run_is_not_ok(self):
        # After an update of LLVM no fuzzer starts any more, and every finding of the campaign was "ok"
        out = 'dyld[4711]: Library not loaded: libclang_rt\n  Reason: no such file\n'
        self.assertEqual(fuzz.signature(out, 1, 60, 134), 'ended with 134: Reason: no such file')
        self.assertEqual(fuzz.signature('Executed crash-1 in 1 ms\nin exit()\n', 1, 60, 1),
                         'ended with 1: in exit()')
        self.assertEqual(fuzz.signature('usage: treecheck IMAGE\n', 1, 60, 0),
                         'ended with 0: usage: treecheck IMAGE')
        self.assertEqual(fuzz.signature('', 1, 60, -6), 'ended with -6: no output')


class Measured(unittest.TestCase):
    """triage and verify with a program in place of the fuzzer"""

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        self.finding = os.path.join(self.dir, 'crash-1')
        open(self.finding, 'w').close()

    def program(self, commands):
        path = os.path.join(self.dir, 'program')
        with open(path, 'w') as f:
            f.write('#!/bin/sh\n%s\n' % commands)
        os.chmod(path, 0o755)
        return path

    def outputs(self, commands):
        program = self.program(commands)
        triage = argparse.Namespace(dirs=[self.finding], images=None, fuzzer=program, build=None, timeout=60)
        verify = argparse.Namespace(images=[self.finding], old=program, new=program)
        return run_quietly(fuzz.cmd_triage, triage)[0], run_quietly(fuzz.cmd_verify, verify)[0]

    def test_a_program_that_does_not_start_makes_no_input_ok(self):
        for out in self.outputs('echo Library not loaded >&2; exit 134'):
            self.assertIn('ended with 134: Library not loaded', out)
            self.assertNotIn(' ok', out)

    def test_an_input_that_ran_to_its_end_is_ok(self):
        triage, verify = self.outputs('echo Executed crash-1 in 1 ms >&2')
        self.assertIn('   1  ok ', triage)
        self.assertIn('old: ok in 0.', verify)

    def test_the_peak_memory_is_read_in_the_unit_of_the_system(self):
        usage = mock.Mock(ru_maxrss=512 << 10)
        for platform, peak in (('linux', 512), ('darwin', 0.5)):
            with mock.patch.object(fuzz.os, 'wait4', lambda pid, options: (os.waitpid(pid, 0) + (usage,))), \
                    mock.patch.object(fuzz.sys, 'platform', platform):
                self.assertEqual(fuzz.run_measured([self.program('echo x')], 60)[2], peak)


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
        self.assertNotIn('reading its corpus', out.getvalue())
        self.assertIn('cov 15', out.getvalue())
        self.assertIn('runs 200 ', out.getvalue())
        self.assertIn('crash 2, timeout 1', out.getvalue())

    def test_a_target_without_a_run_yet_is_still_reading(self):
        # A large corpus takes ten minutes and more, which count for the time of the campaign
        os.makedirs(os.path.join(FUZZ, 'logs'))
        with open(os.path.join(FUZZ, 'logs', 'run7-fit.log'), 'w') as f:
            f.write('INFO: -fork=2: fuzzing in separate process(s)\n')
        out, _ = run_quietly(fuzz.cmd_status, argparse.Namespace(n='7'))
        self.assertIn('fit    still reading its corpus, nothing was run yet', out)


if __name__ == '__main__':
    unittest.main()
