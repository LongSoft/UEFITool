"""CI's jobs on local machines: the build and test steps of every job of .github/workflows/main.yml, run on a
commit by `harness.py platforms`, so that what fails in CI fails here first.

- Jobs: CI's build and test steps are copied into JOBS, by their step names, with placeholders (@@name@@) where a
  machine differs from CI's runner. Steps that only set up the runner (getting Qt, actions, installing packages)
  are left to the machine, and packaging and uploads are left out. Each job keeps a fingerprint of its block in
  main.yml: when CI changes the job, it is reported as changed and not run until the copy is brought up to date.
- Machines: a local JSON file named by UEFITOOL_PLATFORMS says how to reach each machine and which jobs it runs.
  The repository holds no host, user or path of anyone's machines. references/setup.md describes the file.
- Results: a job is ok when every step passed and the log has no compiler warning that ALLOWED doesn't name.
  A job without a machine is skipped, which is never counted as passed.
"""
import collections
import contextlib
import fcntl
import fnmatch
import functools
import hashlib
import io
import json
import os
import re
import shlex
import subprocess
import tarfile
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor

# A step runs from a folder of the job's folder: 'UEFITool' is the tree, 'build' CI's ${{runner.workspace}}/build
Step = collections.namedtuple('Step', 'name directory command')
# shell is 'bash' or 'powershell'; env the job's env: of main.yml; fingerprint None for a job that CI doesn't have
Job = collections.namedtuple('Job', 'shell env steps fingerprint')
# Machines with the same host take turns, as they are systems in one computer and share its memory
Machine = collections.namedtuple('Machine', 'name shell run copy dir up start stop values host', defaults=(None,))
Place = collections.namedtuple('Place', 'machine values env')
Config = collections.namedtuple('Config', 'machines places')
LogWarning = collections.namedtuple('LogWarning', 'path line key text')
# A warning that a job may have: jobs it may have it in, a path pattern in the tree, its flag or code, and why
Allowed = collections.namedtuple('Allowed', 'jobs path key reason')
# status is ok, failed, changed, not mirrored or skipped; log the path of the job's log, or None
Result = collections.namedtuple('Result', 'job status warnings allowed log note')
# CI's jobs that need the project's token for a service on the web. Only CI has it, so they have no copy here
SERVICE_JOBS = ('check_coverity_quota', 'build_analyze_linux_coverity')

# CI's jobs, by their keys in main.yml: each step that builds or tests, by its name there, with its folder and its
# commands as CI has them. CI's ${{runner.workspace}} is @@workspace@@, and what CI's runners and the machines
# don't share, such as where Qt is, is a placeholder that the config fills. Windows steps all run in PowerShell,
# the cmd one through cmd /c; a step's own env: is set in front of its commands. When CI changes a job, the
# command reports it as changed and doesn't run it: copy its steps again, and put in the new fingerprint that
# `harness.py platforms --fingerprints` prints
TREE = 'UEFITool'


def static_tools(arch, target, file, emulator):
    """The steps of build_release_linux_tools for one processor. CI has a container for each one, and the machine
    has a folder with the libraries of each one instead. The emulator is empty where CI's runner needs none"""
    cross = ('CROSS="-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR={0} -DCMAKE_SYSROOT=/sysroot-{0} '
             '-DCMAKE_C_COMPILER=clang -DCMAKE_C_COMPILER_TARGET={0}-alpine-linux-musl '
             '-DCMAKE_CXX_COMPILER=clang++ -DCMAKE_CXX_COMPILER_TARGET={0}-alpine-linux-musl '
             '-DCMAKE_CROSSCOMPILING_EMULATOR={1}"\n'
             'STATIC="-static -fuse-ld=lld"\n').format(target, emulator)
    build, tests = 'build-' + arch, 'build-tests-' + arch
    return [
        Step('Build the command line tools (%s)' % arch, TREE, cross +
             'for tool in UEFIExtract UEFIBuild; do\n'
             '  cmake -S $tool -B %s/$tool $CROSS -DCMAKE_EXE_LINKER_FLAGS="$STATIC"\n'
             '  cmake --build %s/$tool --parallel 4\n'
             'done' % (build, build)),
        Step('Check that they are static and start (%s)' % arch, TREE,
             "file {0}/UEFIExtract/uefiextract | grep '{1}'\n"
             "file {0}/UEFIBuild/uefibuild | grep '{1}'\n"
             '{2} {0}/UEFIExtract/uefiextract --version\n'
             '{2} {0}/UEFIBuild/uefibuild --version'.format(build, file, emulator)),
        Step('Build unit tests (%s)' % arch, TREE, cross +
             'cmake -S tests -B %s $CROSS -DCMAKE_EXE_LINKER_FLAGS="$STATIC"\n'
             'cmake --build %s --parallel 4' % (tests, tests)),
        Step('Run unit tests (%s)' % arch, TREE, 'ctest --test-dir %s --output-on-failure' % tests),
    ]


