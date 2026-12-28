"""Tests of steps.py and buildstate.py on a small repository of their own. Run: harness.py selftest"""
import contextlib
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import textwrap
import threading
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import buildstate  # noqa: E402
import steps  # noqa: E402

IDENTITY = {'GIT_%s_%s' % (who, what): 't@t' for who in ('AUTHOR', 'COMMITTER') for what in ('NAME', 'EMAIL')}


class Repository(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.folder)
        self.repo = os.path.join(self.folder, 'repo')
        saved = {n: os.environ.get(n) for n in list(IDENTITY) + ['UEFITOOL_COMMIT_CMD']}
        self.addCleanup(lambda: [os.environ.pop(n, None) if v is None else os.environ.update({n: v})
                                 for n, v in saved.items()])
        os.environ.update(IDENTITY)
        os.environ.pop('UEFITOOL_COMMIT_CMD', None)
        subprocess.run(['git', 'init', '-q', self.repo], check=True)
        self.write('common/one.cpp', 'int one = 1;\n')
        self.write('common/formats/two.cpp', 'int two = 2;\n')
        self.write('common/one.md', 'A document\n')
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'First')

    def write(self, path, text):
        target = os.path.join(self.repo, path)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        with open(target, 'w') as f:
            f.write(text)

    def read(self, path):
        with open(os.path.join(self.repo, path)) as f:
            return f.read()

    def git(self, *args):
        return subprocess.run(['git', '-C', self.repo] + list(args), stdout=subprocess.PIPE,
                              check=True).stdout.decode()


class BuildState(Repository):
    def test_files_beside_the_folders_that_a_build_reads_count_too(self):
        before = buildstate.source_hash(self.repo)
        for name in ('version.h', 'CMakeLists.txt', 'meson.build'):
            self.write(name, 'x')
            self.assertNotEqual(buildstate.source_hash(self.repo), before, name)
            before = buildstate.source_hash(self.repo)
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'Second')
        self.assertEqual(buildstate.source_hash_at(self.repo, 'HEAD'), before)

    def test_a_build_speaks_for_the_sources_it_was_made_from(self):
        build = os.path.join(self.folder, 'plain')
        os.makedirs(build)
        self.assertIn('not known', buildstate.problem(build, buildstate.source_hash(self.repo)))
        buildstate.write(build, buildstate.source_hash(self.repo), buildstate.head(self.repo))
        self.assertIsNone(buildstate.problem(build, buildstate.source_hash(self.repo)))
        self.write('common/formats/two.cpp', 'int two = 3;\n')
        self.assertIn(buildstate.head(self.repo)[:8], buildstate.problem(build, buildstate.source_hash(self.repo)))
        buildstate.forget(build)
        self.assertIn('not known', buildstate.problem(build, buildstate.source_hash(self.repo)))

    def test_new_and_renamed_sources_count_and_documents_do_not(self):
        before = buildstate.source_hash(self.repo)
        self.write('common/one.md', 'Another text\n')
        self.assertEqual(buildstate.source_hash(self.repo), before)
        self.write('common/three.cpp', '')
        added = buildstate.source_hash(self.repo)
        self.assertNotEqual(added, before)
        os.rename(os.path.join(self.repo, 'common/three.cpp'), os.path.join(self.repo, 'common/four.cpp'))
        self.assertNotIn(buildstate.source_hash(self.repo), (before, added))

    def test_a_commit_has_the_hash_its_checkout_had(self):
        first, commit = buildstate.source_hash(self.repo), buildstate.head(self.repo)
        self.write('common/one.cpp', 'int one = 7;\n')
        self.write('tests/new test.cpp', 'int three;\n')
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'Second')
        self.assertEqual(buildstate.source_hash_at(self.repo, commit), first)
        self.assertEqual(buildstate.source_hash_at(self.repo, 'HEAD'), buildstate.source_hash(self.repo))
        self.assertNotEqual(buildstate.source_hash_at(self.repo, 'HEAD'), first)
        self.assertIsNone(buildstate.source_hash_at(self.repo, 'nowhere'))

    def test_builds_have_common_sources_only_when_all_were_made_from_the_same(self):
        for kind, sources in (('plain', 'a'), ('qt', 'a'), ('san', 'b')):
            os.makedirs(os.path.join(self.folder, kind))
            buildstate.write(os.path.join(self.folder, kind), sources, 'c')
        self.assertEqual(buildstate.common_sources(self.folder, ['plain', 'qt']), 'a')
        self.assertIsNone(buildstate.common_sources(self.folder, ['plain', 'san']))
        self.assertIsNone(buildstate.common_sources(self.folder, ['plain', 'root']))


