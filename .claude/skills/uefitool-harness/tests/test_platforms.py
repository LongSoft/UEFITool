"""Tests of platforms.py: CI's jobs on local machines. Run: harness.py selftest"""
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import platforms  # noqa: E402
from platforms import Allowed, Config, ConfigError, Job, LogWarning, Machine, Place, Result, Step  # noqa: E402

WORKFLOW = ('name: CI\non:\n  push:\njobs:\n\n  job_a:\n    runs-on: x\n    steps:\n      - run: a  \n\n'
            '  job_b:\n    steps:\n      - run: b\n\n#  job_c:\n#    steps:\n')


class Workflow(unittest.TestCase):
    def test_job_blocks_run_from_their_key_to_the_next(self):
        blocks = platforms.job_blocks(WORKFLOW)
        self.assertEqual(sorted(blocks), ['job_a', 'job_b'])
        self.assertIn('- run: a', blocks['job_a'])
        self.assertNotIn('job_b', blocks['job_a'])
        # A job that is commented out is no job, and isn't part of the one in front of it either
        self.assertNotIn('job_c', blocks['job_b'])

    def test_trailing_spaces_dont_change_a_fingerprint(self):
        self.assertEqual(platforms.fingerprint('a  \nb\n\n'), platforms.fingerprint('a\nb'))
        self.assertNotEqual(platforms.fingerprint('a\nb'), platforms.fingerprint('a\nc'))

    def test_a_changed_job_and_one_without_steps_here_are_found(self):
        jobs = {'job_a': Job('bash', {}, [], 'stale'), 's390x_system': Job('bash', {}, [], None)}
        self.assertEqual(platforms.drift(WORKFLOW, jobs), (['job_a'], ['job_b']))
        current = platforms.fingerprint(platforms.job_blocks(WORKFLOW)['job_a'])
        jobs['job_a'] = Job('bash', {}, [], current)
        self.assertEqual(platforms.drift(WORKFLOW, jobs), ([], ['job_b']))

    def test_a_job_with_a_token_of_ci_needs_no_steps_here(self):
        key = platforms.SERVICE_JOBS[0]
        workflow = WORKFLOW.replace('job_b', key)
        self.assertEqual(platforms.drift(workflow, {}), ([], ['job_a']))
        with tempfile.TemporaryDirectory() as logs:
            results = platforms.run_jobs(REPO, None, None, logs, {}, workflow, tree='0' * 40)
        self.assertEqual([(r.job, r.status, r.note) for r in results if r.job == key],
                         [(key, 'skipped', 'needs a token that only CI has')])


MACHINE = {'shell': 'bash', 'dir': '/w', 'run': ['bash', '@@script@@'],
           'copy': ['tar', '-x', '-C', '@@workspace@@']}


def config_file(directory, machines, places):
    path = os.path.join(directory, 'platforms.json')
    with open(path, 'w') as f:
        json.dump({'machines': machines, 'jobs': places}, f)
    return path


