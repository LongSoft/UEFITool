"""The unit tests on a big-endian processor, for `harness.py unit --only s390x,s390x-qt`: seconds for one format,
where the CI job for s390x takes the better part of an hour.

- Here: run() sends the working tree to the machine that the platforms config gives the job CI_JOB, as a job of
  platforms.py, and reads its log.
- There: main() builds the tests with that job's cross compiler and runs them under QEMU's user mode, in ranges at
  the same time. The builds stay on the machine, in a folder for each checkout, and only files whose bytes changed
  are written there, so only what a change touches is compiled again.
"""
import fcntl
import os
import re
import shlex
import subprocess
import sys

# The machine runs this file with python3 -I, which leaves its folder off sys.path
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import platforms  # noqa: E402
import unitruns  # noqa: E402

CI_JOB = 'build_release_linux_s390x'
# Kind of `harness.py unit` -> UEFITOOL_TESTS_USE_QT
KINDS = {'s390x': 'OFF', 's390x-qt': 'ON'}
SCRIPT = '.claude/skills/uefitool-harness/scripts/bigendian.py'
# The optimization of CMake's default build type here, without its debug information, which nothing reads there
FLAGS = ['-DCMAKE_%s_FLAGS_RELWITHDEBINFO=-O2 -DNDEBUG' % language for language in ('C', 'CXX')]
SHOWN_ERRORS = 10
# Under emulation some tests take a minute each, and they lie next to each other: short ranges share them out
RANGES = 400


def unit_job(name, kinds, arguments):
    """The job of platforms.py that builds the kinds and runs their tests with doctest's arguments"""
    words = [','.join(kinds)] + arguments
    command = 'python3 -I %s @@workspace@@-kept %s' % (SCRIPT, ' '.join(shlex.quote(word) for word in words))
    return platforms.Job('bash', platforms.JOBS[CI_JOB].env,
                         [platforms.Step('Unit tests of ' + name, platforms.TREE, command)], None)


def read_log(text, kinds, note):
    """([(kind, test cases, checks)], problems) of a log. note says why the job failed, if it did"""
    counts = [(kind, int(total), int(checks))
              for kind, total, checks in re.findall(r'^== tests (\S+) (\d+) (\d+)$', text, re.M)]
    problems = ['%s: %s' % found for found in re.findall(r'^== problem (\S+) (.*)$', text, re.M)]
    for warning in platforms.find_warnings(text):
        if platforms.allowed_by(warning, CI_JOB) is None:
            place = ' in %s:%d' % (warning.path, warning.line) if warning.path else ''
            problems.append('warning%s: %s [%s]' % (place, warning.text, warning.key))
    named = [kind for kind, _, _ in counts] + [problem.split(':')[0] for problem in problems]
    problems += ['%s: %s' % (kind, note or 'no result') for kind in kinds if kind not in named]
    if not problems and platforms.JOB_OK not in text.split('\n'):
        problems.append(note or 'the run broke off')
    return counts, problems


def run(repo, config, kinds, arguments, out):
    """Builds and runs the tests of the working tree on the machine: what read_log() makes of it, and the log"""
    place = config.places.get(CI_JOB)
    if place is None:
        raise platforms.ConfigError('no machine for the job %s, which has the compiler' % CI_JOB)
    name = re.sub(r'[^A-Za-z0-9_-]', '-', os.path.basename(repo))
    key = 's390x-' + name
    os.makedirs(out, exist_ok=True)
    # The job's folder is emptied at its start, which mustn't happen to a run that still reads it
    with open(os.path.join(out, key + '.lock'), 'w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        result = platforms.run_jobs(repo, [key], config._replace(places={key: place}), out,
                                    {key: unit_job(name, kinds, arguments)}, '',
                                    tree=platforms.working_tree(repo))[0]
        text = ''
        if result.log:
            with open(result.log, encoding='utf-8') as f:
                text = f.read()
    return read_log(text, kinds, result.note) + (result.log,)


def files_of(folder):
    return {os.path.relpath(os.path.join(parent, name), folder)
            for parent, _, names in os.walk(folder) for name in names}


def sync(source, target):
    """Makes target hold the files of source, (written, removed). A file with the same bytes keeps its time, so
    that nothing is compiled again for it"""
    wanted, there, written = files_of(source), files_of(target), 0
    for name in sorted(wanted):
        path = os.path.join(target, name)
        with open(os.path.join(source, name), 'rb') as f:
            data = f.read()
        if name in there:
            with open(path, 'rb') as f:
                if f.read() == data:
                    continue
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'wb') as f:
            f.write(data)
        written += 1
    for name in there - wanted:
        os.remove(os.path.join(target, name))
    for parent, _, _ in os.walk(target, topdown=False):
        if parent != target and not os.listdir(parent):
            os.rmdir(parent)
    return written, len(there - wanted)


def compile_warned_again(output, tree):
    """Makes the sources with a warning newer than their objects: otherwise the next run, which compiles only what
    changed, would pass without a word"""
    for warning in platforms.find_warnings(output):
        path = os.path.join(tree, warning.path)
        if warning.path and os.path.isfile(path):
            os.utime(path)


def build_errors(output):
    """The lines of a failed build that say why, with paths in the tree"""
    lines = [line for line in output.splitlines() if re.search(r'\berror: |undefined reference|CMake Error', line)]
    return [re.sub(r'^\S*/UEFITool/', '', line) for line in lines[:SHOWN_ERRORS]]


def emulator(option):
    """The words of the emulator's command in the option that names it to CMake"""
    return option.partition('=')[2].split(';')


def build(kind, tree, folder):
    """Builds the unit tests, and says whether it worked"""
    configure = ['cmake', '-S', os.path.join(tree, 'tests'), '-B', folder, '-G', 'Ninja',
                 '-DUEFITOOL_TESTS_USE_QT=' + KINDS[kind], os.environ['EMULATOR']]
    compile_all = ['cmake', '--build', folder, '--target', 'uefitool_unit_tests', '--parallel',
                   str(os.cpu_count())]
    for command in (configure + shlex.split(os.environ['CROSS']) + FLAGS, compile_all):
        r = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
        print(r.stdout, flush=True)
        compile_warned_again(r.stdout, tree)
        if r.returncode:
            for error in build_errors(r.stdout) or ['see the log']:
                print('== problem %s build failed: %s' % (kind, error))
            return False
    return True


def main(arguments):
    """On the machine, in the tree that was sent: FOLDER KIND,KIND [DOCTEST OPTION]... FOLDER keeps the builds"""
    folder, kinds, options = arguments[0], arguments[1].split(','), arguments[2:]
    tree = os.path.join(folder, 'UEFITool')
    os.makedirs(tree, exist_ok=True)
    # One checkout at a time: a first build uses all processors and much of the memory
    with open(os.path.join(os.path.dirname(folder), 's390x.lock'), 'w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        print('sources: %d written, %d removed' % sync(os.getcwd(), tree), flush=True)
        for kind in kinds:
            bdir = os.path.join(folder, kind)
            if not build(kind, tree, bdir):
                continue
            result = unitruns.run(emulator(os.environ['EMULATOR']) + [os.path.join(bdir, 'uefitool_unit_tests')],
                                  options, os.path.join(bdir, 'unit-work'), os.cpu_count(), split=RANGES)
            for problem in result.problems:
                print('== problem %s %s' % (kind, problem.replace('\n', ' | ')))
            print('== tests %s %d %d' % (kind, result.total, result.assertions), flush=True)


if __name__ == '__main__':
    main(sys.argv[1:])
