"""Tests of commits.py: -U0 hunks, staging into the index, plans. Run: harness.py selftest"""
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import textwrap
import types
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import commits  # noqa: E402
import lint  # noqa: E402

# A placeholder author for the first commit of each throwaway repo, written as a raw object, so the tests need
# no git identity and set none
ROOT_COMMIT = ('tree %s\nauthor Test <test@example.invalid> 0 +0000\n'
               'committer Test <test@example.invalid> 0 +0000\n\nbase\n')

SOURCE = textwrap.dedent('''\
    int first()
    {
        return 1;
    }

    int second()
    {
        return 2;
    }
    ''')


def read(path):
    with open(path) as f:
        return f.read()


def git(repo, *args, data=None):
    return subprocess.run(['git', '-C', repo] + list(args), input=data, capture_output=True, text=True,
                          check=True).stdout


class Repo:
    """A throwaway repository whose HEAD holds the given files"""

    def __init__(self, files):
        self.path = tempfile.mkdtemp()
        git(self.path, 'init', '-q')
        for name, content in files.items():
            self.write(name, content)
        git(self.path, 'add', '-A')
        tree = git(self.path, 'write-tree').strip()
        commit = git(self.path, 'hash-object', '-t', 'commit', '-w', '--stdin', data=ROOT_COMMIT % tree).strip()
        git(self.path, 'update-ref', 'HEAD', commit)

    def write(self, name, content):
        path = os.path.join(self.path, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w', newline='') as f:
            f.write(content)

    def staged(self, name):
        return git(self.path, 'show', ':' + name)

    def close(self):
        shutil.rmtree(self.path, ignore_errors=True)


class ParseHunks(unittest.TestCase):
    def test_replacement_insertion_and_deletion(self):
        diff = textwrap.dedent('''\
            diff --git a/f b/f
            --- a/f
            +++ b/f
            @@ -2 +2 @@ int first()
            -old
            +new
            @@ -5,0 +6,2 @@ int second()
            +added 1
            +added 2
            @@ -9,2 +10,0 @@
            -gone 1
            -gone 2
            ''')
        h = commits.parse_hunks(diff)
        self.assertEqual([(x['old_start'], x['old_len']) for x in h], [(2, 1), (5, 0), (9, 2)])
        self.assertEqual(h[0]['old'], ['old\n'])
        self.assertEqual(h[0]['new'], ['new\n'])
        self.assertEqual(h[1]['new'], ['added 1\n', 'added 2\n'])
        self.assertEqual(h[2]['old'], ['gone 1\n', 'gone 2\n'])
        self.assertEqual(h[1]['func'], 'int second()')

    def test_missing_newline_at_end(self):
        diff = '@@ -3 +3 @@\n-last\n\\ No newline at end of file\n+last\n'
        h = commits.parse_hunks(diff)[0]
        self.assertEqual(h['old'], ['last'])
        self.assertEqual(h['new'], ['last\n'])


class ApplyHunks(unittest.TestCase):
    def test_insertion_goes_after_its_line(self):
        hunk = dict(old_start=1, old_len=0, old=[], new=['x\n'])
        self.assertEqual(commits.apply_hunks('a\nb\n', [hunk]), 'a\nx\nb\n')

    def test_insertion_at_the_top(self):
        hunk = dict(old_start=0, old_len=0, old=[], new=['x\n'])
        self.assertEqual(commits.apply_hunks('a\n', [hunk]), 'x\na\n')

    def test_hunks_apply_from_the_bottom(self):
        hunks = [dict(old_start=1, old_len=1, old=['a\n'], new=['A\n', 'A2\n']),
                 dict(old_start=3, old_len=1, old=['c\n'], new=[])]
        self.assertEqual(commits.apply_hunks('a\nb\nc\n', hunks), 'A\nA2\nb\n')

    def test_mismatch_is_an_error(self):
        hunk = dict(old_start=1, old_len=1, old=['z\n'], new=['y\n'])
        with self.assertRaises(ValueError):
            commits.apply_hunks('a\n', [hunk])

    def test_form_feed_and_carriage_return_are_not_line_ends(self):
        content = 'a\x0cb\r\nc'
        self.assertEqual(commits.split_lines(content), ['a\x0cb\r\n', 'c'])
        hunk = dict(old_start=2, old_len=1, old=['c'], new=['c\n'])
        self.assertEqual(commits.apply_hunks(content, [hunk]), 'a\x0cb\r\nc\n')


class Stage(unittest.TestCase):
    def setUp(self):
        self.repo = Repo({'src/a.cpp': SOURCE})

    def tearDown(self):
        self.repo.close()

    def test_neighbouring_fixes_stage_apart(self):
        # Two fixes three lines apart share one hunk with git's usual context, and are two hunks with -U0
        self.repo.write('src/a.cpp', SOURCE.replace('return 1;', 'return 10;').replace('return 2;', 'return 20;'))
        hunks = commits.file_hunks(self.repo.path, 'src/a.cpp')
        self.assertEqual(len(hunks), 2)
        staged, total = commits.stage(self.repo.path, 'src/a.cpp', text='return 20', count=1)
        self.assertEqual((staged, total), (1, 2))
        self.assertEqual(self.repo.staged('src/a.cpp'), SOURCE.replace('return 2;', 'return 20;'))
        # The working tree keeps both fixes
        self.assertIn('return 10;', read(os.path.join(self.repo.path, 'src/a.cpp')))

    def test_function_selector_and_numbers(self):
        self.repo.write('src/a.cpp', SOURCE.replace('return 1;', 'return 10;').replace('return 2;', 'return 20;'))
        commits.stage(self.repo.path, 'src/a.cpp', numbers={1})
        self.assertEqual(self.repo.staged('src/a.cpp'), SOURCE.replace('return 1;', 'return 10;'))
        commits.stage(self.repo.path, 'src/a.cpp', func='second')
        self.assertEqual(self.repo.staged('src/a.cpp'), read(os.path.join(self.repo.path, 'src/a.cpp')))

    def test_unexpected_count_stages_nothing(self):
        self.repo.write('src/a.cpp', SOURCE.replace('return', 'return -'))
        with self.assertRaisesRegex(ValueError, '2 hunks match, 1 expected'):
            commits.stage(self.repo.path, 'src/a.cpp', text='return', count=1)
        self.assertEqual(self.repo.staged('src/a.cpp'), SOURCE)

    def test_not_text_and_no_match(self):
        self.repo.write('src/a.cpp', SOURCE.replace('return 1;', 'return 10;'))
        with self.assertRaisesRegex(ValueError, 'no hunk'):
            commits.stage(self.repo.path, 'src/a.cpp', not_text='return')

    def test_from_file_and_new_file(self):
        partial = os.path.join(self.repo.path, '..', os.path.basename(self.repo.path) + '-partial')
        with open(partial, 'w') as f:
            f.write('partial\n')
        try:
            commits.stage(self.repo.path, 'src/a.cpp', source=partial)
            self.assertEqual(self.repo.staged('src/a.cpp'), 'partial\n')
        finally:
            os.remove(partial)
        self.repo.write('src/new.cpp', 'int n;\n')
        self.assertEqual(commits.stage(self.repo.path, 'src/new.cpp'), (1, 1))
        self.assertEqual(self.repo.staged('src/new.cpp'), 'int n;\n')

    def test_new_file_from_file(self):
        # A new file that a later commit changes again gets an in-between version too
        partial = os.path.join(self.repo.path, '..', os.path.basename(self.repo.path) + '-partial')
        with open(partial, 'w') as f:
            f.write('int n;\n')
        self.repo.write('src/new.cpp', 'int n;\nint m;\n')
        try:
            self.assertEqual(commits.stage(self.repo.path, 'src/new.cpp', source=partial), (1, 1))
        finally:
            os.remove(partial)
        self.assertEqual(self.repo.staged('src/new.cpp'), 'int n;\n')
        self.assertTrue(git(self.repo.path, 'ls-files', '-s', 'src/new.cpp').startswith('100644 '))

    def test_a_file_without_text_goes_in_whole(self):
        picture = bytes(range(256)) * 4
        for name, intent in (('new.png', True), ('b.h', False)):
            with open(os.path.join(self.repo.path, name), 'wb') as f:
                f.write(picture)
            if intent:
                git(self.repo.path, 'add', '-N', name)
            self.assertEqual(commits.stage(self.repo.path, name), (1, 1))
            stored = subprocess.run(['git', '-C', self.repo.path, 'show', ':' + name], capture_output=True).stdout
            self.assertEqual(stored, picture)
        # Hunks of one can't be chosen
        with self.assertRaises(ValueError):
            commits.stage(self.repo.path, 'new.png', numbers=(1,))

    def test_whitespace_errors_are_reported(self):
        self.repo.write('src/a.cpp', SOURCE.replace('return 1;', 'return 1; '))
        commits.stage(self.repo.path, 'src/a.cpp')
        self.assertIn('trailing whitespace', commits.whitespace_errors(self.repo.path))


class ExportTree(unittest.TestCase):
    def setUp(self):
        self.repo = Repo({'a.cpp': SOURCE, 'b.h': 'int b;\n'})
        self.dest = tempfile.mkdtemp()

    def tearDown(self):
        self.repo.close()
        shutil.rmtree(self.dest)

    def test_ref_then_index_rewrites_only_what_differs(self):
        commits.export_tree(self.repo.path, 'HEAD', self.dest)
        self.assertEqual(read(os.path.join(self.dest, 'b.h')), 'int b;\n')
        a_path = os.path.join(self.dest, 'a.cpp')
        os.utime(a_path, (1, 1))
        # The index differs in b.h and drops a.cpp; an unchanged file keeps its time, so a build skips it
        self.repo.write('b.h', 'int b = 2;\n')
        self.repo.write('c.h', 'int c;\n')
        git(self.repo.path, 'add', 'b.h', 'c.h')
        commits.export_tree(self.repo.path, 'index', self.dest)
        self.assertEqual(os.path.getmtime(a_path), 1)
        self.assertEqual(read(os.path.join(self.dest, 'b.h')), 'int b = 2;\n')
        self.assertTrue(os.path.exists(os.path.join(self.dest, 'c.h')))
        git(self.repo.path, 'rm', '-q', '--cached', 'a.cpp')
        commits.export_tree(self.repo.path, 'index', self.dest)
        self.assertFalse(os.path.exists(a_path))

    def test_a_python_without_the_filters_of_tarfile_exports_too(self):
        # Those came to 3.10 and 3.11 with a later release
        extract, older = tarfile.TarFile.extractall, types.SimpleNamespace(open=tarfile.open)
        with mock.patch.object(tarfile.TarFile, 'extractall', lambda tar, path: extract(tar, path)), \
                mock.patch.object(commits, 'tarfile', older):
            commits.export_tree(self.repo.path, 'HEAD', self.dest)
        self.assertEqual(read(os.path.join(self.dest, 'b.h')), 'int b;\n')


class Compile(unittest.TestCase):
    def test_compile_command_becomes_a_syntax_check_of_the_export(self):
        args = ['c++', '-I/repo/common', '-MD', '-MT', 'x.o', '-MF', 'x.d', '-o', 'x.o', '-c',
                '/repo/common/a.cpp']
        self.assertEqual(commits.syntax_only(args, '/repo', '/export'),
                         ['c++', '-I/export/common', '/export/common/a.cpp', '-fsyntax-only'])

    @unittest.skipUnless(shutil.which('c++'), 'no C++ compiler')
    def test_staged_source_compiles_and_broken_one_fails(self):
        repo = Repo({'a.cpp': 'int f() { return 1; }\n'})
        build = tempfile.mkdtemp()
        try:
            db = [dict(directory=build, file=os.path.join(os.path.realpath(repo.path), 'a.cpp'),
                       arguments=['c++', '-c', os.path.join(os.path.realpath(repo.path), 'a.cpp'), '-o', 'a.o'])]
            with open(os.path.join(build, 'compile_commands.json'), 'w') as f:
                json.dump(db, f)
            repo.write('a.cpp', 'int f() { return 1 }\n')  # broken in the working tree only
            export = os.path.join(build, 'export')
            self.assertTrue(commits.compile_staged(repo.path, export, [build], ['a.cpp'])[0][2])
            commits.stage(repo.path, 'a.cpp')
            self.assertFalse(commits.compile_staged(repo.path, export, [build], ['a.cpp'])[0][2])
        finally:
            repo.close()
            shutil.rmtree(build)

    def test_sources_compile_side_by_side_and_are_named_in_their_order(self):
        # Each of these compilers waits for the other one, and only the second source has a mistake
        compiler = textwrap.dedent("""\
            import os, sys, time
            source = next(a for a in sys.argv if a.endswith('.cpp'))
            name = os.path.basename(source)
            open(name + '.started', 'w').close()
            other = {'a.cpp': 'b.cpp', 'b.cpp': 'a.cpp'}[name] + '.started'
            end = time.time() + 5
            while not os.path.exists(other) and time.time() < end:
                time.sleep(0.01)
            if not os.path.exists(other):
                sys.exit('error: alone')
            if name == 'b.cpp':
                sys.exit('error: a mistake')
            """)
        repo = Repo({'a.cpp': 'int a;\n', 'b.cpp': 'int b;\n'})
        build = tempfile.mkdtemp()
        try:
            with open(os.path.join(build, 'compiler.py'), 'w') as f:
                f.write(compiler)
            sources = [os.path.join(os.path.realpath(repo.path), n) for n in ('a.cpp', 'b.cpp')]
            with open(os.path.join(build, 'compile_commands.json'), 'w') as f:
                json.dump([dict(directory=build, file=source, arguments=[sys.executable, 'compiler.py', source])
                           for source in sources], f)
            results = commits.compile_staged(repo.path, os.path.join(build, 'export'), [build], ['a.cpp', 'b.cpp'])
            self.assertEqual([r[1:] for r in results],
                             [('a.cpp', True, []), ('b.cpp', False, ['error: a mistake'])])
        finally:
            repo.close()
            shutil.rmtree(build)

    def test_a_header_stands_for_the_sources_that_include_it(self):
        export = tempfile.mkdtemp()
        try:
            files = (('a.h', 'int g();\n'), ('b.h', '#include "a.h"\n'), ('x.h', ''),
                     ('a.cpp', '#include "b.h"\nint f() { return g(); }\n'), ('c.cpp', '#include <x.h>\n'))
            for name, text in files:
                with open(os.path.join(export, name), 'w') as f:
                    f.write(text)
            self.assertEqual(commits.including_sources(export, ['a.cpp', 'c.cpp'], ['a.h']), ['a.cpp'])
        finally:
            shutil.rmtree(export)

    @unittest.skipUnless(shutil.which('c++'), 'no C++ compiler')
    def test_a_staged_broken_header_fails_its_sources(self):
        repo = Repo({'a.h': 'int g();\n', 'a.cpp': '#include "a.h"\nint f() { return g(); }\n'})
        build = tempfile.mkdtemp()
        try:
            source = os.path.join(os.path.realpath(repo.path), 'a.cpp')
            with open(os.path.join(build, 'compile_commands.json'), 'w') as f:
                json.dump([dict(directory=build, file=source, arguments=['c++', '-c', source, '-o', 'a.o'])], f)
            repo.write('a.h', 'int g(\n')
            commits.stage(repo.path, 'a.h')
            results = commits.compile_staged(repo.path, os.path.join(build, 'export'), [build], ['a.h'])
            self.assertEqual([(src, ok) for _, src, ok, _ in results], [('a.cpp', False)])
        finally:
            repo.close()
            shutil.rmtree(build)


FAKE_COMMIT = '''
import subprocess, sys
# Stands in for a commit: records the message file and the staged diff, then unstages
log, message = sys.argv[1], sys.argv[2]
staged = subprocess.run(['git', 'diff', '--cached', '--no-color'], capture_output=True, text=True).stdout
with open(log, 'a') as f:
    f.write('== ' + open(message).readline() + staged)
subprocess.run(['git', 'reset', '-q'])
'''


class Plan(unittest.TestCase):
    def setUp(self):
        self.repo = Repo({'a.cpp': SOURCE, 'b.h': 'int b;\n'})
        self.dir = tempfile.mkdtemp()
        self.log = os.path.join(self.dir, 'log')
        fake = os.path.join(self.dir, 'fake_commit.py')
        with open(fake, 'w') as f:
            f.write(FAKE_COMMIT)
        self.env = os.environ.get('UEFITOOL_COMMIT_CMD')
        os.environ['UEFITOOL_COMMIT_CMD'] = '%s -I %s %s' % (sys.executable, fake, self.log)

    def tearDown(self):
        if self.env is None:
            os.environ.pop('UEFITOOL_COMMIT_CMD', None)
        else:
            os.environ['UEFITOOL_COMMIT_CMD'] = self.env
        self.repo.close()
        shutil.rmtree(self.dir)

    def plan(self, commits_):
        for i, _ in enumerate(commits_, 1):
            with open(os.path.join(self.dir, '%d.txt' % i), 'w') as f:
                f.write('Commit %d\n\nBody.\n' % i)
        path = os.path.join(self.dir, 'plan.json')
        with open(path, 'w') as f:
            json.dump(dict(commits=[dict(message='%d.txt' % i, stage=s, compile=[])
                                    for i, s in enumerate(commits_, 1)]), f)
        return commits.load_plan(path)

    def test_commit_command_gets_the_message_file(self):
        self.assertEqual(commits.commit_command('/m.txt')[-1], '/m.txt')
        del os.environ['UEFITOOL_COMMIT_CMD']
        self.assertEqual(commits.commit_command('/m.txt'), ['git', 'commit', '-q', '-F', '/m.txt'])

    def test_each_commit_stages_its_own_hunks(self):
        self.repo.write('a.cpp', SOURCE.replace('return 1;', 'return 10;').replace('return 2;', 'return 20;'))
        self.repo.write('b.h', 'int b = 2;\n')
        plan = self.plan([[dict(file='a.cpp', text='return 10', count=1)],
                          [dict(file='a.cpp', func='second', count=1), dict(file='b.h')]])
        lines = []
        commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lines.append)
        log = read(self.log)
        first, second = log.split('== Commit 2')
        self.assertIn('+    return 10;', first)
        self.assertNotIn('return 20', first)
        self.assertIn('+    return 20;', second)
        self.assertIn('+int b = 2;', second)

    def test_dry_run_stops_after_one_commit(self):
        self.repo.write('b.h', 'int b = 2;\n')
        plan = self.plan([[dict(file='b.h')], [dict(file='a.cpp')]])
        commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), dry_run=True, log=lambda _: 0)
        self.assertFalse(os.path.exists(self.log))
        self.assertEqual(self.repo.staged('b.h'), 'int b = 2;\n')

    def test_simulate_stages_every_commit_and_resets_the_index(self):
        self.repo.write('a.cpp', SOURCE.replace('return 1;', 'return 10;'))
        self.repo.write('b.h', 'int b = 2;\n')
        plan = self.plan([[dict(file='b.h')], [dict(file='a.cpp')]])
        lines = []
        commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), simulate=True,
                         log=lines.append)
        self.assertFalse(os.path.exists(self.log))
        self.assertEqual(git(self.repo.path, 'diff', '--cached', '--name-only'), '')
        self.assertTrue(any(l.startswith('== 2') for l in lines))
        # Each commit's own diffstat, to check its message against
        second = lines[[l.startswith('== 2') for l in lines].index(True):]
        self.assertTrue(any(l.startswith('  | a.cpp') for l in second))
        self.assertFalse(any(l.startswith('  | b.h') for l in second))

    def test_a_file_staged_whole_and_again_later_is_refused(self):
        # The whole file would carry the later commit's change into the earlier one
        self.repo.write('b.h', 'int b = 3;\n')
        plan = self.plan([[dict(file='b.h')], [dict(file='b.h')]])
        with self.assertRaisesRegex(ValueError, 'b.h is staged whole in commit 1 and again in commit 2'):
            commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda _: 0)
        self.assertEqual(git(self.repo.path, 'diff', '--cached', '--name-only'), '')
        between = os.path.join(self.dir, 'b.h.1')
        with open(between, 'w') as f:
            f.write('int b = 2;\n')
        plan[0]['stage'][0]['from'] = between
        commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda _: 0)
        first, second = read(self.log).split('== Commit 2')
        self.assertIn('+int b = 2;', first)
        self.assertIn('+int b = 3;', second)

    def test_staged_changes_before_a_commit_stop_the_plan(self):
        self.repo.write('b.h', 'int b = 2;\n')
        git(self.repo.path, 'add', 'b.h')
        plan = self.plan([[dict(file='b.h')]])
        with self.assertRaisesRegex(RuntimeError, 'already has staged changes'):
            commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda _: 0)

    def test_trailing_whitespace_stops_the_plan(self):
        self.repo.write('b.h', 'int b = 2; \n')
        plan = self.plan([[dict(file='b.h')]])
        with self.assertRaisesRegex(RuntimeError, 'whitespace'):
            commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda _: 0)

    def test_last_stops_after_that_commit(self):
        self.repo.write('a.cpp', SOURCE.replace('return 1;', 'return 10;'))
        self.repo.write('b.h', 'int b = 2;\n')
        plan = self.plan([[dict(file='b.h')], [dict(file='a.cpp')]])
        commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda _: 0, last=1)
        log = read(self.log)
        self.assertIn('+int b = 2;', log)
        self.assertNotIn('Commit 2', log)

    def test_delete_step_stages_the_removal(self):
        os.remove(os.path.join(self.repo.path, 'b.h'))
        plan = self.plan([[dict(file='b.h', delete=True)]])
        lines = []
        commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lines.append)
        self.assertIn('deleted file mode', read(self.log))
        self.assertIn('  removed 1 of 1 hunks of b.h', lines)

    def test_a_removed_file_without_delete_is_named_with_the_way_out(self):
        os.remove(os.path.join(self.repo.path, 'b.h'))
        plan = self.plan([[dict(file='b.h')]])
        with self.assertRaisesRegex(ValueError, r'b\.h \(commit 1, removed: stage that with "delete": true\)'):
            commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda _: 0)

    def test_a_staged_index_names_reset_and_delete(self):
        git(self.repo.path, 'rm', '-q', 'b.h')
        self.repo.write('a.cpp', SOURCE + 'int z;\n')
        plan = self.plan([[dict(file='a.cpp')]])
        with self.assertRaisesRegex(RuntimeError, r'git reset -q.*"delete": true'):
            commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda _: 0)

    def test_staged_sources_leave_out_removals(self):
        self.repo.write('c.cpp', 'int c;\n')
        git(self.repo.path, 'add', 'c.cpp')
        git(self.repo.path, 'rm', '-q', 'b.h')
        self.assertEqual(commits.staged_sources(self.repo.path), ['c.cpp'])
        self.assertEqual(commits.staged_removals(self.repo.path), ['b.h'])

    def test_missing_files_stop_the_plan_before_staging(self):
        # A typo in the second commit's path must not leave the first commit made
        self.repo.write('b.h', 'int b = 2;\n')
        plan = self.plan([[dict(file='b.h')], [dict(file='a.hpp'), dict(file='c.h', delete=True)]])
        with self.assertRaisesRegex(ValueError, r'a\.hpp \(commit 2\), c\.h \(commit 2, not in the index\)'):
            commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda _: 0)
        self.assertFalse(os.path.exists(self.log))
        self.assertEqual(git(self.repo.path, 'diff', '--cached', '--name-only'), '')

    def test_a_source_that_no_build_compiles_stops_the_plan(self):
        # A slip in a name of "compile" let a source go in that didn't compile
        build, source = os.path.join(self.dir, 'plain'), os.path.join(os.path.realpath(self.repo.path), 'a.cpp')
        os.mkdir(build)
        with open(os.path.join(build, 'compile_commands.json'), 'w') as f:
            json.dump([dict(directory=build, file=source, arguments=['true'])], f)
        self.repo.write('a.cpp', SOURCE.replace('return 1;', 'return 10;'))
        self.repo.write('new.cpp', 'int n;\n')
        plan = self.plan([[dict(file='a.cpp'), dict(file='new.cpp')]])

        def run():
            git(self.repo.path, 'reset', '-q')
            commits.run_plan(self.repo.path, plan, [build], os.path.join(self.dir, 'export'), log=lambda _: 0)
        plan[0]['compile'] = ['a.cpp', 'aa.cpp']
        with self.assertRaisesRegex(RuntimeError, r'^aa\.cpp is in none of the builds plain'):
            run()
        del plan[0]['compile']
        with self.assertRaisesRegex(RuntimeError, r'^new\.cpp is in none of the builds plain'):
            run()
        self.assertFalse(os.path.exists(self.log))
        plan[0]['compile'] = ['a.cpp']
        run()
        self.assertIn('+int n;', read(self.log))

    def test_a_message_too_wide_stops_the_plan_before_staging(self):
        self.repo.write('b.h', 'int b = 2;\n')
        self.repo.write('a.cpp', SOURCE.replace('return 1;', 'return 10;'))
        plan = self.plan([[dict(file='b.h')], [dict(file='a.cpp')]])
        with open(plan[1]['message'], 'a') as f:
            f.write('w' * 73 + '\n')
        with self.assertRaises(ValueError) as stopped:
            commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda line: None)
        self.assertIn('2.txt: line 4 has 73 characters', str(stopped.exception))
        self.assertEqual(git(self.repo.path, 'diff', '--cached', '--name-only'), '')
        self.assertFalse(os.path.exists(self.log))

    def test_unwritable_export_folder_stops_the_plan(self):
        locked = os.path.join(self.dir, 'locked')
        os.mkdir(locked, 0o500)
        self.repo.write('b.h', 'int b = 2;\n')
        plan = self.plan([[dict(file='b.h')]])
        try:
            with self.assertRaisesRegex(RuntimeError, 'cannot write the export folder'):
                commits.run_plan(self.repo.path, plan, [], os.path.join(locked, 'export'), log=lambda _: 0)
        finally:
            os.chmod(locked, 0o700)
        self.assertEqual(git(self.repo.path, 'diff', '--cached', '--name-only'), '')

    def test_from_version_with_lines_the_working_tree_lacks_warns(self):
        # An in-between version written before another change to the file brings old lines back
        self.repo.write('a.cpp', SOURCE.replace('return 1;', 'return 10;').replace('return 2;', 'return 20;'))
        between = os.path.join(self.dir, 'a.cpp.1')
        with open(between, 'w') as f:
            f.write(SOURCE.replace('return 1;', 'return 10;').replace('return 2;', 'return 99;'))
        self.assertEqual(commits.stale_lines(self.repo.path, 'a.cpp', between), ['    return 99;'])
        with open(between, 'w') as f:
            f.write(SOURCE.replace('return 1;', 'return 10;'))
        self.assertEqual(commits.stale_lines(self.repo.path, 'a.cpp', between), [])
        plan = self.plan([[dict(file='a.cpp', **{'from': between})], [dict(file='a.cpp')]])
        lines = []
        commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lines.append)
        self.assertFalse(any('warning' in l for l in lines))

    @unittest.skipUnless(lint.clang_format_tools(), 'no clang-format')
    def test_staged_lines_clang_format_would_change_stop_the_plan(self):
        self.repo.close()
        self.repo = Repo({'.clang-format': 'BasedOnStyle: WebKit\n', 'common/c.cpp': 'int  old ;\nint c;\n'})
        self.repo.write('common/c.cpp', 'int  old ;\nint  c ;\n')
        plan = self.plan([[dict(file='common/c.cpp')]])
        with self.assertRaisesRegex(RuntimeError, 'clang-format would change, in common/c.cpp'):
            commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda _: 0)
        git(self.repo.path, 'reset', '-q')
        self.repo.write('common/c.cpp', 'int  old ;\nint c = 2;\n')
        commits.run_plan(self.repo.path, plan, [], os.path.join(self.dir, 'export'), log=lambda _: 0)


if __name__ == '__main__':
    unittest.main()
