"""Tests of harness.py's review helpers over a synthetic corpus and check work dir. Run: harness.py selftest"""
import argparse
import contextlib
import gzip
import io
import json
import os
import re
import shutil
import sys
import tempfile
import textwrap
import time
import unittest

# The harness reads its folders from the environment when it is imported
CORPUS = tempfile.mkdtemp()
os.environ['UEFITOOL_CORPUS'] = CORPUS
os.environ['UEFITOOL_BUILDS'] = tempfile.mkdtemp()
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import harness  # noqa: E402

OLD = textwrap.dedent('''\
    # uefitool_snapshot v1
    # size 2000h
    ## tree
    [0] Image / UEFI | UEFI image
      | Destination: 1Xh
    [0.0] Volume / FFSv2 | 8C8CE578-8A3D-4F1C-9935-896185C32DD3
    [0.0.0] File / DXE driver | 11111111-0000-0000-0000-000000000001 | unknown
    [0.0.1] File / DXE driver | 11111111-0000-0000-0000-000000000002 | Second
    ## messages
    [0.0.1] parseVolumeBody: file skipped
    ## fit
    ''')
NEW = (OLD.replace('Destination: 1Xh', 'Destination: 1h').replace('| unknown', '| First')
       .replace('[0.0.1] parseVolumeBody: file skipped\n', ''))


def run_quietly(func, *args):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        func(*args)
    return out.getvalue()


def unified(old, new):
    import difflib
    return ''.join(difflib.unified_diff(old.splitlines(True), new.splitlines(True), 'golden/x', 'new/x', n=1))


class Pairs(unittest.TestCase):
    def test_runs_pair_up(self):
        diff = '--- a\n+++ b\n@@ -1,4 +1,4 @@\n same\n-a\n-b\n+A\n+B\n same\n-c\n+C\n'
        self.assertEqual(harness.changed_pairs(diff), [('a', 'A'), ('b', 'B'), ('c', 'C')])

    def test_uneven_run_is_one_pair_with_a_missing_side(self):
        diff = '@@ -1,2 +1,1 @@\n-a\n-b\n+A\n@@ -9 +8,0 @@\n-gone\n'
        self.assertEqual(harness.changed_pairs(diff), [('a\nb', 'A'), ('gone', None)])

    def test_rules_rewrite_or_blank_out(self):
        rules = harness.parse_rules([r'Xh$=>h', r'(\| [0-9A-F-]{36} \| ).*$=>\1NAME'])
        diff = unified(OLD, NEW)
        bad = harness.unexpected_pairs(diff, rules)
        # The removed message has no partner, everything else is explained by the two rules
        self.assertEqual(bad, [('[0.0.1] parseVolumeBody: file skipped', None)])
        self.assertEqual(len(harness.unexpected_pairs(diff, harness.parse_rules([r'Xh$=>h']))), 2)

    def test_rule_needs_an_arrow(self):
        with self.assertRaises(SystemExit):
            harness.parse_rules(['Xh$=h'])


