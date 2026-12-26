"""Tests of unitruns.py with a script in place of the unit tests. Run: harness.py selftest"""
import os
import shutil
import sys
import tempfile
import textwrap
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import unitruns  # noqa: E402

# Ten tests that note what ran, as doctest does with --count, --first and --last. BAD names what goes wrong
PROGRAM = textwrap.dedent('''\
    import os, signal, sys
    options = dict(a[2:].split('=') for a in sys.argv[1:] if a.startswith('--') and '=' in a)
    total = 4 if '-ts=Files' in sys.argv else 10
    if '--count' in sys.argv:
        print('[doctest] unskipped test cases passing the current filters: %d' % total)
        sys.exit(0)
    first, last, failed = int(options['first']), int(options['last']), 0
    os.mkdir('own')
    for n in range(first, last + 1):
        if n == 7 and 'fails' in os.environ.get('BAD', ''):
            print('==\\nTEST CASE:  Test seven\\n\\na_tests.cpp:7: ERROR: CHECK( 1 == 2 ) is NOT correct!\\n')
            failed = 1
        if n == 7 and 'crashes' in os.environ.get('BAD', ''):
            print('a_tests.cpp:7: before the end', flush=True)
            # The parent sees a signal as after a crash. os.abort() would make macOS show one to the user each time
            os.kill(os.getpid(), signal.SIGKILL)
        if n == 7 and 'reports' in os.environ.get('BAD', ''):
            sys.stderr.write('WARNING: ThreadSanitizer: data race (pid=1)\\n'
                             'SUMMARY: ThreadSanitizer: data race a.cpp:3 in f()\\n')
    print('[doctest] test cases: %d | %d passed | %d failed | 0 skipped' % (total, total - failed, failed))
    print('[doctest] assertions: %d | %d passed | %d failed |' % ((last - first + 1) * 3, 0, failed))
    sys.exit(failed)
    ''')


class FailedTests(unittest.TestCase):
    OUTPUT = ('=====\n../tests/a_tests.cpp:10:\nTEST SUITE: Files\nTEST CASE:  A file is read\n\n'
              '../tests/a_tests.cpp:12: ERROR: CHECK( 1 == 2 ) is NOT correct!\n\n'
              '../tests/a_tests.cpp:14: ERROR: CHECK( 1 == 3 ) is NOT correct!\n\n=====\n'
              '../tests/b_tests.cpp:20:\nTEST CASE:  A store is read\n  With a key\n\n'
              '../tests/b_tests.cpp:22: ERROR: test case THREW exception: no\n\n=====\n'
              '[doctest] test cases: 9 | 7 passed | 2 failed | 0 skipped\n')

    def test_each_failed_test_is_named_once_with_its_first_line(self):
        self.assertEqual(unitruns.failed_tests(self.OUTPUT),
                         ['A file is read (a_tests.cpp:12)', 'A store is read (b_tests.cpp:22)'])
        self.assertEqual(unitruns.failed_tests('[doctest] test cases: 9 | 9 passed\n'), [])


class UnitRuns(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        self.program = os.path.join(self.dir, 'tests.py')
        with open(self.program, 'w') as f:
            f.write(PROGRAM)

    def run_all(self, bad='', arguments=(), jobs=3, split=None):
        return unitruns.run([sys.executable, self.program], list(arguments), os.path.join(self.dir, 'work'), jobs,
                            dict(os.environ, BAD=bad), split)

    def test_the_ranges_hold_every_test_once(self):
        self.assertEqual(unitruns.ranges(10, 3), [(1, 3), (4, 6), (7, 10)])
        self.assertEqual(unitruns.ranges(2, 4), [(1, 1), (2, 2)])
        for total, parts in ((1523, 28), (1, 1), (5, 5)):
            tests = [n for first, last in unitruns.ranges(total, parts) for n in range(first, last + 1)]
            self.assertEqual(tests, list(range(1, total + 1)))

    def test_a_good_suite_counts_every_test_and_check(self):
        result = self.run_all()
        self.assertEqual((result.total, result.assertions, result.problems), (10, 30, []))
        self.assertEqual(os.listdir(self.dir), ['tests.py'])

    def test_a_filter_holds_for_the_count_and_for_each_range(self):
        result = self.run_all(arguments=['-ts=Files'])
        self.assertEqual((result.total, result.assertions, result.problems), (4, 12, []))

    def test_the_caller_can_ask_for_shorter_ranges(self):
        with mock.patch.object(unitruns, 'run_range', wraps=unitruns.run_range) as ranged:
            result = self.run_all(split=5)
        self.assertEqual((ranged.call_count, result.total, result.problems), (5, 10, []))

    def test_a_filter_that_leaves_no_test_is_a_problem(self):
        with open(self.program, 'w') as f:
            f.write(PROGRAM.replace('else 10', 'else 0'))
        self.assertEqual(self.run_all().problems, ['no test case passes the filters'])

    def test_a_failed_test_is_named(self):
        self.assertEqual(self.run_all('fails').problems, ['Test seven (a_tests.cpp:7)'])

    def test_a_program_that_ends_early_shows_its_last_lines(self):
        problems = self.run_all('crashes').problems
        self.assertEqual(len(problems), 1)
        self.assertRegex(problems[0], r'tests \d+ to \d+ ended with code -9')
        self.assertIn('before the end', problems[0])

    def test_a_sanitizer_report_is_a_problem_though_all_tests_pass(self):
        report = 'ThreadSanitizer: data race a.cpp:3 in f() (1 time)'
        self.assertEqual(self.run_all('reports').problems, [report])
        # First, as they say why many tests fail
        self.assertEqual(self.run_all('fails, reports').problems, [report, 'Test seven (a_tests.cpp:7)'])


if __name__ == '__main__':
    unittest.main()
