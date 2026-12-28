"""Runs UEFIBuild once for each way it can end, as scripts see it: exit code, output and the files it leaves.
harness.py cli calls this.

Whatever a run does, the image and the files the changes use stay as they are, nothing is left of a run that
failed, and a run that leaves no new image says why on stderr.
"""
import collections
import json
import os
import shutil
import subprocess

import make_crafted
import utefschema

# words are what the tool is started with, text is printed on stdout or stderr, and new names the files it makes.
# holds says of the bytes of the first of them whether they are right
Case = collections.namedtuple('Case', 'name words code text new holds', defaults=(None,))
Outcome = collections.namedtuple('Outcome', 'code out err')

FIRST = '33333333-0000-0000-0000-000000000001'
SECOND = '33333333-0000-0000-0000-000000000002'
ELSEWHERE = '33333333-0000-0000-0000-000000000009'
FREEFORM, DRIVER, PE32 = 0x02, 0x07, 0x10
NEW_BODY = b'a new body of another size'
SPACED = 'new image \u00fc.bin'
REPO = os.path.join(os.path.dirname(os.path.abspath(__file__)), *['..'] * 4)
SCHEMA = utefschema.load(REPO)
NAMED_VOLUME = '44444444-0000-0000-0000-000000000040'
TWIN = '33333333-0000-0000-0000-000000000003'  # Of two files
OLD_REGION, NEW_REGION = b'platform data...' * 0x100, b'other platform..' * 0x100
RISKS = ('broken-hash', 'unverified-hash', 'recovery', 'moved-target', 'wrong-checksum', 'own-file', 'start-order',
         'volume-version', 'larger-window')
LONG = '/'.join(['long' * 25] * 3) + '/'  # More letters than the 260 that Windows takes by itself


def utef_list(*changes, **start):
    """A list of changes as other programs write them"""
    lines = [dict({'kind': 'start', 'format': 'utef', 'version': 1, 'content': 'changes'}, **start)]
    lines += [dict({'kind': 'change'}, **change) for change in changes] + [{'kind': 'end'}]
    return ''.join(json.dumps(line) + '\n' for line in lines).encode()


def image_with_parts():
    """An image with everything that a change can name: regions, a volume with a GUID, two files with the same one,
    and microcode"""
    def file(guid, body):
        return make_crafted.ffs_file(guid, FREEFORM, make_crafted.raw_section(body))
    named = make_crafted.named_volume(NAMED_VOLUME, [file(FIRST, b'the first file'), file(TWIN, b'twin file 1'),
                                                     file(TWIN, b'twin file 2')], size=0x2000)
    updates = make_crafted.updates(0x800) + b'\xff' * 0x800
    return (make_crafted.descriptor({0: (0, 0), 4: (1, 1), 1: (2, 0x13)}) + OLD_REGION + named
            + make_crafted.volume_with_updates(updates, [0, 0x800, 0x1000]))


def write_inputs(folder):
    """The image, and the files the cases use"""
    first = make_crafted.ffs_file(FIRST, FREEFORM, make_crafted.raw_section(b'the first file'))
    second = make_crafted.ffs_file(SECOND, FREEFORM, make_crafted.raw_section(b'the second file'))
    changes = '# A comment\r\nreplace %s 19 body new body.bin\r\nremove %s\r\n' % (FIRST, SECOND)
    files = {
        'image.bin': make_crafted.volume([first, second], size=0x1000),
        'new body.bin': NEW_BODY,
        'large.bin': b'L' * 0x2000,
        # Its section says that it is a PE32 image, which the parser warns about
        'strange.ffs': make_crafted.ffs_file(ELSEWHERE, DRIVER, make_crafted.section(PE32, b'N' * 0x40)),
        'changes.txt': changes.encode(),
        'changes.utef': utef_list({'do': 'replace', 'item': {'guid': FIRST, 'number': 25}, 'part': 'body',
                                   'file': 'new body.bin'}, {'do': 'remove', 'item': {'guid': SECOND}}),
        'bytes.utef': utef_list({'do': 'replace', 'item': {'guid': FIRST, 'number': 25}, 'part': 'body',
                                 'bytes': NEW_BODY.hex()}),
        'condition.utef': utef_list({'do': 'remove', 'item': {'guid': SECOND}, 'only_if': 'the moon is full'}),
        'other image.utef': utef_list({'do': 'remove', 'item': {'guid': SECOND}}, image={'sha256': '0' * 64, 'size': 1}),
        'mistake.txt': b'remove\n',
        'place.txt': b'remove item 0.0.0\n',
        'protected/image.bin': make_crafted.volume([first], size=0x1000),
        'kept.bin': b'an older image',
        'parts.bin': image_with_parts(),
        'region.bin': NEW_REGION,
        'new.ffs': make_crafted.ffs_file(ELSEWHERE, FREEFORM, make_crafted.raw_section(b'an inserted file')),
        'new.sct': make_crafted.raw_section(b'an inserted section'),
        '-new.bin': NEW_BODY,
        LONG + 'image.bin': make_crafted.volume([first, second], size=0x1000),
        LONG + 'changes.txt': changes.encode(),
        LONG + 'new body.bin': NEW_BODY,
    }
    for name, data in files.items():
        path = os.path.join(folder, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'wb') as f:
            f.write(data)
    os.chmod(os.path.join(folder, 'protected'), 0o500)
    os.chmod(os.path.join(folder, 'kept.bin'), 0o400)