class Commit(Repository):
    def setUp(self):
        super().setUp()
        self.calls, self.failing = [], None
        saved = steps.harness_step
        self.addCleanup(lambda: setattr(steps, 'harness_step', saved))
        steps.harness_step = self.step
        self.message = os.path.join(self.folder, 'message.txt')
        with open(self.message, 'w') as f:
            f.write('Change one\n\nIt was 1.\n')

    def step(self, harness, *args):
        self.calls.append(' '.join(args))
        return (1, 'a finding') if args[0] == self.failing else (0, 'fine')

    def commit(self, files=(), move=False):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            steps.commit(self.repo, 'harness.py', self.message, files, move)
        return out.getvalue()

    def test_everything_changed_goes_in_after_the_steps(self):
        self.write('common/one.cpp', 'int one = 2;\n')
        self.write('common/new.cpp', 'int three = 3;\n')
        os.remove(os.path.join(self.repo, 'common/one.md'))
        self.git('mv', 'common/formats/two.cpp', 'common/formats/zwei.cpp')
        self.commit()
        self.assertEqual([c.split()[0] for c in self.calls], ['format', 'lint', 'build', 'unit'])
        self.assertEqual(self.git('status', '--porcelain'), '')
        self.assertEqual(self.git('log', '-1', '--format=%s').strip(), 'Change one')
        self.assertEqual(sorted(self.git('ls-files').split()),
                         ['common/formats/zwei.cpp', 'common/new.cpp', 'common/one.cpp'])

    def test_only_the_named_files_go_in_and_the_others_are_listed(self):
        self.write('common/one.cpp', 'int one = 2;\n')
        self.write('common/formats/two.cpp', 'int two = 3;\n')
        self.assertIn('left out: common/formats/two.cpp', self.commit(['common/one.cpp']))
        self.assertEqual(self.git('show', '--name-only', '--format=').split(), ['common/one.cpp'])

    def change_others(self):
        self.write('common/one.cpp', 'int one = 2;\n')
        self.write('common/formats/two.cpp', 'int two = 3;\n')
        self.write('common/new.cpp', 'int three = 3;\n')
        os.remove(os.path.join(self.repo, 'common/one.md'))

    def tree(self):
        found = {}
        for root, folders, names in os.walk(self.repo):
            folders[:] = [f for f in folders if f != '.git']
            for name in names:
                path = os.path.relpath(os.path.join(root, name), self.repo)
                found[path] = self.read(path)
        return found

    def test_the_steps_see_the_commit_alone_and_the_other_changes_come_back(self):
        # A finding in a file that isn't part of the commit stopped it, and a source it lacks went unseen
        self.change_others()
        changed, seen, step = self.tree(), [], self.step

        def look(harness, *args):
            seen.append(self.tree())
            return step(harness, *args)
        steps.harness_step = look
        self.commit(['common/one.cpp'])
        self.assertEqual(seen, [{'common/one.cpp': 'int one = 2;\n', 'common/formats/two.cpp': 'int two = 2;\n',
                                 'common/one.md': 'A document\n'}] * 4)
        self.assertEqual(self.tree(), changed)
        self.assertEqual(self.git('show', '--name-only', '--format=').split(), ['common/one.cpp'])

    def test_the_other_changes_come_back_after_a_failure_too(self):
        self.change_others()
        changed = self.tree()
        self.failing = 'lint'
        with self.assertRaises(steps.Stopped):
            self.commit(['common/one.cpp'])
        self.assertEqual(self.tree(), changed)

    def test_what_comes_back_is_newer_than_what_was_built_meanwhile(self):
        # With its old time, a build would take the object of the version at HEAD for current
        self.change_others()
        two = os.path.join(self.repo, 'common/formats/two.cpp')
        os.utime(two, (1000, 1000))
        self.commit(['common/one.cpp'])
        self.assertGreater(os.stat(two).st_mtime, 1000)

    def test_modes_and_links_come_back_as_they_were(self):
        self.write('common/one.cpp', 'int one = 2;\n')
        self.write('new.py', 'print()\n')
        script, link, dead, two = (os.path.join(self.repo, name) for name in
                                   ('new.py', 'link', 'dead', 'common/formats/two.cpp'))
        os.chmod(script, 0o755)
        os.symlink('new.py', link)
        os.symlink('nowhere', dead)
        # A link in place of a file of HEAD: nothing may be written through it
        os.remove(two)
        os.symlink('../../new.py', two)
        self.commit(['common/one.cpp'])
        self.assertEqual(os.stat(script).st_mode & 0o777, 0o755)
        self.assertEqual([os.readlink(path) for path in (link, dead, two)], ['new.py', 'nowhere', '../../new.py'])
        self.assertEqual(self.read('new.py'), 'print()\n')

    def test_a_file_staged_before_but_not_named_stops_the_commit(self):
        self.write('common/one.cpp', 'int one = 2;\n')
        self.write('common/formats/two.cpp', 'int two = 3;\n')
        self.git('add', 'common/formats/two.cpp')
        with self.assertRaises(steps.Stopped) as stopped:
            self.commit(['common/one.cpp'])
        self.assertIn('common/formats/two.cpp', str(stopped.exception))
        self.assertEqual(self.git('log', '-1', '--format=%s').strip(), 'First')

    def test_a_failing_step_stops_before_anything_is_staged(self):
        self.write('common/one.cpp', 'int one = 2;\n')
        self.failing = 'lint'
        with self.assertRaises(steps.Stopped):
            self.commit()
        self.assertEqual([c.split()[0] for c in self.calls], ['format', 'lint'])
        self.assertEqual(self.git('diff', '--cached', '--name-only'), '')
        self.assertEqual(self.git('log', '-1', '--format=%s').strip(), 'First')

    def test_a_bad_message_or_an_unchanged_file_stops_at_once(self):
        with self.assertRaises(steps.Stopped):
            self.commit(['common/one.cpp'])
        self.write('common/one.cpp', 'int one = 2;\n')
        with open(self.message, 'w') as f:
            f.write('Title\nno empty line\n\n' + 'x' * 73)
        with self.assertRaises(steps.Stopped) as stopped:
            self.commit()
        self.assertIn('line 4 has 73 characters', str(stopped.exception))
        self.assertIn('no empty line below the title', str(stopped.exception))
        self.assertEqual(self.calls, [])

    def test_a_move_leaves_the_shape_rules_out(self):
        self.write('common/one.cpp', 'int one = 2;\n')
        self.commit(move=True)
        self.assertIn('lint --no-shape', self.calls)