JOBS = {
    'build_release_macos': Job('bash', {}, [
        Step('Create build directory', TREE, 'cmake -E make_directory @@workspace@@/build'),
        Step('Configure everything', 'build',
             'cmake -DCMAKE_PREFIX_PATH="@@qt@@" -DCMAKE_OSX_ARCHITECTURES="x86_64;arm64" '
             '-DCMAKE_OSX_DEPLOYMENT_TARGET="12.0" -DCMAKE_C_FLAGS="-gline-tables-only" '
             '-DCMAKE_CXX_FLAGS="-gline-tables-only" ../UEFITool'),
        Step('Build everything', 'build', 'cmake --build . --config Release --parallel 4'),
        Step('Configure unit tests', TREE, 'cmake -S tests -B @@workspace@@/build-tests'),
        Step('Build unit tests', TREE, 'cmake --build @@workspace@@/build-tests --parallel 4'),
        Step('Run unit tests', TREE, 'ctest --test-dir @@workspace@@/build-tests --output-on-failure'),
    ], 'f58f70ae2ae05a6c1317b475e4330c4c449679445c05a3a101615adaef6d2868'),
    'build_release_linux': Job('bash', {}, [
        Step('Create build directory', TREE, 'cmake -E make_directory @@workspace@@/build'),
        Step('Configure everything', 'build', 'cmake ../UEFITool'),
        Step('Build everything', 'build', 'cmake --build . --config Release --parallel 4'),
        Step('Configure unit tests', TREE, 'cmake -S tests -B @@workspace@@/build-tests'),
        Step('Build unit tests', TREE, 'cmake --build @@workspace@@/build-tests --parallel 4'),
        Step('Run unit tests', TREE, 'ctest --test-dir @@workspace@@/build-tests --output-on-failure'),
        Step('Configure unit tests (Qt 6)', TREE,
             'cmake -S tests -B @@workspace@@/build-tests-qt -DUEFITOOL_TESTS_USE_QT=ON'),
        Step('Build unit tests (Qt 6)', TREE, 'cmake --build @@workspace@@/build-tests-qt --parallel 4'),
        Step('Run unit tests (Qt 6)', TREE,
             'QT_QPA_PLATFORM=offscreen ctest --test-dir @@workspace@@/build-tests-qt --output-on-failure'),
    ], '7d5ffd87a7216d18842577076980bdde752af0193357d336f54f31ded75209fc'),
    'build_release_linux_tools': Job(
        'bash', {}, static_tools('x64', 'x86_64', 'LSB.*x86-64.*statically linked', '@@x64_emulator@@')
        + static_tools('s390x', 's390x', 'MSB.*S/390.*statically linked', 'qemu-s390x'),
        '181c90ff5490103fe090931a3f2304a3df7e78e8ccc3782c85a9bd0c36cc3f3e'),
    # The one step of CI, without installing the packages and packing the programs
    'build_release_freebsd': Job('bash', {}, [
        Step('Build', TREE, "sh << 'EOF'\n"
                            'set -e\n'
                            'mkdir build\n'
                            'cd build\n'
                            'cmake ..\n'
                            'cmake --build . --parallel 4\n'
                            'cd ..\n'
                            'cmake -S tests -B build-tests\n'
                            'cmake --build build-tests --parallel 4\n'
                            'ctest --test-dir build-tests --output-on-failure\n'
                            'EOF'),
    ], '932396121d082d0fe26fee9d56ea3ae1df6afc4a8164d7b3d9be885b9abdd163'),
    'build_release_windows_32': Job('powershell', {'CL': '-MP'}, [
        Step('Create UEFIExtract build directory', TREE,
             'cmake -E make_directory @@workspace@@/build/UEFIExtract'),
        Step('Configure UEFIExtract', 'build/UEFIExtract',
             'cmake -G "Visual Studio 17 2022" -A Win32 -T "v141_xp" -DCMAKE_MSVC_RUNTIME_LIBRARY="MultiThreaded" '
             '../../UEFITool/UEFIExtract/'),
        Step('Build UEFIExtract', 'build/UEFIExtract', 'cmake --build . --config Release'),
        Step('Create UEFIBuild build directory', TREE,
             'cmake -E make_directory @@workspace@@/build/UEFIBuild'),
        Step('Configure UEFIBuild', 'build/UEFIBuild',
             'cmake -G "Visual Studio 17 2022" -A Win32 -T "v141_xp" -DCMAKE_MSVC_RUNTIME_LIBRARY="MultiThreaded" '
             '../../UEFITool/UEFIBuild/'),
        Step('Build UEFIBuild', 'build/UEFIBuild', 'cmake --build . --config Release'),
        Step('Create UEFITool build directory', TREE, 'cmake -E make_directory @@workspace@@/build/UEFITool'),
        Step('Configure UEFITool', 'build/UEFITool', '@@qt5@@/bin/qmake.exe -tp vc ../../UEFITool/UEFITool/'),
        Step('Build UEFITool', 'build/UEFITool',
             'cmd /c "call `"@@vcvars32@@`" && '
             'msbuild -t:Rebuild -p:PlatformToolset=v141_xp;Configuration=Release"'),
        Step('Create unit tests build directory', TREE, 'cmake -E make_directory @@workspace@@/build/tests'),
        Step('Configure unit tests', 'build/tests',
             'cmake -G "Visual Studio 17 2022" -A Win32 -T "v141_xp" ../../UEFITool/tests/'),
        Step('Build unit tests', 'build/tests', 'cmake --build . --config Release --parallel 4'),
        Step('Run unit tests', 'build/tests', 'ctest -C Release --output-on-failure'),
    ], '2a9fa40375a87db6382e41cded14b0d020f2fdb30f27c46499f8845f5841e709'),
    'build_release_windows_64': Job('powershell', {'CL': '-MP'}, [
        Step('Create build directory', TREE, 'cmake -E make_directory @@workspace@@/build'),
        Step('Configure everything', 'build',
             'cmake -DCMAKE_PREFIX_PATH="@@qt@@" -DCMAKE_MSVC_RUNTIME_LIBRARY="MultiThreaded" -A x64 ../UEFITool'),
        Step('Build everything', 'build', 'cmake --build . --config Release'),
        Step('Create unit tests build directory', TREE, 'cmake -E make_directory @@workspace@@/build/tests'),
        Step('Configure unit tests', 'build/tests', 'cmake -A x64 ../../UEFITool/tests/'),
        Step('Build unit tests', 'build/tests', 'cmake --build . --config Release --parallel 4'),
        Step('Run unit tests', 'build/tests', 'ctest -C Release --output-on-failure'),
    ], 'ed92e58101e8abd396c665d83f77b50a5c89fe18c60b0c440eb80cec79cd6ecd'),
    'build_test_linux_meson': Job('bash', {}, [
        Step('Configure build', TREE, 'mkdir build-meson && meson ./build-meson'),
        Step('Build everything', TREE, 'ninja -C build-meson'),
        Step('Configure unit tests (Qt 5)', TREE,
             'cmake -S tests -B build-tests-qt5 -DUEFITOOL_TESTS_USE_QT=ON -DUEFITOOL_TESTS_QT_MAJOR=5'),
        Step('Build unit tests (Qt 5)', TREE, 'cmake --build build-tests-qt5 --parallel 4'),
        Step('Run unit tests (Qt 5)', TREE,
             'QT_QPA_PLATFORM=offscreen ctest --test-dir build-tests-qt5 --output-on-failure'),
    ], '378f6f1366e0a5ed82ca85b1cbe3c5255d6680d8b041baf9362335d1c23384b9'),
    'build_release_linux_s390x': Job('bash', {
        'CROSS': '-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=s390x '
                 '-DCMAKE_C_COMPILER=s390x-linux-gnu-gcc -DCMAKE_CXX_COMPILER=s390x-linux-gnu-g++',
        'EMULATOR': '-DCMAKE_CROSSCOMPILING_EMULATOR=qemu-s390x;-L;/usr/s390x-linux-gnu',
        'QT_QPA_PLATFORM': 'offscreen',
    }, [
        Step('Build everything', TREE, 'cmake -S . -B build $CROSS\n'
                                       'cmake --build build --parallel 4'),
        Step('Check that UEFITool is big-endian and starts', TREE,
             "file build/UEFITool/uefitool | grep 'MSB.*S/390'\n"
             'timeout 20 qemu-s390x -L /usr/s390x-linux-gnu build/UEFITool/uefitool || test $? -eq 124'),
        Step('Configure unit tests', TREE, 'cmake -S tests -B build-tests $CROSS "$EMULATOR"'),
        Step('Build unit tests', TREE, 'cmake --build build-tests --parallel 4'),
        Step('Run unit tests', TREE, 'ctest --test-dir build-tests --output-on-failure'),
        Step('Configure unit tests (Qt 6)', TREE,
             'cmake -S tests -B build-tests-qt -DUEFITOOL_TESTS_USE_QT=ON $CROSS "$EMULATOR"'),
        Step('Build unit tests (Qt 6)', TREE, 'cmake --build build-tests-qt --parallel 4'),
        Step('Run unit tests (Qt 6)', TREE, 'ctest --test-dir build-tests-qt --output-on-failure'),
    ], '76d90dc9a27ec8a87ef5d64eda4d7bb3f01337ec22109cfd292cc66ff65b67c5'),
    # Qt and its compiler come from install-qt-action in CI: the config puts them on the PATH
    'build_test_windows_mingw': Job('powershell', {}, [
        Step('Build everything', TREE, 'cmake -G "MinGW Makefiles" -B build .\n'
                                       'cmake --build build --parallel 4'),
        Step('Configure unit tests', TREE, 'cmake -G "MinGW Makefiles" -S tests -B build-tests'),
        Step('Build unit tests', TREE, 'cmake --build build-tests --parallel 4'),
        Step('Run unit tests', TREE, 'ctest --test-dir build-tests --output-on-failure'),
        Step('Configure unit tests (Qt 6)', TREE,
             'cmake -G "MinGW Makefiles" -S tests -B build-tests-qt -DUEFITOOL_TESTS_USE_QT=ON'),
        Step('Build unit tests (Qt 6)', TREE, 'cmake --build build-tests-qt --parallel 4'),
        Step('Run unit tests (Qt 6)', TREE, "$env:QT_QPA_PLATFORM = 'offscreen'\n"
                                            'ctest --test-dir build-tests-qt --output-on-failure'),
    ], '6802fb9a200ef221ac92e2248a85f6872f9b55446cae40e3e2be6c72ee4ad3c1'),
    'build_test_linux_fuzzer': Job('bash', {}, [
        Step('Create build directory', TREE, 'cmake -E make_directory @@workspace@@/build'),
        Step('Configure everything', 'build',
             'CC=/usr/bin/clang CXX=/usr/bin/clang++ cmake -DUEFITOOL_TESTS_FUZZ=ON -DUEFITOOL_TESTS_SANITIZE=ON '
             '../UEFITool/tests'),
        Step('Build everything', 'build', 'cmake --build . --parallel 4'),
    ], '2d198254530495ba2043a37884142ebc44773a8c83610c3fd4e2e1159ee06d64'),
    # Not one of CI's: both test builds on a real big-endian system, built as releases are, where the cross job
    # only emulates one in user mode
    's390x_system': Job('bash', {}, [
        Step('Configure unit tests', TREE, 'cmake -S tests -B build-nonqt -G Ninja -DCMAKE_BUILD_TYPE=Release'),
        Step('Build unit tests', TREE, 'cmake --build build-nonqt --parallel 4'),
        Step('Run unit tests', TREE, 'ctest --test-dir build-nonqt --output-on-failure'),
        Step('Configure unit tests (Qt 6)', TREE,
             'cmake -S tests -B build-qt -G Ninja -DCMAKE_BUILD_TYPE=Release -DUEFITOOL_TESTS_USE_QT=ON'),
        Step('Build unit tests (Qt 6)', TREE, 'cmake --build build-qt --parallel 4'),
        Step('Run unit tests (Qt 6)', TREE,
             'QT_QPA_PLATFORM=offscreen ctest --test-dir build-qt --output-on-failure'),
    ], None),
}