def holding(*parts, without=()):
    """Whether an image has all of the parts, in this order, and none of the others"""
    def check(data):
        places = [data.find(part) for part in parts]
        return -1 not in places and places == sorted(places) and not any(part in data for part in without)
    return check


# The mode of a folder protects nothing on Windows, only a rule of its access list does
NOT_ON_WINDOWS = ('output in a protected folder', 'plan for a protected folder')


def naming_cases():
    """Every way to name an item, and every change to one that the other cases lack"""
    first, twins = b'the first file', (b'twin file 1', b'twin file 2')
    inserted, section = b'an inserted file', b'an inserted section'
    cpus = [cpu.to_bytes(4, 'little') for cpu in make_crafted.MICROCODE_CPUS]
    saved = ('new.bin', 'new.bin.log')

    def case(name, words, holds):
        return Case(name, ['parts.bin'] + words + ['-o', 'new.bin'], 0, 'Saved as new.bin', saved, holds)
    return [
        case('region', ['replace', 'region', 'PDR', 'region.bin'],
             holding(NEW_REGION, first, without=[OLD_REGION])),
        case('microcode', ['remove', 'microcode', '%X' % make_crafted.MICROCODE_CPUS[2], '--allow', 'recovery'],
             holding(first, *cpus[:2], without=cpus[2:])),
        case('into a volume', ['insert', 'into', 'volume', NAMED_VOLUME, 'new.ffs'],
             holding(first, *twins, inserted)),
        case('before a file', ['insert', 'before', TWIN, '1/2', 'new.ffs'], holding(first, inserted, *twins)),
        case('into a file', ['insert', 'into', FIRST, 'new.sct'], holding(first, section, *twins)),
        case('second of two', ['remove', TWIN, '2/2'], holding(first, twins[0], without=[twins[1]])),
        case('all of two', ['remove', TWIN, 'all'], holding(first, without=twins)),
        case('a file', ['remove', FIRST, 'file'], holding(*twins, without=[first])),
        case('at an address', ['remove', 'at', '2060'], holding(*twins, without=[first])),
        case('item of the tree', ['remove', 'item', '0.2.0.1'], holding(first, twins[1], without=[twins[0]])),
        case('bytes at an offset', [FIRST, '19', 'O:4:' + b'FIRST'.hex()],
             holding(b'the FIRST file', *twins, without=[first])),
        Case('one of two not said', ['parts.bin', 'remove', TWIN, '-o', 'new.bin'], 2, '2 items fit', ()),
        Case('name behind --', ['parts.bin', '--output', 'new.bin', '--', 'replace', FIRST, '19', 'body',
                                '-new.bin'],
             0, 'Saved as new.bin', saved, holding(NEW_BODY, *twins, without=[first])),
    ]


