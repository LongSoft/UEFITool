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
    failures = [line for line in told if line.startswith('failed: ') and not any(fits(line, e) for e in expected)]
    found = ['%s: %s' % (where, line[len('failed: '):]) for line in failures]
    told = [line for line in told if line not in failures]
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
    new = {letter.lower() + '.ffs': ffs(letter, letter.lower().encode() * 32) for letter in 'CDE'}
    new.update({'large.ffs': ffs('F', b'f' * size), 'text.ffs': b'This is no file of a volume. ' * 4,
                'body.bin': b'new data' * 6, 'section.sct': make_crafted.raw_section(b'section ' * 2)})
    new.update({'image.bin': make_crafted.volume([a, b], size), 'other.bin': other, 'a.ffs': a, 'b.ffs': b})
    return new


def files_of_types():
    """An image with items of most types that a user can change"""
    block = 0x1000
    image = bytearray(make_crafted.descriptor({1: (2, 5), 3: (1, 1)}))
    image += b'network ' * (block // 8)
    image += make_crafted.volume([ffs('A', b'a' * 32)], 2 * block) + b'padding ' * (2 * block // 8)
    return {'image.bin': bytes(image)}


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
    'menu of each type': (files_of_types, '''
        open image.bin
        select 0.0
        menu
          > menu: *, Extract body..., *
        select 0.1
        menu
          > menu: *, Extract body..., Replace as is...*
        select 0.2.0
        menu
          > menu: *, Insert into..., Replace as is..., Replace body..., Keep in place, *
        select 0.2.0.0
        menu
          > menu: *Insert into..., Insert before..., Insert after..., Replace as is..., Replace body..., Remove, *
        select 0.2.0.0.0
        menu
          > menu: *, Insert before..., Insert after..., Replace as is..., Replace body..., Remove, Keep in place
        select 0.2.0.1
        menu
          > failed: no menu opens
        select 0.2.1
        menu
          > menu: *, Extract body..., Replace as is...
        '''),
    'replace a file': (files_of_volume, '''
        open image.bin
        tell tab
          > tab: gray
        select 0.0.0
        tell action actionTakeBackLast
          > action: Take back the last change gray
        do actionReplace
        tell dialog
          > dialog: Select FFS file to replace selected object | FFS files (*.ffs *.bin);;All files (*)
        file c.ffs
        settle
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Replace | File
        tell tab
          > tab: behind | Can be saved*
          > tab: Changes
          > tab: - Replace | AAAAAAAA-0000-0000-0000-000000000000 with c.ffs (0.0.0 at 48h)
        picture tree
        do actionReplace
        file d.ffs
        tell dialog
          > dialog: message | AAAAAAAA-*can't be replaced, as AAAAAAAA-* is replaced already | OK*
        answer OK
        menu Take back this change
          > menu: *, Remove, Keep in place, Take back this change, *
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
        tell tab
          > tab: gray
        menu
          > menu: *, Remove, Keep in place, Expand*
        '''),
    'changes of all kinds': (files_of_volume, '''
        open image.bin
        select 0.0.1.0
        menu Replace body...
          > menu: *
        tell dialog
          > dialog: Select raw file to replace body | Raw files (*.raw *.bin);;All files (*)
        file body.bin
        select 0.0.0
        do actionInsertBefore
        tell dialog
          > dialog: Select FFS file to insert | FFS files (*.ffs *.bin);;All files (*)
        file c.ffs
        tell tree
          > tree: current 0.0.1 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | c.ffs | Insert | File
          > tree: 0.0.2.0 | Raw section | Replace | Section
        select 0.0.2
        do actionInsertAfter
        file d.ffs
        do actionInsertInto
        tell dialog
          > dialog: Select section file to insert | Section files (*.sct *.bin);;All files (*)
        file section.sct
        select 0.0
        do actionInsertInto
        file e.ffs
        select 0.0.1
        do actionKeepInPlace
        settle
        # The new file in front of it has no place there now
        tell tab
          > tab: in front | Can't be saved: EfiFirmwareFileSystem2Guid lacks 40h bytes*
          > *
          > tab: - Refused | *
          > tab: - - In the way | *
          > tab: - - Way out | Let go of the item that is kept in place*
          > tab: Changes
          > *
          > *
          > *
          > *
          > *
          > tab: - Keep | AAAAAAAA-0000-0000-0000-000000000000 in place (0.0.0 at 48h)
        tell action actionKeepInPlace
          > action: Keep in place [x]
        tell tree
          > tree: current 0.0.1 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | c.ffs | Insert | File
          > tree: 0.0.1 | AAAAAAAA-0000-0000-0000-000000000000 | Keep | File
          > tree: 0.0.2.0 | Raw section | Replace | Section
          > tree: 0.0.2.1 | section.sct | Insert | Section
          > tree: 0.0.3 | d.ffs | Insert | File
          > tree: 0.0.4 | e.ffs | Insert | File
        do actionKeepInPlace
        tell action actionKeepInPlace
          > action: Keep in place
        do actionRemove
        settle
        tell tab
          > tab: in front | Can be saved*
          > tab: Changes
          > tab: - Replace | the body of Raw section of BBBBBBBB-* with body.bin (0.0.1.0 at A0h)
          > tab: - Insert | c.ffs before AAAAAAAA-0000-0000-0000-000000000000 (0.0.0 at 48h)
          > tab: - Insert | d.ffs after BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
          > tab: - Insert | section.sct into BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
          > tab: - Insert | e.ffs into EfiFirmwareFileSystem2Guid (0.0 at 0h)
          > tab: - Remove | AAAAAAAA-0000-0000-0000-000000000000 (0.0.0 at 48h)
        picture tree
        do actionTakeBackLast
        do actionTakeBackLast
        tell tree
          > tree: current 0.0.1 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | c.ffs | Insert | File
          > tree: 0.0.2.0 | Raw section | Replace | Section
          > tree: 0.0.2.1 | section.sct | Insert | Section
          > tree: 0.0.3 | d.ffs | Insert | File
        '''),
    'an inserted line': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionInsertAfter
        file c.ffs
        settle
        select 0.0.1
        tell tree
          > tree: current 0.0.1 | c.ffs | File
          > tree: 0.0.1 | c.ffs | Insert | File
        tell info
          > info: empty
        menu
          > menu: Take back this change
        tell action actionCopyItemName
          > action: Copy item name gray
        tell action actionKeepInPlace
          > action: Keep in place gray
        select 0.0.2
        tell info
          > info: Base: 88h
        select 0.0.1
        menu Take back this change
          > menu: Take back this change
        tell tree
          > tree: current *
        tell tab
          > tab: gray
        '''),
    'no whole file': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionReplace
        file text.ffs
        tell dialog
          > dialog: message | The new data isn't a whole file with a valid header.* | OK*
        answer OK
        lock c.ffs
        do actionReplace
        file c.ffs
        tell dialog
          > dialog: message | *c.ffs can't be read | OK*
        answer OK
        do actionReplace
        answer Cancel
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
        tell tab
          > tab: gray
        '''),
    'no room': (files_of_volume, '''
        open image.bin
        select 0.0.1
        do actionRemove
        settle
        tell tab
          > tab: behind | Can be saved*
          > tab: Changes
          > tab: - Remove | BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
        select 0.0.0
        do actionInsertAfter
        file large.ffs
        settle
        tell tab
          > tab: in front | Can't be saved: *lacks *h bytes*
          > tab: What is in the way
          > tab: - Refused | *lacks *h bytes
          > tab: - - In the way | It can't grow, as the image keeps its size
          > tab: - - Way out | Remove a file from it, or use a smaller one
          > tab: Changes
          > tab: - Remove | BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
          > tab: - Insert | large.ffs after AAAAAAAA-0000-0000-0000-000000000000 (0.0.0 at 48h)
        picture refused
        select-line Refused
        line-menu
          > line-menu: Copy, Copy all
        double-click-line Remove |
        dark
        picture dark
        tell tree
          > tree: current 0.0.2 | BBBBBBBB-0000-0000-0000-000000000000 | File
          > tree: 0.0.1 | large.ffs | Insert | File
          > tree: 0.0.2 | BBBBBBBB-0000-0000-0000-000000000000 | Remove | File
        select-line large.ffs after
        line-menu Copy
          > line-menu: Take back this change, Copy, Copy all
        tell clipboard
          > clipboard: Insert*large.ffs after AAAAAAAA-0000-0000-0000-000000000000 (0.0.0 at 48h)
        select-line large.ffs after
        line-menu Take back this change
          > line-menu: Take back this change, Copy, Copy all
        settle
        tell tab
          > tab: in front | Can be saved*
          > tab: Changes
          > tab: - Remove | BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
        '''),
    'another image after changes': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionRemove
        open other.bin
        tell tree
          > tree: current 0 | UEFI image | Image
        tell tab
          > tab: gray
        tell action actionTakeBackLast
          > action: Take back the last change gray
        select 0.0.0
        do actionRemove
        settle
        tell tree
          > tree: current 0.0.0 | CCCCCCCC-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | CCCCCCCC-0000-0000-0000-000000000000 | Remove | File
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