class ConfigFile(unittest.TestCase):
    JOBS = {'job_a': Job('bash', {}, [], 'x')}

    def test_a_missing_placeholder_names_the_job(self):
        with self.assertRaisesRegex(ConfigError, 'job_a: no value for @@qt@@'):
            platforms.fill('cmake -DQT=@@qt@@', {}, 'job_a')
        self.assertEqual(platforms.fill('cmake -DQT=@@qt@@ @@qt@@', {'qt': '/q'}, 'job_a'), 'cmake -DQT=/q /q')

    def test_a_good_config_is_read(self):
        with tempfile.TemporaryDirectory() as d:
            config = platforms.load_config(config_file(d, {'vm': dict(MACHINE, values={'qt': '/q'})},
                                                       {'job_a': {'machine': 'vm', 'env': {'A': 'b'}}}), self.JOBS)
        self.assertEqual(config.machines['vm'].values, {'qt': '/q'})
        self.assertEqual(config.machines['vm'].host, 'vm')
        self.assertEqual(config.places['job_a'].machine, 'vm')
        self.assertEqual(config.places['job_a'].env, {'A': 'b'})

    def test_a_command_word_that_starts_with_a_tilde_is_a_path_here(self):
        machine = dict(MACHINE, run=['~/vm.py', 'run', '@@script@@'], up=['ssh', 'host', 'test -d ~/x', 'a~/b'])
        with tempfile.TemporaryDirectory() as d:
            path = config_file(d, {'vm': machine}, {'job_a': {'machine': 'vm'}})
            config = platforms.load_config(path, self.JOBS)
        self.assertEqual(config.machines['vm'].run, [os.path.expanduser('~/vm.py'), 'run', '@@script@@'])
        self.assertEqual(config.machines['vm'].up, ['ssh', 'host', 'test -d ~/x', 'a~/b'])
        self.assertEqual(config.machines['vm'].dir, '/w')

    def test_config_errors(self):
        cases = {
            'unknown machine': ({'vm': MACHINE}, {'job_a': {'machine': 'other'}}),
            'no run': ({'vm': {k: v for k, v in MACHINE.items() if k != 'run'}}, {'job_a': {'machine': 'vm'}}),
            'unknown shell': ({'vm': dict(MACHINE, shell='cmd')}, {'job_a': {'machine': 'vm'}}),
            'unknown job': ({'vm': MACHINE}, {'job_z': {'machine': 'vm'}}),
            'start without stop': ({'vm': dict(MACHINE, start=['true'])}, {'job_a': {'machine': 'vm'}}),
            'a folder named like the tree': ({'vm': dict(MACHINE, dir='/w/UEFITool/x')},
                                             {'job_a': {'machine': 'vm'}}),
            'a folder named like the tree in another case': ({'vm': dict(MACHINE, dir='C:\\w\\uefitool')},
                                                             {'job_a': {'machine': 'vm'}}),
            # The folder goes into remote shell commands as it is, where a space would split it
            'a folder with a space': ({'vm': dict(MACHINE, dir='/var/tmp/my dir')}, {'job_a': {'machine': 'vm'}}),
            'a folder with a shell character': ({'vm': dict(MACHINE, dir='/w/$(x)')},
                                                {'job_a': {'machine': 'vm'}}),
            # Wrong types are config errors too, not a traceback halfway through a run
            'machines as a list': ([MACHINE], {'job_a': {'machine': 'vm'}}),
            'a machine that is a string': ({'vm': 'linux'}, {'job_a': {'machine': 'vm'}}),
            'a job that is a string': ({'vm': MACHINE}, {'job_a': 'vm'}),
            'a number in the values of a machine': ({'vm': dict(MACHINE, values={'qt': 6})},
                                                    {'job_a': {'machine': 'vm'}}),
            'a number in the values of a job': ({'vm': MACHINE},
                                                {'job_a': {'machine': 'vm', 'values': {'qt': 6}}}),
            'a number in env': ({'vm': MACHINE}, {'job_a': {'machine': 'vm', 'env': {'A': 1}}}),
            'env as a list': ({'vm': MACHINE}, {'job_a': {'machine': 'vm', 'env': ['A']}}),
            # A name goes into the script as it is, as in export NAME= and $env:NAME =
            'an env name with a space': ({'vm': MACHINE}, {'job_a': {'machine': 'vm', 'env': {'A B': 'x'}}}),
            'an env name with a shell character': ({'vm': MACHINE},
                                                   {'job_a': {'machine': 'vm', 'env': {'A;rm': 'x'}}}),
        }
        for name, (machines, places) in cases.items():
            with self.subTest(name), tempfile.TemporaryDirectory() as d:
                with self.assertRaises(ConfigError):
                    platforms.load_config(config_file(d, machines, places), self.JOBS)

    def test_a_config_that_isnt_an_object_is_an_error(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'platforms.json')
            with open(path, 'w') as f:
                f.write('[]')
            with self.assertRaises(ConfigError):
                platforms.load_config(path, self.JOBS)