def cases(folder):
    """What to run in the folder, whose path makes some of the names absolute"""
    image, saved = 'image.bin', ('new.bin', 'new.bin.log')
    return [
        Case('help', ['--help'], 0, 'Usage:', ()),
        Case('short help', ['-h'], 0, 'Usage:', ()),
        Case('version', ['--version'], 0, 'UEFIBuild ', ()),
        Case('short version', ['-v'], 0, 'UEFIBuild ', ()),
        Case('no words', [], 1, '--help', ()),
        Case('unknown option', [image, 'changes.txt', '--force'], 1, '--force', ()),
        Case('unknown risk', [image, 'changes.txt', '--plan', '--allow', 'all'], 1, 'broken-hash', ()),
        Case('no output', [image, 'changes.txt'], 1, '-o FILE', ()),
        Case('plan', [image, 'changes.txt', '--plan'], 0, 'can be saved', ()),
        Case('plan with output and log', [image, 'changes.txt', '--plan', '--log', '-o', 'new.bin'], 0,
             'What was done', ()),
        Case('list', [image, 'changes.txt', '-o', 'new.bin'], 0, 'Saved as new.bin', saved),
        Case('list in UTEF', [image, 'changes.utef', '-o', 'new.bin'], 0, 'Saved as new.bin', saved),
        Case('list in UTEF with bytes', [image, 'bytes.utef', '-o', 'new.bin'], 0, 'Saved as new.bin', saved),
        Case('unknown condition', [image, 'condition.utef', '-o', 'new.bin'], 2, 'Line 2: ', ()),
        Case('UTEF for another image', [image, 'other image.utef', '-o', 'new.bin'], 2, 'SHA-256', ()),
        Case('outcome in UTEF', [image, 'changes.utef', '-o', 'new.bin', '--log', '--utef'], 0, '"done"', saved),
        Case('refusal in UTEF', [image, 'replace', FIRST, '19', 'body', 'large.bin', '--plan', '--utef'], 3,
             '"refused"', ()),
        Case('wrong words in UTEF', [image, 'changes.txt', '--utef'], 1, '"wrong-arguments"', ()),
        Case('no image in UTEF', ['missing.bin', 'changes.txt', '--plan', '--utef'], 6, '"wrong-file"', ()),
        Case('names with spaces', [os.path.join(folder, image), 'replace', FIRST, '19', 'body', 'new body.bin',
                                   '-o', SPACED], 0, 'Saved as', (SPACED, SPACED + '.log')),
        Case('long names', [LONG + image, LONG + 'changes.txt', '-o', LONG + 'new.bin'], 0, 'Saved as',
             (LONG + 'new.bin', LONG + 'new.bin.log')),
        Case('patch', [image, FIRST, '19', 'P:%s:%s' % (b'first'.hex(), b'FIRST'.hex()), '-o', 'new.bin'], 0,
             'Patch ', saved),
        Case('mistake in a list', [image, 'mistake.txt', '-o', 'new.bin'], 2, 'Line 1: ', ()),
        Case('place in another image', [image, 'place.txt', '-o', 'new.bin'], 2, 'SHA-256', ()),
        Case('item not there', [image, 'remove', ELSEWHERE, '--plan'], 2, "isn't in the image", ()),
        Case('no room', [image, 'replace', FIRST, '19', 'body', 'large.bin', '-o', 'new.bin'], 3, 'Refused: ', ()),
        Case('plan without room', [image, 'replace', FIRST, '19', 'body', 'large.bin', '--plan'], 3, 'Refused: ',
             ()),
        Case('open question', [image, 'insert', 'after', FIRST, 'strange.ffs', '-o', 'new.bin'], 4,
             '--allow own-file', ()),
        Case('wrong answer', [image, 'insert', 'after', FIRST, 'strange.ffs', '-o', 'new.bin', '--allow',
                              'recovery'], 4, '--allow own-file', ()),
        Case('answered question', [image, 'insert', 'after', FIRST, 'strange.ffs', '-o', 'new.bin', '--allow',
                                   'own-file'], 0, 'Allowed own-file', saved),
        Case('every answer', [image, 'changes.txt', '--plan']
             + [word for risk in RISKS for word in ('--allow', risk)], 0, 'can be saved', ()),
        Case('nothing to change', [image, FIRST, '19', 'P:00:01', '-o', 'new.bin'], 5, 'Nothing in ', ()),
        Case('missing image', ['missing.bin', 'changes.txt', '--plan'], 6, 'missing.bin', ()),
        Case('missing file', [image, 'replace', FIRST, 'missing.ffs', '-o', 'new.bin'], 6, 'missing.ffs', ()),
        Case('output is the image', [image, 'changes.txt', '-o', './image.bin'], 6, './image.bin', ()),
        Case('output is a used file', [image, 'changes.txt', '-o', 'new body.bin'], 6, 'new body.bin', ()),
        Case('output is a folder', [image, 'changes.txt', '-o', 'protected'], 6, 'protected', ()),
        Case('output in no folder', [image, 'changes.txt', '-o', 'missing/new.bin'], 6, 'missing/new.bin', ()),
        Case('output in a protected folder', [image, 'changes.txt', '-o', 'protected/new.bin'], 6,
             'No new file can be made in the folder for protected/new.bin', ()),
        Case('plan for a protected folder', [image, 'changes.txt', '-o', 'protected/new.bin', '--plan'], 6,
             'No new file can be made in the folder for protected/new.bin', ()),
        Case('protected output', [image, 'changes.txt', '-o', 'kept.bin'], 6, 'kept.bin is write-protected', ()),
        Case('plan for a protected output', [image, 'changes.txt', '-o', 'kept.bin', '--plan'], 6,
             'kept.bin is write-protected', ()),
    ] + naming_cases()


def snapshot(folder):
    """The bytes of all files in the folder, by their names in it, with / between folders on any system"""
    found = {}
    for root, _, names in os.walk(folder):
        for name in names:
            path = os.path.join(root, name)
            with open(path, 'rb') as f:
                found[os.path.relpath(path, folder).replace(os.sep, '/')] = f.read()
    return found