ALLOWED = [
    Allowed(('build_release_windows_32',), 'common/third-party/brotli/dec/bit_reader.c', 'C4028',
            "Brotli's own code declares a parameter const in one place and not in the other; the copy stays as "
            'upstream has it'),
    Allowed(('build_release_windows_32',), 'common/third-party/zstd/compress/zstd_compress.c', 'C4028',
            "Zstandard's own code declares a parameter const in one place and not in the other; the copy stays as "
            'upstream has it'),
    Allowed(('build_release_windows_32',), 'common/third-party/brotli/dec/bit_reader.h', 'C4100',
            "Qt 5's qmake turns this warning on, and Brotli uses the parameter only in 64-bit builds; the copy "
            'stays as upstream has it'),
    Allowed(('build_release_windows_32',), 'common/third-party/brotli/enc/hash_longest_match_quickly_inc.h',
            'C4189', "Qt 5's qmake turns this warning on, and only some of the variants Brotli builds from this "
            'header read the variable; the copy stays as upstream has it'),
    Allowed(('build_release_macos',), '', 'ld: ignoring duplicate libraries',
            "Qt's static CMake package names some plugin libraries twice when it links them; the linker uses "
            'each once'),
]

SHELLS = ('bash', 'powershell')
PLACEHOLDER = re.compile(r'@@([A-Za-z0-9_]+)@@')
FOLDER = re.compile(r'^[A-Za-z0-9_./:\\-]+$')
ENV_NAME = re.compile(r'^[A-Za-z_][A-Za-z0-9_]*$')
JOB_KEY = re.compile(r'^  ([A-Za-z_][\w-]*):\s*$')


