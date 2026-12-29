"""Tests of harness.py's review helpers over a synthetic corpus and check work dir. Run: harness.py selftest"""
import argparse
import atexit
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
import types
import subprocess
import unittest
from unittest import mock

# The harness reads its folders from the environment when it is imported
CORPUS, BUILDS = tempfile.mkdtemp(), tempfile.mkdtemp()
for _folder in (CORPUS, BUILDS):
    atexit.register(shutil.rmtree, _folder, ignore_errors=True)
os.environ['UEFITOOL_CORPUS'], os.environ['UEFITOOL_BUILDS'] = CORPUS, BUILDS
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
    ## security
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


class Configure(unittest.TestCase):
    CACHE = 'CMAKE_BUILD_TYPE:STRING=Release\nUEFITOOL_TESTS_USE_QT:BOOL=ON\nCMAKE_CXX_FLAGS:STRING=-a -b\n'

    def test_options_that_the_cache_of_a_build_lacks_are_found(self):
        options = ['-DUEFITOOL_TESTS_USE_QT=ON', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', '-DCMAKE_CXX_FLAGS=-a -b']
        self.assertEqual(harness.missing_options(self.CACHE, options), ['-DCMAKE_EXPORT_COMPILE_COMMANDS=ON'])

    def test_an_option_with_another_value_in_the_cache_is_missing(self):
        self.assertEqual(harness.missing_options(self.CACHE, ['-DUEFITOOL_TESTS_USE_QT=OFF']),
                         ['-DUEFITOOL_TESTS_USE_QT=OFF'])

    def test_a_folder_that_builds_another_checkout_is_found(self):
        cache = 'CMAKE_HOME_DIRECTORY:INTERNAL=%s\n'
        with tempfile.TemporaryDirectory() as folder:
            here, other = os.path.join(folder, 'here'), os.path.join(folder, 'other')
            os.makedirs(os.path.join(here, 'tests'))
            os.symlink(here, os.path.join(folder, 'link'))
            tests = os.path.join(here, 'tests')
            self.assertEqual(harness.other_checkout(cache % os.path.join(other, 'tests'), tests),
                             os.path.join(other, 'tests'))
            self.assertIsNone(harness.other_checkout(cache % tests, tests))
            self.assertIsNone(harness.other_checkout(cache % os.path.join(folder, 'link', 'tests'), tests))
            self.assertIsNone(harness.other_checkout(self.CACHE, tests))

    def test_a_build_folder_that_was_moved_is_found(self):
        cache = 'CMAKE_CACHEFILE_DIR:INTERNAL=%s\n'
        with tempfile.TemporaryDirectory() as folder:
            old, new = os.path.join(folder, 'old'), os.path.join(folder, 'new')
            os.makedirs(new)
            self.assertEqual(harness.moved_from(cache % old, new), old)
            # Qt's relative paths lead nowhere behind a link at the old place, so that doesn't make it whole
            os.symlink(new, old)
            self.assertEqual(harness.moved_from(cache % old, new), old)
            self.assertIsNone(harness.moved_from(cache % new, new))
            self.assertIsNone(harness.moved_from(cache % new, os.path.join(new, '')))
            self.assertIsNone(harness.moved_from(self.CACHE, new))


class Help(unittest.TestCase):
    def test_every_command_is_in_the_help(self):
        commands = [name[4:].replace('_', '-') for name in vars(harness) if name.startswith('cmd_')]
        self.assertGreater(len(commands), 50)
        lines = harness.__doc__.splitlines()
        self.assertEqual([c for c in commands if not any(re.match(r'  %s( |$)' % c, line) for line in lines)], [])


class ConsoleTools(unittest.TestCase):
    def test_each_build_system_has_its_own_names(self):
        # Only a file system that takes no notice of cases finds one by the name of the other
        self.assertTrue(harness.console_tool('root', 'UEFIExtract').endswith('root/UEFIExtract/uefiextract'))
        self.assertTrue(harness.console_tool('meson', 'UEFIExtract').endswith('meson/UEFIExtract/UEFIExtract'))
        self.assertTrue(harness.builder_tools('plain').builder.endswith('root/UEFIBuild/uefibuild'))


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
        self.work = os.path.join(tempfile.mkdtemp(), 'corpus-qt')
        gold = os.path.join(CORPUS, 'snapshots', 'qt')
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

    def test_a_backend_the_set_lost_is_refused_and_snapshot_at_reads_qt(self):
        stale = os.path.join(os.path.dirname(self.work), 'corpus-nonqt')
        shutil.copytree(self.work, stale)
        with self.assertRaises(SystemExit) as stop:
            harness.compared(stale)
        self.assertIn('no nonqt backend any more', str(stop.exception))
        at = os.path.join(os.path.dirname(self.work), 'corpus-at')
        shutil.copytree(self.work, at)
        backend, names, gold, _ = harness.compared(at)
        self.assertEqual((backend, names), ('qt', ['x']))
        self.assertTrue(gold.endswith(os.path.join('snapshots', 'qt')))

    def test_changes_can_leave_out_what_only_moved(self):
        # One item that goes away moves every path behind it
        old = OLD.replace('## messages', '[0.0.2] File / Raw | 11111111-0000-0000-0000-000000000003 | Third\n'
                          '  | Size: 10h\n## messages')
        new = old.replace('[0.0.0] File / DXE driver | 11111111-0000-0000-0000-000000000001 | unknown\n', '')
        new = new.replace('[0.0.1]', '[0.0.0]').replace('[0.0.2]', '[0.0.1]').replace('Size: 10h', 'Size: 20h')
        name = 'moved.bin'
        with gzip.open(os.path.join(CORPUS, 'snapshots', 'qt', name + '.snap.gz'), 'wt') as f:
            f.write(old)
        with open(os.path.join(self.work, 'new', name + '.snap'), 'w') as f:
            f.write(new)
        with open(os.path.join(self.work, 'diffs', name + '.diff'), 'w') as f:
            f.write(unified(old, new))
        with open(os.path.join(self.work, 'results.json'), 'w') as f:
            json.dump([dict(name=name, status='changed')], f)
        a = argparse.Namespace(workdir=self.work, expect=[], show=20, moved=True)
        out = run_quietly(harness.cmd_changes, a)
        self.assertIn('0 changed images hold only what the patterns and rules allow, 1 hold more', out)
        left = [' '.join(l.split()) for l in out.splitlines() if re.match(r'    [-+] ', l)]
        self.assertEqual(sorted(left), ['+ | Size: 20h',
                                        '- [] File / DXE driver | 11111111-0000-0000-0000-000000000001 | unknown',
                                        '- | Size: 10h'])

    def test_changes_kinds_and_tally_read_a_compare_folder(self):
        folder = os.path.join(os.path.dirname(self.work), 'corpus-compare-brute')
        os.makedirs(folder)
        with open(os.path.join(folder, 'x.diff'), 'w') as f:
            f.write(unified(OLD, NEW))
        out = run_quietly(harness.cmd_changes, argparse.Namespace(workdir=folder, expect=[], show=20))
        self.assertIn('1 images differ between the two builds', out)
        args = argparse.Namespace(workdir=folder, expect=[r'Xh$=>h', r'\| unknown$=>| First'], show=20)
        self.assertIn('2 changed line pairs match the rules, 1 do not', run_quietly(harness.cmd_changes, args))
        self.assertIn('over 1 images', run_quietly(harness.cmd_kinds, argparse.Namespace(workdir=folder, show=20)))
        args = argparse.Namespace(workdir=folder, regex=r'Destination: (\w+)', removed=False, show=10)
        self.assertIn('1 matches, 1 values', run_quietly(harness.cmd_tally, args))
        with self.assertRaises(SystemExit):
            harness.compared(folder, 'qt')

    def test_superset_view_keeps_items_marked_for_removal(self):
        text = '[0.1] File / Raw | X\n  offset=18h base=18h compressed=0 action=Remove\n'
        self.assertEqual(harness.superset_view(text),
                         '[0.1] File / Raw | X\n  offset=18h base=18h compressed=0\n')
        self.assertEqual(harness.superset_view('| action=Remove is text\n'), '| action=Remove is text\n')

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

    def test_review_names_what_has_no_counterpart(self):
        out = run_quietly(harness.cmd_review, argparse.Namespace(folder=self.work, show=20, marks=False))
        self.assertIn('1 changed images, 1 to look at', out)
        self.assertRegex(out, r'x +- parseVolumeBody: file skipped')
        folder = tempfile.mkdtemp(dir=self.work)
        with open(os.path.join(folder, 'moved.bin.diff'), 'w') as f:
            f.write('-[0.1] Padding / Data | Padding\n+[0.2] Padding / Data | Padding\n')
        out = run_quietly(harness.cmd_review, argparse.Namespace(folder=folder, show=20, marks=False))
        self.assertEqual(out, '1 changed images, 0 to look at\n')

    def test_parents_counts_new_items_by_their_parent(self):
        with open(os.path.join(self.work, 'new', 'x.snap'), 'w') as f:
            f.write(OLD.replace('## messages', '[0.0.2] File / Raw | 11111111-0000-0000-0000-000000000003\n'
                                               '  offset=40h base=40h compressed=0\n'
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
            # The corpus has no nonqt baselines any more: the brute-force ones hold its trees from the same build
            self.assertFalse([m for m in missing if m[1] == 'nonqt'])
            self.assertIn(('corpus', 'qt', ['y']), missing)  # x has the qt baseline of setUp
            self.assertIn(('corpus', 'bruteforce-nonqt', ['x', 'y']), missing)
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

    def test_corpus_checks_full_qt_trees_the_qt_model_and_full_brute_force_trees(self):
        self.assertEqual(harness.check_pairs('corpus'),
                         [('corpus', 'qt'), ('corpus', 'modeltest-qt'), ('corpus', 'buildlog-qt'),
                          ('corpus', 'bruteforce-nonqt')])

    def test_a_backend_or_a_set_that_is_not_there_stops_the_check(self):
        # A check with a backend no set has compared nothing and ended with 0
        for sets, backends, named in (('corpus,crafted', 'nonsense', 'nonsense'), ('corpse', None, 'corpse'),
                                      ('fuzzregress', 'qt', 'qt'), ('corpus', 'qt,nonsense', 'nonsense')):
            with self.assertRaisesRegex(SystemExit, named):
                harness.check_pairs(sets, backends)

    def test_check_pairs_filter_backends(self):
        self.assertEqual(harness.check_pairs('crafted'),
                         [('crafted', 'nonqt'), ('crafted', 'buildlog-nonqt'), ('crafted', 'qt'),
                          ('crafted', 'buildlog-qt'), ('crafted', 'modeltest-qt'),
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

    def test_a_build_log_is_no_snapshot_and_counts_no_failures(self):
        self.assertEqual(harness.tool_path('buildlog-nonqt'), harness.tool_path('nonqt'))
        self.assertEqual(harness.tool_options('buildlog-nonqt'), ['--tool-arg=--rebuild'])
        self.assertFalse(harness.full_snapshots('buildlog-nonqt'))
        self.assertFalse(harness.counts_failures('buildlog-nonqt'))
        self.assertFalse(harness.counts_failures('bruteforce-nonqt'))
        self.assertTrue(harness.counts_failures('modeltest-qt'))

    def test_check_passes_the_option_to_snapshots_py(self):
        commands, folders = [], [tempfile.mkdtemp(), tempfile.mkdtemp()]
        for folder in folders:
            self.addCleanup(shutil.rmtree, folder)
        real_run = harness.run
        harness.run = lambda cmd, **kw: commands.append(cmd) or argparse.Namespace(stdout='', stderr='')
        try:
            harness.check_one('crafted', 'bruteforce-nonqt', folders[0], 1)
            harness.check_one('crafted', 'nonqt', folders[1], 1)
        finally:
            harness.run = real_run
        self.assertIn('--tool-arg=--brute-force', commands[0])
        self.assertNotIn('--tool-arg=--brute-force', commands[1])


class Against(unittest.TestCase):
    """--against compares a work dir with another backend's baselines, and says so when it can't"""
    def setUp(self):
        self.work = os.path.join(tempfile.mkdtemp(), 'corpus-bruteforce-nonqt')
        gold = os.path.join(CORPUS, 'snapshots', 'qt')
        for d in (gold, os.path.join(self.work, 'new')):
            os.makedirs(d, exist_ok=True)
        with gzip.open(os.path.join(gold, 'x.snap.gz'), 'wt') as f:
            f.write(OLD)
        with open(os.path.join(self.work, 'new', 'x.snap'), 'w') as f:
            f.write(NEW)
        self.results(x='new')

    def tearDown(self):
        shutil.rmtree(os.path.dirname(self.work))
        shutil.rmtree(os.path.join(CORPUS, 'snapshots'))

    def results(self, **statuses):
        with open(os.path.join(self.work, 'results.json'), 'w') as f:
            json.dump([dict(name=name, status=status) for name, status in statuses.items()], f)

    def superset(self, against='qt'):
        """(output, exit status) of changes --superset; the status is None when the command doesn't exit"""
        args = argparse.Namespace(workdir=self.work, expect=[], superset=True, section=None, show=20,
                                  against=against)
        out, status = io.StringIO(), None
        with contextlib.redirect_stdout(out):
            try:
                harness.cmd_changes(args)
            except SystemExit as e:
                status = e.code or 0
        return out.getvalue(), status

    def test_compares_with_the_baselines_of_the_other_backend(self):
        args = argparse.Namespace(workdir=self.work, expect=[], show=20, against='qt')
        self.assertIn('1 changed, 0 new', run_quietly(harness.cmd_changes, args))
        args = argparse.Namespace(workdir=self.work, regex=r'Destination: (\w+)', removed=False, show=10,
                                  against='qt')
        self.assertIn('1 matches, 1 values', run_quietly(harness.cmd_tally, args))
        out, status = self.superset()
        self.assertIn('x: 3 baseline lines missing', out)
        self.assertIsNone(status)

    def test_a_backend_without_baselines_in_the_set_is_an_error(self):
        out, status = self.superset('nonqt')
        self.assertEqual(out, '')
        self.assertIn('the corpus set has no nonqt baselines', status)
        self.assertIn('qt, modeltest-qt, buildlog-qt, bruteforce-nonqt', status)

    def test_a_failed_diff_is_an_error(self):
        os.remove(os.path.join(self.work, 'new', 'x.snap'))
        os.mkdir(os.path.join(self.work, 'new', 'x.snap'))  # diff looks for the baseline's file name in it
        out, status = self.superset()
        self.assertEqual(out, '')
        self.assertIn('diff failed on x: ', status)

    def test_no_changed_or_new_image_is_said_and_is_no_error(self):
        self.results(x='same')
        out, status = self.superset()
        self.assertIn('marked no image as changed or new', out)
        self.assertNotIn('keep every baseline line', out)
        self.assertEqual(status, 0)

    def test_images_without_a_baseline_are_listed(self):
        self.results(x='new', y='new')
        out, status = self.superset()
        self.assertIn('1 of 2 images not compared, they lack a qt baseline or a new snapshot: y', out)
        self.assertIn('0 of 1 changed images keep every baseline line', out)
        self.assertIsNone(status)
        self.results(y='new')
        out, status = self.superset()
        self.assertEqual(out, '')
        self.assertIn('1 of 1 images not compared', status)

    def test_equal_snapshots_leave_nothing_to_check(self):
        with open(os.path.join(self.work, 'new', 'x.snap'), 'w') as f:
            f.write(OLD)
        self.assertEqual(self.superset(), ('nothing to check: no image differs from its baseline\n', None))


class NoResult(unittest.TestCase):
    """A tool that fails is never a success, whatever the options say"""
    def setUp(self):
        self.work = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.work)

    def test_a_check_without_a_result_or_with_failed_images_is_named(self):
        for backend, status in (('qt', 'failed'), ('nonqt', 'changed')):
            os.makedirs(os.path.join(self.work, 'corpus-' + backend))
            with open(os.path.join(self.work, 'corpus-' + backend, 'results.json'), 'w') as f:
                json.dump([dict(name='x', status=status)], f)
        results = [('corpus', 'qt', 'check: 1 images', [], []), ('corpus', 'nonqt', 'check: 1 images', ['x'], []),
                   ('crafted', 'qt', 'no result: the tool is not there', [], [])]
        self.assertEqual(harness.without_result(results, self.work), ['corpus qt', 'crafted qt'])

    def test_a_recording_that_fails_ends_with_an_error(self):
        args = argparse.Namespace(set='corpus', backends='qt', names=['x'], from_work=None, from_check=None,
                                  all=False, as_built=True, work=self.work)
        failed = subprocess.CompletedProcess([], 1, '', 'the tool is not there')
        with mock.patch.object(harness, 'run', return_value=failed), \
                mock.patch.object(harness, 'require_current'):
            with self.assertRaises(SystemExit) as end, contextlib.redirect_stdout(io.StringIO()):
                harness.cmd_record(args)
        self.assertIn('not recorded: qt', str(end.exception.code))

    def test_a_file_the_compiler_cannot_analyze_is_no_file_without_warnings(self):
        for code, stderr, expected in ((1, 'x.cpp:1: error: no such header', ([], 'x.cpp')),
                                       (0, 'x.cpp:2: warning: null', (['x.cpp:2: warning: null'], None))):
            done = subprocess.CompletedProcess([], code, '', stderr)
            with mock.patch.object(harness, 'run', return_value=done):
                self.assertEqual(harness.analyze_one(('.', 'x.cpp', ['cc'])), expected)


class ModelTestWithSnapshot(unittest.TestCase):
    """snapshots.py --modeltest-work and --buildlog-work: one run of the snapshot tool writes the snapshot, the Qt
    model test of the same parse and the log of the image built anew, each checked against its own baselines into
    its own work dir"""
    def setUp(self):
        self.root = tempfile.mkdtemp()
        self.corpus = os.path.join(self.root, 'corpus')
        os.makedirs(os.path.join(self.corpus, 'images'))
        with open(os.path.join(self.corpus, 'images', 'x'), 'wb') as f:
            f.write(b'image')
        self.tool = os.path.join(self.root, 'tool')
        with open(self.tool, 'w') as f:
            f.write('#!%s\n' % sys.executable + textwrap.dedent('''\
                import sys
                args = sys.argv[1:]
                open(args[args.index('-o') + 1], 'w').write('# snapshot\\n')
                if '--modeltest' in args:
                    open(args[args.index('--modeltest') + 1], 'w').write('# failures=1\\n')
                if '--build-log' in args:
                    open(args[args.index('--build-log') + 1], 'w').write('# log\\n')
                '''))
        os.chmod(self.tool, 0o755)

        self.addCleanup(shutil.rmtree, self.root)

    def snapshots(self, command, *more):
        return harness.run([sys.executable, '-I', harness.SNAPSHOTS_PY, command, '--tool', self.tool,
                            '--corpus', self.corpus, '--backend', 'qt', '--work', os.path.join(self.root, 'w'),
                            '--modeltest-work', os.path.join(self.root, 'm'),
                            '--buildlog-work', os.path.join(self.root, 'b')] + list(more))

    def status(self, wdir):
        with open(os.path.join(self.root, wdir, 'results.json')) as f:
            return [r['status'] for r in json.load(f)]

    def test_record_writes_all_baselines_and_check_compares_each_with_its_own(self):
        self.assertEqual(self.snapshots('record').returncode, 0)
        for backend, text in (('qt', '# snapshot\n'), ('modeltest-qt', '# failures=1\n'),
                              ('buildlog-qt', '# log\n')):
            with gzip.open(os.path.join(self.corpus, 'snapshots', backend, 'x.snap.gz'), 'rt') as f:
                self.assertEqual(f.read(), text)
        self.assertEqual(self.snapshots('check').returncode, 0)
        self.assertEqual([self.status(d) for d in 'wmb'], [['same']] * 3)

        with gzip.open(os.path.join(self.corpus, 'snapshots', 'modeltest-qt', 'x.snap.gz'), 'wt') as f:
            f.write('# failures=0\n')
        r = self.snapshots('check')
        self.assertEqual(r.returncode, 1)
        self.assertEqual([self.status(d) for d in 'wmb'], [['same'], ['changed'], ['same']])
        self.assertIn('modeltest-qt check: 1 images', r.stdout)

    def list_images(self, *names):
        with open(os.path.join(self.corpus, 'corpus.json'), 'w') as f:
            json.dump([dict(name=n, class_='firmware') for n in names], f)

    def test_an_image_of_the_list_that_the_folder_lost_fails(self):
        self.list_images('x', 'gone')
        for command, status in (('record', 'recorded'), ('check', 'same')):
            r = self.snapshots(command)
            self.assertEqual(r.returncode, 1)
            self.assertRegex(r.stdout, r'gone +listed in corpus.json, but not in images/')
            self.assertEqual([self.status(d) for d in 'wmb'], [['failed', status]] * 3)
        self.assertEqual(self.snapshots('check', '--filter', 'x').returncode, 0)

    def test_no_image_at_all_is_no_pass(self):
        self.assertEqual(self.snapshots('record').returncode, 0)
        self.list_images('x')
        for command in ('check', 'record'):
            for options in (('--filter', 'nothing'), ('--class', 'unknown')):
                r = self.snapshots(command, *options)
                self.assertEqual((r.returncode, r.stdout), (1, ''))
                self.assertIn('no image', r.stderr)
        self.list_images()
        self.assertEqual(self.snapshots('check').returncode, 1)
        os.remove(os.path.join(self.corpus, 'corpus.json'))
        os.remove(os.path.join(self.corpus, 'images', 'x'))
        self.assertEqual(self.snapshots('check').returncode, 1)

    def test_record_takes_the_snapshots_of_a_check_and_parses_only_the_other_images(self):
        with open(os.path.join(self.corpus, 'images', 'y'), 'wb') as f:
            f.write(b'image')
        kept = os.path.join(self.root, 'check', 'new')
        os.makedirs(kept)
        with open(os.path.join(kept, 'x.snap'), 'w') as f:
            f.write('# of the check\n')
        r = harness.run([sys.executable, '-I', harness.SNAPSHOTS_PY, 'record', '--tool', self.tool, '--corpus',
                         self.corpus, '--work', os.path.join(self.root, 'w'), '--snapshots', kept])
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        for name, text in (('x', '# of the check\n'), ('y', '# snapshot\n')):
            with gzip.open(os.path.join(self.corpus, 'snapshots', 'nonqt', name + '.snap.gz'), 'rt') as f:
                self.assertEqual(f.read(), text)
        # A second recording from the same check finds its snapshots again
        self.assertTrue(os.path.exists(os.path.join(kept, 'x.snap')))


class ExplainedLogs(unittest.TestCase):
    """rebuild-check and replace-check run the snapshot tool on each image and compare its two outputs"""
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.saved = harness.BUILDS, harness.set_images
        harness.BUILDS = self.dir
        images = []
        for name in ('right', 'wrong', 'broken'):
            images.append(os.path.join(self.dir, name))
            with open(images[-1], 'w') as f:
                f.write(name)
        harness.set_images = lambda set_name: images
        os.makedirs(os.path.join(self.dir, 'san'))
        tool = os.path.join(self.dir, 'san', 'uefitool_snapshot')
        with open(tool, 'w') as f:
            f.write('#!%s\n' % sys.executable + textwrap.dedent('''\
                import sys
                args = sys.argv[1:]
                name = open(args[-1]).read()
                if name == 'broken':
                    sys.exit('no tree')
                line = '[0.1] File header checksum: 5Ah, was 3Ch\\n' if name == 'wrong' else ''
                open(args[args.index('-o') + 1], 'w').write(
                    '# v1\\n## tree\\n[0] Image\\n## result\\nparse=0 (Success)\\n')
                if '--layout-log' in args:
                    at = args.index('--layout-log')
                    steps = ('# remove [0.1] file in the image\\nerror 6 missing 8h\\nwhy\\n'
                             'outcome refused build\\n') * int(args[at + 1])
                    problem = ('# shrink [0.2] file in the image\\nbuilt moved=0 linked=0 notLinked=0 grown=0 '
                               'passed=0 reordered=0 widened=0 versions=0\\n')
                    if name != 'full':
                        steps += problem + ('problem [0.3] gone\\n' if name == 'wrong' else '')
                        steps += 'outcome clean\\n'
                    open(args[at + 2], 'w').write(steps + 'done\\n')
                elif '--replace-log' in args:
                    sections = ['replaced', 'build', 'changed', 'effects', 'items', 'wrong tails', 'back',
                                'parsed', 'own']
                    lines = {'build': line, 'parsed': 'parse=0\\n'}
                    open(args[args.index('--replace-log') + 1], 'w').write('# v1\\n' + ''.join(
                        '## %s\\n%s' % (s, lines.get(s, '')) for s in sections) + '## result\\ndone\\n')
                else:
                    open(args[args.index('--build-log') + 1], 'w').write(
                        '# v1\\n# Image: the same\\n## build\\n' + line + '## result\\nbuild=0 (Success)\\n')
                '''))
        os.chmod(tool, 0o755)

    def tearDown(self):
        harness.BUILDS, harness.set_images = self.saved
        shutil.rmtree(self.dir)

    def run_check(self, names, command=harness.cmd_rebuild_check, every=1, keep_logs=False, sets='crafted',
                  steps=2):
        a = argparse.Namespace(sets=sets, names=names, filter=None, only='san', jobs=2, show=5, as_built=True,
                               work=os.path.join(self.dir, 'work'), steps=steps, every=every,
                               keep_logs=keep_logs)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            try:
                command(a)
            except SystemExit as e:
                return out.getvalue(), e.code
        return out.getvalue(), 0

    def test_an_image_whose_lines_are_explained_passes_and_leaves_no_files(self):
        out, code = self.run_check(['right'])
        self.assertEqual(code, 0)
        self.assertIn('1 images, 0 with lines', out)
        self.assertEqual(os.listdir(os.path.join(self.dir, 'work', 'crafted-san')), [])

    def test_a_line_nothing_explains_and_a_tool_that_fails_are_shown(self):
        out, code = self.run_check([])
        self.assertEqual(code, 1)
        self.assertIn('3 images, 2 with lines', out)
        self.assertIn('wrong: 1\n    [0.1] File header checksum: 5Ah, was 3Ch', out)
        self.assertIn('broken: 1\n    tool exit 1: no tree', out)
        self.assertEqual(sorted(os.listdir(os.path.join(self.dir, 'work', 'crafted-san'))),
                         ['wrong.log', 'wrong.snap'])

    def test_replace_check_reads_the_log_of_replaced_items(self):
        out, code = self.run_check([], harness.cmd_replace_check)
        self.assertEqual(code, 1)
        self.assertIn('3 images, 2 with lines', out)
        self.assertIn('wrong: 1\n    [0.1] File header checksum: 5Ah, was 3Ch', out)

    def test_layout_check_tries_the_steps_and_counts_those_without_room(self):
        out, code = self.run_check([], harness.cmd_layout_check)
        self.assertEqual(code, 1)
        self.assertIn('3 images, 2 with lines', out)
        self.assertIn('wrong: 1\n    shrink [0.2] file in the image: problem [0.3] gone', out)
        self.assertIn('  right: lacks room 2\n', out)

    def test_each_check_can_take_a_part_of_the_images(self):
        for command in (harness.cmd_rebuild_check, harness.cmd_replace_check, harness.cmd_layout_check):
            out, code = self.run_check([], command, every=3, sets='corpus')
            self.assertEqual(code, 0)
            self.assertIn('1 images, 0 with lines', out)
            self.assertIn('findings in 0 of 1 images, --every 3 left out 2 of the corpus', out)

    def test_a_part_of_the_images_never_leaves_out_crafted_ones(self):
        out, code = self.run_check([], every=3)
        self.assertEqual(code, 1)
        self.assertIn('findings in 2 of 3 images', out.splitlines()[-1])
        self.assertNotIn('left out', out)

    def test_the_last_line_counts_the_images_with_findings(self):
        out, _ = self.run_check([])
        self.assertEqual(out.splitlines()[-1], 'findings in 2 of 3 images')
        out, _ = self.run_check(['right'], harness.cmd_layout_check)
        self.assertEqual(out.splitlines()[-1], 'findings in 0 of 1 images, with 2 of 24 changes in each: '
                                               '1 of 3 builds made')

    def test_a_layout_check_without_a_build_is_no_pass(self):
        with open(os.path.join(self.dir, 'full'), 'w') as f:
            f.write('full')
        with mock.patch.object(harness, 'set_images', lambda name: [os.path.join(self.dir, 'full')]):
            for steps, tried in ((0, 0), (2, 2)):
                out, code = self.run_check(['full'], harness.cmd_layout_check, steps=steps)
                self.assertEqual(out.splitlines()[-1], 'findings in 0 of 1 images, with %d of 24 changes in each: '
                                                       '0 of %d builds made' % (steps, tried))
                self.assertIn('nothing was checked', str(code))

    def test_a_finding_is_told_before_the_other_images_are_done(self):
        out, _ = self.run_check([])
        lines = out.splitlines()
        summary = next(n for n, line in enumerate(lines) if 'images,' in line)
        self.assertLess(lines.index('finding in wrong'), summary)

    def test_the_logs_of_images_without_findings_can_stay(self):
        self.run_check(['right'], harness.cmd_layout_check, keep_logs=True)
        self.assertEqual(os.listdir(os.path.join(self.dir, 'work', 'crafted-san')), ['right.log'])


class LayoutCompare(unittest.TestCase):
    """layout-compare reads the logs that two runs of the layout check kept"""
    def compare(self, old, new):
        with tempfile.TemporaryDirectory() as work:
            for folder, logs in (('old', old), ('new', new)):
                os.makedirs(os.path.join(work, folder, 'corpus-plain'))
                for name, lines in logs.items():
                    with open(os.path.join(work, folder, 'corpus-plain', name), 'w') as f:
                        f.write('# shrink [0.1] file in the image\n%s\ndone\n' % lines)
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                harness.cmd_layout_compare(argparse.Namespace(old=os.path.join(work, 'old'), show=1,
                                                              new=os.path.join(work, 'new')))
            return out.getvalue()

    def test_what_became_of_each_change_is_counted_and_the_first_are_shown(self):
        less, more = 'error 6 missing 8h', 'error 6 missing 100h'
        out = self.compare({'a.log': less, 'b.log': less, 'c.log': less, 'd.log': less},
                           {'a.log': less, 'b.log': more, 'c.log': more, 'e.log': more, 'b.snap': less})
        self.assertEqual(out, '3 images in both folders, 2 only in one\n'
                              '      2 fails for another reason\n'
                              '        corpus-plain/b: shrink [0.1] file in the image: error 6 missing 100h\n'
                              '      1 the same\n')

    def test_folders_without_a_common_log_are_an_error(self):
        with self.assertRaisesRegex(SystemExit, 'keep-logs'):
            self.compare({'a.log': ''}, {'b.log': ''})


class BuildProblems(unittest.TestCase):
    def test_each_warning_counts_once_and_errors_stay_apart(self):
        output = '\n'.join([
            '[1/2] Building CXX object CMakeFiles/uefitool_common.dir/common/ffs.cpp.o',
            'common/ffs.h:10:5: warning: unused variable [-Wunused-variable]',
            'common/ffs.h:10:5: warning: unused variable [-Wunused-variable]',
            'ld: warning: ignoring duplicate libraries',
            'common/ffs.cpp:3:1: error: expected expression',
            '[2/2] Building C object CMakeFiles/zstd.dir/common/third-party/zstd/error_private.c.o',
            'CMake Error at CMakeLists.txt:3 (add_library):',
            'clang++: error: linker command failed with exit code 1',
        ])
        errors, warnings = harness.build_problems(output)
        # A file with such a name is no error
        self.assertEqual(errors, ['CMake Error at CMakeLists.txt:3 (add_library):',
                                  'clang++: error: linker command failed with exit code 1',
                                  'common/ffs.cpp:3:1: error: expected expression'])
        self.assertEqual(warnings, ['common/ffs.h:10:5: warning: unused variable [-Wunused-variable]',
                                    'ld: warning: ignoring duplicate libraries'])


class Suites(unittest.TestCase):
    def test_ctest_builds_what_it_runs_unless_told_not_to(self):
        calls = []
        saved = harness.cmd_build, harness.run, harness.missing_baselines
        harness.cmd_build = lambda a: calls.append(('build', a.only))
        done = argparse.Namespace(returncode=0, stdout='', stderr='')
        harness.run = lambda cmd, **kw: calls.append(('run', cmd[3])) or done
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

    def test_ctest_fails_when_a_suite_does_and_still_runs_the_others(self):
        kinds = []

        def fake_run(cmd, **kw):
            kind = os.path.basename(cmd[2])
            kinds.append(kind)
            return argparse.Namespace(returncode=8 if kind == 'plain' else 0, stdout='x***Failed', stderr='')
        saved = harness.run, harness.missing_baselines
        harness.run, harness.missing_baselines = fake_run, lambda: []
        try:
            with self.assertRaises(SystemExit) as raised:
                run_quietly(harness.cmd_ctest, argparse.Namespace(only='plain,qt', no_build=True, full=True))
            self.assertEqual(raised.exception.code, 1)
            self.assertEqual(kinds, ['plain', 'qt'])
        finally:
            harness.run, harness.missing_baselines = saved


class Narrowed(unittest.TestCase):
    def setUp(self):
        saved = harness.set_images
        self.addCleanup(lambda: setattr(harness, 'set_images', saved))
        images = {'corpus': ['/c/a.bin', '/c/b.bin'], 'crafted': ['/d/b2.bin']}
        harness.set_images = images.__getitem__

    def test_names_and_patterns_choose_images_of_each_set(self):
        self.assertEqual(harness.chosen_names('corpus,crafted', ['a.bin'], None), {'corpus': ['a.bin']})
        self.assertEqual(harness.chosen_names('corpus,crafted', None, '^b'), {'corpus': ['b.bin'],
                                                                             'crafted': ['b2.bin']})

    def test_images_are_chosen_by_what_their_baselines_hold(self):
        folder = os.path.join(CORPUS, 'snapshots', 'qt')
        os.makedirs(folder)
        self.addCleanup(shutil.rmtree, os.path.join(CORPUS, 'snapshots'))
        for name, text in (('a.bin', OLD), ('b.bin', OLD.replace('skipped', 'left out')), ('gone.bin', OLD)):
            with gzip.open(os.path.join(folder, name + '.snap.gz'), 'wt') as f:
                f.write(text)
        self.assertEqual(harness.chosen_names('corpus', None, None, 'skipped'), {'corpus': ['a.bin']})
        # With names or a pattern as well, an image has to meet both
        self.assertEqual(harness.chosen_names('corpus', None, 'bin', 'left out'), {'corpus': ['b.bin']})
        with self.assertRaises(SystemExit):
            harness.chosen_names('corpus', None, '^a', 'left out')

    def test_a_line_only_the_brute_force_search_shows_chooses_an_image_too(self):
        self.addCleanup(shutil.rmtree, os.path.join(CORPUS, 'snapshots'))
        for backend, found in (('qt', ''), ('bruteforce-nonqt', '[0.0.2] File / PEI module | found\n')):
            folder = os.path.join(CORPUS, 'snapshots', backend)
            os.makedirs(folder)
            for name, text in (('a.bin', OLD), ('b.bin', OLD + found)):
                with gzip.open(os.path.join(folder, name + '.snap.gz'), 'wt') as f:
                    f.write(text)
        with self.assertRaises(SystemExit):
            harness.chosen_names('corpus', None, None, 'PEI module', ['qt'])
        self.assertEqual(harness.chosen_names('corpus', None, None, 'PEI module', ['qt', 'bruteforce-nonqt']),
                         {'corpus': ['b.bin']})

    def test_files_that_start_with_a_dot_are_no_baselines(self):
        folder = os.path.join(CORPUS, 'snapshots', 'qt')
        os.makedirs(folder)
        self.addCleanup(shutil.rmtree, os.path.join(CORPUS, 'snapshots'))
        for name in ('a.bin.snap.gz', '.a.bin.snap.gz', '.cc-writes'):
            with open(os.path.join(folder, name), 'w'):
                pass
        self.assertEqual([os.path.basename(p) for p in harness.baseline_files('corpus')], ['a.bin.snap.gz'])

    def test_reach_counts_the_images_holding_each_pattern_per_set(self):
        folder = os.path.join(CORPUS, 'snapshots', 'qt')
        os.makedirs(folder)
        self.addCleanup(shutil.rmtree, os.path.join(CORPUS, 'snapshots'))
        for name, text in (('a.bin', OLD), ('b.bin', OLD.replace('skipped', 'left out'))):
            with gzip.open(os.path.join(folder, name + '.snap.gz'), 'wt') as f:
                f.write(text)
        args = argparse.Namespace(patterns=['skipped$', 'Destination: 1Xh', 'nowhere'], sets='corpus', show=5,
                                  jobs=1, backend='qt')
        out = run_quietly(harness.cmd_reach, args)
        self.assertRegex(out, r'corpus +1 of +2 images  skipped\$\n +a\.bin\n')
        self.assertIn('2 of     2 images  Destination: 1Xh', out)
        self.assertIn('0 of     2 images  nowhere', out)

    def test_an_unknown_name_and_a_pattern_without_a_match_stop(self):
        for names, regex in ((['a.bin', 'gone.bin'], None), (None, '^x')):
            with self.assertRaises(SystemExit):
                harness.chosen_names('corpus,crafted', names, regex)


class RewrapCommand(unittest.TestCase):
    def test_only_pages_with_a_long_line_are_written(self):
        with tempfile.TemporaryDirectory() as d:
            texts = {'long.md': 'word ' * 30 + '\n', 'short.md': 'word\n'}
            for name, text in texts.items():
                with open(os.path.join(d, name), 'w') as f:
                    f.write(text)
            with contextlib.redirect_stdout(io.StringIO()) as out:
                harness.cmd_rewrap(types.SimpleNamespace(files=[os.path.join(d, name) for name in texts]))
            self.assertEqual(out.getvalue(), 'wrapped long.md\n')
            self.assertLessEqual(max(map(len, harness.read_text(os.path.join(d, 'long.md')).split('\n'))), 115)
            self.assertEqual(harness.read_text(os.path.join(d, 'short.md')), 'word\n')

    def test_a_long_line_that_was_there_before_stays(self):
        with tempfile.TemporaryDirectory() as d:
            env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL='t@example.invalid',
                       GIT_COMMITTER_NAME='t', GIT_COMMITTER_EMAIL='t@example.invalid')
            git = lambda *args: harness.run(['git', '-C', d] + list(args), env=env)
            git('init', '-q')
            path = os.path.join(d, 'page.md')
            old = 'old ' * 30 + '\n'
            with open(path, 'w') as f:
                f.write(old)
            git('add', '.')
            git('commit', '-q', '-m', 'page')
            with open(path, 'w') as f:
                f.write(old + '\n' + 'new ' * 30 + '\n')
            with contextlib.redirect_stdout(io.StringIO()), mock.patch.object(harness, 'REPO', d):
                harness.cmd_rewrap(types.SimpleNamespace(files=[path]))
            text = harness.read_text(path)
            self.assertTrue(text.startswith(old + '\nnew '), text)
            self.assertLessEqual(max(map(len, text[len(old):].split('\n'))), 115)

    def test_a_file_that_is_no_page_is_refused(self):
        with self.assertRaisesRegex(SystemExit, 'a.py'):
            harness.cmd_rewrap(types.SimpleNamespace(files=['a.py']))


class SelfTest(unittest.TestCase):
    TEXT = ('import unittest\n\n\nclass Helper:\n    pass\n\n\nclass One(unittest.TestCase):\n'
            '    def test_a(self):\n        self.assertEqual(%s, 1)\n\n    def test_b(self):\n        pass\n\n\n'
            'class Two(One):\n    pass\n\n\nif __name__ == \'__main__\':\n    unittest.main()\n')

    def skill(self, text):
        folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, folder)
        with open(os.path.join(folder, 'test_x.py'), 'w') as f:
            f.write(text)
        return folder

    def test_every_class_with_tests_runs_and_the_tests_are_added_up(self):
        # Two has the tests of One
        self.assertEqual(harness.run_tests(self.skill(self.TEXT % '1'), 2), (4, [], {}))

    def test_skipped_tests_are_counted_with_what_they_lack(self):
        # On a computer without a compiler, the tests that need one looked like those that ran
        text = (self.TEXT % '1').replace('class Two', "@unittest.skipUnless(None, 'no such program')\nclass Two")
        text = text.replace('        pass\n', '        self.skipTest("it isn\'t there")\n')
        self.assertEqual(harness.run_tests(self.skill(text), 2),
                         (4, [], {'no such program': 2, "it isn't there": 1}))
        with tempfile.TemporaryDirectory() as repo:
            shutil.copytree(self.skill(text), os.path.join(repo, '.claude', 'skills', 'one', 'tests'))
            with contextlib.redirect_stdout(io.StringIO()) as out, self.assertRaises(SystemExit) as end, \
                    mock.patch.object(harness, 'REPO', repo):
                harness.cmd_selftest(argparse.Namespace(jobs=2))
        self.assertEqual(end.exception.code, 0)
        self.assertRegex(out.getvalue(), r"^one +Ran 4 tests OK, 3 skipped: it isn't there, no such program\n$")

    def test_a_failure_is_shown_with_its_class(self):
        count, failed, _ = harness.run_tests(self.skill(self.TEXT % '2'), 2)
        self.assertEqual(count, 4)
        self.assertEqual([name for name, _ in failed], ['test_x.py One', 'test_x.py Two'])
        self.assertIn('2 != 1', failed[0][1])
        self.assertNotIn('test_b', failed[0][1])

    def test_a_file_whose_tests_would_not_run_is_a_failure(self):
        for text in (self.TEXT.split('if __name__')[0] % '1', 'import unittest\n', self.TEXT % '1' + ')'):
            count, failed, _ = harness.run_tests(self.skill(text), 2)
            self.assertEqual((count, [name for name, _ in failed]), (0, ['test_x.py']))


class GuiProbe(unittest.TestCase):
    COMPILE = ('/usr/bin/c++ -DQT_CORE_LIB -I/r/UEFITool -o UEFITool/CMakeFiles/UEFITool.dir/uefitool_main.cpp.o '
               '-c /r/UEFITool/uefitool_main.cpp')
    LINK = (': && /usr/bin/c++ -O2 UEFITool/CMakeFiles/UEFITool.dir/uefitool_main.cpp.o '
            'UEFITool/CMakeFiles/UEFITool.dir/uefitool.cpp.o -o UEFITool/UEFITool common/libuefitool_c.a && :')

    def test_the_probe_takes_the_place_of_the_main_source_and_nothing_else_changes(self):
        built, linked = harness.probe_commands(self.COMPILE, self.LINK, '/s/gui_probe.cpp', '/b/probe')
        self.assertEqual(built, ['/usr/bin/c++', '-DQT_CORE_LIB', '-I/r/UEFITool', '-o', '/b/probe.o', '-c',
                                 '/s/gui_probe.cpp'])
        self.assertEqual(linked, ['/usr/bin/c++', '-O2', '/b/probe.o',
                                  'UEFITool/CMakeFiles/UEFITool.dir/uefitool.cpp.o', '-o', '/b/probe',
                                  'common/libuefitool_c.a'])

    def test_only_the_look_of_the_system_uses_its_platform(self):
        command, env = harness.probe_run('/b/probe', '/out', ['a.bin'], ['--menus'], native=False, style=None)
        self.assertEqual(command, ['/b/probe', '/out', '--menus', os.path.abspath('a.bin')])
        self.assertEqual(env['QT_QPA_PLATFORM'], 'offscreen')
        command, env = harness.probe_run('/b/probe', '/out', ['a.bin'], [], native=True, style='windows')
        self.assertEqual(env['QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM'], '1')  # Leaves the focus alone
        self.assertEqual(command, ['/b/probe', '-style', 'windows', '/out', os.path.abspath('a.bin')])
        self.assertNotIn('QT_QPA_PLATFORM', env)

    def test_a_screen_of_another_size_is_told_to_the_platform(self):
        with tempfile.TemporaryDirectory() as out:
            _, env = harness.probe_run('/b/probe', out, ['a.bin'], [], native=False, style=None, screen='1366x768')
            platform, _, path = env['QT_QPA_PLATFORM'].partition(':configfile=')
            self.assertEqual(platform, 'offscreen')
            with open(path) as f:
                screen, = json.load(f)['screens']
            self.assertEqual((screen['width'], screen['height']), (1366, 768))
            for size, native in (('1366', False), ('0x768', False), ('1366x768', True)):
                with self.assertRaises(SystemExit):
                    harness.probe_run('/b/probe', out, ['a.bin'], [], native=native, style=None, screen=size)

    def test_a_build_without_the_main_source_is_refused(self):
        with self.assertRaises(SystemExit):
            harness.probe_commands(self.COMPILE, ': && cc a.o -o b && :', '/s/gui_probe.cpp', '/b/probe')

    def test_a_probe_that_ended_early_or_found_something_fails(self):
        good = ('PROBE image 1 a.bin: [*Parser]\n'
                'PROBE   table t: 3 rows, too narrow: none, empty: none\nPROBE done\n')
        self.assertEqual(harness.probe_faults(good, 0), [])
        early = good.replace('PROBE done\n', '')
        self.assertEqual(harness.probe_faults(early, 0), ['it ended before it was done'])
        self.assertEqual(harness.probe_faults(good, -11), ['it ended with exit code -11'])
        looks = 'PROBE look: style macos, platform cocoa\n' + good
        self.assertEqual(harness.probe_faults(looks, 0, 'macOS'), [])
        self.assertEqual(harness.probe_faults(looks, 0, 'windows'),
                         ['it was drawn in the style macos, as there is no windows here'])
        bad = good.replace('narrow: none', 'narrow: Name')
        bad = bad.replace('PROBE done', 'PROBE shortcut Ctrl+C is shared: a, b\nPROBE done')
        self.assertEqual(harness.probe_faults(bad, 0), ['table t: 3 rows, too narrow: Name, empty: none',
                                                        'shortcut Ctrl+C is shared: a, b'])


class BuildStamps(unittest.TestCase):
    def test_a_build_is_stamped_only_when_it_passed_and_its_sources_stayed(self):
        folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, folder)
        saved = harness.buildstate.source_hash
        self.addCleanup(lambda: setattr(harness.buildstate, 'source_hash', saved))
        harness.buildstate.source_hash = lambda repo: 'now'
        run_quietly(harness.stamp_build, folder, 'now', False)
        self.assertIsNotNone(harness.buildstate.problem(folder, 'now'))
        self.assertIn('changed during this build', run_quietly(harness.stamp_build, folder, 'before', True))
        self.assertIsNotNone(harness.buildstate.problem(folder, 'now'))
        run_quietly(harness.stamp_build, folder, 'now', True)
        self.assertIsNone(harness.buildstate.problem(folder, 'now'))

    def test_the_tool_that_was_checked_may_record_after_the_sources_moved_on(self):
        work = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, work)
        tool = harness.tool_path('nonqt')
        os.makedirs(os.path.dirname(tool), exist_ok=True)
        with open(tool, 'w') as f:
            f.write('checked')
        harness.write_stamp(work, 'nonqt', time.time())
        self.assertTrue(harness.same_tool(work, ['nonqt']))
        with open(tool, 'w') as f:
            f.write('built again since')
        self.assertFalse(harness.same_tool(work, ['nonqt']))


