"""Tests of coverage.py's reading of llvm-cov line counts. Run: harness.py selftest"""
import os
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import coverage  # noqa: E402

# llvm-cov show -show-line-counts output: line number, count (blank for lines without code), source
SHOW = '''\
    1|       |// comment
    2|      5|USTATUS FfsParser::parseA(const UByteArray & data)
    3|      5|{
    4|      5|    if (data.isEmpty()) {
    5|      0|        msg(usprintf("%s: empty", __FUNCTION__));
    6|      0|        return U_INVALID_PARAMETER;
    7|      0|    }
    8|      5|    return U_SUCCESS;
    9|      5|}
   10|       |
   11|      0|static int helper(int x)
   12|      0|{
   13|      0|    return x;
   14|      0|}
'''


class ProfileSet(unittest.TestCase):
    def test_options_go_before_the_image(self):
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        # A stand-in for the snapshot tool that writes its arguments where the profile would go
        tool = os.path.join(tmp, 'tool')
        with open(tool, 'w') as f:
            f.write('#!/bin/sh\necho "$@" > "$LLVM_PROFILE_FILE"\n')
        os.chmod(tool, 0o755)
        prof = os.path.join(tmp, 'prof')
        self.assertEqual(coverage.profile_set(tool, ['a.bin'], prof, 1, options=['--brute-force']), [])
        with open(os.path.join(prof, '00000.profraw')) as f:
            self.assertEqual(f.read(), '--brute-force a.bin\n')


class LineCounts(unittest.TestCase):
    def test_lines_get_their_function_and_reach(self):
        counts = coverage.line_counts(SHOW)
        self.assertNotIn(1, counts)
        self.assertEqual(counts[5][:2], (False, 'FfsParser::parseA'))
        self.assertEqual(counts[8][:2], (True, 'FfsParser::parseA'))
        self.assertEqual(counts[13][1], 'helper')

    def test_gaps_count_text_lines_apart(self):
        lines, total, texts = coverage.gaps_report('a.cpp', coverage.line_counts(SHOW))
        self.assertEqual((total, texts), (7, 1))
        self.assertEqual(lines[1], '## FfsParser::parseA: 3 lines, 1 text lines')
        self.assertIn('  5-7: msg(usprintf("%s: empty", __FUNCTION__));', lines)

    def test_only_report_leaves_out_what_other_sets_reach(self):
        this = coverage.line_counts(SHOW.replace('|      0|', '|      1|'))
        other = coverage.line_counts(SHOW)
        lines, n = coverage.only_report('a.cpp', this, [other])
        self.assertEqual(n, 7)
        self.assertEqual(lines[1], '## FfsParser::parseA 5-7 (3 lines)')
        self.assertEqual(lines[5], '## helper 11-14 (4 lines)')

    def test_runs_split_at_function_and_distance(self):
        groups = coverage.runs([(1, 'f', ''), (3, 'f', ''), (9, 'f', ''), (10, 'g', '')])
        self.assertEqual([[n for n, _, _ in g] for g in groups], [[1, 3], [9], [10]])


class Tools(unittest.TestCase):
    def setUp(self):
        self.build = tempfile.mkdtemp()
        self.saved = os.environ.pop('LLVM_COV', None)

    def tearDown(self):
        shutil.rmtree(self.build)
        if self.saved is not None:
            os.environ['LLVM_COV'] = self.saved

    def test_tool_next_to_the_compiler_wins(self):
        bindir = os.path.join(self.build, 'llvm', 'bin')
        os.makedirs(bindir)
        open(os.path.join(bindir, 'llvm-cov'), 'w').close()
        with open(os.path.join(self.build, 'CMakeCache.txt'), 'w') as f:
            f.write('CMAKE_CXX_COMPILER:STRING=%s\n' % os.path.join(bindir, 'clang++'))
        self.assertEqual(coverage.llvm_tool(self.build, 'llvm-cov'), os.path.join(bindir, 'llvm-cov'))

    def test_environment_overrides(self):
        os.environ['LLVM_COV'] = '/somewhere/llvm-cov'
        self.assertEqual(coverage.llvm_tool(self.build, 'llvm-cov'), '/somewhere/llvm-cov')
        del os.environ['LLVM_COV']


if __name__ == '__main__':
    unittest.main()