class Land(Repository):
    def land(self, failing=None, again=False):
        calls, self.commands = [], []

        def step(harness, *args):
            calls.append(args[0])
            self.commands.append(args)
            return (1, 'changed 3') if args[0] == failing else (0, 'fine')
        saved, steps.harness_step = steps.harness_step, step
        try:
            with contextlib.redirect_stdout(io.StringIO()) as out:
                steps.land(self.repo, 'harness.py', 'HEAD', os.path.join(self.folder, 'land.log'), again=again)
        finally:
            steps.harness_step = saved
            self.calls, self.out = calls, out.getvalue()

    def test_all_steps_run_and_the_sources_are_free_after_the_builds(self):
        self.land()
        self.assertIn('READY TO LAND', self.out)
        self.assertEqual(self.calls, ['format', 'lint', 'audit', 'selftest', 'build', 'unit', 'cli',
                                      'rebuild-check', 'replace-check', 'layout-check', 'tasks-check', 'gui-check',
                                      'check', 'ctest', 'ctest'])
        self.assertLess(self.out.index('unit --only wasm'), self.out.index('BUILDS DONE'))

    def test_the_build_with_the_classes_of_a_big_endian_host_is_built_and_its_suites_run_in_full(self):
        names = [name for group in steps.landing_steps('harness.py', 'main') for name, _ in group]
        built = next(n for n in names if n.startswith('build '))
        self.assertIn('lebytes', built.split()[-1].split(','))
        full = next(n for n in names if n.startswith('ctest ') and '--full' in n)
        self.assertIn('lebytes', full.split()[-1].split(','))
        self.assertIn('lebytes', steps.TEST_BUILDS.split(','))

    def test_the_builder_and_the_window_are_checked_with_what_was_built(self):
        _, outputs, _ = steps.landing_steps('harness.py', 'main')
        names = [name for name, _ in outputs]
        for command in ('rebuild-check', 'replace-check', 'layout-check --steps 24', 'tasks-check'):
            name = next(n for n in names if n.startswith(command + ' '))
            self.assertIn('--sets crafted,fuzzregress', name)
            self.assertIn('--as-built', name)
        self.assertIn('gui-check --as-built', names)
        self.assertIn('root', steps.LANDING_BUILDS.split(','))

    def test_after_a_finding_the_other_checks_run_but_the_long_suites_wait_for_the_fix(self):
        for failing in ('gui-check', 'check'):
            with self.assertRaises(steps.Stopped):
                self.land(failing)
            self.assertEqual(self.calls[-2:], ['gui-check', 'check'])
            self.assertNotIn('READY', self.out)

    def test_steps_that_remember_what_passed_are_told_to_run_again(self):
        self.land(again=True)
        told = {args[0] for args in self.commands if '--again' in args}
        self.assertEqual(told, {'check', 'ctest'})
        self.land()
        self.assertFalse([args for args in self.commands if '--again' in args])

    def test_a_failed_build_or_a_changed_tree_ends_it(self):
        with self.assertRaises(steps.Stopped):
            self.land('build')
        self.assertEqual(self.calls[-1], 'build')
        self.write('common/one.cpp', 'int one = 2;\n')
        with self.assertRaises(steps.Stopped):
            self.land()
        self.assertEqual(self.calls, [])


