#!/usr/bin/env python3
"""Runs every input in the given directories once through the libFuzzer target.

The fuzz build (clang with libFuzzer, ASan, UBSan) fills new allocations with a pattern, which makes reads of
uninitialized fields visible that the other builds don't show. Inputs run one by one, so a failure names its input
and large inputs aren't cut to libFuzzer's corpus size limit.
Usage: python3 -I replay.py <uefitool_treecheck_fuzzer> <dir>...
"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor


def run(fuzzer, path):
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='print_stacktrace=1')
    try:
        r = subprocess.run([fuzzer, path], capture_output=True, text=True, errors='replace', timeout=120, env=env)
    except subprocess.TimeoutExpired:
        return path, 'timeout after 120 s'
    if r.returncode == 0:
        return path, None
    lines = [l for l in r.stderr.splitlines() if 'PARSER INVARIANT' in l or 'ERROR:' in l or 'runtime error' in l]
    return path, lines[0] if lines else 'exit code %d' % r.returncode


def main():
    fuzzer, dirs = sys.argv[1], sys.argv[2:]
    paths = sorted(os.path.join(d, n) for d in dirs for n in os.listdir(d) if not n.startswith('.'))
    with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        failures = [(p, why) for p, why in pool.map(lambda p: run(fuzzer, p), paths) if why]
    for path, why in failures:
        print('%s: %s' % (path, why))
    print('replay: %d inputs, %d failed' % (len(paths), len(failures)))
    return 1 if failures or not paths else 0


if __name__ == '__main__':
    sys.exit(main())