class WorkDir(unittest.TestCase):
    def setUp(self):
        self.work = os.path.join(tempfile.mkdtemp(), 'corpus-nonqt')
        gold = os.path.join(CORPUS, 'snapshots', 'nonqt')
        for d in (gold, os.path.join(self.work, 'diffs'), os.path.join(self.work, 'new')):
            os.makedirs(d, exist_ok=True)
        with gzip.open(os.path.join(gold, 'x.snap.gz'), 'wt') as f:
            f.write(OLD)
        for name, text in (('x', NEW), ('brand-new', OLD)):
            with open(os.path.join(self.work, 'new', name + '.snap'), 'w') as f:
                f.write(text)
        with open(os.path.join(self.work, 'diffs', 'x.diff'), 'w') as f:
            f.write(unified(OLD, NEW))
        with open(os.path.join(self.work, 'results.json'), 'w') as f:
            json.dump([dict(name='x', status='changed'), dict(name='brand-new', status='new'),
                       dict(name='same', status='same')], f)

    def tearDown(self):
        shutil.rmtree(os.path.dirname(self.work))
        shutil.rmtree(os.path.join(CORPUS, 'snapshots'))

    def test_work_names_take_changed_and_new_images(self):
        self.assertEqual(harness.work_names(self.work), ['brand-new', 'x'])
        self.assertEqual(harness.work_names(self.work, ('changed',)), ['x'])
        os.remove(os.path.join(self.work, 'results.json'))
        self.assertEqual(harness.work_names(self.work), ['x'])  # older work dirs: diffs only

    def test_changes_shows_old_and_new_message_counts_and_new_images(self):
        out = run_quietly(harness.cmd_changes, argparse.Namespace(workdir=self.work, expect=[], show=20))
        self.assertIn('1>0/0>0/0>0', out)  # one skip message gone
        self.assertIn('brand-new', out)
        self.assertIn('1 changed, 1 new; lost volumes or files: none', out)

    def test_changes_with_expect_lists_what_the_rules_do_not_explain(self):
        args = argparse.Namespace(workdir=self.work, expect=[r'Xh$=>h', r'\| unknown$=>| First'], show=20)
        out = run_quietly(harness.cmd_changes, args)
        self.assertIn('2 changed line pairs match the rules, 1 do not', out)
        self.assertIn('parseVolumeBody: file skipped', out)


    def test_changes_with_added_and_removed_compares_lines_as_multisets(self):
        args = argparse.Namespace(workdir=self.work, expect=[r'Xh$=>h', r'\| unknown$=>| First'], added=[],
                                  removed=['parseVolumeBody: file skipped'], show=20)
        out = run_quietly(harness.cmd_changes, args)
        self.assertIn('1 changed images hold only what the patterns and rules allow, 0 hold more', out)
        args.removed, args.added = [], ['matches nothing']
        self.assertIn('0 changed images hold only', run_quietly(harness.cmd_changes, args))

    def test_tally_counts_the_first_group_on_added_or_removed_lines(self):
        args = argparse.Namespace(workdir=self.work, regex=r'Destination: (\w+)', removed=False, show=10)
        out = run_quietly(harness.cmd_tally, args)
        self.assertIn('1 matches, 1 values', out)
        self.assertIn('1h', out)
        args.removed = True
        self.assertIn('1Xh', run_quietly(harness.cmd_tally, args))

    def test_changes_superset_lists_the_baseline_lines_a_snapshot_lacks(self):
        args = argparse.Namespace(workdir=self.work, expect=[], superset=True, section=None, show=20)
        out = run_quietly(harness.cmd_changes, args)
        self.assertIn('x: 3 baseline lines missing', out)
        self.assertIn('- [0.0.1] parseVolumeBody: file skipped', out)
        self.assertIn('0 of 1 changed images keep every baseline line', out)

    def test_changes_section_names_the_other_sections_that_changed(self):
        args = argparse.Namespace(workdir=self.work, expect=[], superset=False, section='messages', show=20)
        out = run_quietly(harness.cmd_changes, args)
        self.assertIn('messages: 1 > 0 lines, other sections changed: tree', out)
        self.assertIn('0 of 1 changed images leave the other sections unchanged', out)

    def test_kinds_counts_added_and_removed_lines_by_kind(self):
        out = run_quietly(harness.cmd_kinds, argparse.Namespace(workdir=self.work, show=20))
        self.assertIn('5 lines added or removed, 5 kinds, over 1 images', out)
        self.assertRegex(out, r'- +1  message parseVolumeBody: file skipped')
        self.assertRegex(out, r'\+ +1  info Destination')
        self.assertRegex(out, r'- +1  item File/DXE driver')

    def test_parents_counts_new_items_by_their_parent(self):
        with open(os.path.join(self.work, 'new', 'x.snap'), 'w') as f:
            f.write(OLD.replace('## messages', '[0.0.2] File / Raw | 11111111-0000-0000-0000-000000000003\n'
                                               '  offset=40h base=40h fixed=0 compressed=0 marking=0\n'
                                               '## messages'))
        args = argparse.Namespace(workdir=self.work, type=None, offsets=True, show=10)
        out = run_quietly(harness.cmd_parents, args)
        self.assertIn('1 items added, 1 kinds', out)
        self.assertRegex(out, r'1  File/Raw +in Volume/FFSv2 +40h +e\.g\. x \[0\.0\.2\]')
        args.type = 'Volume'
        self.assertIn('0 items added', run_quietly(harness.cmd_parents, args))

    def test_lost_items_are_named(self):
        new = OLD.replace('[0.0.1] File / DXE driver | 11111111-0000-0000-0000-000000000002 | Second\n', '')
        self.assertEqual(harness.lost_items(OLD, new),
                         ['File/DXE driver 11111111-0000-0000-0000-000000000002 | Second'])

    def test_images_not_in_the_manifest_are_left_out(self):
        images = os.path.join(CORPUS, 'images')
        os.makedirs(images, exist_ok=True)
        for name in ('x', 'stray'):
            with open(os.path.join(images, name), 'wb') as f:
                f.write(b'')
        try:
            with open(os.path.join(CORPUS, 'corpus.json'), 'w') as f:
                json.dump([dict(name='x')], f)
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                self.assertEqual([os.path.basename(i) for i in harness.set_images('corpus')], ['x'])
            self.assertIn('left out: stray', err.getvalue())
        finally:
            shutil.rmtree(images)
            os.remove(os.path.join(CORPUS, 'corpus.json'))

    def test_itemdiff_matches_items_by_content(self):
        out = run_quietly(harness.cmd_itemdiff, argparse.Namespace(workdir=self.work, show=10))
        self.assertRegex(out, r'x: \d+ removed, \d+ added, \d+ changed')

    def test_items_without_a_baseline_are_listed_per_backend(self):
        images = os.path.join(CORPUS, 'images')
        os.makedirs(images, exist_ok=True)
        for name in ('x', 'y'):
            with open(os.path.join(images, name), 'wb') as f:
                f.write(b'')
        try:
            missing = [m for m in harness.missing_baselines() if m[0] == 'corpus']
            self.assertIn(('corpus', 'nonqt', ['y']), missing)
            self.assertIn(('corpus', 'qt', ['x', 'y']), missing)
        finally:
            shutil.rmtree(images)