class RecordFromCheck(unittest.TestCase):
    def test_every_changed_set_and_backend_of_a_check_is_recorded_from_its_own_folder(self):
        work = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, work)
        changed = {'corpus-qt': ['a'], 'corpus-bruteforce-nonqt': ['a', 'b'], 'crafted-qt': [], 'corpus-at': ['c']}
        for folder, names in changed.items():
            os.makedirs(os.path.join(work, folder))
            with open(os.path.join(work, folder, 'results.json'), 'w') as f:
                json.dump([dict(name=n, status='changed') for n in names] + [dict(name='z', status='same')], f)
        # A folder that isn't of a set and backend, such as that of snapshot-at, isn't a check's
        self.assertEqual(harness.changed_by_check(work), [
            ('corpus', 'bruteforce-nonqt', os.path.join(work, 'corpus-bruteforce-nonqt')),
            ('corpus', 'qt', os.path.join(work, 'corpus-qt'))])


    def record(self, **options):
        a = argparse.Namespace(**dict(dict(from_check=None, from_work=None, backends=None, set='corpus', names=[],
                                           all=False, as_built=True, work='none'), **options))
        with self.assertRaises(SystemExit) as stopped:
            harness.cmd_record(a)
        return str(stopped.exception)

    def test_a_folder_that_is_no_check_says_so(self):
        # An image's name behind --from-check is taken for the folder
        self.assertEqual(self.record(from_check='crafted-a.bin'), 'no check in crafted-a.bin')

    def test_the_folder_of_a_whole_check_names_those_to_choose_from(self):
        work = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, work)
        for folder in ('corpus-qt', 'crafted-qt', 'notes'):
            os.makedirs(os.path.join(work, folder))
        self.assertEqual(self.record(from_work=work, backends='qt'),
                         '%s is a whole check: take --from-check %s, or one of corpus-qt, crafted-qt in it'
                         % (work, work))