class ConfigError(Exception):
    pass


def job_blocks(workflow):
    """Each job of a workflow with the text of its block: from its key, indented by two spaces under jobs:, to the
    next key or the next line at the left edge, such as a job that is commented out"""
    blocks, key, lines, in_jobs = {}, None, [], False
    for line in workflow.split('\n'):
        if not in_jobs:
            in_jobs = line.rstrip() == 'jobs:'
            continue
        m = JOB_KEY.match(line)
        ends = m or (line[:1] not in ('', ' '))
        if ends and key:
            blocks[key] = '\n'.join(lines)
            key, lines = None, []
        if m:
            key = m.group(1)
        if key:
            lines.append(line)
    if key:
        blocks[key] = '\n'.join(lines)
    return blocks


def fingerprint(block):
    """The SHA-256 of a job's block, without trailing spaces and blank lines at its ends"""
    text = '\n'.join(line.rstrip() for line in block.split('\n')).strip('\n')
    return hashlib.sha256(text.encode()).hexdigest()


def drift(workflow, jobs):
    """(changed, not mirrored): jobs whose block in the workflow isn't the one they were copied from, and CI's jobs
    that jobs doesn't have, but for SERVICE_JOBS. A job without a fingerprint isn't one of CI's"""
    blocks = job_blocks(workflow)
    changed = [key for key, job in jobs.items() if job.fingerprint is not None
               and (key not in blocks or fingerprint(blocks[key]) != job.fingerprint)]
    return sorted(changed), sorted(key for key in blocks if key not in jobs and key not in SERVICE_JOBS)


def fill(text, values, where):
    """text with its placeholders replaced by their values. A placeholder without a value is a mistake of the
    config, named by where"""
    def value(m):
        if m.group(1) not in values:
            raise ConfigError('%s: no value for @@%s@@' % (where, m.group(1)))
        return values[m.group(1)]
    return PLACEHOLDER.sub(value, text)


def command_list(name, machine, key, required):
    """A command of a machine in the config: a list of strings, or None for an optional one that is missing"""
    command = machine.get(key)
    if command is None and not required:
        return None
    valid = isinstance(command, list) and command and all(isinstance(word, str) for word in command)
    if not valid:
        raise ConfigError('machine %s: %s must be a list of strings' % (name, key))
    # The commands run here, so a word that starts with ~/ is a path on this computer, and the config names no home
    return [os.path.expanduser(word) if word.startswith('~/') else word for word in command]


def object_of(value, what):
    """value when it is a JSON object, or a ConfigError that says what should be one"""
    if not isinstance(value, dict):
        raise ConfigError('%s must be an object' % what)
    return value


def strings_of(value, what):
    """A JSON object whose values are all strings, as a dict, or a ConfigError"""
    if not isinstance(value, dict) or not all(isinstance(item, str) for item in value.values()):
        raise ConfigError('%s must be an object of strings' % what)
    return dict(value)