class Multiset(unittest.TestCase):
    def test_lines_added_under_a_renamed_item_are_accounted_for(self):
        # A rename with info lines added around it pairs unrelated lines, but compares fine as multisets
        old = 'a\n[0] Section / Raw | Raw section\nb\n'
        new = 'a\n  | Signature: DSDT\n[0] Section / Raw | Raw section with X\n  | Length: 1\nb\n'
        info = [re.compile(r'^  \| (Signature|Length): ')]
        diff = unified(old, new)
        self.assertEqual(harness.unexplained_lines(diff, [], info),
                         [('-', '[0] Section / Raw | Raw section'),
                          ('+', '[0] Section / Raw | Raw section with X')])
        self.assertEqual(harness.unexplained_lines(diff, harness.parse_rules([' with X$=>']), info), [])

    def test_code_tokens_differ_in_code_only(self):
        self.assertEqual(harness.code_tokens('int  f(int a,\n      int b);\n#define X \\\n    1\n'),
                         harness.code_tokens('int f(int a, int b);\n#define X 1\n'))
        self.assertNotEqual(harness.code_tokens('a = b - 1;'), harness.code_tokens('a = b + 1;'))


class Summary(unittest.TestCase):
    def test_tree_summary_counts_items_and_messages(self):
        s = harness.tree_summary(OLD)
        self.assertEqual((s['root'], s['items'], s['volumes'], s['files'], s['skipped']),
                         ('Image / UEFI', 4, 1, 2, 1))

    def test_check_pairs_filter_backends(self):
        self.assertEqual(harness.check_pairs('crafted'),
                         [('crafted', 'nonqt'), ('crafted', 'qt'), ('crafted', 'modeltest-qt'),
                          ('crafted', 'bruteforce-nonqt'), ('crafted', 'bruteforce-modeltest-qt')])
        self.assertEqual(harness.check_pairs('corpus,crafted', 'qt'), [('corpus', 'qt'), ('crafted', 'qt')])


