"""Which functions and lines the inputs of a fuzz target reach, from libFuzzer's own list, for fuzz.py reach"""
import collections
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

Function = collections.namedtuple('Function', 'name path line covered missing')
FUNCTION = re.compile(r'(UN)?COVERED_FUNC: hits: \d+ edges: \d+/\d+ (.*) (\S+):(\d+)$')
LINE = re.compile(r'\s+UNCOVERED_PC: (\S+):(\d+)$')


def functions_of(log):
    """The functions that -print_coverage=1 lists, with the lines of a covered one that no input reached"""
    found = []
    for text in log.splitlines():
        m = FUNCTION.match(text)
        if m:
            found.append(Function(m[2].split('(')[0], m[3], int(m[4]), not m[1], set()))
            continue
        m = LINE.match(text)
        if m and found and m[1] == found[-1].path:
            found[-1].missing.add(int(m[2]))
    return found


def names_file(listed, path):
    """Whether a path of libFuzzer's list, a whole one or only the name of the file, is this one"""
    return ('/' + listed).endswith('/' + path) or listed == os.path.basename(path)


def changed_functions(parts, added):
    """[(path, function, line, covered, changed lines never reached)] for the functions with added lines. parts are
    the lists of runs over different inputs: what one of them reaches is reached"""
    if not any(f.covered for functions in parts for f in functions):
        raise ValueError('the list has no function that is reached, so the fuzzer has no names of its functions')
    out = []
    for path, lines in sorted(added.items()):
        by_start = collections.defaultdict(list)
        for f in (f for functions in parts for f in functions if names_file(f.path, path)):
            by_start[f.line].append(f)
        starts = sorted(by_start)
        owned = collections.defaultdict(set)
        for line in lines:
            before = [start for start in starts if start <= line]
            if before:
                owned[before[-1]].add(line)
        for start, mine in sorted(owned.items()):
            covered = [f for f in by_start[start] if f.covered]
            missing = set.intersection(*(f.missing for f in covered)) if covered else mine
            out.append((path, by_start[start][0].name, start, bool(covered), sorted(missing & mine)))
    if not out:
        raise ValueError('none of the changed functions is in the fuzzer: ' + ' '.join(sorted(added)))
    return out


def replay(program, inputs, options, jobs, env):
    """What functions_of finds in the output of runs that share the inputs. Each input runs once, unchanged"""
    with tempfile.TemporaryDirectory() as folder:
        own = shutil.copy(program, folder)
        if sys.platform == 'darwin':
            # libFuzzer leaves out each function whose file it can't name, and there the names are in a dSYM only
            subprocess.run(['dsymutil', own], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

        def run(number):
            place = os.path.join(folder, str(number))
            os.makedirs(os.path.join(place, 'in'))
            for n, path in enumerate(inputs[number::jobs]):
                os.symlink(os.path.abspath(path), os.path.join(place, 'in', '%06d' % n))
            command = [own, '-runs=0', '-print_coverage=1', '-artifact_prefix=' + place + '/'] + options
            r = subprocess.run(command + [os.path.join(place, 'in')], stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, env=env)
            text = r.stdout.decode('utf-8', 'replace')
            if r.returncode:
                raise ValueError('an input stops the target:\n' + text[-2000:])
            return functions_of(text)

        with ThreadPoolExecutor(jobs) as pool:
            return list(pool.map(run, range(min(jobs, len(inputs)))))