def read_machine(name, machine):
    object_of(machine, 'machine %s' % name)
    if machine.get('shell') not in SHELLS:
        raise ConfigError('machine %s: shell must be one of %s' % (name, ', '.join(SHELLS)))
    folder = machine.get('dir')
    # The folder goes into the machine's shell commands as it is, so a space or a shell character would split it
    # or run something: rm -rf of a folder with a space empties two others
    if not isinstance(folder, str) or not FOLDER.match(folder):
        raise ConfigError('machine %s: dir must be a folder named with letters, digits and _ . / : \\ - only'
                          % name)
    # Warnings are found in the tree by its folder's name, in any case, as Windows' paths are
    if '/uefitool/' in (folder.replace('\\', '/') + '/').lower():
        raise ConfigError('machine %s: dir must not be in a folder named UEFITool' % name)
    start, stop = command_list(name, machine, 'start', False), command_list(name, machine, 'stop', False)
    if (start is None) != (stop is None):
        raise ConfigError('machine %s: start and stop go together' % name)
    return Machine(name, machine['shell'], command_list(name, machine, 'run', True),
                   command_list(name, machine, 'copy', True), folder, command_list(name, machine, 'up', False),
                   start, stop, strings_of(machine.get('values', {}), 'machine %s: values' % name),
                   machine.get('host', name))


def load_config(path, jobs):
    """The machines of the config file and the place of each job in it. jobs are the jobs there are"""
    with open(path) as f:
        data = object_of(json.load(f), 'the config')
    machines = {name: read_machine(name, machine)
                for name, machine in object_of(data.get('machines', {}), 'machines').items()}
    places = {}
    for key, place in object_of(data.get('jobs', {}), 'jobs').items():
        if key not in jobs:
            raise ConfigError('job %s: there is no such job' % key)
        if object_of(place, 'job %s' % key).get('machine') not in machines:
            raise ConfigError('job %s: no machine %s' % (key, place.get('machine')))
        env = strings_of(place.get('env', {}), 'job %s: env' % key)
        # The names go into the scripts as they are, as in export NAME= and $env:NAME =
        names = [name for name in env if not ENV_NAME.match(name)]
        if names:
            raise ConfigError('job %s: env names no variable: %s' % (key, ', '.join(names)))
        places[key] = Place(place['machine'], strings_of(place.get('values', {}), 'job %s: values' % key), env)
    return Config(machines, places)


def bash_word(text):
    return shlex.quote(text)


# PowerShell takes the typographic quotes for quotes too, single and double
POWERSHELL_SINGLE_QUOTES = "'\u2018\u2019\u201a\u201b"
POWERSHELL_DOUBLE_QUOTES = '"\u201c\u201d\u201e'


def powershell_word(text):
    """text as a single-quoted PowerShell string, where a quote of any kind is doubled"""
    return "'%s'" % ''.join(c + c if c in POWERSHELL_SINGLE_QUOTES else c for c in text)


def double_quoted(text, shell):
    """A value in double quotes, so that it can name variables of the shell, such as a PATH it adds to"""
    if shell == 'bash':
        return '"%s"' % text.replace('"', '\\"')
    return '"%s"' % ''.join('`' + c if c in POWERSHELL_DOUBLE_QUOTES else c for c in text)


def job_files(job, values, env, where='job'):
    """The scripts of a job, by their names in the job's folder: job.sh or job.ps1, which runs the steps in order,
    each in a shell of its own from its folder, and stops at the first that fails, and one file per step.
    values fill the placeholders (workspace is the job's folder), env adds environment variables to the job's"""
    workspace = values['workspace']
    variables = dict(job.env)
    variables.update(env)
    files = {}
    if job.shell == 'bash':
        lines = ['cd %s || exit 1' % bash_word(workspace)]
        lines += ['export %s=%s' % (name, double_quoted(fill(value, values, where), 'bash'))
                  for name, value in sorted(variables.items())]
        lines.append('step() {\n'
                     '    echo "== step $1"\n'
                     '    (cd "$2" && bash --noprofile --norc -eo pipefail "$3") ||\n'
                     '        { echo "== failed $1"; exit 1; }\n'
                     '}')
    else:
        lines = ["$ErrorActionPreference = 'Continue'",
                 'Set-Location -LiteralPath %s' % powershell_word(workspace)]
        lines += ['$env:%s = %s' % (name, double_quoted(fill(value, values, where), 'powershell'))
                  for name, value in sorted(variables.items())]
        lines.append("$shell = 'powershell'\n"
                     "if (Get-Command pwsh -ErrorAction SilentlyContinue) { $shell = 'pwsh' }\n"
                     'function Step($name, $folder, $file) {\n'
                     '    Write-Output "== step $name"\n'
                     '    if (-not (Test-Path -LiteralPath $folder -PathType Container)) {\n'
                     '        Write-Output "no folder $folder"; Write-Output "== failed $name"; exit 1\n'
                     '    }\n'
                     '    Push-Location -LiteralPath $folder\n'
                     '    & $shell -NoProfile -ExecutionPolicy Bypass -File $file\n'
                     '    $code = $LASTEXITCODE\n'
                     '    Pop-Location\n'
                     '    if ($code -ne 0) { Write-Output "== failed $name"; exit 1 }\n'
                     '}')
    for number, step in enumerate(job.steps, 1):
        here = '%s, step %s' % (where, step.name)
        command = fill(step.command, values, here)
        folder = workspace + '/' + fill(step.directory, values, here)
        if job.shell == 'bash':
            name = 'steps/%02d.sh' % number
            files[name] = command + '\n'
            lines.append('step %s %s %s' % (bash_word(step.name), bash_word(folder),
                                            bash_word(workspace + '/' + name)))
        else:
            name = 'steps/%02d.ps1' % number
            # What CI's runner puts around a PowerShell step: it fails on an error, and on the last exit code
            files[name] = ("$ErrorActionPreference = 'stop'\n" + command + '\n'
                           'if ((Test-Path -LiteralPath variable:\\LASTEXITCODE)) { exit $LASTEXITCODE }\n')
            lines.append('Step %s %s %s' % (powershell_word(step.name), powershell_word(folder),
                                            powershell_word(workspace + '/' + name)))
    if job.shell == 'bash':
        lines.append("echo '== job ok'")
        files['job.sh'] = '\n'.join(lines) + '\n'
    else:
        lines.append("Write-Output '== job ok'")
        files['job.ps1'] = '\n'.join(lines) + '\n'
        # Windows PowerShell reads a script without a byte-order mark in the ANSI code page, which garbles a value
        # that isn't ASCII, and with one in UTF-8, as the files are written
        files = {name: '\ufeff' + text for name, text in files.items()}
    return files