class BruteForceBackends(unittest.TestCase):
    def test_bruteforce_backends_run_their_tool_with_the_option(self):
        self.assertTrue(harness.tool_path('bruteforce-treecheck-nonqt').endswith(
            os.path.join('plain', 'uefitool_treecheck')))
        self.assertEqual(harness.tool_options('bruteforce-modeltest-qt'), ['--tool-arg=--brute-force'])
        self.assertEqual(harness.tool_options('nonqt'), [])
        self.assertTrue(harness.full_snapshots('bruteforce-nonqt'))
        self.assertFalse(harness.full_snapshots('bruteforce-treecheck-nonqt'))

    def test_check_passes_the_option_to_snapshots_py(self):
        commands = []
        real_run = harness.run
        harness.run = lambda cmd, **kw: commands.append(cmd) or argparse.Namespace(stdout='', stderr='')
        try:
            harness.check_one('crafted', 'bruteforce-nonqt', tempfile.mkdtemp(), 1)
            harness.check_one('crafted', 'nonqt', tempfile.mkdtemp(), 1)
        finally:
            harness.run = real_run
        self.assertIn('--tool-arg=--brute-force', commands[0])
        self.assertNotIn('--tool-arg=--brute-force', commands[1])

    def test_changes_against_another_backend_compares_with_its_baselines(self):
        work = os.path.join(tempfile.mkdtemp(), 'corpus-bruteforce-nonqt')
        gold = os.path.join(CORPUS, 'snapshots', 'nonqt')
        for d in (gold, os.path.join(work, 'new')):
            os.makedirs(d, exist_ok=True)
        try:
            with gzip.open(os.path.join(gold, 'x.snap.gz'), 'wt') as f:
                f.write(OLD)
            with open(os.path.join(work, 'new', 'x.snap'), 'w') as f:
                f.write(NEW)
            with open(os.path.join(work, 'results.json'), 'w') as f:
                json.dump([dict(name='x', status='new')], f)
            args = argparse.Namespace(workdir=work, expect=[], show=20, against='nonqt')
            self.assertIn('1 changed, 0 new', run_quietly(harness.cmd_changes, args))
            args = argparse.Namespace(workdir=work, regex=r'Destination: (\w+)', removed=False, show=10,
                                      against='nonqt')
            self.assertIn('1 matches, 1 values', run_quietly(harness.cmd_tally, args))
        finally:
            shutil.rmtree(os.path.dirname(work))
            shutil.rmtree(os.path.join(CORPUS, 'snapshots'))


class BuildProblems(unittest.TestCase):
    def test_each_warning_counts_once_and_errors_stay_apart(self):
        output = '\n'.join([
            '[1/2] Building CXX object CMakeFiles/uefitool_common.dir/common/ffs.cpp.o',
            'common/ffs.h:10:5: warning: unused variable [-Wunused-variable]',
            'common/ffs.h:10:5: warning: unused variable [-Wunused-variable]',
            'ld: warning: ignoring duplicate libraries',
            'common/ffs.cpp:3:1: error: expected expression',
        ])
        errors, warnings = harness.build_problems(output)
        self.assertEqual(errors, ['common/ffs.cpp:3:1: error: expected expression'])
        self.assertEqual(warnings, ['common/ffs.h:10:5: warning: unused variable [-Wunused-variable]',
                                    'ld: warning: ignoring duplicate libraries'])


class Suites(unittest.TestCase):
    def test_ctest_builds_what_it_runs_unless_told_not_to(self):
        calls = []
        saved = harness.cmd_build, harness.run, harness.missing_baselines
        harness.cmd_build = lambda a: calls.append(('build', a.only))
        harness.run = lambda cmd, **kw: calls.append(('run', cmd[3])) or argparse.Namespace(stdout='', stderr='')
        harness.missing_baselines = lambda: []
        try:
            run_quietly(harness.cmd_ctest, argparse.Namespace(only='plain,qt', no_build=False))
            self.assertEqual(calls[0], ('build', 'plain,qt'))
            self.assertEqual(len(calls), 3)
            del calls[:]
            run_quietly(harness.cmd_ctest, argparse.Namespace(only='plain', no_build=True))
            self.assertEqual([c[0] for c in calls], ['run'])
        finally:
            harness.cmd_build, harness.run, harness.missing_baselines = saved