class Programs(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        saved = harness.BUILDS
        self.addCleanup(lambda: setattr(harness, 'BUILDS', saved))
        harness.BUILDS = os.path.join(self.dir, 'builds')
        for name in ('plain/uefitool_snapshot', 'plain/uefitool_unit_tests', 'plain/libuefitool.a',
                     'root/UEFIBuild/UEFIBuild', 'root/UEFIBuild/Makefile',
                     'root/UEFITool/UEFITool.app/Contents/MacOS/UEFITool',
                     'root/UEFITool/UEFITool.app/Contents/Info.plist', 'root/UEFITool/main.o'):
            path = os.path.join(harness.BUILDS, name)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'w') as f:
                f.write(name)
            os.chmod(path, 0o644 if name.endswith(('.a', 'Makefile', '.o', '.plist')) else 0o755)
        for kind in ('plain', 'root'):
            harness.buildstate.write(os.path.join(harness.BUILDS, kind), 'sources', 'c0ffee')

    def copy(self, only='plain,root'):
        with contextlib.redirect_stdout(io.StringIO()):
            harness.cmd_copy_programs(argparse.Namespace(dir=os.path.join(self.dir, 'copy'), only=only))

    def test_the_copy_is_a_folder_of_builds_that_says_what_it_was_made_from(self):
        self.copy()
        found = [os.path.relpath(os.path.join(root, name), os.path.join(self.dir, 'copy'))
                 for root, _, names in os.walk(os.path.join(self.dir, 'copy')) for name in names]
        self.assertEqual(sorted(found), [
            'plain/uefitool-sources.json', 'plain/uefitool_snapshot', 'plain/uefitool_unit_tests',
            'root/UEFIBuild/UEFIBuild', 'root/UEFITool/UEFITool.app/Contents/Info.plist',
            'root/UEFITool/UEFITool.app/Contents/MacOS/UEFITool', 'root/uefitool-sources.json'])
        self.assertTrue(os.access(os.path.join(self.dir, 'copy', 'plain', 'uefitool_snapshot'), os.X_OK))
        self.assertIsNone(harness.buildstate.problem(os.path.join(self.dir, 'copy', 'plain'), 'sources'))

    def test_the_window_starts_from_a_copy(self):
        self.copy('root')
        with mock.patch.object(harness, 'BUILDS', os.path.join(self.dir, 'copy')):
            self.assertTrue(os.access(harness.gui_binary(), os.X_OK), harness.gui_binary())

    def test_a_window_without_a_bundle_is_copied_too(self):
        shutil.rmtree(os.path.join(harness.BUILDS, 'root', 'UEFITool'))
        path = os.path.join(harness.BUILDS, 'root', 'UEFITool', 'UEFITool')
        os.makedirs(os.path.dirname(path))
        with open(path, 'w') as f:
            f.write('window')
        os.chmod(path, 0o755)
        self.copy('root')
        self.assertTrue(os.access(os.path.join(self.dir, 'copy', 'root', 'UEFITool', 'UEFITool'), os.X_OK))

    def test_a_folder_that_is_there_or_a_build_that_is_not_stops_it(self):
        self.copy('plain')
        for only in ('root', 'qt'):
            with self.assertRaises(SystemExit):
                self.copy(only)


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

    def runs_along(self):
        """The backends that the run of another one takes along have results, too"""
        patch = mock.patch.object(harness, 'along_result', lambda s, b, work: (s, b, 'check: same', [], []))
        patch.start()
        self.addCleanup(patch.stop)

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

    def test_a_quick_check_proves_no_corpus_test(self):
        # It covered only the quick set, which says nothing about the rest
        for name in ('a', 'b'):
            self.baseline(name, OLD)
        self.work({'a': 'same'}, {})
        harness.write_stamp(self.wdir, 'nonqt', time.time() - 50)
        self.assertIsNone(harness.covered_by_check(self.wdir, self.gold, ['a', 'b'], self.tool))

    def test_a_quick_check_takes_the_quick_set_of_the_corpus_only(self):
        ran = {}

        def check_one(set_name, backend, work, jobs, names=None):
            ran[(set_name, backend)] = names
            return set_name, backend, 'check: same', [], []

        saved = harness.check_one, harness.set_images, harness.distill.changed_lines
        self.runs_along()
        harness.check_one = check_one
        harness.set_images = lambda set_name: ['/c/a', '/c/b', '/c/new'] if set_name == 'corpus' else ['/x/y']
        harness.distill.changed_lines = lambda repo, commit: 0
        harness.distill.save(CORPUS, {'commit': 'abc1234', 'images': ['a'], 'known': ['a', 'b']})
        try:
            a = argparse.Namespace(sets='corpus,crafted', backends='qt', work=self.dir, jobs=1, parallel=1,
                                   show=5, full=False, quick=True, names=None,
                                   filter=None, strict=False, holds=None, as_built=True)
            out = run_quietly(harness.cmd_check, a)
        finally:
            harness.check_one, harness.set_images, harness.distill.changed_lines = saved
            os.remove(os.path.join(CORPUS, harness.distill.QUICK_SET))
        # The image added after the distill is checked too; crafted is checked whole
        self.assertEqual(ran[('corpus', 'qt')], ['a', 'new'])
        self.assertIsNone(ran[('crafted', 'qt')])
        self.assertIn('quick set: 2 of 3 corpus images, made at abc1234', out)

    def test_a_check_fails_on_labels_of_the_brute_force_run_not_written_as_words(self):
        for backend in ('bruteforce-nonqt', 'qt'):
            for sub in ('diffs', 'new'):
                os.makedirs(os.path.join(self.dir, 'crafted-' + backend, sub))
            with open(os.path.join(self.dir, 'crafted-' + backend, 'diffs', 'a.diff'), 'w') as f:
                f.write('+  | NumBlocks: 4\n+  | Full size: 10h (16)\n')
            with open(os.path.join(self.dir, 'crafted-' + backend, 'new', 'b.snap'), 'w') as f:
                f.write('## tree\n[0] Image\n  | NumBlocks: 4\n  | Region id: 4\n')
        saved = harness.check_one
        self.runs_along()
        harness.check_one = lambda s, b, work, jobs, names=None: (s, b, 'check: done', ['a'], ['b'])
        try:
            a = argparse.Namespace(sets='crafted', backends='qt', work=self.dir, jobs=1, parallel=1, show=5,
                                   quick=False, names=None,
                                   filter=None, strict=False, holds=None, as_built=True)
            self.assertNotIn('label', run_quietly(harness.cmd_check, a))
            a.backends = 'bruteforce-nonqt'
            out = io.StringIO()
            with contextlib.redirect_stdout(out), self.assertRaises(SystemExit) as stop:
                harness.cmd_check(a)
        finally:
            harness.check_one = saved
        self.assertEqual(stop.exception.code, 1)
        self.assertIn('label "NumBlocks" of crafted/a', out.getvalue())
        self.assertIn('label "Region id" of crafted/b', out.getvalue())
        self.assertEqual(out.getvalue().count('label "'), 2)  # one line per label, however many images show it

    def test_distill_names_the_commit_it_began_with(self):
        saved = harness.distill_features, harness.set_images, harness.check_seconds, harness.run
        heads = ['before\n']
        harness.set_images = lambda set_name: ['/corpus/a']
        harness.check_seconds = lambda names: None
        harness.run = lambda command, **options: subprocess.CompletedProcess(command, 0, heads[-1], '')

        def profile(names, paths, a, table):
            heads.append('after\n')
            return {n: table.mask(['line 1']) for n in names}, {n: 1.0 for n in names}
        harness.distill_features = profile
        try:
            run_quietly(harness.cmd_distill, argparse.Namespace(as_built=True, add=None, jobs=1, work=None))
            self.assertEqual(harness.distill.load(CORPUS)['commit'], 'before')
        finally:
            harness.distill_features, harness.set_images, harness.check_seconds, harness.run = saved
            if os.path.exists(os.path.join(CORPUS, harness.distill.QUICK_SET)):
                os.remove(os.path.join(CORPUS, harness.distill.QUICK_SET))

    def test_distill_add_puts_an_image_in_the_quick_set_only_for_what_the_set_lacks(self):
        saved = harness.distill_features, harness.set_images
        harness.set_images = lambda set_name: ['/c/a', '/c/b', '/c/n1', '/c/n2']
        harness.distill_features = lambda names, paths, a, table: ({n: table.mask(
            {'a': {'f1', 'f2'}, 'n1': {'f1'}, 'n2': {'f3'}}[n]) for n in names}, {})
        harness.distill.save(CORPUS, {'commit': 'abc1234', 'images': ['a'], 'known': ['a', 'b']})
        try:
            a = argparse.Namespace(add=['n1', 'n2'], work=self.dir, jobs=1, as_built=True)
            out = run_quietly(harness.cmd_distill, a)
            quick = harness.distill.load(CORPUS)
        finally:
            harness.distill_features, harness.set_images = saved
            os.remove(os.path.join(CORPUS, harness.distill.QUICK_SET))
        self.assertEqual(quick['images'], ['a', 'n2'])
        self.assertEqual(quick['known'], ['a', 'b', 'n1', 'n2'])
        self.assertIn('full corpus only: n1', out)
        self.assertIn('quick set: n2', out)

    def test_distill_stops_when_no_profile_can_be_read(self):
        # An llvm-profdata of another version refuses them all, and every image looked like one that brings nothing
        folder = os.path.join(CORPUS, 'snapshots')
        self.addCleanup(shutil.rmtree, folder, ignore_errors=True)
        for backend in ('qt', 'bruteforce-nonqt'):
            os.makedirs(os.path.join(folder, backend))
            for name in ('one', 'two'):
                with gzip.open(os.path.join(folder, backend, name + '.snap.gz'), 'wt') as f:
                    f.write(OLD)
        binary = os.path.join(harness.BUILDS, 'cov', 'uefitool_snapshot')
        os.makedirs(os.path.dirname(binary), exist_ok=True)
        open(binary, 'w').close()
        self.addCleanup(shutil.rmtree, os.path.dirname(binary))
        read = {'one': {'line 1'}, 'two': None}
        a, table = argparse.Namespace(work=self.dir, jobs=1), harness.distill.Features()
        paths = {name: name for name in read}
        with mock.patch.object(harness.distill, 'profile',
                               lambda binary, images, *rest: {image: (image, 1.0) for image in images}), \
                mock.patch.object(harness.distill, 'profile_branches',
                                  lambda profdata, cov, binary, raw, *rest: read[raw]), \
                mock.patch.object(harness.coverage, 'llvm_tool', lambda folder, name: name), \
                mock.patch.object(harness, 'distill_sources', lambda repo: []):
            out = run_quietly(harness.distill_features, ['one', 'two'], paths, a, table)
            self.assertIn('bf:          1 images without a profile that can be read: two', out)
            read['one'] = None
            with self.assertRaisesRegex(SystemExit, 'build --only cov --clean'):
                run_quietly(harness.distill_features, ['one', 'two'], paths, a, table)

    def test_a_run_takes_the_other_outputs_of_the_same_parse_along(self):
        commands = []

        def fake_run(cmd, **kw):
            commands.append(cmd)
            for option in ('--modeltest-work', '--buildlog-work'):
                if option in cmd:
                    folder = cmd[cmd.index(option) + 1]
                    os.makedirs(folder, exist_ok=True)
                    with open(os.path.join(folder, 'results.json'), 'w') as f:
                        json.dump([dict(name='a', status='same'), dict(name='b', status='changed')], f)
            return argparse.Namespace(stdout='check: 2 images in 1.0s: same 2', stderr='')

        saved = harness.run
        harness.run = fake_run
        try:
            a = argparse.Namespace(sets='corpus,crafted', backends=None, work=self.dir, jobs=1, parallel=2, show=5,
                                   quick=False, names=None,
                                   filter=None, strict=False, holds=None, as_built=True)
            out = run_quietly(harness.cmd_check, a)
        finally:
            harness.run = saved
        backends = [(c[c.index('--corpus') + 1] == CORPUS, c[c.index('--backend') + 1]) for c in commands]
        self.assertEqual(sorted(b for corpus, b in backends if corpus), ['bruteforce-nonqt', 'qt'])
        self.assertIn((False, 'modeltest-qt'), backends)  # the crafted set keeps its own model test run
        self.assertEqual([b for _, b in backends if b.startswith('buildlog')], [])
        logs = [c[c.index('--buildlog-work') + 1] for c in commands if '--buildlog-work' in c]
        self.assertEqual(sorted(logs), [os.path.join(self.dir, folder) for folder in (
            'corpus-buildlog-qt', 'crafted-buildlog-nonqt', 'crafted-buildlog-qt')])
        self.assertRegex(out, r'crafted +buildlog-nonqt +check: 2 images with the nonqt run: changed 1, same 1')
        merged = [c for c in commands if '--modeltest-work' in c]
        self.assertEqual(len(merged), 1)
        self.assertEqual(merged[0][merged[0].index('--modeltest-work') + 1],
                         os.path.join(self.dir, 'corpus-modeltest-qt'))
        self.assertRegex(out, r'corpus +modeltest-qt +check: 2 images with the qt run: changed 1, same 1')
        self.assertIn('changed: b', out)
        with open(os.path.join(self.dir, 'corpus-modeltest-qt', 'stamp.json')) as f:
            self.assertEqual(json.load(f)['tool'], harness.fingerprint(harness.tool_path('qt')))

    def test_ctest_leaves_out_proved_corpus_tests_and_the_sanitizer_corpus(self):
        cmds = []
        saved = harness.run, harness.missing_baselines, harness.covered_by_check, harness.set_images
        done = argparse.Namespace(returncode=0, stdout='', stderr='')
        harness.run = lambda cmd, **kw: cmds.append(cmd) or done
        harness.missing_baselines = lambda: []
        harness.covered_by_check = lambda wdir, gold, names, tool: 'proved' if wdir.endswith('-nonqt') else None
        harness.set_images = lambda s: []
        os.makedirs(os.path.join(CORPUS, 'images'), exist_ok=True)
        try:
            out = run_quietly(harness.cmd_ctest, argparse.Namespace(only='plain,qt,san', no_build=True,
                                                                    full=False, work=self.dir))
            plain, qt, san = cmds
            self.assertEqual(plain[-2:], ['-E', '^(bruteforce_nonqt)$'])
            self.assertNotIn('-E', qt)
            self.assertEqual(san[-1], '^(bruteforce_nonqt)$')
            self.assertIn('left out bruteforce_nonqt: proved', out)
            # The Qt snapshot test checks the model test too, so both work dirs must prove it, and the model
            # test's was written by the snapshot tool
            asked = []
            harness.covered_by_check = lambda wdir, gold, names, tool: asked.append((wdir, tool)) or 'proved'
            del cmds[:]
            run_quietly(harness.cmd_ctest, argparse.Namespace(only='qt', no_build=True, full=False, work=self.dir))
            self.assertEqual(cmds[0][-1], '^(snapshot_qt)$')
            self.assertIn((os.path.join(self.dir, 'corpus-modeltest-qt'), harness.tool_path('qt')), asked)
            harness.covered_by_check = lambda wdir, gold, names, tool: None if 'modeltest' in wdir else 'proved'
            del cmds[:]
            run_quietly(harness.cmd_ctest, argparse.Namespace(only='qt', no_build=True, full=False, work=self.dir))
            self.assertNotIn('-E', cmds[0])
            del cmds[:]
            run_quietly(harness.cmd_ctest, argparse.Namespace(only='plain,san', no_build=True, full=True,
                                                              work=self.dir))
            self.assertTrue(all('-E' not in c for c in cmds))
        finally:
            harness.run, harness.missing_baselines, harness.covered_by_check, harness.set_images = saved
            os.rmdir(os.path.join(CORPUS, 'images'))