class CopiedSources(Repository):
    def test_a_copy_gets_what_differs_and_loses_what_is_gone(self):
        copy = os.path.join(self.folder, 'copy')
        self.write('common/new.cpp', 'int n;\n')
        steps.copy_sources(self.repo, copy)
        one = os.path.join(copy, 'common', 'one.cpp')
        os.utime(one, (1000, 1000))
        # What a stopped run left broken in the copy is put right, and a file that is the same keeps its time, or
        # each run would build everything anew
        with open(os.path.join(copy, 'common', 'new.cpp'), 'w') as f:
            f.write('broken')
        os.remove(os.path.join(self.repo, 'common/formats/two.cpp'))
        steps.copy_sources(self.repo, copy)
        with open(os.path.join(copy, 'common', 'new.cpp')) as f:
            self.assertEqual(f.read(), 'int n;\n')
        self.assertEqual(os.stat(one).st_mtime, 1000)
        # The tests of a script can read any file of the repository
        self.assertFalse(os.path.exists(os.path.join(copy, 'common', 'one.md')))
        self.write('skill/scripts/three.py', 'THREE = 3\n')
        steps.copy_sources(self.repo, copy, buildstate.all_files(self.repo))
        for name in ('common/one.md', 'skill/scripts/three.py'):
            self.assertTrue(os.path.exists(os.path.join(copy, name)), name)
        self.assertFalse(os.path.exists(os.path.join(copy, 'common', 'formats', 'two.cpp')))