class FasterSuites(unittest.TestCase):
    """check runs the tree-only corpus backends only on a tree change, and ctest leaves out what check proved"""
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.gold, self.wdir = os.path.join(self.dir, 'gold'), os.path.join(self.dir, 'work')
        os.makedirs(self.gold)
        os.makedirs(os.path.join(self.wdir, 'new'))
        self.tool = harness.tool_path('nonqt')
        os.makedirs(os.path.dirname(self.tool), exist_ok=True)
        with open(self.tool, 'w') as f:
            f.write('tool')

    def tearDown(self):
        shutil.rmtree(self.dir)

    def baseline(self, name, text, age=100):
        path = os.path.join(self.gold, name + '.snap.gz')
        with gzip.open(path, 'wt') as f:
            f.write(text)
        os.utime(path, (time.time() - age, time.time() - age))

    def work(self, statuses, new=None):
        with open(os.path.join(self.wdir, 'results.json'), 'w') as f:
            json.dump([dict(name=n, status=st) for n, st in statuses.items()], f)
        for name, text in (new or {}).items():
            with open(os.path.join(self.wdir, 'new', name + '.snap'), 'w') as f:
                f.write(text)

    def test_structure_leaves_out_texts_info_and_messages(self):
        from snapread import structure
        self.assertEqual(structure(OLD), structure(NEW))
        self.assertNotEqual(structure(OLD), structure(OLD.replace('File / DXE driver', 'File / PEI module', 1)))
        self.assertNotEqual(structure(OLD), structure(OLD.replace('## fit', '## result\nparse=37\n## fit')))
        moved = OLD.replace('[0.0.1] File', '[0.0.1] File').replace(
            '| Second\n', '| Second\n  offset=10h base=1010h fixed=0 compressed=0 marking=0\n')
        self.assertNotEqual(structure(OLD), structure(moved))

    def test_only_tree_changes_new_and_failed_images_count(self):
        self.baseline('texts', OLD)
        self.baseline('tree', OLD)
        self.work({'texts': 'changed', 'tree': 'changed', 'fresh': 'new', 'bad': 'failed', 'ok': 'same'},
                  {'texts': NEW, 'tree': NEW.replace('Volume / FFSv2', 'Volume / FFSv3')})
        self.assertEqual(harness.structure_changes(self.gold, self.wdir), ['bad', 'fresh', 'tree'])

    def test_a_check_proves_a_corpus_test_until_the_tool_or_a_baseline_changes(self):
        self.baseline('a', OLD)
        self.baseline('b', OLD)
        self.work({'a': 'same', 'b': 'changed'}, {'b': NEW})
        harness.write_stamp(self.wdir, 'nonqt', time.time() - 50)
        covered = lambda: harness.covered_by_check(self.wdir, self.gold, ['a', 'b'], self.tool)
        # b changed and isn't recorded yet
        self.assertIsNone(covered())
        self.baseline('b', NEW, age=10)
        self.assertEqual(covered(), 'checked by the last check')
        # An image the check didn't see, a baseline recorded from elsewhere, a rebuilt tool
        self.assertIsNone(harness.covered_by_check(self.wdir, self.gold, ['a', 'b', 'c'], self.tool))
        self.baseline('a', NEW, age=10)
        self.assertIsNone(covered())
        self.baseline('a', OLD)
        os.utime(self.tool, (time.time() + 5, time.time() + 5))
        self.assertIsNone(covered())

    def test_a_skipped_backend_stays_proved_while_its_baselines_stand(self):
        self.baseline('a', 'status')
        harness.write_stamp(self.wdir, 'nonqt', time.time() - 50, skipped='nonqt')
        self.assertEqual(harness.covered_by_check(self.wdir, self.gold, ['a'], self.tool),
                         'no tree change in nonqt')
        self.baseline('a', 'status', age=10)
        self.assertIsNone(harness.covered_by_check(self.wdir, self.gold, ['a'], self.tool))

    def test_check_runs_tree_only_corpus_backends_after_a_tree_change_only(self):
        ran = []
        saved = harness.check_one, harness.structure_changes
        harness.check_one = lambda s, b, work, jobs: ran.append((s, b)) or (s, b, 'check: same', [], [])
        try:
            for changes, deferred_run in (([], False), (['x'], True)):
                del ran[:]
                harness.structure_changes = lambda gold, wdir: changes
                a = argparse.Namespace(sets='corpus', backends=None, work=self.dir, jobs=1, parallel=2, show=5,
                                       full=False)
                out = run_quietly(harness.cmd_check, a)
                self.assertEqual(('corpus', 'treecheck-qt') in ran, deferred_run)
                self.assertIn(('corpus', 'bruteforce-nonqt'), ran)
                self.assertEqual('skipped: no tree' in out, not deferred_run)
            self.assertTrue(os.path.exists(os.path.join(self.dir, 'corpus-modeltest-qt', 'stamp.json')))
        finally:
            harness.check_one, harness.structure_changes = saved

    def test_ctest_leaves_out_proved_corpus_tests_and_the_sanitizer_corpus(self):
        cmds = []
        saved = harness.run, harness.missing_baselines, harness.covered_by_check, harness.set_images
        harness.run = lambda cmd, **kw: cmds.append(cmd) or argparse.Namespace(stdout='', stderr='')
        harness.missing_baselines = lambda: []
        harness.covered_by_check = lambda wdir, gold, names, tool: 'proved' if wdir.endswith('-nonqt') else None
        harness.set_images = lambda s: []
        os.makedirs(os.path.join(CORPUS, 'images'), exist_ok=True)
        try:
            out = run_quietly(harness.cmd_ctest, argparse.Namespace(only='plain,qt,san', no_build=True,
                                                                    full=False, work=self.dir))
            plain, qt, san = cmds
            self.assertEqual(plain[-2:], ['-E', '^(bruteforce_treecheck_nonqt|snapshot_nonqt|treecheck_nonqt)$'])
            self.assertNotIn('-E', qt)
            self.assertEqual(san[-1], '^(bruteforce_treecheck_nonqt|snapshot_nonqt|treecheck_nonqt)$')
            self.assertIn('left out treecheck_nonqt: proved', out)
            del cmds[:]
            run_quietly(harness.cmd_ctest, argparse.Namespace(only='plain,san', no_build=True, full=True,
                                                              work=self.dir))
            self.assertTrue(all('-E' not in c for c in cmds))
        finally:
            harness.run, harness.missing_baselines, harness.covered_by_check, harness.set_images = saved
            os.rmdir(os.path.join(CORPUS, 'images'))