class Passed(unittest.TestCase):
    """check, ctest and compare leave out what passed before on the same sources, images and baselines"""
    def setUp(self):
        self.folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.folder)
        for sub in ('images', os.path.join('snapshots', 'qt')):
            os.makedirs(os.path.join(self.folder, sub))
        self.put('images/a.bin', 'image')
        self.put('snapshots/qt/a.bin.snap.gz', 'baseline')
        names = 'BUILDS', 'SETS', 'ALONG', 'CORPUS', 'run', 'check_one', 'missing_baselines', 'snapshot_tool_at'
        saved = [getattr(harness, n) for n in names]
        self.addCleanup(lambda: [setattr(harness, n, v) for n, v in zip(names, saved)])
        harness.BUILDS, harness.CORPUS = self.folder, self.folder
        harness.SETS, harness.ALONG = {'crafted': (self.folder, ['qt'])}, {}
        self.runs, self.result, self.code = [], 'check: same', 0
        harness.missing_baselines = lambda: []
        harness.run = lambda cmd, **kw: self.runs.append(cmd) or argparse.Namespace(
            returncode=self.code, stdout='100% tests passed', stderr='')
        harness.check_one = lambda s, b, work, jobs, names=None: self.runs.append(b) or (
            s, b, self.result, [], [])
        for kind in ('plain', 'qt', 'san'):
            self.build(kind, 'first')

    def put(self, path, text):
        with open(os.path.join(self.folder, path), 'w') as f:
            f.write(text)

    def build(self, kind, sources):
        os.makedirs(os.path.join(self.folder, kind), exist_ok=True)
        harness.buildstate.write(os.path.join(self.folder, kind), sources, 'c')

    def check(self, **kw):
        a = dict(sets='crafted', backends=None, work=os.path.join(self.folder, 'work'), jobs=1, parallel=1, show=5,
                 quick=False, names=None, filter=None, strict=True, holds=None, as_built=True, again=False)
        a.update(kw)
        del self.runs[:]
        out = run_quietly(harness.cmd_check, argparse.Namespace(**a))
        return len(self.runs), out

    def test_a_whole_check_of_the_corpus_waits_for_the_quick_rules_of_lint(self):
        harness.SETS['corpus'] = harness.SETS['crafted']
        found = ['long-line a.cpp:1: 120 columns']
        with mock.patch.object(harness, 'require_current'), \
                mock.patch.object(harness, 'note_quick_misses'), \
                mock.patch.object(harness.lint, 'text_findings', return_value=found) as rules:
            with self.assertRaises(SystemExit) as end:
                self.check(sets='corpus', as_built=False)
            self.assertIn('long-line a.cpp:1: 120 columns\n1 findings of lint', end.exception.code)
            self.assertEqual(self.runs, [])
            # Runs that end soon, those of another state of the sources, and those that passed before go on
            for options in ({'sets': 'crafted', 'as_built': False}, {'sets': 'corpus', 'as_built': True},
                            {'sets': 'corpus', 'as_built': False, 'names': ['a.bin']}):
                rules.reset_mock()
                self.assertEqual(self.check(**options)[0], 1)
                rules.assert_not_called()
            rules.return_value = []
            self.assertEqual(self.check(sets='corpus', as_built=False, again=True)[0], 1)
            rules.assert_called_once()

    def ctest(self, only='qt', full=True, again=False):
        del self.runs[:]
        out = run_quietly(harness.cmd_ctest, argparse.Namespace(
            only=only, no_build=True, full=full, again=again, work=os.path.join(self.folder, 'work')))
        return len(self.runs), out

    def test_a_check_that_passed_is_not_repeated_until_something_it_read_changes(self):
        self.assertEqual(self.check()[0], 1)
        ran, out = self.check()
        self.assertEqual(ran, 0)
        self.assertIn('passed before', out)
        self.assertIn('--again', out)
        self.assertEqual(self.check(again=True)[0], 1)
        for change in (lambda: self.put('snapshots/qt/a.bin.snap.gz', 'BASELINE'),
                       lambda: self.put('images/b.bin', 'a new image'), lambda: self.build('qt', 'second')):
            change()
            self.assertEqual(self.check()[0], 1)
            self.assertEqual(self.check()[0], 0)
        # Going back to sources that passed needs no new run either
        self.build('qt', 'first')
        self.assertEqual(self.check()[0], 0)

    def test_a_check_that_found_something_or_saw_only_a_part_passes_nothing(self):
        self.result = 'no result'
        with self.assertRaises(SystemExit):
            self.check()
        self.result = 'check: same'
        for part in (dict(filter='a'), dict(names=['a.bin']), dict(backends='qt')):
            self.assertEqual(self.check(**part)[0], 1)
        self.assertEqual(self.check()[0], 1)
        # A part that is asked for runs, whatever passed
        self.assertEqual(self.check(filter='a')[0], 1)

    def test_nothing_is_remembered_for_a_build_of_unknown_sources(self):
        harness.buildstate.forget(os.path.join(self.folder, 'qt'))
        self.assertEqual([self.check()[0], self.check()[0]], [1, 1])

    def test_a_suite_is_remembered_by_itself(self):
        self.code = 8
        with self.assertRaises(SystemExit):
            self.ctest('san')
        self.code = 0
        self.assertEqual(self.ctest('qt')[0], 1)
        ran, out = self.ctest('qt,san')
        self.assertEqual(ran, 1)
        self.assertIn('qt     passed before', out)
        self.assertEqual(self.ctest('qt,san')[0], 0)
        self.assertEqual(self.ctest('qt,san', again=True)[0], 2)

    def test_a_full_run_stands_for_a_short_one_but_not_the_other_way_round(self):
        self.assertEqual(self.ctest('san', full=False)[0], 1)
        self.assertEqual(self.ctest('san', full=False)[0], 0)
        self.assertEqual(self.ctest('san', full=True)[0], 1)
        self.assertEqual(self.ctest('san', full=False)[0], 0)
        self.build('san', 'second')
        self.assertEqual(self.ctest('san', full=True)[0], 1)
        self.assertEqual(self.ctest('san', full=False)[0], 0)

    def test_a_build_that_changed_during_the_run_passes_nothing(self):
        harness.run = lambda cmd, **kw: self.build('qt', 'third') or self.runs.append(cmd) or argparse.Namespace(
            returncode=0, stdout='', stderr='')
        self.ctest('qt')
        self.build('qt', 'first')
        self.assertEqual(self.ctest('qt')[0], 1)

    def compare(self, ref, expect=()):
        a = argparse.Namespace(ref=ref, set='crafted', filter=None, jobs=1, show=5, modes='brute', expect=expect,
                               as_built=True, again=False, work=os.path.join(self.folder, 'work'))
        return run_quietly(harness.cmd_compare, a)

    def test_a_comparison_is_remembered_for_the_sources_at_both_ends_and_the_rules(self):
        saved = harness.buildstate.source_hash_at, harness.compared_output
        self.addCleanup(lambda: [setattr(harness.buildstate, 'source_hash_at', saved[0]),
                                 setattr(harness, 'compared_output', saved[1])])
        sources = {'old': 'zero', 'older': 'minus', 'HEAD': 'first'}
        harness.buildstate.source_hash_at = lambda repo, ref: sources[ref]
        harness.snapshot_tool_at = lambda ref, jobs: __file__
        harness.compared_output = lambda job: None
        self.assertIn('1 images, 0 changed', self.compare('old'))
        self.assertIn('passed before', self.compare('old'))
        self.assertIn('1 images, 0 changed', self.compare('older'))
        self.assertIn('1 images, 0 changed', self.compare('old', ['a=>b']))
        # The build has the sources of the commit it is compared with
        out = self.compare('HEAD')
        self.assertIn('same sources', out)
        self.assertNotIn('changed', out)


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