class Mutate(Repository):
    """The stand-in for the tests notices a variant of "one", and nothing else"""
    matching = 3

    def setUp(self):
        super().setUp()
        self.write('common/one.cpp', 'int one = 1;\nint limit = 5;\n')
        self.commands = []

    def run_tool(self, cmd, **kw):
        self.commands.append(cmd)
        text = self.read('common/one.cpp')
        failed = 'broken' in text if cmd[0] == 'cmake' else 'int one = 1;' not in text
        out = b'[doctest] test cases: %3d |' % self.matching
        return subprocess.CompletedProcess(cmd, int(failed), b'' if cmd[0] == 'cmake' else out)

    def test_the_tests_are_chosen_by_suite_too(self):
        cmd = steps.test_command('source', 'build', 'common/a.cpp', ['One*'], ['intel_fit*', 'utility'])
        self.assertEqual(cmd[1:], ['-tc=One*', '-ts=intel_fit*,utility'])
        with self.assertRaisesRegex(steps.Stopped, 'suites'):
            steps.test_command('source', 'build', 'scripts/a.py', [], ['intel_fit*'])

    def mutate(self, *variants, tests=('One*',)):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            faults = steps.parse_faults('common/one.cpp', variants)
            missed = steps.mutate([(self.repo, 'build')], faults, list(tests), 2, self.run_tool)
        return missed, out.getvalue()

    def test_each_variant_is_tried_alone_and_the_file_comes_back(self):
        missed, out = self.mutate('one = 1=>one = 2', 'limit = 5=>limit = 6', 'limit = 5=>broken')
        self.assertEqual(missed, ['limit = 5 => limit = 6', 'limit = 5 => broken'])
        self.assertIn('noticed', out)
        self.assertEqual(self.read('common/one.cpp'), 'int one = 1;\nint limit = 5;\n')

    def test_every_named_test_runs(self):
        self.mutate('one = 1=>one = 2', tests=['One*', 'Limits*'])
        self.assertIn('-tc=One*,Limits*', self.commands[1])

    def test_a_file_names_faults_in_several_sources(self):
        faults = [{'file': 'common/one.cpp', 'old': 'limit = 5', 'new': 'limit = 6', 'name': 'a higher limit'},
                  {'file': 'common/one.cpp', 'old': 'int one = 1;\n', 'new': ''}]
        self.write('faults.json', json.dumps(faults))
        read = steps.read_faults(os.path.join(self.repo, 'faults.json'))
        self.assertEqual(read, [steps.Fault('a higher limit', 'common/one.cpp', 'limit = 5', 'limit = 6'),
                                steps.Fault('int one = 1; => ', 'common/one.cpp', 'int one = 1;\n', '')])
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(steps.mutate([(self.repo, 'build')], read, [], 2, self.run_tool), ['a higher limit'])

    def test_a_file_of_faults_without_a_place_is_refused(self):
        self.write('faults.json', json.dumps([{'file': 'common/one.cpp', 'new': 'x'}]))
        with self.assertRaises(steps.Stopped):
            steps.read_faults(os.path.join(self.repo, 'faults.json'))

    def test_the_tests_must_exist_and_pass_before_anything_is_broken(self):
        # Without a test every variant counts as missed, and with one that always fails every variant as noticed
        self.matching = 0
        with self.assertRaises(steps.Stopped) as stopped:
            self.mutate('limit = 5=>limit = 6')
        self.assertIn('no test', str(stopped.exception))
        self.matching = 3
        self.write('common/one.cpp', 'int one = 7;\nint limit = 5;\n')
        with self.assertRaises(steps.Stopped) as stopped:
            self.mutate('limit = 5=>limit = 6')
        self.assertIn('before anything is broken', str(stopped.exception))

    def test_a_variant_that_never_ends_is_stopped_and_counts_as_noticed(self):
        # A loop that no longer moves on takes all memory there is before anybody looks
        run, limits = self.run_tool, []

        def endless(cmd, **kw):
            limits.append(kw.get('timeout'))
            if cmd[0] != 'cmake' and 'endless' in self.read('common/one.cpp'):
                raise subprocess.TimeoutExpired(cmd, kw['timeout'])
            return run(cmd, **kw)
        self.run_tool = endless
        missed, out = self.mutate('limit = 5=>endless', 'limit = 5=>limit = 6')
        self.assertEqual(missed, ['limit = 5 => limit = 6'])
        self.assertIn('endless', out)
        self.assertGreaterEqual(min(l for l in limits if l), 10)

    def test_faults_are_tried_at_once_in_copies_of_their_own(self):
        with tempfile.TemporaryDirectory() as folder:
            places = [tuple(os.path.join(folder, '%s-%d' % (kind, n)) for kind in ('source', 'build'))
                      for n in (1, 2)]
            for source, _ in places:
                os.makedirs(os.path.join(source, 'common'))
                shutil.copy(os.path.join(self.repo, 'common', 'one.cpp'), os.path.join(source, 'common'))
            both, broken = threading.Barrier(2, timeout=20), []

            def run_tool(cmd, **kw):
                source = cmd[2] if cmd[0] == 'cmake' else os.path.dirname(cmd[0])
                with open(os.path.join(source.replace('build', 'source'), 'common', 'one.cpp')) as f:
                    text = f.read()
                if cmd[0] != 'cmake' and text != 'int one = 1;\nint limit = 5;\n':
                    both.wait()  # Neither of the two goes on before the other one runs
                    broken.append(text)
                failed = cmd[0] != 'cmake' and 'one = 1' not in text
                return subprocess.CompletedProcess(cmd, int(failed), b'[doctest] test cases:   3 |')
            faults = steps.parse_faults('common/one.cpp', ['limit = 5=>limit = 6', 'one = 1=>one = 2'])
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(steps.mutate(places, faults, [], 2, run_tool), ['limit = 5 => limit = 6'])
            self.assertEqual(sorted(broken), ['int one = 1;\nint limit = 6;\n', 'int one = 2;\nint limit = 5;\n'])

    def test_a_script_is_tried_with_its_own_tests_and_without_a_build(self):
        self.write('skill/scripts/two.py', 'ONE = 1\nLIMIT = 5\n')
        self.write('skill/tests/test_two.py', textwrap.dedent('''\
            import os, sys, unittest
            sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
            import two


            class One(unittest.TestCase):
                def test_one(self):
                    self.assertEqual(two.ONE, 1)


            class Other(unittest.TestCase):
                def test_nothing(self):
                    pass


            if __name__ == '__main__':
                unittest.main()
            '''))
        faults = steps.parse_faults('skill/scripts/two.py', ['ONE = 1=>ONE = 2', 'LIMIT = 5=>LIMIT = 6'])
        for tests, expected in (([], ['LIMIT = 5 => LIMIT = 6']),
                                (['Other'], ['ONE = 1 => ONE = 2', 'LIMIT = 5 => LIMIT = 6'])):
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(steps.mutate([(self.repo, None)], faults, tests, 2), expected)
        with self.assertRaises(steps.Stopped):
            steps.mutate([(self.repo, None)], faults, ['Absent'], 2)
        self.assertEqual(self.read('skill/scripts/two.py'), 'ONE = 1\nLIMIT = 5\n')

    def test_a_place_must_be_there_once(self):
        for variant in ('absent=>x', 'n=>m', 'no arrow'):
            with self.assertRaises(steps.Stopped):
                self.mutate(variant)


if __name__ == '__main__':
    unittest.main()
