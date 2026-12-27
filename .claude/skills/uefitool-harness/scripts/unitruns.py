"""Runs a unit test program in ranges of tests, several at a time, and says what went wrong.

Each range runs in an empty folder of its own, so a test that crashes leaves nothing the next run stumbles over.
What the sanitizers find goes to the standard error, and the tests pass all the same, so it is read from there.
"""
import collections
import os
import re
import shutil
import subprocess
from concurrent.futures import ThreadPoolExecutor

# The slow tests lie next to each other, so only many short ranges keep all workers busy to the end
RANGES_PER_JOB = 24
SHOWN_LINES = 15

Result = collections.namedtuple('Result', 'total assertions problems')


def run_quietly(command, **options):
    return subprocess.run(command, capture_output=True, text=True, errors='replace', **options)


def failed_tests(output):
    """Each failed test of doctest's output once, with the place of its first failure"""
    found, name = {}, None
    for line in output.splitlines():
        case = re.match(r'TEST CASE:\s+(.*)', line)
        error = re.match(r'(\S+):(\d+): (?:FATAL )?ERROR:', line)
        if case:
            name = case.group(1)
        elif error and name not in found:
            found[name] = '%s (%s:%s)' % (name, os.path.basename(error.group(1)), error.group(2))
    return list(found.values())


def reports(text):
    """What sanitizers say in one line each: the summaries of ASan and TSan, and the errors of UBSan"""
    summaries = re.findall(r'^SUMMARY: (\w+Sanitizer: .+)$', text, re.M)
    return summaries + re.findall(r'(runtime error: .+)$', text, re.M)


def ranges(total, parts):
    """[(first, last)] of about as many tests each, which hold every test from 1 to total once"""
    parts = min(parts, total)
    ends = [total * i // parts for i in range(parts + 1)]
    return [(first + 1, last) for first, last in zip(ends, ends[1:])]


def run_range(command, folder, env, first, last):
    """(assertions, failed tests, sanitizer reports, how it ended when no test says why)"""
    work = os.path.join(folder, str(first))
    os.makedirs(work)
    r = run_quietly(command + ['--first=%d' % first, '--last=%d' % last], cwd=work, env=env)
    # Its line about test cases counts those outside of the range as well
    checks = re.search(r'^\[doctest\] assertions:\s*(\d+)', r.stdout, re.M)
    failed, reported = failed_tests(r.stdout), reports(r.stderr)
    ended = None
    if not checks or (r.returncode and not failed and not reported):
        lines = (r.stdout + r.stderr).strip().splitlines()[-SHOWN_LINES:]
        ended = 'tests %d to %d ended with code %d:\n%s' % (first, last, r.returncode, '\n'.join(lines))
    return int(checks.group(1)) if checks else 0, failed, reported, ended


def run(command, arguments, folder, jobs, env=None, split=None):
    """Runs the tests of a program that pass the filters among the arguments, split into so many ranges"""
    r = run_quietly(command + arguments + ['--count'], env=env)
    count = re.search(r'passing the current filters: (\d+)', r.stdout)
    if not count:
        return Result(0, 0, ['the tests can\'t be counted: ' + (r.stdout + r.stderr)[-500:]])
    total = int(count.group(1))
    if not total:
        return Result(0, 0, ['no test case passes the filters'])
    shutil.rmtree(folder, ignore_errors=True)
    with ThreadPoolExecutor(jobs) as pool:
        parts = list(pool.map(lambda part: run_range(command + arguments, folder, env, *part),
                              ranges(total, split or jobs * RANGES_PER_JOB)))
    shutil.rmtree(folder)
    reported = collections.Counter(line for part in parts for line in part[2])
    # What the sanitizers say comes first, as one fault can make a hundred tests fail
    problems = ['%s (%d time%s)' % (line, n, '' if n == 1 else 's') for line, n in reported.items()]
    problems += [part[3] for part in parts if part[3]]
    problems += [test for part in parts for test in part[1]]
    return Result(total, sum(part[0] for part in parts), problems)