# GCC, Clang and MinGW: path:line[:column]: warning: text [-Wflag]; MSVC: path(line[,column]): warning C1234: text
GCC_WARNING = re.compile(r'^\s*(?P<path>(?:[A-Za-z]:)?[^:\n]+?):(?P<line>\d+):(?:\d+:)? warning: (?P<text>.*?)'
                         r'(?: \[(?P<key>-W[^\]]+)\])?\s*$')
MSVC_WARNING = re.compile(r'^\s*(?P<path>.+?)\((?P<line>\d+)(?:,\d+)?\)\s*: warning (?P<key>C\d{4}): (?P<text>.*?)'
                          r'(?: \[[^\]]*\])?\s*$')
LINK_WARNING = re.compile(r'warning (?P<key>LNK\d{4}): (?P<text>.*?)(?: \[[^\]]*\])?\s*$')
# Warnings without a place: MSVC's command line, linkers and compiler drivers by any name and in any folder, such
# as a cross linker or MinGW's ld.exe in a folder with spaces. GNU ld may name the file before the word warning
CMDLINE_WARNING = re.compile(r'command line warning (?P<key>D\d{4}): (?P<text>.*?)(?: \[[^\]]*\])?\s*$')
TOOL_FOLDER = r'^(?:[A-Za-z]:)?(?:[^:\n]*[/\\])?(?:[\w.+-]*-)?'
LD_WARNING = re.compile(TOOL_FOLDER + r'(?:ld|ld64|lld|ld\.lld|ld\.gold|ld\.bfd)(?:\.exe)?: '
                        r'(?:(?P<file>(?:[A-Za-z]:)?[^:\n]+): )?warning: (?P<text>.*?)\s*$')
DRIVER_WARNING = re.compile(TOOL_FOLDER + r'(?:gcc|g\+\+|cc|c\+\+|cc1|cc1plus|clang|clang\+\+)(?:-\d+(?:\.\d+)*)?'
                            r'(?:\.exe)?: warning: (?P<text>.*?)(?: \[(?P<key>-W[^\]]+)\])?\s*$')
# MSVC prints some paths in lower case, and on Windows they are the same file in any case
IN_TREE = re.compile(r'(?:^|/)UEFITool/(.*)$', re.IGNORECASE)


def tree_path(path):
    """A path of the log as a path in the tree, when it is in the tree"""
    path = path.replace('\\', '/')
    m = IN_TREE.search(path)
    return m.group(1) if m else path


def warning_of(line):
    """The warning that a line of a log reports, or None"""
    m = MSVC_WARNING.match(line) or GCC_WARNING.match(line)
    if m:
        return LogWarning(tree_path(m.group('path')), int(m.group('line')), m.group('key') or 'warning',
                          m.group('text'))
    m = LINK_WARNING.search(line) or CMDLINE_WARNING.search(line)
    if m:
        return LogWarning('', 0, m.group('key'), m.group('text'))
    # A message without a place or a code has its kind in the key, what it says before its first colon: the allow
    # list names one kind, and different ones are found apart
    m = LD_WARNING.match(line)
    if m:
        kind, _, detail = m.group('text').partition(': ')
        # GNU ld may also name the file after the word warning. A message has spaces, a file name doesn't
        file = m.group('file')
        if file is None and detail and not any(c.isspace() for c in kind):
            file = kind
            kind, _, detail = detail.partition(': ')
        if file:
            detail = file + (': ' + detail if detail else '')
        return LogWarning('', 0, 'ld: ' + kind, detail)
    m = DRIVER_WARNING.match(line)
    if m and m.group('key'):
        return LogWarning('', 0, m.group('key'), m.group('text'))
    if m:
        kind, _, detail = m.group('text').partition(': ')
        return LogWarning('', 0, kind, detail)
    return None


def find_warnings(log):
    """The compiler's and linker's warnings in a log, each place and kind once, in the order they came"""
    found, seen = [], set()
    for line in log.split('\n'):
        warning = warning_of(line)
        if warning is None:
            continue
        place = (warning.path.lower(), warning.line, warning.key)
        if place not in seen:
            seen.add(place)
            found.append(warning)
    return found


def allowed_by(warning, job, allowed=ALLOWED):
    """The entry of the allow list that lets the job have the warning, or None"""
    path = warning.path.lower()
    matches = (a for a in allowed
               if job in a.jobs and a.key == warning.key and fnmatch.fnmatchcase(path, a.path.lower()))
    return next(matches, None)


# The statuses that fail a run. Skipped isn't one: a job without a machine says nothing either way
FAILING = ('failed', 'changed', 'not mirrored')
JOB_OK = '== job ok'


def working_tree(repo):
    """The tree of the files as they are on disk, new ones included, for git archive. It is written with an index
    of its own, so nothing is staged and no commit is made"""
    with tempfile.TemporaryDirectory() as folder:
        env = dict(os.environ, GIT_INDEX_FILE=os.path.join(folder, 'index'))
        for command in (['read-tree', 'HEAD'], ['add', '-A']):
            subprocess.run(['git', '-C', repo] + command, env=env, capture_output=True, check=True)
        return subprocess.run(['git', '-C', repo, 'write-tree'], env=env, capture_output=True, text=True,
                              check=True).stdout.strip()