class Cli(unittest.TestCase):
    def test_a_program_that_crashes_has_not_refused(self):
        crash = 'libc++abi: terminating due to uncaught exception'
        for code, message, succeeds, expected in (
                (0, '', True, True), (1, 'no such file', True, False), (1, 'no such file', False, True),
                (1, 'no such file', 'such', True), (1, 'no such file', 'other', False), (1, '', False, False),
                (0, 'no such file', False, False), (-6, crash, False, False), (134, crash, False, False),
                (-9, crash, 'uncaught', False), (0xC0000409, crash, False, False)):
            self.assertEqual(harness.ended_well(code, message, succeeds), expected, (code, message, succeeds))

    def test_a_separator_of_lines_inside_of_a_text_splits_no_line(self):
        lines = ('{"kind":"start","format":"utef"}', '{"kind":"problem","text":"no Na\u2028med"}',
                 '{"kind":"end","exit":"refused","exit_code":2}')
        self.assertEqual(harness.utef_faults(''.join(line + '\n' for line in lines).encode(), 2), '')

    def test_a_build_that_is_not_there_is_left_out_unless_it_was_asked_for(self):
        with tempfile.TemporaryDirectory() as builds, mock.patch.object(harness, 'BUILDS', builds):
            for name in ('UEFIExtract', 'UEFIBuild'):
                path = os.path.join(builds, 'root', name, name)
                os.makedirs(os.path.dirname(path))
                open(path, 'w').close()
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(harness.cli_builds(None), ['root'])
            self.assertIn('meson is not built, so its tools are not tried', out.getvalue())
            with self.assertRaisesRegex(SystemExit, 'meson'):
                harness.cli_builds('root,meson')
            shutil.rmtree(os.path.join(builds, 'root'))
            with self.assertRaisesRegex(SystemExit, 'root'):
                harness.cli_builds(None)

    def test_a_word_of_the_usage_needs_a_run_that_succeeds(self):
        usages = ('UEFIExtract imagefile find {all} PATTERN [ --count ]\nMode is one of: body, file.\n',
                  'CHANGE is one of\n  remove ITEM\nAn ITEM is one of\n  GUID TYPE  a section\n\nOptions:\n'
                  '  --allow RISK  answer with yes: own-file.\nExit codes: 0 done, 3 refused, 7 no memory. With\n')
        done = ['extract', 'image', 'find', 'all', 'AA', '--count']
        extracted = ['extract', 'image', 'Name', '-m', 'body', 'file']
        guid = '33333333-0000-0000-0000-000000000001'
        case = harness.buildertool.Case
        builds = [case('remove', ['image', 'remove', guid, '10', '--allow', 'own-file'], 0, '', ()),
                  case('list', ['image', 'list'], 0, '', ()),
                  case('refused', ['image', 'remove', guid], 3, '', ())]
        both = [('', words, True, {}, None) for words in (done, extracted)]
        self.assertEqual(harness.untried_words(usages, both, builds), [])
        refused = [('', done, 'why', {}, None), ('', extracted, True, {}, None)]
        self.assertEqual(harness.untried_words(usages, refused, builds[1:]),
                         ['UEFIExtract: mode find', 'UEFIExtract: option --count', 'UEFIExtract: scope all',
                          'UEFIBuild: change remove', 'UEFIBuild: item GUID', 'UEFIBuild: item TYPE',
                          'UEFIBuild: option --allow', 'UEFIBuild: risk own-file'])