class Scripts(unittest.TestCase):
    def test_powershell_steps_fail_like_on_the_runner(self):
        job = Job('powershell', {}, [Step('Build', 'build', 'cmake --build .')], 'x')
        files = platforms.job_files(job, {'workspace': 'C:/w'}, {})
        lines = files['steps/01.ps1'].lstrip('\ufeff').strip().splitlines()
        self.assertEqual(lines[0], "$ErrorActionPreference = 'stop'")
        self.assertIn('cmake --build .', lines)
        self.assertEqual(lines[-1], 'if ((Test-Path -LiteralPath variable:\\LASTEXITCODE)) { exit $LASTEXITCODE }')
        self.assertIn("'C:/w/build'", files['job.ps1'])

    def test_a_powershell_step_whose_folder_is_missing_fails(self):
        # As in CI and the bash steps. Push-Location alone only writes an error, and the step runs in the job's
        # folder
        job = Job('powershell', {}, [Step('Build', 'build', 'cmake --build .')], 'x')
        script = platforms.job_files(job, {'workspace': 'C:/w'}, {})['job.ps1']
        check = script.find('Test-Path -LiteralPath $folder -PathType Container')
        enter = script.find('Push-Location -LiteralPath $folder')
        self.assertTrue(0 <= check < enter)
        self.assertIn('Write-Output "== failed $name"; exit 1', script[check:enter])

    def test_powershell_scripts_start_with_a_byte_order_mark(self):
        # Windows PowerShell reads a script without one in the ANSI code page, which garbles a value like grüße
        job = Job('powershell', {}, [Step('Build', 'build', 'cmake --build .')], 'x')
        files = platforms.job_files(job, {'workspace': 'C:/w'}, {})
        self.assertEqual(sorted(name for name, text in files.items() if text.startswith('\ufeff')),
                         ['job.ps1', 'steps/01.ps1'])
        files = platforms.job_files(job._replace(shell='bash'), {'workspace': '/w'}, {})
        self.assertEqual([name for name, text in files.items() if text.startswith('\ufeff')], [])

    def test_powershell_quotes_of_every_kind_are_escaped(self):
        # PowerShell also takes the typographic quotes for quotes, so they are escaped like the plain ones
        self.assertEqual(platforms.powershell_word("it\u2019s \u2018a\u201b \u201a'"),
                         "'it\u2019\u2019s \u2018\u2018a\u201b\u201b \u201a\u201a'''")
        self.assertEqual(platforms.double_quoted('say \u201chi\u201d \u201e"', 'powershell'),
                         '"say `\u201chi`\u201d `\u201e`""')
        self.assertEqual(platforms.double_quoted('say \u201chi\u201d "', 'bash'), '"say \u201chi\u201d \\""')

    def test_bash_steps_run_in_their_folder_and_stop_at_the_first_failure(self):
        job = Job('bash', {'GREETING': 'hi'}, [Step('First', 'build', 'pwd; echo "$GREETING $PLACE"; @@stop@@'),
                                               Step('Second', 'build', 'echo second')], 'x')
        with tempfile.TemporaryDirectory() as w:
            w = os.path.realpath(w)
            os.makedirs(os.path.join(w, 'build'))
            for stop, ok in (('true', True), ('false', False)):
                files = platforms.job_files(job, {'workspace': w, 'stop': stop}, {'PLACE': 'here'})
                for name, text in files.items():
                    os.makedirs(os.path.dirname(os.path.join(w, name)), exist_ok=True)
                    with open(os.path.join(w, name), 'w') as f:
                        f.write(text)
                r = subprocess.run(['bash', os.path.join(w, 'job.sh')], capture_output=True, text=True)
                self.assertIn(os.path.join(w, 'build') + '\nhi here\n', r.stdout)
                self.assertEqual('== step Second' in r.stdout, ok)
                self.assertEqual('== failed First' in r.stdout, not ok)
                self.assertEqual(r.stdout.rstrip().endswith('== job ok'), ok)
                self.assertEqual(r.returncode == 0, ok)


