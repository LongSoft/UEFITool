"""Drives the window through scenarios without a screen, and compares what it shows with what it has to show.
harness.py gui-check builds the probe and runs them.

A scenario is text: a step on each line, and below it the lines that it has to print, each after a ">". A "*" in
such a line stands for any text. gui_steps.h has the steps. The files of a scenario are made here, so that nothing
depends on a corpus."""
import concurrent.futures
import os
import re
import shutil
import subprocess

import make_crafted

RAW_FILE, FREEFORM_FILE, PAD_FILE = 0x01, 0x02, 0xF0
NAME = '%s%s%s%s%s%s%s%s-0000-0000-0000-000000000000'


def parse(text):
    """The steps of a scenario, each with the lines it has to print"""
    steps = []
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        if not line.startswith('>'):
            steps.append((line, []))
        elif steps:
            steps[-1][1].append(line[1:].strip())
        else:
            raise ValueError('no step prints "%s"' % line)
    return steps


def steps_file(steps):
    return ''.join(step + '\n' for step, _ in steps)


def fits(line, expected):
    return re.fullmatch('.*'.join(re.escape(part) for part in expected.split('*')), line) is not None


def compare(where, told, expected):
    """What one step printed against what it had to"""
    found = ['%s: %s' % (where, line[len('failed: '):]) for line in told if line.startswith('failed: ')]
    told = [line for line in told if not line.startswith('failed: ')]
    for i in range(max(len(told), len(expected))):
        if i >= len(expected):
            found.append('%s: "%s" is too much' % (where, told[i]))
        elif i >= len(told):
            found.append('%s: nothing instead of "%s"' % (where, expected[i]))
        elif not fits(told[i], expected[i]):
            found.append('%s: "%s" instead of "%s"' % (where, told[i], expected[i]))
    return found


def findings(steps, output, code):
    """What is wrong in a run: its output, and its exit code, or None when it had to be stopped"""
    told, last = {}, 0
    found, ended = [], False
    for line in (l[len('PROBE '):] for l in output.splitlines() if l.startswith('PROBE ')):
        if re.fullmatch(r'step \d+', line):
            last = int(line.split()[1])
        elif line == 'done':
            ended = True
        elif line.startswith('left open: '):
            found.append('a dialog was left open: ' + line[len('left open: '):])
        else:
            told.setdefault(last, []).append(line)
    where = ['step %d, %s' % (i + 1, step) for i, (step, _) in enumerate(steps)]
    end = None
    if code is None:
        end = 'it was still running'
    elif code:
        end = 'it ended with exit code %d' % code
    elif not ended:
        end = 'it ended before it was done'
    done = last if end is None else last - 1  # What the last step still had to print is no news then
    lines = [f for i in range(done) for f in compare(where[i], told.get(i + 1, []), steps[i][1])]
    if end:
        lines.append((where[last - 1] + ': ' if last else '') + end)
    return lines + found


def ffs(letter, body, ftype=FREEFORM_FILE):
    """A file whose GUID is made of a letter, with one raw section"""
    return make_crafted.ffs_file(NAME % ((letter,) * 8), ftype, make_crafted.raw_section(body))


def files_of_volume(size=0x2000):
    """An image with two files and free space, and files to change it with"""
    a, b = ffs('A', b'a' * 32), ffs('B', b'b' * 32)
    other = make_crafted.volume([ffs('C', b'c' * 16)])
    return {'image.bin': make_crafted.volume([a, b], size), 'other.bin': other, 'a.ffs': a, 'b.ffs': b}


# Name -> (the files it needs, its steps)
SCENARIOS = {
    'open and extract': (files_of_volume, '''
        tell docks
          > docks: gray *Builder*
        open image.bin
        select 0.0.1
        tell tree
          > tree: current 0.0.1 | BBBBBBBB-0000-0000-0000-000000000000 | File
        do actionBodyHexView
        tell dialog
          > dialog: Body hex view: BBBBBBBB-* | *
        answer close
        do actionExtract
        tell dialog
          > dialog: Save FFS file to file | FFS files (*.ffs *.bin);;All files (*)
        file out.ffs
        compare out.ffs b.ffs
          > compare: same
        compare out.ffs a.ffs
          > compare: different
        open other.bin
        tell tree
          > tree: current 0 | UEFI image | Image
        select 0.0.0
        tell tree
          > tree: current 0.0.0 | CCCCCCCC-0000-0000-0000-000000000000 | File
        '''),
}


def run_scenario(probe, name, out, timeout):
    """Runs one scenario in an empty folder of its own, and returns what is wrong"""
    folder = os.path.join(out, name.replace(' ', '-'))
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    make_files, text = SCENARIOS[name]
    for file_name, data in make_files().items():
        with open(os.path.join(folder, file_name), 'wb') as f:
            f.write(data)
    steps = parse(text)
    with open(os.path.join(folder, 'steps.txt'), 'w') as f:
        f.write(steps_file(steps))
    env = dict(os.environ, QT_QPA_PLATFORM='offscreen')
    try:
        r = subprocess.run([probe, folder, '--steps', 'steps.txt'], cwd=folder, env=env, capture_output=True,
                           text=True, errors='replace', timeout=timeout)
        output, code = r.stderr, r.returncode
    except subprocess.TimeoutExpired as e:
        output, code = (e.stderr or b'').decode('utf-8', 'replace'), None
    with open(os.path.join(folder, 'output.txt'), 'w') as f:
        f.write(output)
    return findings(steps, output, code)


def check(probe, names, out, jobs, timeout):
    """Yields the name of each scenario with what is wrong in it"""
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        runs = [(name, pool.submit(run_scenario, probe, name, out, timeout)) for name in names]
        for name, future in runs:
            yield name, future.result()