@functools.lru_cache(maxsize=2)
def git_archive(repo, commit, for_windows):
    """The tree of a commit as a tar, with its files under UEFITool/, as in CI's checkout. On Windows that has the
    line ends of Windows in text files, unless .gitattributes says otherwise"""
    line_ends = 'core.autocrlf=' + ('true' if for_windows else 'false')
    command = ['git', '-C', repo, '-c', line_ends, 'archive', '--format=tar', '--prefix=UEFITool/', commit]
    return subprocess.run(command, capture_output=True, check=True).stdout


def tree_archive(repo, commit, files):
    """A tar of the tree of a commit and the files of a job, by their names in the job's folder"""
    out = io.BytesIO()
    with tarfile.open(fileobj=io.BytesIO(git_archive(repo, commit, 'job.ps1' in files))) as tree, \
            tarfile.open(fileobj=out, mode='w', format=tarfile.PAX_FORMAT) as tar:
        for member in tree.getmembers():
            tar.addfile(member, tree.extractfile(member) if member.isfile() else None)
        for name, text in sorted(files.items()):
            data = text.encode()
            info = tarfile.TarInfo(name)
            info.size, info.mode = len(data), 0o644
            tar.addfile(info, io.BytesIO(data))
    return out.getvalue()


def start_failure(what, command, error):
    return '%s: %s can\'t be started (%s)' % (what, command[0], error.strerror or error)


def call(what, command, data=None):
    """Runs a command of a machine to its end. None when it succeeded, otherwise why not"""
    try:
        r = subprocess.run(command, input=data, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except OSError as error:
        return start_failure(what, command, error)
    if r.returncode == 0:
        return None
    last = r.stdout.decode(errors='replace').strip().split('\n')[-1].strip()
    return '%s failed (exit %d)%s' % (what, r.returncode, ': ' + last if last else '')


def stream(command, log):
    """Runs a job's script, writing its output to the log line by line as it comes. (exit status, text), or
    (None, why it couldn't start). Output in the machine's code page is read with replacement characters"""
    try:
        proc = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT)
    except OSError as error:
        return None, start_failure('run', command, error)
    lines = []
    with proc.stdout:
        for raw in proc.stdout:
            line = raw.decode(errors='replace').rstrip('\r\n') + '\n'
            lines.append(line)
            log.write(line)
            log.flush()
    return proc.wait(), ''.join(lines)


def failed_step(text):
    return next((line[len('== failed '):].strip() for line in reversed(text.split('\n'))
                 if line.startswith('== failed ')), None)


def job_values(machine, place, key):
    values = dict(machine.values)
    values.update(place.values)
    values['workspace'] = machine.dir.rstrip('/\\') + '/' + key
    values['script'] = values['workspace'] + ('/job.sh' if machine.shell == 'bash' else '/job.ps1')
    return values


def prepared(key, job, machine, place):
    """(files, copy, run): the scripts of a job and the commands that copy and run them on its machine, with
    every placeholder filled. ConfigError when the config doesn't give what the job needs"""
    if job.shell != machine.shell:
        raise ConfigError('job %s: its steps are %s, machine %s runs %s'
                          % (key, job.shell, machine.name, machine.shell))
    values = job_values(machine, place, key)
    return (job_files(job, values, place.env, key), [fill(word, values, key) for word in machine.copy],
            [fill(word, values, key) for word in machine.run])


def machine_commands(machine):
    """(up, start, stop) of a machine with their placeholders filled, each None when the config has none"""
    values = dict(machine.values)
    return [[fill(word, values, 'machine ' + machine.name) for word in command] if command else None
            for command in (machine.up, machine.start, machine.stop)]


def run_job(repo, commit, key, ready, out):
    """Copies the tree and the job's scripts to its machine, runs them and reads the log. ready is what prepared()
    made of the job. A Result"""
    files, copy, command = ready
    note = call('copy', copy, tree_archive(repo, commit, files))
    if note:
        return Result(key, 'failed', 0, 0, None, note)
    path = os.path.join(out, key + '.log')
    with open(path, 'w', encoding='utf-8') as log:
        status, text = stream(command, log)
        if status is None:
            log.write(text + '\n')
            return Result(key, 'failed', 0, 0, path, text)
        warnings = find_warnings(text)
        allowed = [(w, allowed_by(w, key)) for w in warnings]
        bad = [w for w, entry in allowed if entry is None]
        log.write('\n== warnings: %d, %d of them allowed\n' % (len(warnings), len(warnings) - len(bad)))
        for warning, entry in allowed:
            where = '%s:%d ' % (warning.path, warning.line) if warning.path else ''
            what = '%s: %s' % (warning.key, warning.text) if warning.text else warning.key
            log.write('%s%s%s\n' % ('allowed ' if entry else '', where, what))
    passed = status == 0 and JOB_OK in text.split('\n')
    # The result line gives the warnings, so a job that failed only on them needs no note
    note = ''
    if not passed:
        step = failed_step(text)
        last = next((line.strip() for line in reversed(text.split('\n')) if line.strip()), '')
        said = ': ' + last if last else ''
        note = 'step %s failed' % step if step else 'the script ended early (exit %d)%s' % (status, said)
    status = 'ok' if passed and not bad else 'failed'
    return Result(key, status, len(warnings), len(warnings) - len(bad), path, note)


def reported(result, report):
    """result, after report got it, or each of a list of them"""
    for one in result if isinstance(result, list) else [result]:
        report(one)
    return result