class Warnings(unittest.TestCase):
    def test_warnings_of_each_compiler_are_found_once(self):
        log = ('/w/UEFITool/common/a.cpp:3:5: warning: unused [-Wunused-variable]\n'
               '/w/UEFITool/common/a.cpp:3:5: warning: unused [-Wunused-variable]\n'
               'C:/w/UEFITool/UEFITool/b.cpp:7: warning: odd\n'
               '  C:\\w\\UEFITool\\common\\third-party\\brotli\\dec\\bit_reader.c(29): warning C4028: formal '
               'parameter 1 different from declaration [C:\\w\\build\\x.vcxproj]\n'
               'LINK : warning LNK4098: defaultlib conflicts\n'
               "ld: warning: ignoring duplicate libraries: '/q/a.a'\n"
               'a line that mentions a warning: but is none\n')
        self.assertEqual([(w.path, w.line, w.key) for w in platforms.find_warnings(log)],
                         [('common/a.cpp', 3, '-Wunused-variable'), ('UEFITool/b.cpp', 7, 'warning'),
                          ('common/third-party/brotli/dec/bit_reader.c', 29, 'C4028'), ('', 0, 'LNK4098'),
                          ('', 0, 'ld: ignoring duplicate libraries')])

    def test_each_kind_of_linker_message_is_a_warning_of_its_own(self):
        # A linker message has no place, so its kind is in the key, and the allow list can name one kind
        log = ("ld: warning: ignoring duplicate libraries: '/q/a.a', '/q/b.a'\n"
               "ld: warning: ignoring duplicate libraries: '/q/c.a'\n"
               'ld: warning: ignoring file /q/d.a, building for macOS-arm64 but attempting to link with file '
               'built for macOS-x86_64\n')
        warnings = platforms.find_warnings(log)
        self.assertEqual([(w.key, w.text) for w in warnings],
                         [('ld: ignoring duplicate libraries', "'/q/a.a', '/q/b.a'"),
                          ('ld: ignoring file /q/d.a, building for macOS-arm64 but attempting to link with file '
                           'built for macOS-x86_64', '')])
        allowed = [Allowed(('job',), '', 'ld: ignoring duplicate libraries', '')]
        self.assertEqual([platforms.allowed_by(w, 'job', allowed) is not None for w in warnings], [True, False])

    def test_a_linker_message_that_names_a_file_first_is_keyed_by_the_message(self):
        # GNU ld names the file after the word warning, so two messages about one file are two kinds
        log = ('/usr/bin/ld: warning: x.o: missing .note.GNU-stack section implies executable stack\n'
               '/usr/bin/ld: warning: x.o: requires executable stack\n'
               "ld: warning: ignoring duplicate libraries: '/q/a.a'\n")
        self.assertEqual([(w.key, w.text) for w in platforms.find_warnings(log)],
                         [('ld: missing .note.GNU-stack section implies executable stack', 'x.o'),
                          ('ld: requires executable stack', 'x.o'),
                          ('ld: ignoring duplicate libraries', "'/q/a.a'")])

    def test_warnings_without_a_place_are_found_too(self):
        # Compiler drivers, MSVC's command line and linkers of any name or folder print warnings without a place
        cases = [
            ("clang: warning: argument unused during compilation: '-pthread' [-Wunused-command-line-argument]",
             '-Wunused-command-line-argument'),
            ("cc1plus: warning: command-line option '-Wno-x' is valid for C/ObjC but not for C++",
             "command-line option '-Wno-x' is valid for C/ObjC but not for C++"),
            ("cl : command line warning D9025: overriding '/W3' with '/W4' [C:\\w\\build\\x.vcxproj]", 'D9025'),
            ('/usr/bin/s390x-linux-gnu-ld: warning: creating DT_TEXTREL in a PIE',
             'ld: creating DT_TEXTREL in a PIE'),
            ("/usr/bin/ld: libx.a(y.o): warning: the use of `tmpnam' is dangerous, better use `mkstemp'",
             "ld: the use of `tmpnam' is dangerous, better use `mkstemp'"),
            ('C:\\Program Files\\mingw64\\bin/../x86_64-w64-mingw32/bin/ld.exe: warning: cannot find entry '
             'symbol mainCRTStartup', 'ld: cannot find entry symbol mainCRTStartup'),
        ]
        for line, key in cases:
            with self.subTest(line):
                self.assertEqual([(w.path, w.line, w.key) for w in platforms.find_warnings(line + '\n')],
                                 [('', 0, key)])
        others = ('-- Check for working CXX compiler: /usr/bin/c++ - skipped\n'
                  '[ 15%] Building CXX object common/CMakeFiles/x.dir/warning.cpp.o\n'
                  'ld: 2 duplicate symbols for architecture arm64\n')
        self.assertEqual(platforms.find_warnings(others), [])

    def test_a_path_in_another_case_is_the_same_file(self):
        # MSVC prints some paths in lower case, and Windows' paths are the same file in any case
        log = ('C:\\w\\job\\UEFITool\\common\\third-party\\brotli\\dec\\bit_reader.c(29): warning C4028: formal '
               'parameter 1 different from declaration\n'
               'c:/w/job/uefitool/common/third-party/brotli/dec/bit_reader.c(29): warning C4028: formal '
               'parameter 1 different from declaration\n'
               'c:/w/job/uefitool/common/lzma/a.c(3): warning C4100: unused\n')
        warnings = platforms.find_warnings(log)
        self.assertEqual([(w.path, w.line, w.key) for w in warnings],
                         [('common/third-party/brotli/dec/bit_reader.c', 29, 'C4028'),
                          ('common/lzma/a.c', 3, 'C4100')])
        allowed = [Allowed(('job',), 'common/LZMA/*.c', 'C4100', '')]
        self.assertIsNotNone(platforms.allowed_by(warnings[1], 'job', allowed))

    def test_only_listed_warnings_are_allowed(self):
        warning = LogWarning('common/a.c', 29, 'C4028', '')
        allowed = [Allowed(('job',), 'common/a.c', 'C4028', '')]
        self.assertIsNotNone(platforms.allowed_by(warning, 'job', allowed))
        self.assertIsNone(platforms.allowed_by(warning, 'other_job', allowed))
        self.assertIsNone(platforms.allowed_by(warning._replace(key='C4029'), 'job', allowed))
        self.assertIsNone(platforms.allowed_by(warning._replace(path='common/b.c'), 'job', allowed))