class Compare(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.folder)
        os.makedirs(os.path.join(self.folder, 'images'))
        for name in ('one.bin', 'two.bin', 'three.bin'):
            with open(os.path.join(self.folder, 'images', name), 'w') as f:
                f.write(name + '\n')
        saved = harness.BUILDS, harness.SETS, harness.snapshot_tool_at
        self.addCleanup(lambda: [setattr(harness, n, v) for n, v in
                                 zip(('BUILDS', 'SETS', 'snapshot_tool_at'), saved)])
        harness.BUILDS, harness.SETS = self.folder, {'corpus': (self.folder, [])}
        harness.snapshot_tool_at = lambda ref, jobs: self.tool('old', 'echo "$1"; cat "$2"')

    def tool(self, kind, commands):
        path = os.path.join(self.folder, kind, 'uefitool_snapshot')
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write('#!/bin/sh\n%s\n' % commands)
        os.chmod(path, 0o755)
        return path

    def compare(self, commands, regex=None, expect=()):
        self.tool('plain', commands)
        a = argparse.Namespace(ref='REF', set='corpus', filter=regex, jobs=2, show=5, modes='brute', expect=expect,
                               as_built=True, work=os.path.join(self.folder, 'work'))
        harness.cmd_compare(a)

    def test_the_same_output_is_no_finding_and_the_mode_is_asked_for(self):
        out = run_quietly(self.compare, 'echo --brute-force; cat "$2"')
        self.assertIn('3 images, 0 changed', out)

    def test_a_mode_that_is_not_there_stops_it_before_the_build(self):
        harness.snapshot_tool_at = lambda ref, jobs: self.fail('it was built')
        a = argparse.Namespace(ref='REF', set='corpus', filter=None, jobs=2, show=5, modes='normal,brute-force',
                               expect=(), as_built=True, work=self.folder)
        with self.assertRaisesRegex(SystemExit, 'brute-force.*normal, brute'):
            harness.cmd_compare(a)

    def test_a_folder_in_which_another_one_runs_is_refused(self):
        folder = os.path.join(self.folder, 'work', 'corpus-compare-brute')
        with harness.only_one(folder):
            with self.assertRaisesRegex(SystemExit, '--work'), contextlib.redirect_stdout(io.StringIO()):
                self.compare('echo "$1"; cat "$2"')
        self.assertIn('0 changed', run_quietly(self.compare, 'echo "$1"; cat "$2"'))

    def test_each_one_has_an_old_program_of_its_own(self):
        # A second one that builds another commit in the same place must not change what the first one runs
        built = self.tool('at', 'echo first')
        with harness.own_copy(built) as own:
            self.tool('at', 'echo second')
            self.assertEqual(harness.run([own]).stdout, 'first\n')
        self.assertFalse(os.path.exists(own))

    def test_no_command_runs_the_shared_old_program_itself(self):
        # While it runs, another one can build another commit in the same place
        shared, ran = self.tool('at', 'cat "$2"'), []
        self.tool('plain', 'cat "$2"')
        saved = harness.run, harness.measure, harness.snapshot_tool_at
        self.addCleanup(lambda: [setattr(harness, n, v) for n, v in
                                 zip(('run', 'measure', 'snapshot_tool_at'), saved)])
        harness.snapshot_tool_at = lambda ref, jobs: shared
        harness.run = lambda cmd: ran.append(cmd[cmd.index('--tool') + 1]) or argparse.Namespace(
            stdout='check: 0 images', stderr='')
        harness.measure = lambda cmd: ran.append(cmd[0]) or (0.1, 1, 0)
        with contextlib.redirect_stdout(io.StringIO()):
            harness.cmd_snapshot_at(argparse.Namespace(source='REF', set='corpus', filter=None, names=[], jobs=2,
                                                       show=5, work=self.folder))
            harness.cmd_time_compare(argparse.Namespace(ref='REF', set='corpus', filter='one', largest=0, runs=1,
                                                        jobs=2, show=5, brute_force=False))
        self.assertEqual(len(ran), 3)
        self.assertNotIn(shared, ran)

    def test_an_old_program_without_a_result_is_an_error(self):
        wdir = os.path.join(self.folder, 'work', 'corpus-at')
        os.makedirs(wdir)
        with open(os.path.join(wdir, 'results.json'), 'w') as f:
            json.dump([dict(name='one.bin', status='changed')], f)
        a = argparse.Namespace(source='REF', set='corpus', filter=None, names=[], jobs=2, show=5,
                               work=os.path.join(self.folder, 'work'))
        out = argparse.Namespace(stdout='check: 1 images in 0.1s: changed 1', stderr='')
        with mock.patch.object(harness, 'run', lambda cmd: out):
            self.assertIn('changed: one.bin', run_quietly(harness.cmd_snapshot_at, a))
            with open(os.path.join(wdir, 'results.json'), 'w') as f:
                json.dump([dict(name='one.bin', status='failed')], f)
            with self.assertRaisesRegex(SystemExit, 'failed on: one.bin'):
                run_quietly(harness.cmd_snapshot_at, a)
            out.stdout, out.stderr = '', 'the tool is not there'
            with self.assertRaisesRegex(SystemExit, 'the tool is not there'):
                run_quietly(harness.cmd_snapshot_at, a)

    def test_changed_output_and_a_failing_tool_are_findings(self):
        for commands, changed in (('echo "$1"; cat "$2" | sed s/two/2/', 1), ('echo "$1"; cat "$2"; exit 3', 3)):
            out = io.StringIO()
            with contextlib.redirect_stdout(out), self.assertRaises(SystemExit):
                self.compare(commands)
            self.assertIn('3 images, %d changed' % changed, out.getvalue())
        with open(os.path.join(self.folder, 'work', 'corpus-compare-brute', 'two.bin.diff')) as f:
            self.assertIn('+exit code 3', f.read())

    def test_a_difference_has_two_lines_around_it_and_zero_bytes_are_text(self):
        with self.assertRaises(SystemExit), contextlib.redirect_stdout(io.StringIO()):
            self.compare(r'echo "$1"; cat "$2"; printf "a\\000b\\nc\\nd\\n"', 'one')
        with open(os.path.join(self.folder, 'work', 'corpus-compare-brute', 'one.bin.diff')) as f:
            self.assertEqual(f.read(), '--- old\n+++ new\n@@ -1,2 +1,5 @@\n --brute-force\n one.bin\n'
                                       '+a\0b\n+c\n+d\n')

    def test_rules_rewrite_both_sides(self):
        out = run_quietly(self.compare, 'echo "$1"; cat "$2" | sed s/two/2/', None, ('two|2=>N',))
        self.assertIn('3 images, 0 changed', out)

    def test_a_build_of_other_sources_is_refused(self):
        self.tool('plain', 'true')
        with self.assertRaises(SystemExit), contextlib.redirect_stdout(io.StringIO()) as out:
            harness.cmd_compare(argparse.Namespace(ref='REF', as_built=False))
        self.assertIn('plain build: not known what it was built from', out.getvalue())

    def test_the_filter_chooses_images(self):
        self.assertIn('1 images, 0 changed', run_quietly(self.compare, 'echo "$1"; cat "$2"', 'three'))
        with self.assertRaisesRegex(SystemExit, 'nothing was compared'):
            run_quietly(self.compare, 'echo "$1"; cat "$2"', 'four')

    def test_holds_chooses_images_by_their_baselines(self):
        folder = os.path.join(self.folder, 'snapshots', 'qt')
        os.makedirs(folder)
        for name in ('one.bin', 'two.bin'):
            with gzip.open(os.path.join(folder, name + '.snap.gz'), 'wt') as f:
                f.write('[0] Image / UEFI | %s\n' % name)
        self.tool('plain', 'echo "$1"; cat "$2"')
        a = argparse.Namespace(ref='REF', set='corpus', filter=None, jobs=2, show=5, modes='brute', expect=(),
                               as_built=True, work=os.path.join(self.folder, 'work'), holds='Image .*two')
        self.assertIn('1 images, 0 changed', run_quietly(harness.cmd_compare, a))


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