def run_machine(repo, commit, machine, commands, ready, out, report):
    """Runs the jobs of one machine, starting it first when it isn't up, and stopping it after when this run
    started it. commands are machine_commands(machine), and ready holds what prepared() made of each job"""
    up, start, stop = commands
    keys = list(ready)
    started = False
    if (up is None or call('up', up) is not None) and start:
        note = call('start', start)
        if note:
            return reported([Result(key, 'failed', 0, 0, None, 'machine %s: %s' % (machine.name, note))
                             for key in keys], report)
        started = True
    try:
        return [reported(run_job(repo, commit, key, ready[key], out), report) for key in keys]
    finally:
        if started:
            call('stop', stop)


@contextlib.contextmanager
def only_run(path):
    """Holds the machines of a config file (or None) for one run at a time. Two runs would share the folders of
    their jobs: the copy of one takes the sources away under a build of the other, and its end stops the machine.
    The system lets go of the lock when the process ends, in whatever way"""
    if path is None:
        yield
        return
    with open(path) as f:
        try:
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise ConfigError('another run uses these machines, wait for its end') from None
        yield


def run_jobs(repo, keys, config, out, jobs=JOBS, workflow=None, report=None, parallel=None, tree=None):
    """Runs the jobs (keys, or all of CI's and the mirrored ones) of HEAD, or of another tree, on their machines,
    so many of these at the same time, or one of each host. Jobs that CI changed since they were copied, and CI's
    without a copy, aren't run. A list of Result, in the order of jobs and then of the workflow. report gets each
    result as soon as it is known, as a run takes hours"""
    report, reporting = report or (lambda result: None), threading.Lock()

    def report_alone(result):
        with reporting:
            report(result)
    commit = tree or subprocess.run(['git', '-C', repo, 'rev-parse', 'HEAD'], capture_output=True, text=True,
                                    check=True).stdout.strip()
    if workflow is None:
        workflow = subprocess.run(['git', '-C', repo, 'show', 'HEAD:.github/workflows/main.yml'],
                                  capture_output=True, text=True, check=True).stdout
    changed, missing = drift(workflow, jobs)
    wanted = list(jobs) + [key for key in job_blocks(workflow) if key not in jobs]
    if keys is not None:
        wanted = [key for key in wanted if key in keys]
    results = {key: Result(key, 'changed', 0, 0, None, 'CI changed it since it was copied: update its copy in '
                           'platforms.py') for key in changed}
    results.update((key, Result(key, 'not mirrored', 0, 0, None, 'CI has it, platforms.py has no copy'))
                   for key in missing)
    results.update((key, Result(key, 'skipped', 0, 0, None, 'needs a token that only CI has'))
                   for key in wanted if key in SERVICE_JOBS and key not in jobs)
    by_machine = collections.OrderedDict()
    for key in wanted:
        if key in results:
            continue
        if config is None or key not in config.places:
            results[key] = Result(key, 'skipped', 0, 0, None, 'no machine in the config')
            continue
        by_machine.setdefault(config.places[key].machine, []).append(key)
    # Everything the jobs need from the config is filled in before any machine starts, as a run takes hours and a
    # value that the last job lacks mustn't cost the jobs before it
    plans = collections.OrderedDict()
    for name, machine_keys in by_machine.items():
        machine = config.machines[name]
        ready = collections.OrderedDict((key, prepared(key, jobs[key], machine, config.places[key]))
                                        for key in machine_keys)
        plans[name] = (machine_commands(machine), ready)
    for key in wanted:
        if key in results:
            report(results[key])
    os.makedirs(out, exist_ok=True)
    by_host = collections.OrderedDict()
    for name in plans:
        by_host.setdefault(config.machines[name].host or name, []).append(name)

    def run_host(names):
        return [result for name in names
                for result in run_machine(repo, commit, config.machines[name], *plans[name], out, report_alone)]
    with ThreadPoolExecutor(max(1, parallel or len(by_host))) as pool:
        for found in pool.map(run_host, by_host.values()):
            results.update((result.job, result) for result in found)
    return [results[key] for key in wanted]


def warning_counts(r):
    """How many warnings a job's log has, and how many of them the allow list lets the job have"""
    if r.warnings == 0:
        return 'warnings 0'
    if r.allowed == r.warnings:
        return 'warnings %d, all allowed' % r.warnings
    if r.allowed == 0:
        return 'warnings %d, none allowed' % r.warnings
    return 'warnings %d, %d allowed' % (r.warnings, r.allowed)


def result_line(r):
    """One line for a job's result: its key, status and why, its warnings when it ran, and where its log is"""
    details = [r.note] if r.note else []
    if r.log:
        details.append(warning_counts(r))
    text = '%-32s %s' % (r.job, r.status)
    if details:
        text += ': ' + '; '.join(details)
    if r.log and r.status != 'ok':
        text += ' (log: %s)' % r.log
    return text


def summary(results):
    """How many jobs ended how. Skipped jobs are named as not verified, so they aren't taken for passed"""
    counts = collections.Counter(r.status for r in results)
    names = {'changed': 'changed in CI', 'skipped': 'skipped (not verified)'}
    others = ['%d %s' % (counts[status], names.get(status, status))
              for status in ('failed', 'changed', 'not mirrored', 'skipped') if counts[status]]
    return ', '.join(['%d of %d jobs ok' % (counts['ok'], len(results))] + others)


def exit_status(results):
    """1 when a job failed, or CI's jobs and their copies differ, otherwise 0"""
    return 1 if any(r.status in FAILING for r in results) else 0