ROOT_COMMIT = ('tree %s\nauthor Test <test@example.invalid> 0 +0000\n'
               'committer Test <test@example.invalid> 0 +0000\n\nbase\n')
RUNNER_WORKFLOW = 'jobs:\n  job_a:\n    steps:\n      - run: echo hi\n'


def git(repo, *args, data=None):
    return subprocess.run(['git', '-C', repo] + list(args), input=data, capture_output=True, text=True,
                          check=True).stdout


class Runner(unittest.TestCase):
    """Jobs run on a machine that is this computer, from a throwaway repository"""

    def setUp(self):
        self.dir = os.path.realpath(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dir)
        self.repo = os.path.join(self.dir, 'repo')
        os.makedirs(os.path.join(self.repo, '.github', 'workflows'))
        with open(os.path.join(self.repo, 'README'), 'w') as f:
            f.write('the tree\n')
        with open(os.path.join(self.repo, '.github', 'workflows', 'main.yml'), 'w') as f:
            f.write(RUNNER_WORKFLOW)
        git(self.repo, 'init', '-q')
        git(self.repo, 'add', '-A')
        tree = git(self.repo, 'write-tree').strip()
        commit = git(self.repo, 'hash-object', '-t', 'commit', '-w', '--stdin', data=ROOT_COMMIT % tree).strip()
        git(self.repo, 'update-ref', 'HEAD', commit)
        self.logs = os.path.join(self.dir, 'logs')
        self.current = platforms.fingerprint(platforms.job_blocks(RUNNER_WORKFLOW)['job_a'])

    def marker(self, name):
        return os.path.join(self.dir, name)

    def machine(self, **changes):
        fields = dict(name='here', shell='bash', run=['bash', '--noprofile', '--norc', '@@script@@'],
                      copy=['sh', '-c', 'rm -rf "$0" && mkdir -p "$0" && tar -x -C "$0"', '@@workspace@@'],
                      dir=os.path.join(self.dir, 'machine'), up=None, start=None, stop=None, values={})
        fields.update(changes)
        return Machine(**fields)

    def run_job(self, command, machine=None, fingerprint=None):
        jobs = {'job_a': Job('bash', {}, [Step('Hello', 'UEFITool', command)], fingerprint or self.current)}
        config = Config({'here': machine or self.machine()}, {'job_a': Place('here', {}, {})})
        results = platforms.run_jobs(self.repo, None, config, self.logs, jobs, RUNNER_WORKFLOW)
        self.assertEqual([r.job for r in results], ['job_a'])
        return results[0]

    def log(self):
        with open(os.path.join(self.logs, 'job_a.log'), encoding='utf-8') as f:
            return f.read()

    def test_windows_gets_the_line_ends_of_a_checkout_there(self):
        names = ['README', 'common/guids.csv', 'common/utef/examples/tree.utef']
        os.makedirs(os.path.join(self.repo, 'common', 'utef', 'examples'))
        for name in names[1:]:
            with open(os.path.join(self.repo, name), 'w', newline='') as f:
                f.write('a line\n')
        shutil.copy(os.path.join(REPO, '.gitattributes'), self.repo)
        git(self.repo, 'add', '-A')
        tree = git(self.repo, 'write-tree').strip()
        for script, windows_ends in (('job.sh', []), ('job.ps1', ['README'])):
            archive = platforms.tree_archive(self.repo, tree, {script: ''})
            with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
                texts = {name: tar.extractfile('UEFITool/' + name).read() for name in names}
            # The programs' tests compare the bytes of the other two
            self.assertEqual([name for name in names if b'\r\n' in texts[name]], windows_ends, script)

    def test_a_job_runs_on_its_machine_and_passes(self):
        result = self.run_job('echo hi; cat README')
        self.assertEqual(result.status, 'ok')
        self.assertEqual(platforms.exit_status([result]), 0)
        log = self.log()
        self.assertIn('hi\nthe tree\n', log)
        self.assertIn('== job ok', log)

    def test_a_warning_that_isnt_allowed_fails_the_job(self):
        result = self.run_job("echo 'UEFITool/common/a.cpp:1:1: warning: x [-Wx]'")
        self.assertEqual((result.status, result.warnings, result.allowed), ('failed', 1, 0))
        self.assertIn('common/a.cpp:1 -Wx', self.log())
        self.assertEqual(platforms.exit_status([result]), 1)

    def test_a_linker_message_is_listed_by_its_kind(self):
        result = self.run_job("echo 'ld: warning: ignoring duplicate libraries: a.a'; "
                              "echo 'ld: warning: dylib was built for newer macOS'")
        self.assertEqual(result.warnings, 2)
        self.assertIn('\nld: ignoring duplicate libraries: a.a\nld: dylib was built for newer macOS\n', self.log())

    def test_a_job_without_a_machine_is_skipped_and_doesnt_fail_the_run(self):
        jobs = {'job_a': Job('bash', {}, [Step('Hello', 'UEFITool', 'echo hi')], self.current)}
        results = platforms.run_jobs(self.repo, None, None, self.logs, jobs, RUNNER_WORKFLOW)
        self.assertEqual([r.status for r in results], ['skipped'])
        self.assertEqual(platforms.exit_status(results), 0)
        self.assertIn('1 skipped (not verified)', platforms.summary(results))

    def test_a_machine_that_doesnt_answer_fails_its_jobs(self):
        result = self.run_job('echo hi', self.machine(run=['false']))
        self.assertEqual(result.status, 'failed')
        result = self.run_job('echo hi', self.machine(run=['no-such-program-here']))
        self.assertEqual(result.status, 'failed')
        self.assertIn('no-such-program-here', result.note)
        result = self.run_job('echo hi', self.machine(start=['false'], stop=['touch', self.marker('stopped')]))
        self.assertEqual(result.status, 'failed')
        self.assertIn('start', result.note)
        self.assertFalse(os.path.exists(self.marker('stopped')))

    def test_a_machine_is_stopped_only_when_this_run_started_it(self):
        start, stop = ['touch', self.marker('started')], ['touch', self.marker('stopped')]
        self.assertEqual(self.run_job('echo hi', self.machine(up=['true'], start=start, stop=stop)).status, 'ok')
        self.assertFalse(os.path.exists(self.marker('started')) or os.path.exists(self.marker('stopped')))
        self.assertEqual(self.run_job('echo hi', self.machine(up=['false'], start=start, stop=stop)).status, 'ok')
        self.assertTrue(os.path.exists(self.marker('started')) and os.path.exists(self.marker('stopped')))

    def run_two(self, commands, hosts, parallel):
        """The status of a job on each of two machines, with the time they have to wait for each other"""
        workflow = 'jobs:\n  job_a:\n    a\n  job_b:\n    b\n'
        prints = {key: platforms.fingerprint(block) for key, block in platforms.job_blocks(workflow).items()}
        keys = ['job_a', 'job_b']
        jobs = {key: Job('bash', {}, [Step('One', 'UEFITool', command)], prints[key])
                for key, command in zip(keys, commands)}
        machines = {key: self.machine(name=key, host=host, dir=os.path.join(self.dir, key))
                    for key, host in zip(keys, hosts)}
        config = Config(machines, {key: Place(key, {}, {}) for key in keys})
        told = []
        results = platforms.run_jobs(self.repo, None, config, self.logs, jobs, workflow, told.append, parallel)
        self.assertEqual(sorted(r.job for r in told), keys)
        return [r.status for r in results]

    # Tells the other job that this one runs, and fails when the other doesn't within five seconds
    MEET = 'touch %s; for i in $(seq 50); do [ -e %s ] && exit 0; sleep 0.1; done; exit 1'

    def test_machines_of_different_hosts_work_side_by_side(self):
        a, b = self.marker('a'), self.marker('b')
        commands = [self.MEET % (a, b), self.MEET % (b, a)]
        self.assertEqual(self.run_two(commands, ['one', 'two'], None), ['ok', 'ok'])

    def test_fewer_machines_work_at_once_when_asked(self):
        first, second = self.marker('first'), self.marker('second')
        commands = ['sleep 0.5; touch ' + first, 'test -e %s && touch %s' % (first, second)]
        self.assertEqual(self.run_two(commands, ['one', 'two'], 1), ['ok', 'ok'])

    def test_a_second_run_on_the_same_machines_is_refused(self):
        path = os.path.join(self.dir, 'machines.json')
        with open(path, 'w') as f:
            f.write('{}')
        # Another process, as a second run is one, that stops by itself should the test fail
        code = ('import sys, time; sys.path.insert(0, sys.argv[1]); import platforms\n'
                'with platforms.only_run(sys.argv[2]):\n    print("runs", flush=True); sys.stdin.read()')
        scripts = os.path.dirname(os.path.abspath(platforms.__file__))
        with subprocess.Popen([sys.executable, '-B', '-c', code, scripts, path], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, text=True) as other:
            self.assertEqual(other.stdout.readline(), 'runs\n')
            with self.assertRaisesRegex(ConfigError, 'another run uses these machines'):
                with platforms.only_run(path):
                    pass
            other.stdin.close()
            other.wait(10)
        # Its end frees the machines, however it ended
        with platforms.only_run(path):
            pass
        with platforms.only_run(None):
            pass

    def test_machines_of_one_host_take_turns(self):
        # Two systems in one virtual machine share its memory
        first, second = self.marker('first'), self.marker('second')
        commands = ['sleep 0.5; touch ' + first, 'test -e %s && touch %s' % (first, second)]
        self.assertEqual(self.run_two(commands, ['same', 'same'], 2), ['ok', 'ok'])

    def test_the_working_tree_can_run_in_place_of_the_commit(self):
        with open(os.path.join(self.repo, 'README'), 'w') as f:
            f.write('changed\n')
        with open(os.path.join(self.repo, 'new'), 'w') as f:
            f.write('new\n')
        index = os.path.join(self.repo, '.git', 'index')
        with open(index, 'rb') as f:
            before = f.read()
        tree = platforms.working_tree(self.repo)
        self.assertEqual(git(self.repo, 'show', tree + ':README'), 'changed\n')
        self.assertEqual(git(self.repo, 'show', tree + ':new'), 'new\n')
        # Neither the index nor the branch know of it
        with open(index, 'rb') as f:
            self.assertEqual(f.read(), before)
        self.assertEqual(git(self.repo, 'show', 'HEAD:README'), 'the tree\n')

    def test_a_changed_job_is_not_run(self):
        result = self.run_job('touch %s' % self.marker('ran'), fingerprint='stale')
        self.assertEqual(result.status, 'changed')
        self.assertFalse(os.path.exists(self.marker('ran')))
        self.assertEqual(platforms.exit_status([result]), 1)

    def test_a_missing_value_stops_the_run_before_any_machine_starts(self):
        # A run takes hours, so a value that the last job lacks must not cost the jobs before it
        workflow = RUNNER_WORKFLOW + '  job_b:\n    steps:\n      - run: echo b\n'
        blocks = platforms.job_blocks(workflow)
        jobs = {'job_a': Job('bash', {}, [Step('A', 'UEFITool', 'touch %s' % self.marker('ran'))],
                             platforms.fingerprint(blocks['job_a'])),
                'job_b': Job('bash', {}, [Step('B', 'UEFITool', 'echo @@qt@@')],
                             platforms.fingerprint(blocks['job_b']))}
        machine = self.machine(up=['false'], start=['touch', self.marker('started')], stop=['true'])
        config = Config({'here': machine}, {key: Place('here', {}, {}) for key in jobs})
        with self.assertRaisesRegex(ConfigError, 'job_b, step B: no value for @@qt@@'):
            platforms.run_jobs(self.repo, None, config, self.logs, jobs, workflow)
        self.assertFalse(os.path.exists(self.marker('started')))
        self.assertFalse(os.path.exists(self.marker('ran')))

    def test_a_job_on_a_machine_of_another_shell_stops_the_run(self):
        jobs = {'job_a': Job('powershell', {}, [Step('Hello', 'UEFITool', 'echo hi')], self.current)}
        config = Config({'here': self.machine()}, {'job_a': Place('here', {}, {})})
        with self.assertRaisesRegex(ConfigError, 'job_a: its steps are powershell, machine here runs bash'):
            platforms.run_jobs(self.repo, None, config, self.logs, jobs, RUNNER_WORKFLOW)

    def test_output_that_isnt_utf8_is_read(self):
        self.assertEqual(self.run_job("printf 'a\\377b\\n'").status, 'ok')
        self.assertIn('a\ufffdb', self.log())

    def test_the_last_marker_is_needed(self):
        result = self.run_job('echo hi', self.machine(run=['sh', '-c', 'echo partial; echo bash: not found']))
        self.assertEqual(result.status, 'failed')
        # What the script said last tells why it ended, such as a shell the machine lacks
        self.assertIn('bash: not found', result.note)

    def test_a_script_that_ends_early_without_output_says_only_how(self):
        result = self.run_job('echo hi', self.machine(run=['sh', '-c', 'exit 3']))
        self.assertEqual(result.note, 'the script ended early (exit 3)')

    def test_ci_jobs_that_arent_here_fail_the_run(self):
        results = platforms.run_jobs(self.repo, None, None, self.logs, {}, RUNNER_WORKFLOW)
        self.assertEqual([(r.job, r.status) for r in results], [('job_a', 'not mirrored')])
        self.assertEqual(platforms.exit_status(results), 1)
        self.assertIn('not mirrored', platforms.result_line(results[0]))