class Timing(unittest.TestCase):
    def test_measure_reads_the_childs_own_time_memory_and_exit_code(self):
        seconds, peak, code = harness.measure([sys.executable, '-I', '-c', 'x = bytearray(64 << 20); exit(3)'])
        self.assertGreater(seconds, 0)
        self.assertGreaterEqual(peak, 64)
        self.assertEqual(code, 3)

    def test_worst_cases_at_two_sizes_get_ratios(self):
        import make_crafted
        builds = tempfile.mkdtemp()
        saved = harness.BUILDS, dict(make_crafted.WORST_CASES)
        try:
            tool = os.path.join(builds, 'plain', 'uefitool_snapshot')
            os.makedirs(os.path.dirname(tool))
            with open(tool, 'w') as f:
                f.write('#!/bin/sh\nexit 0\n')
            os.chmod(tool, 0o755)
            harness.BUILDS = builds
            make_crafted.WORST_CASES.clear()
            make_crafted.WORST_CASES.update({'fill-1m': lambda: bytes(1 << 20), 'fill-4m': lambda: bytes(4 << 20),
                                             'other': lambda: b''})
            out = run_quietly(harness.cmd_worst_case, argparse.Namespace(regex='fill', brute_force=False))
            self.assertIn('fill-4m', out)
            self.assertNotIn('other', out)
            self.assertRegex(out, r'fill +size x4\.0: time x[0-9.]+, memory x[0-9.]+')
        finally:
            harness.BUILDS = saved[0]
            make_crafted.WORST_CASES.clear()
            make_crafted.WORST_CASES.update(saved[1])
            shutil.rmtree(builds)


class BruteForceWork(unittest.TestCase):
    def test_largest_share_and_images_at_half_or_all_of_the_budget(self):
        builds = tempfile.mkdtemp()
        saved = harness.BUILDS, harness.set_images
        try:
            tool = os.path.join(builds, 'plain', 'uefitool_snapshot')
            os.makedirs(os.path.dirname(tool))
            # The last argument is the image: its name says how much work the sections detector did
            with open(tool, 'w') as f:
                f.write('#!/bin/sh\nfor a; do last=$a; done\n'
                        'echo "bf-work sections: ${last##*-}" >&2\necho "bf-work FFS files: 0" >&2\n')
            os.chmod(tool, 0o755)
            harness.BUILDS = builds
            harness.set_images = lambda s: ['/x/a-150', '/x/b-3200', '/x/c-6400']
            out = run_quietly(harness.cmd_bf_work, argparse.Namespace(sets='corpus', factor=64, jobs=2))
            self.assertIn('3 images; work in times the leaf size, the budget is 64 times', out)
            self.assertRegex(out, r'sections +largest +64\.00 in c-6400; half the budget in 2 images, '
                                  r'all of it in 1: c-6400')
            self.assertRegex(out, r'FFS files +largest +0\.00 in a-150; half the budget in 0 images, '
                                  r'all of it in 0\n')
        finally:
            harness.BUILDS, harness.set_images = saved
            shutil.rmtree(builds)


if __name__ == '__main__':
    unittest.main()