class DistillSources(unittest.TestCase):
    def test_the_branches_of_common_the_formats_and_the_compression_code_count_but_not_their_tests(self):
        repo = tempfile.mkdtemp()
        try:
            for name in ('common/ffsparser.cpp', 'common/ffsparser.h', 'common/formats/intel/intel_image.cpp',
                         'common/formats/intel/intel_image_tests.cpp', 'common/compression/tiano.cpp',
                         'common/compression/tiano_tests.cpp', 'common/third-party/lzma/LzmaDec.c'):
                path = os.path.join(repo, name)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                open(path, 'w').close()
            self.assertEqual([os.path.relpath(p, repo) for p in harness.distill_sources(repo)],
                             ['common/ffsparser.cpp', 'common/formats/intel/intel_image.cpp',
                              'common/compression/tiano.cpp'])
        finally:
            shutil.rmtree(repo)


class ParserSources(unittest.TestCase):
    def make_repo(self, names):
        repo = tempfile.mkdtemp()
        for name in names:
            path = os.path.join(repo, name)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            open(path, 'w').close()
        return repo

    def test_the_parsers_own_files_count_with_the_formats_but_not_other_files_of_common(self):
        own = [os.path.join('common', f) for f in harness.PARSER_SOURCES] + [harness.BRUTE_FORCE_SOURCE]
        repo = self.make_repo(own + ['common/treemodel.cpp', 'common/formats/intel/intel_image.cpp',
                                     'common/formats/intel/intel_image_tests.cpp'])
        try:
            sources = harness.parser_sources(repo)
            self.assertEqual(sources, sorted(own) + ['common/formats/intel/intel_image.cpp'])
            self.assertIn('common/rawarea.cpp', sources)
        finally:
            shutil.rmtree(repo)

    def test_a_listed_file_that_is_gone_stops_it(self):
        repo = self.make_repo(['common/ffsparser.cpp'])
        try:
            with self.assertRaises(SystemExit):
                harness.parser_sources(repo)
        finally:
            shutil.rmtree(repo)

    def test_every_listed_file_is_in_the_repository(self):
        self.assertTrue(harness.parser_sources())


class Unit(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.folder)
        for kind in ('plain', 'san'):
            os.makedirs(os.path.join(self.folder, kind))
            with open(os.path.join(self.folder, kind, 'CMakeCache.txt'), 'w') as f:
                f.write('CMAKE_EXPORT_COMPILE_COMMANDS:BOOL=ON\nUEFITOOL_TESTS_SANITIZE:BOOL=ON\n')

    def unit(self, code=0, output='', problems=(), **options):
        """(exit code, what it prints, the builds whose tests ran) of a run whose builds end like this"""
        a = dict(only='plain,san', all=False, as_built=False, suites=None, jobs=1, args=[])
        a.update(options)
        ran, built = [], argparse.Namespace(returncode=code, stdout=output, stderr='')

        def tests(command, *rest):
            ran.append(os.path.basename(os.path.dirname(command[0])))
            return harness.unitruns.Result(30, 90, list(problems))
        out, end = io.StringIO(), 0
        with mock.patch.object(harness, 'BUILDS', self.folder), \
                mock.patch.object(harness, 'run', return_value=built), \
                mock.patch.object(harness, 'build_wasm', return_value=built), \
                mock.patch.object(harness.unitruns, 'run', side_effect=tests), contextlib.redirect_stdout(out):
            try:
                harness.cmd_unit(argparse.Namespace(**a))
            except SystemExit as stop:
                end = stop.code
        return end, out.getvalue(), ran

    def test_a_build_for_the_tests_is_as_good_as_any(self):
        self.assertEqual(self.unit()[0::2], (0, ['plain', 'san']))
        now = harness.buildstate.source_hash(harness.REPO)
        self.assertIsNone(harness.buildstate.problem(os.path.join(self.folder, 'plain'), now))

    def test_a_build_that_isnt_there_is_named_before_any_test_runs(self):
        open(os.path.join(self.folder, 'plain', 'uefitool_unit_tests'), 'w').close()
        code, _, ran = self.unit(only='plain,qt5', as_built=True)
        self.assertIn('no unit tests are built in qt5', str(code))
        self.assertEqual(ran, [])

    def test_a_failed_build_shows_its_errors_and_runs_no_tests(self):
        output = 'a.cpp:7:1: error: no such name\n' + 'note: something else\n' * 500
        code, out, ran = self.unit(1, output, only='plain')
        self.assertEqual((code, ran), (1, []))
        self.assertIn('a.cpp:7:1: error: no such name', out)
        self.assertNotIn('something else', out)

    def test_each_build_shows_its_own_problems(self):
        code, out, _ = self.unit(problems=['test %d' % i for i in range(1, 26)])
        self.assertEqual(code, 1)
        for kind in ('plain', 'san'):
            self.assertIn('failed: %s: test 20\n' % kind, out)
            self.assertNotIn('failed: %s: test 21\n' % kind, out)
            self.assertIn('failed: %s: 5 more\n' % kind, out)

    def test_all_takes_every_build_whose_tests_say_something_of_their_own(self):
        self.assertEqual(self.unit(all=True)[2], ['plain', 'qt', 'san', 'qt5', 'lebytes', 'tsan'])


