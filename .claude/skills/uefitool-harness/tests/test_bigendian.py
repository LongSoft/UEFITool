"""Tests of bigendian.py: the unit tests on a big-endian processor. Run: harness.py selftest"""
import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import bigendian  # noqa: E402
import platforms  # noqa: E402

WARNING = "/w/s390x-tree-kept/UEFITool/common/a.cpp:104:16: warning: expected 'template' [-Wmissing-x]\n"


def write(folder, files):
    for name, text in files.items():
        path = os.path.join(folder, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write(text)


class Sync(unittest.TestCase):
    def test_only_what_changed_is_written_so_the_rest_isnt_compiled_again(self):
        with tempfile.TemporaryDirectory() as folder:
            source, target = os.path.join(folder, 'source'), os.path.join(folder, 'target')
            write(source, {'a/same.cpp': '1', 'a/changed.cpp': 'new', 'new.h': '3'})
            write(target, {'a/same.cpp': '1', 'a/changed.cpp': 'old', 'gone/old.h': '4'})
            for name in ('a/same.cpp', 'a/changed.cpp'):
                os.utime(os.path.join(target, name), (1000, 1000))
            self.assertEqual(bigendian.sync(source, target), (2, 1))
            self.assertEqual(os.stat(os.path.join(target, 'a/same.cpp')).st_mtime, 1000)
            self.assertNotEqual(os.stat(os.path.join(target, 'a/changed.cpp')).st_mtime, 1000)
            self.assertTrue(os.path.exists(os.path.join(target, 'new.h')))
            self.assertFalse(os.path.exists(os.path.join(target, 'gone')))


class Commands(unittest.TestCase):
    def test_the_job_has_the_compiler_of_ci_and_keeps_the_arguments_whole(self):
        job = bigendian.unit_job('tree', ['s390x', 's390x-qt'], ['-ts=intel fit*', "-tc=it's"])
        self.assertEqual(job.env, platforms.JOBS[bigendian.CI_JOB].env)
        values = {'workspace': '/w/s390x-tree', 'script': '/w/s390x-tree/job.sh'}
        script = platforms.job_files(job, values, {})['steps/01.sh']
        words = subprocess.run(['bash', '-c', 'printf "%s\\n" ' + script.split(' ', 1)[1]], capture_output=True,
                               text=True, check=True).stdout.splitlines()
        self.assertEqual(words[-4:], ['/w/s390x-tree-kept', 's390x,s390x-qt', '-ts=intel fit*', "-tc=it's"])

    def test_the_emulator_is_the_one_cmake_gets(self):
        self.assertEqual(bigendian.emulator('-DCMAKE_CROSSCOMPILING_EMULATOR=qemu-s390x;-L;/usr/s390x-linux-gnu'),
                         ['qemu-s390x', '-L', '/usr/s390x-linux-gnu'])

    def test_a_config_without_the_machine_is_an_error(self):
        with self.assertRaises(platforms.ConfigError):
            bigendian.run('/repo', platforms.Config({}, {}), ['s390x'], [], '/out')


class Log(unittest.TestCase):
    def test_counts_and_problems_of_each_build(self):
        text = ('== step x\n== tests s390x 27 412\n== problem s390x A name (a_tests.cpp:9)\n'
                '== tests s390x-qt 28 420\n== job ok\n')
        self.assertEqual(bigendian.read_log(text, ['s390x', 's390x-qt'], ''),
                         ([('s390x', 27, 412), ('s390x-qt', 28, 420)], ['s390x: A name (a_tests.cpp:9)']))

    def test_a_warning_is_a_problem_once(self):
        counts, problems = bigendian.read_log(WARNING * 2 + '== tests s390x 1 1\n== job ok\n', ['s390x'], '')
        self.assertEqual(problems, ["warning in common/a.cpp:104: expected 'template' [-Wmissing-x]"])

    def test_a_build_without_a_result_is_never_passed_over(self):
        self.assertEqual(bigendian.read_log('', ['s390x'], 'copy failed (exit 255)'),
                         ([], ['s390x: copy failed (exit 255)']))
        counts, problems = bigendian.read_log('== tests s390x 1 1\n== job ok\n', ['s390x', 's390x-qt'], '')
        self.assertEqual(problems, ['s390x-qt: no result'])

    def test_a_run_that_broke_off_is_a_problem(self):
        self.assertEqual(bigendian.read_log('== tests s390x 1 1\n', ['s390x'], 'the script ended early')[1],
                         ['the script ended early'])


class Warned(unittest.TestCase):
    def test_a_source_with_a_warning_is_compiled_again_next_time(self):
        with tempfile.TemporaryDirectory() as tree:
            write(tree, {'common/a.cpp': '', 'common/b.cpp': ''})
            for name in ('a', 'b'):
                os.utime(os.path.join(tree, 'common', name + '.cpp'), (1000, 1000))
            bigendian.compile_warned_again(WARNING, tree)
            self.assertNotEqual(os.stat(os.path.join(tree, 'common/a.cpp')).st_mtime, 1000)
            self.assertEqual(os.stat(os.path.join(tree, 'common/b.cpp')).st_mtime, 1000)


class Errors(unittest.TestCase):
    def test_the_errors_of_a_failed_build_are_named(self):
        text = ('[1/2] g++ -Werror=x -c a.cpp\n/k/UEFITool/common/a.cpp:3:1: error: no member\n  3 | x\n'
                'ninja: stopped\n')
        self.assertEqual(bigendian.build_errors(text), ['common/a.cpp:3:1: error: no member'])
        self.assertEqual(bigendian.build_errors('CMake Error: no compiler\n'), ['CMake Error: no compiler'])


if __name__ == '__main__':
    unittest.main()