class Report(unittest.TestCase):
    def test_a_result_line_gives_the_warnings_and_how_many_are_allowed(self):
        line = platforms.result_line
        self.assertIn('ok: warnings 0', line(Result('job_a', 'ok', 0, 0, '/l/a.log', '')))
        self.assertIn('ok: warnings 5, all allowed', line(Result('job_a', 'ok', 5, 5, '/l/a.log', '')))
        self.assertIn('failed: warnings 3, none allowed (log: /l/b.log)',
                      line(Result('job_b', 'failed', 3, 0, '/l/b.log', '')))
        self.assertIn('failed: step Build failed; warnings 3, 2 allowed (log: /l/b.log)',
                      line(Result('job_b', 'failed', 3, 2, '/l/b.log', 'step Build failed')))
        self.assertIn('skipped: no machine in the config',
                      line(Result('job_c', 'skipped', 0, 0, None, 'no machine in the config')))

    def test_the_summary_counts_the_jobs_that_passed_out_of_all(self):
        statuses = ('ok', 'ok', 'failed', 'changed', 'skipped')
        results = [Result('job_%d' % i, status, 0, 0, None, '') for i, status in enumerate(statuses)]
        self.assertEqual(platforms.summary(results),
                         '2 of 5 jobs ok, 1 failed, 1 changed in CI, 1 skipped (not verified)')


REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..'))


class Mirror(unittest.TestCase):
    def test_every_ci_job_is_mirrored_and_up_to_date(self):
        with open(os.path.join(REPO, '.github', 'workflows', 'main.yml')) as f:
            self.assertEqual(platforms.drift(f.read(), platforms.JOBS), ([], []))


if __name__ == '__main__':
    unittest.main()