def stream_faults(printed, code):
    """What is wrong about an outcome for other programs, which is all that stdout may hold"""
    if '\r' in printed or not printed.endswith('\n'):
        return ['wrong line ends']
    try:
        lines = [json.loads(line) for line in utefschema.lines_of(printed)]
    except ValueError as e:
        return ['not all lines are JSON: %s' % e]
    kinds = [line['kind'] for line in lines]
    if kinds[0] != 'start' or kinds[-1] != 'end' or lines[-1]['exit_code'] != code:
        return ['wrong start or end']
    return utefschema.stream_faults(printed, SCHEMA)


def faults(case, outcome, before, after):
    """What is wrong about a run, from what it printed and the files before and after it"""
    out = []
    if outcome.code != case.code:
        out.append('exit code %d, not %d' % (outcome.code, case.code))
    if outcome.code and not outcome.err.strip():
        out.append('nothing on stderr')
    if not outcome.code and outcome.err:
        out.append('on stderr: %r' % outcome.err[:80])
    if case.text not in outcome.out + outcome.err:
        out.append("%r isn't printed" % case.text)
    if '--utef' in case.words:
        out += stream_faults(outcome.out, outcome.code)
    out += ['%s is missing' % name for name in case.new if name not in after]
    if case.holds and case.new[0] in after and not case.holds(after[case.new[0]]):
        out.append('%s holds something else' % case.new[0])
    out += ['%s is left over' % name for name in sorted(set(after) - set(before) - set(case.new))]
    for name in sorted(set(before) - set(case.new)):
        if name not in after:
            out.append('%s is gone' % name)
        elif after[name] != before[name]:
            out.append('%s changed' % name)
    return out


# Examples of the exchange format: a list of changes, what the program says about it, and the words it needs
# for that
EXAMPLES = (('changes_done.utef', 'outcome.utef', ['--log']),
            ('changes_no_room.utef', 'outcome_no_room.utef', []),
            ('changes_question.utef', 'outcome_question.utef', []))


def outcome_faults(example, printed):
    """What differs between an example of an outcome and what the program printed, but for the program's version"""
    try:
        old, new = [[json.loads(line) for line in utefschema.lines_of(data.decode('utf-8'))]
                    for data in (example, printed)]
    except ValueError:
        return ['no stream']
    for lines in (old, new):
        lines[0].pop('program_version', None)
    if len(old) != len(new):
        return ['%d lines, not %d' % (len(new), len(old))]
    return ['line %d is another one' % n for n, (a, b) in enumerate(zip(old, new), 1) if a != b]


def check_examples(tool, folder):
    """Runs the lists among the examples and yields the name, the exit code and the faults of each outcome"""
    examples = os.path.join(REPO, 'common', 'utef', 'examples')
    os.makedirs(folder)
    with open(os.path.join(examples, 'tree.utef'), encoding='utf-8') as f:
        size = json.loads(f.readline())['image']['size']
    with open(os.path.join(examples, 'tree.utef.data'), 'rb') as f, \
            open(os.path.join(folder, 'image.bin'), 'wb') as image:
        image.write(f.read(size))
    for changes, outcome, words in EXAMPLES:
        shutil.copyfile(os.path.join(examples, changes), os.path.join(folder, changes))
        r = subprocess.run([tool, 'image.bin', changes, '-o', outcome + '.bin', '--utef'] + words, cwd=folder,
                           capture_output=True, timeout=120)
        with open(os.path.join(examples, outcome), 'rb') as f:
            wrong = outcome_faults(f.read(), r.stdout)
        yield outcome, r.returncode, wrong or stream_faults(r.stdout.decode('utf-8'), r.returncode)


def body_faults(extract, folder):
    """Whether UEFIExtract finds the new body in the saved image"""
    subprocess.run([extract, SPACED, FIRST, '-o', 'extracted', '-m', 'body', '-t', '19'], cwd=folder,
                   capture_output=True, timeout=120)
    found = snapshot(os.path.join(folder, 'extracted')).get('body.bin')
    return [] if found == NEW_BODY else ['the new body is %r' % found]


def check(tool, extract, folder):
    """Runs all cases in a new folder and yields the name, the exit code and the faults of each"""
    os.makedirs(folder)
    write_inputs(folder)
    try:
        for case in cases(folder):
            if os.name == 'nt' and case.name in NOT_ON_WINDOWS:
                continue
            before = snapshot(folder)
            r = subprocess.run([tool] + case.words, cwd=folder, capture_output=True, timeout=120)
            # Read as bytes, as Python would hide wrong line ends
            out, err = r.stdout.decode('utf-8', 'replace'), r.stderr.decode('utf-8', 'replace')
            yield case.name, r.returncode, faults(case, Outcome(r.returncode, out, err), before, snapshot(folder))
        yield 'new body in the image', 0, body_faults(extract, folder)
    finally:
        os.chmod(os.path.join(folder, 'protected'), 0o700)
