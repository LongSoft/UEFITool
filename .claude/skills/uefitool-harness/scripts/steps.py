"""Steps that join several harness commands and stop at the first failure: committing a finished change, checking a
branch before it lands, and proving that tests notice a broken variant of new code. harness.py runs them.

Each was a chain of shell commands before. A chain that goes on after a failed lint, or reads a result through a
pipe that drops the exit code, let mistakes into commits.
"""
import collections
import contextlib
import filecmp
import json
import os
import queue
import re
import shutil
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

import buildstate
import commits

# A variant that runs this many times as long as the unbroken code, and at least these seconds, never ends
ENDLESS_FACTOR, ENDLESS_SECONDS = 5, 10
TEST_BUILDS = 'plain,qt,qt5,san,lebytes'
LANDING_BUILDS = 'plain,qt,san,qt5,lebytes,gui-qt5,root,meson'


class Stopped(Exception):
    """A step failed, and the ones after it must not run"""


def harness_step(harness, *args):
    """Runs one harness command; returns its exit code and its output"""
    r = subprocess.run([sys.executable, '-I', harness] + list(args), stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    return r.returncode, r.stdout.decode('utf-8', 'replace')


def report(name, code, output, seconds, lines=1):
    last = [l.strip() for l in output.strip().splitlines()[-lines:]]
    print('%-34s %s %4.0f s  %s' % (name, 'ok    ' if not code else 'FAILED', seconds, ' / '.join(last)[:200]),
          flush=True)


def run_steps(steps, log=None, keep_going=False):
    """Runs (name, function) steps, each returning an exit code and its output. Stops at the first failure, or
    with keep_going runs them all; returns whether all passed"""
    good = True
    for name, step in steps:
        started = time.time()
        code, output = step()
        report(name, code, output, time.time() - started)
        if log:
            log.write('##### %s -> %d\n%s\n' % (name, code, output))
            log.flush()
        if not code:
            continue
        good = False
        print('\n'.join('    ' + l for l in output.strip().splitlines()[-30:]), flush=True)
        if not keep_going:
            return False
    return good


def changed_files(repo):
    """Every path the working tree changes, adds or removes, both names of a renamed file included"""
    out = commits.git(repo, 'status', '--porcelain', '-z', '--untracked-files=all').decode('utf-8', 'replace')
    entries, paths = out.split('\0'), []
    while entries:
        entry = entries.pop(0)
        if not entry:
            continue
        paths.append(entry[3:])
        # With -z, the old name of a renamed file is an entry of its own behind the new one
        if entry[0] in 'RC' or entry[1] in 'RC':
            paths.append(entries.pop(0))
    return paths


def names(output):
    return [n for n in output.decode('utf-8', 'surrogateescape').split('\0') if n]


def stage(repo, chosen):
    """Stages these paths whole, and stops if anything else is staged: it would go into the commit unseen"""
    # The old name of a file moved with git mv is gone from the index as well, and git add refuses such a path
    tracked = set(names(commits.git(repo, 'ls-files', '-z')))
    commits.git(repo, 'add', '-A', '--', *[f for f in chosen
                                           if f in tracked or os.path.lexists(os.path.join(repo, f))])
    others = set(names(commits.git(repo, 'diff', '--cached', '--name-only', '--no-renames', '-z'))) - set(chosen)
    if others:
        raise Stopped('staged before, but not named for this commit: ' + ', '.join(sorted(others)))


@contextlib.contextmanager
def kept_aside(repo, paths):
    """Puts these changed files back to what HEAD has, and brings the changes back at the end, whatever happens. A
    file that comes back gets a new time, or a build would go on with what it made of the version at HEAD"""
    if not paths:
        yield
        return
    aside = tempfile.mkdtemp(prefix='uefitool-aside-')
    print('their changes are kept in %s meanwhile' % aside, flush=True)
    changed = [p for p in paths if os.path.lexists(os.path.join(repo, p))]
    for path in changed:
        os.makedirs(os.path.dirname(os.path.join(aside, path)), exist_ok=True)
        shutil.copyfile(os.path.join(repo, path), os.path.join(aside, path))
    at_head = set(names(commits.git(repo, 'ls-tree', '-r', '-z', '--name-only', 'HEAD')))
    try:
        for path in paths:
            target = os.path.join(repo, path)
            if path in at_head:
                os.makedirs(os.path.dirname(target), exist_ok=True)
                with open(target, 'wb') as f:
                    f.write(commits.git(repo, 'show', 'HEAD:' + path))
            else:
                os.remove(target)
        yield
    finally:
        for path in paths:
            target = os.path.join(repo, path)
            if path in changed:
                os.makedirs(os.path.dirname(target), exist_ok=True)
                shutil.copyfile(os.path.join(aside, path), target)
            elif os.path.lexists(target):
                os.remove(target)
    shutil.rmtree(aside)


def commit(repo, harness, message, files, move=False):
    """One finished change as one commit: format, lint, the builds and their unit tests come first. Other changes
    of the working tree are kept aside, so the steps see what the commit will hold"""
    faults = commits.message_faults(commits.read_text(message))
    if faults:
        raise Stopped('the message: ' + ', '.join(faults))
    everything = changed_files(repo)
    chosen = list(files) or everything
    unknown = [f for f in chosen if f not in everything]
    if unknown or not chosen:
        raise Stopped('nothing changed in ' + (', '.join(unknown) or 'the working tree'))
    print('%d files: %s' % (len(chosen), ', '.join(chosen)))
    others = [f for f in everything if f not in chosen]
    for f in others:
        print('left out: ' + f)
    with kept_aside(repo, others):
        commit_alone(repo, harness, message, chosen, move)


def commit_alone(repo, harness, message, chosen, move):
    lint = ['lint'] + (['--no-shape'] if move else [])
    steps = [(' '.join(args), lambda args=args: harness_step(harness, *args)) for args in (
        ['format', '--check'], lint, ['build', '--only', TEST_BUILDS + ',root'],
        ['unit', '--as-built', '--only', TEST_BUILDS])]
    if not run_steps(steps):
        raise Stopped('a step failed, nothing was committed')
    stage(repo, chosen)
    problems = commits.whitespace_errors(repo)
    if problems:
        raise Stopped('whitespace errors in staged lines:\n' + problems)
    r = subprocess.run(commits.commit_command(message), cwd=repo, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode:
        raise Stopped('commit failed: ' + r.stdout.decode('utf-8', 'replace').strip())
    print(commits.git(repo, 'log', '-1', '--format=%h %s').decode().strip())


def landing_steps(harness, base, ref, expect=(), again=False):
    """The steps before a branch lands, in three lists: those that read or build the sources, the comparisons of
    what the tools print, and the long suites. The last two only run what is built, so that the sources may
    change again meanwhile. The rules of expect rewrite both sides of the comparison in UEFIFind's mode, for a
    change to it that was reviewed. With again, the steps that remember what passed before run all the same"""
    def step(*args):
        return ' '.join(args), lambda: harness_step(harness, *args)
    repeat = ['--again'] if again else []
    # The audit reads the recorded baselines, which the check compares with later: it can end the run early
    reading = [step('format', '--check', '--base', base), step('lint', '--no-shape', '--base', base),
               step('audit'), step('selftest'), step('build', '--only', LANDING_BUILDS),
               step('unit', '--only', 'wasm')]
    # The builder and the window on the small sets, which takes minutes. The comparison in UEFIFind's mode stops
    # most landings, so it comes before the whole check
    small = ['--sets', 'crafted,fuzzregress', '--as-built']
    outputs = [step('cli', '--builds', 'root,meson'), step('rebuild-check', *small), step('replace-check', *small),
               step('layout-check', '--steps', '24', *small), step('tasks-check', *small),
               step('gui-check', '--as-built')]
    if ref:
        rules = [arg for rule in expect for arg in ('--expect', rule)]
        outputs.append(step('compare', ref, '--as-built', '--modes', 'find', *rules, *repeat))
    outputs.append(step('check', '--strict', '--as-built', *repeat))
    suites = [step('ctest', '--no-build', '--only', 'plain,qt', *repeat),
              step('ctest', '--no-build', '--full', '--only', 'qt5,san,lebytes', *repeat)]
    return reading, outputs, suites


def land(repo, harness, base, ref, log_path, wasm=True, expect=(), again=False):
    """Everything a branch has to pass before it lands. It moves no branch. A run after a fix or a review leaves
    out the steps that passed before on the same sources"""
    print(commits.git(repo, 'log', '-1', '--format=%h %s').decode().strip())
    if not ref:
        print('left out: the comparison in UEFIFind\'s mode, as no --compare names a commit')
    if commits.git(repo, 'status', '--porcelain').strip():
        raise Stopped('the working tree has changes, so the result would not be about the commit')
    reading, outputs, suites = landing_steps(harness, base, ref, expect, again)
    if not wasm:
        reading = [s for s in reading if 'wasm' not in s[0]]
    with open(log_path, 'w') as log:
        if not run_steps(reading, log):
            raise Stopped('not built, so nothing was checked; the log is ' + log_path)
        print('BUILDS DONE: the sources may change again', flush=True)
        if not run_steps(outputs, log, keep_going=True):
            raise Stopped('not ready to land, and the long suites wait for that; the log is ' + log_path)
        if not run_steps(suites, log, keep_going=True):
            raise Stopped('not ready to land; the log is ' + log_path)
    print('READY TO LAND')


def copy_sources(repo, dest, names=None):
    """Makes dest hold the sources of the working tree, or these files of it. Only files whose content differs are
    written, so a build of the copy goes on where it was, and whatever a stopped run left broken there is put
    right"""
    wanted = set(buildstate.source_files(repo) if names is None else names)
    for name in wanted:
        new, old = os.path.join(repo, name), os.path.join(dest, name)
        if not (os.path.exists(old) and filecmp.cmp(new, old, shallow=False)):
            os.makedirs(os.path.dirname(old), exist_ok=True)
            shutil.copyfile(new, old)
    for root, _, files in os.walk(dest):
        for name in files:
            if os.path.relpath(os.path.join(root, name), dest) not in wanted:
                os.remove(os.path.join(root, name))


# A place in the code that is broken on purpose: its name, the file, and what is replaced by what
Fault = collections.namedtuple('Fault', 'name path old new')


def fault_name(old, new):
    return re.sub(r'\s+', ' ', '%s => %s' % (old, new))[:110]


def parse_faults(path, texts):
    """The faults of a file given as 'OLD=>NEW'; an empty NEW takes OLD out"""
    faults = []
    for text in texts:
        old, arrow, new = text.partition('=>')
        if not arrow or not old:
            raise Stopped('not written as OLD=>NEW: ' + text)
        faults.append(Fault(fault_name(old, new), path, old, new))
    return faults


def read_faults(path):
    """The faults of a JSON file: a list of objects with file, old and new, and a name if one says more"""
    faults = []
    with open(path) as f:
        for entry in json.load(f):
            if not (entry.get('file') and entry.get('old')):
                raise Stopped('a fault without file or old: %s' % entry)
            old, new = entry['old'], entry.get('new', '')
            faults.append(Fault(entry.get('name') or fault_name(old, new), entry['file'], old, new))
    return faults


def is_script(path):
    """Whether a fault is in a script, whose tests need no build"""
    return path.endswith('.py')


def test_command(source, build, path, tests, suites=()):
    """What tries the code in this file: the unit tests, or for a script the file of tests that belongs to it"""
    if not is_script(path):
        return ([os.path.join(build, 'uefitool_unit_tests')] + (['-tc=' + ','.join(tests)] if tests else [])
                + (['-ts=' + ','.join(suites)] if suites else []))
    if suites:
        raise Stopped('the tests of scripts have no suites: name their classes with --test')
    scripts, name = os.path.split(path)
    # Python takes a file for unchanged that has the same size and the same second, so it keeps no compiled ones
    test = os.path.join(source, os.path.dirname(scripts), 'tests', 'test_' + name)
    return [sys.executable, '-I', '-B', test] + tests


def time_limits(place, paths, tests, output_of, suites=()):
    """How long the tests of each file may take once it is broken. They have to exist, and to pass before that"""
    limits, of_command = {}, {}
    for path in paths:
        cmd = tuple(test_command(place[0], place[1], path, tests, suites))
        if cmd not in of_command:
            started = time.time()
            failed, text = output_of(cmd)
            if failed:
                raise Stopped('the tests fail before anything is broken:\n' + text[-1000:])
            if re.search(r'test cases:\s+0 ', text):
                raise Stopped('no test matches ' + (', '.join(list(tests) + list(suites)) or 'at all'))
            of_command[cmd] = max(ENDLESS_SECONDS, ENDLESS_FACTOR * (time.time() - started))
        limits[path] = of_command[cmd]
    return limits


def mutate(places, faults, tests, jobs, run=subprocess.run, suites=()):
    """Breaks the code in one place at a time and runs its tests: a fault no test notices is missed. One whose
    tests don't end is stopped, and counts as noticed: it would take all memory there is. places are copies of the
    sources, each with a build of its own, so that nobody builds or commits a broken one. Each copy tries one
    fault at a time, and all of them together use this many jobs"""
    def output_of(cmd, limit=None):
        result = run(list(cmd), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=limit)
        return result.returncode, result.stdout.decode('utf-8', 'replace')

    def build_tests(build):
        return output_of(['cmake', '--build', build, '--target', 'uefitool_unit_tests', '-j',
                          str(max(1, jobs // len(places)))])

    originals = {fault.path: commits.read_text(os.path.join(places[0][0], fault.path)) for fault in faults}
    for fault in faults:
        count = originals[fault.path].count(fault.old)
        if count != 1:
            raise Stopped('%d places in %s read: %s' % (count, fault.path, fault.old))
    free = queue.SimpleQueue()
    for place in places:
        free.put(place)

    def result_of(fault):
        place = free.get()
        target = os.path.join(place[0], fault.path)
        with open(target, 'w') as f:
            f.write(originals[fault.path].replace(fault.old, fault.new))
        try:
            if not is_script(fault.path) and build_tests(place[1])[0]:
                result = 'doesn\'t build'
            elif output_of(test_command(place[0], place[1], fault.path, tests, suites), limits[fault.path])[0]:
                result = 'noticed'
            else:
                result = 'MISSED'
        except subprocess.TimeoutExpired:
            result = 'endless'
        finally:
            with open(target, 'w') as f:
                f.write(originals[fault.path])
            free.put(place)
        print('%-14s %s' % (result, fault.name), flush=True)
        return result

    with ThreadPoolExecutor(len(places)) as pool:
        if not all(map(is_script, originals)):
            for failed, text in pool.map(lambda place: build_tests(place[1]), places):
                if failed:
                    raise Stopped('the unit tests don\'t build:\n' + text[-2000:])
        limits = time_limits(places[0], list(originals), tests, output_of, suites)
        results = list(pool.map(result_of, faults))
    return [fault.name for fault, result in zip(faults, results) if result in ('doesn\'t build', 'MISSED')]