class CompileStaged(unittest.TestCase):
    def compile(self, sources, results):
        """(what the command prints, its exit code)"""
        with mock.patch.object(harness.commits, 'compile_staged', lambda *args: results), \
                contextlib.redirect_stdout(io.StringIO()) as out, self.assertRaises(SystemExit) as end:
            harness.cmd_compile_staged(argparse.Namespace(sources=sources, builds='plain,qt'))
        return out.getvalue(), end.exception.code

    def test_a_source_that_no_build_compiles_is_an_error(self):
        compiled = ('plain', 'a.cpp', True, [])
        self.assertEqual(self.compile(['a.cpp', 'b.h'], [compiled])[1], 0)
        out, code = self.compile(['a.cpp', 'c.cpp'], [compiled])
        self.assertIn('c.cpp is in none of the builds plain,qt', out)
        self.assertEqual(code, 1)
        for name in ('c.cpp', 'b.h'):
            self.assertEqual(self.compile([name], [])[1], 1)
        self.assertEqual(self.compile(['a.cpp'], [('plain', 'a.cpp', False, ['error'])])[1], 1)

    def test_a_commit_without_sources_has_nothing_to_compile(self):
        with mock.patch.object(harness.commits, 'staged_sources', lambda repo: []), \
                mock.patch.object(harness.commits, 'staged_removals', lambda repo: []):
            self.assertEqual(self.compile([], [])[1], 0)


class SameCode(unittest.TestCase):
    def test_sources_that_changed_came_or_went_are_named(self):
        with tempfile.TemporaryDirectory() as repo:
            files = {'common/a.cpp': 'int a;\n', 'common/b.cpp': 'int b;\n', 'common/c.cpp': 'int c;\n',
                     'common/third-party/d.c': 'int d;\n', 'common/e.md': 'A page\n'}
            for name, text in files.items():
                os.makedirs(os.path.dirname(os.path.join(repo, name)), exist_ok=True)
                with open(os.path.join(repo, name), 'w') as f:
                    f.write(text)
            git = lambda *args: harness.run(['git', '-C', repo] + list(args)).stdout.strip()
            git('init', '-q')
            git('add', '-A')
            before = git('write-tree')
            with open(os.path.join(repo, 'common', 'a.cpp'), 'w') as f:
                f.write('int  a;\n')
            # The same bytes under a new name, which git would show as one renamed file
            os.rename(os.path.join(repo, 'common', 'b.cpp'), os.path.join(repo, 'common', 'new.cpp'))
            for name in ('common/third-party/d.c', 'common/e.md'):
                os.remove(os.path.join(repo, name))
            git('add', '-A')
            with mock.patch.object(harness, 'REPO', repo), contextlib.redirect_stdout(io.StringIO()) as out, \
                    self.assertRaises(SystemExit) as end:
                harness.cmd_same_code(argparse.Namespace(ref=before, file=None))
        self.assertEqual(end.exception.code, 1)
        self.assertEqual(out.getvalue().splitlines()[:-1], ['differs: common/b.cpp (added or removed)',
                                                            'differs: common/new.cpp (added or removed)'])
        self.assertIn('3 files changed', out.getvalue())


class NothingChecked(unittest.TestCase):
    """A check that looked at nothing is no pass"""
    def setUp(self):
        self.root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.root)
        patch = mock.patch.object(harness, 'SETS', {'corpus': (self.root, ['qt'])})
        patch.start()
        self.addCleanup(patch.stop)

    def baseline(self, name):
        os.makedirs(os.path.join(self.root, 'snapshots', 'qt'), exist_ok=True)
        with gzip.open(os.path.join(self.root, 'snapshots', 'qt', name + '.snap.gz'), 'wt') as f:
            f.write('## tree\n[0] Image / UEFI | UEFI image\n')

    def test_an_audit_without_baselines(self):
        a = argparse.Namespace(sets='corpus', backends='qt', out=os.path.join(self.root, 'out'))
        for folder in (self.root, os.path.join(self.root, 'snapshots', 'qt')):
            os.makedirs(folder, exist_ok=True)
            with self.assertRaisesRegex(SystemExit, 'no baselines'), contextlib.redirect_stdout(io.StringIO()):
                harness.cmd_audit(a)
        self.baseline('one')
        with self.assertRaises(SystemExit) as end, contextlib.redirect_stdout(io.StringIO()) as out:
            harness.cmd_audit(a)
        self.assertEqual(end.exception.code, 0)
        self.assertIn('1 snapshots', out.getvalue())

    def test_a_vendor_check_without_a_module(self):
        self.baseline('one')
        a = argparse.Namespace(sets='corpus', names=[], filter=None, only='plain', as_built=True, jobs=1, show=5,
                               every=1)
        right = harness.vendorcheck.Result('one', 'ami', 'v', 'right', '')
        results = []
        with mock.patch.object(harness.vendorcheck, 'emulator', lambda: self.root), \
                mock.patch.object(harness, 'require_current'), \
                mock.patch.object(harness, 'set_images', lambda name: ['/c/one', '/c/two']), \
                mock.patch.object(harness.vendorcheck, 'check_images', lambda jobs, processes: results), \
                contextlib.redirect_stdout(io.StringIO()) as out:
            with self.assertRaises(SystemExit) as end:
                harness.cmd_vendor_check(a)
            self.assertEqual(end.exception.code, 1)
            self.assertIn('no image has such a module', out.getvalue())
            self.assertIn('corpus: 1 images left out, without a qt baseline', out.getvalue())
            results.append(right)
            harness.cmd_vendor_check(a)

    def test_a_vendor_check_without_the_emulator_is_no_pass(self):
        with mock.patch.object(harness.vendorcheck, 'emulator', lambda: None), \
                self.assertRaisesRegex(SystemExit, 'nothing was checked: UEFIEMULATE'):
            harness.cmd_vendor_check(argparse.Namespace())


class RepeatedOptions(unittest.TestCase):
    def repeated(self, *arguments):
        parser = argparse.ArgumentParser()
        sub = parser.add_subparsers(dest='cmd')
        check = sub.add_parser('check')
        check.add_argument('--sets')
        check.add_argument('--add', action='append')
        return harness.repeated_options(parser, list(arguments))

    def test_only_the_last_of_two_would_count(self):
        self.assertEqual(self.repeated('check', '--sets', 'a', '--sets', 'b'), ['--sets'])
        self.assertEqual(self.repeated('check', '--sets=a', '--sets', 'b'), ['--sets'])

    def test_an_option_that_collects_can_be_given_often(self):
        self.assertEqual(self.repeated('check', '--add', 'a', '--add', 'b', '--sets', 'a'), [])

    def test_what_stands_behind_two_dashes_is_for_another_program(self):
        self.assertEqual(self.repeated('check', '--', '--sets', '--sets'), [])


class PlatformsWithoutAJob(unittest.TestCase):
    def ends(self, *statuses):
        results = [argparse.Namespace(status=status) for status in statuses]
        a = argparse.Namespace(fingerprints=False, tree=False, only=None, parallel=None)
        with mock.patch.object(harness.platforms, 'run_jobs', return_value=results), \
                mock.patch.object(harness, 'platforms_config', return_value=(None, None)), \
                contextlib.redirect_stdout(io.StringIO()) as out, self.assertRaises(SystemExit) as end:
            harness.cmd_platforms(a)
        return end.exception.code, out.getvalue()

    def test_a_run_that_only_skipped_is_no_pass(self):
        code, out = self.ends('skipped', 'skipped')
        self.assertEqual(code, 1)
        self.assertIn('no job ran, so nothing was checked', out)

    def test_one_job_that_ran_is_enough(self):
        self.assertEqual(self.ends('ok', 'skipped')[0], 0)


class Lint(unittest.TestCase):
    def run_lint(self, text_findings, go_on=False):
        out = io.StringIO()
        with mock.patch.object(harness.lint, 'text_findings', return_value=text_findings), \
                mock.patch.object(harness.lint, 'layout_findings', return_value=['format a.cpp']) as layout, \
                mock.patch.object(harness.lint, 'added_numbers', return_value={}), contextlib.redirect_stdout(out):
            with self.assertRaises(SystemExit) as end:
                harness.cmd_lint(argparse.Namespace(base='HEAD', shape=True, all=go_on))
        return out.getvalue(), end.exception.code, layout.called

    def test_the_slow_checks_wait_for_the_quick_ones(self):
        out, code, ran = self.run_lint(['long-line a.py:1: 120 columns'])
        self.assertEqual((code, ran), (1, False))
        self.assertIn('lint: 1 findings. Fix them and run lint again: clang-format and clang-tidy come after '
                      'them (or now, with --all)', out)
        out, code, ran = self.run_lint(['long-line a.py:1: 120 columns'], go_on=True)
        self.assertEqual((code, ran), (1, True))
        self.assertIn('long-line a.py:1: 120 columns\nformat a.cpp\nlint: 2 findings\n', out)
        out, code, ran = self.run_lint([])
        self.assertEqual((code, ran), (1, True))
        self.assertIn('format a.cpp\nlint: 1 findings\n', out)


class TasksCheck(unittest.TestCase):
    """tasks-check over an empty corpus folder's images, with the check of an image replaced"""

    def run_check(self, results, *tasks):
        images = ['%d.bin' % n for n in range(len(results))]
        parsed = argparse.Namespace(as_built=True, only='plain', sets='corpus', names=[], filter=None, every=1,
                                    work='none', jobs=1, tasks=2, task=list(tasks))
        out = io.StringIO()
        with mock.patch.object(harness, 'chosen_names', return_value={'corpus': images}), \
                mock.patch.object(harness, 'set_images', return_value=images), \
                mock.patch.object(harness, 'require_current'), \
                mock.patch.object(harness.taskscheck, 'check_images', return_value=iter(results)) as check, \
                contextlib.redirect_stdout(out):
            try:
                harness.cmd_tasks_check(parsed)
                code = 0
            except SystemExit as e:
                code = e.code
        return code, out.getvalue(), [job[3] for job in check.call_args[0][0]]

    def test_a_finding_comes_with_the_command_that_repeats_it(self):
        results = [[('patch', 0, [], [])], [('driver', 0, ['new.fd is missing'], [])]]
        code, out, _ = self.run_check(results, 'driver', 'patch')
        self.assertEqual(code, 1)
        self.assertIn('finding in 1.bin, driver\n', out)
        self.assertIn('  1.bin driver: new.fd is missing\n'
                      "      again: harness.py tasks-check --task driver '1.bin'\n", out)

    def test_every_named_task_is_done_in_every_image(self):
        done = [('patch', 0, [], []), ('driver', 0, [], [])]
        code, out, tasks = self.run_check([done, done], 'patch', 'driver')
        self.assertEqual((code, tasks), (0, [['patch', 'driver']] * 2))
        self.assertIn('patch              2 done', out)

    def test_a_named_task_that_no_image_has_is_an_error(self):
        code, out, _ = self.run_check([[('patch', 0, [], [])], []], 'patch', 'one-copy')
        self.assertEqual(code, 1)
        self.assertEqual(out.splitlines()[-1], 'one-copy: no image has what it changes, so nothing was checked')

    def test_a_task_nobody_named_is_only_told(self):
        code, out, _ = self.run_check([[('patch', 0, [], [])]])
        self.assertEqual(code, 0)
        self.assertIn('not done in any image: microcode, driver, ', out)


if __name__ == '__main__':
    unittest.main()
