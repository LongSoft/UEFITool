"""Reads the log of size changes (uefitool_snapshot --layout-log). The tool grows, shrinks, removes and doubles
files and sections of an image, and grows and shrinks the microcode updates that a FIT leads to. Each change is a
build of its own. It parses the result and compares both trees without the builder's help, and writes what it can't
explain as a problem, and every message that is new as it is.

A build may fail for a lack of room or an item that has to stay, and has to say so then. A new message is fine only
when the change asks for it: a hash over the change, a second file of the same name, data that isn't whole any
more, or the copy of a doubled item at its place.

Each build also has the outcome a user would get for it: what is refused, and what is asked. That has to fit the
messages and effects the tool lists by itself. A build that took a step to make room, such as another order of
drivers, is made once more without the last step, and a step that wasn't needed is a problem too. harness.py
layout-check calls this.
"""
import collections
import re

STEP = re.compile(r'^# (grow by [0-9A-F]+h|shrink|remove|double) \[([0-9.]+)\] '
                  r'(file|section|microcode) in (the image|packed data)$')
ERROR = re.compile(r'^error (\d+) missing ([0-9A-F]+)h$')
MESSAGE = re.compile(r'^message \[([0-9.]+|-)\] (warning|error) (.*)$')
BUILT = re.compile(r'^built moved=\d+ linked=\d+ notLinked=(?P<not_linked>\d+) grown=\d+ '
                   r'passed=(?P<passed>\d+) reordered=(?P<reordered>\d+) widened=(?P<widened>\d+) '
                   r'versions=(?P<versions>\d+)$')
IMAGE = re.compile(r'^image [0-9a-f]{64}$')  # The SHA-256 of what was built, to compare two builders
COPY = re.compile(r'^copy \[([0-9.]+)\]$')  # Where the copy of a doubled item is
HASH_RISKS = {'broken-hash', 'unverified-hash'}
EFFECT_RISKS = HASH_RISKS | {'recovery', 'moved-target', 'wrong-checksum', 'start-order'}
RISKS = '|'.join(sorted(EFFECT_RISKS | {'own-file', 'volume-version', 'larger-window'}))
REFUSALS = 'build|not-parsed|tree|message|not-linked|container|capsule'
EFFECTS = re.compile(r'^effects((?: (?:%s))+)$' % RISKS)
OUTCOME = re.compile(r'^outcome (?:clean|asks(?P<only>(?: (?:%s))+)|refused(?P<kinds>(?: (?:%s))+)'
                     r'(?: asks(?P<risks>(?: (?:%s))+))?)$' % (RISKS, REFUSALS, RISKS))
# The errors that a change of size can end in, by their number in ReplaceErrors
OTHER_SIZE, NOT_PACKABLE, NO_ROOM, SIZE_TOO_LARGE = 2, 5, 6, 7
HAS_TO_STAY, LINKED_TWO_WAYS, NEEDS_VERSION_3 = 10, 11, 16
EXPECTED_ERRORS = {OTHER_SIZE: 'has to keep its size', NOT_PACKABLE: "can't be packed", NO_ROOM: 'lacks room',
                   SIZE_TOO_LARGE: 'too large for its header', HAS_TO_STAY: 'would move what has to stay',
                   LINKED_TWO_WAYS: 'would link code by a guess',
                   NEEDS_VERSION_3: 'is in a volume that has to stay one of version 2'}
# What a hash or signature covers, or a range that can't be verified any more, as the item that gave its
# addresses is gone
HASHES = re.compile(r'\b(?:hash|hashes|signature|signed|verified|measures no volume)\b', re.I)
DUPLICATE = re.compile(r'\bduplicate GUID\b')
# Data that is read as a whole, so that it is wrong with bytes more or less
WHOLE_DATA = re.compile(r'\b(?:Apriori file has size|Unaligned volume)\b')
# Packed data that is damaged. Packed again, it is whole, and the parser can tell what else is wrong with it
DAMAGED = re.compile(r'^\[([0-9.]+)\] error SEC-018\b', re.M)
# The PEI and the DXE one list what firmware starts first
APRIORI_FILE = re.compile(r'^\[([0-9.]+)\] File / [^|]*\| (?:1B45CC0A-156A-428A-AF62-49864DA0E6E6|'
                          r'FC510EE7-FFDC-11D4-BD41-0080C73C8881)\b', re.M)
# The table of a hash file has two layouts, and nothing in the file tells which. So one that grows by a few bytes
# can have the size of the other table, which the parser takes for a header that states the table alone
SHORT_SIZE = re.compile(r'^message \[([0-9.]+)\] warning PHX-001\b')
# A FIT can have an entry for the start of the free space, for an update that is added later or for a range that is
# measured. A new file there brings the same question, whatever makes the builder put it there
FREE_SPACE = re.compile(r'^problem \[[0-9.]+\] Address [0-9A-F]+h led to "Volume free space", and leads to ')


def is_in(path, holder):
    return path == holder or path.startswith(holder + '.')


def around(path):
    return path.rpartition('.')[0]


def is_expected(step, path, text, copy, damaged):
    """Whether a change like this one brings such a message"""
    operation, item = step.group(1), step.group(2)
    if HASHES.search(text) or path in damaged:
        return True
    if DUPLICATE.search(text):
        return operation == 'double'
    # The copy is new bytes at a place of their own, which its parts may not be aligned for
    if copy and path != '-' and is_in(path, copy):
        return True
    if WHOLE_DATA.search(text):
        return operation != 'double' and (path == '-' or is_in(path, around(item)))
    # What the parser says about the changed item itself is about its new bytes
    return operation != 'remove' and path != '-' and is_in(path, item)


def is_wrong_hash(text):
    """Whether a message is about data and its hash, and not about a table of hashes that can't be read"""
    return bool(HASHES.search(text)) and 'corrupted' not in text


def is_own(step, path, text, copy):
    """Whether a message is about the new bytes themselves"""
    if DUPLICATE.search(text) or (copy and path != '-' and is_in(path, copy)):
        return True
    return step.group(1) != 'remove' and path != '-' and is_in(path, step.group(2))


def outcome_of(lines):
    """The refusals and questions of a build, None if its log doesn't end with them"""
    outcome = OUTCOME.match(lines[-1])
    if not outcome:
        return None
    return (set((outcome.group('kinds') or '').split()),
            set((outcome.group('only') or outcome.group('risks') or '').split()))


def wrong_in_outcome(step, lines, copy, sets_start_order):
    """What a user would be told that the rest of the log doesn't fit, or wouldn't be told"""
    outcome = outcome_of(lines)
    if outcome is None:
        return ['no outcome']
    refused, asked = outcome
    if ERROR.match(lines[1]):
        return [] if 'build' in refused and not asked else ['the build failed, but ' + lines[-1]]

    found = ['refused for its tree'] if 'tree' in refused else []
    messages = [m for m in map(MESSAGE.match, lines) if m]
    notes = [line.partition('] ')[2] for line in lines if line.startswith('note [')]
    unnamed = False
    for message in messages:
        path, level, text = message.groups()
        told = '%s %s' % (level, text)
        if any(note == told or note.startswith(told + ', ') for note in notes):  # Behind the comma it says why
            continue
        if is_own(step, path, text, copy):
            named = 'own-file' in asked or 'message' in refused
        elif is_wrong_hash(text):
            named = refused or asked & HASH_RISKS
            unnamed = unnamed or not asked & HASH_RISKS
        else:
            unnamed = True
            named = 'own-file' in asked or 'message' in refused
        if not named:
            found.append('nothing asks about ' + message.group(0))
    if 'message' in refused and not unnamed:
        found.append('refused for messages that a question is about')

    built = BUILT.match(lines[1])
    effects = {risk for m in map(EFFECTS.match, lines) if m for risk in m.group(1).split()}
    if built and built.group('versions') != '0':
        effects.add('volume-version')
    if built and built.group('widened') != '0':
        effects.add('larger-window')
    found += ['nothing asks about ' + risk for risk in sorted(effects - asked)]
    # A copy of the volume the machine starts from is asked about too, which isn't an effect
    expected = effects | {'recovery'} | ({'own-file'} if messages else set())
    found += ['no reason to ask about ' + risk for risk in sorted(asked - expected)]

    has_wrong_code = bool(built) and built.group('not_linked') != '0'
    if has_wrong_code and 'not-linked' not in refused:
        found.append('new code is linked for another place, but ' + lines[-1])
    if built and not has_wrong_code and 'not-linked' in refused:
        found.append('refused for new code that is linked for its place')
    has_reason = sets_start_order or not built or built.group('reordered') != '0'
    if 'start-order' in effects and not has_reason:
        found.append('drivers start in another order, but no volume got one')
    return found


def steps_of(log):
    """The lines of each build, with the one that names it"""
    steps = []
    for line in log.splitlines():
        if line.startswith('# '):
            steps.append([line])
        elif steps and line != 'done':
            steps[-1].append(line)
    return steps


def is_built(lines):
    """Whether a build gave an image, and wasn't refused"""
    return len(lines) > 1 and BUILT.match(lines[1]) is not None


def is_read_as_short(lines):
    """Whether the parser gives a file that grew another size than its header, and the image isn't saved"""
    step, outcome = STEP.match(lines[0]), outcome_of(lines)
    if not step or not step.group(1).startswith('grow') or outcome is None or 'tree' not in outcome[0]:
        return False
    return any(m.group(1) == step.group(2) for m in map(SHORT_SIZE.match, lines) if m)


def is_asked_about(line, lines):
    """Whether a file that passed others lies where an address led to free space, which the user is asked about"""
    built, outcome = BUILT.match(lines[1]), outcome_of(lines)
    if not built or built.group('passed') == '0' or outcome is None:
        return False
    return bool(FREE_SPACE.match(line)) and 'moved-target' in outcome[1]


def unexplained_in(lines, damaged, apriori_files):
    step = STEP.match(lines[0])
    if not step:
        return ['unknown step: ' + lines[0]]
    if is_read_as_short(lines):
        return []
    found = []
    error = ERROR.match(lines[1]) if len(lines) > 1 else None
    if error:
        if int(error.group(1)) not in EXPECTED_ERRORS:
            found.append(lines[1])
        if len([line for line in lines[2:] if not line.startswith('outcome ')]) < 1:
            found.append('the build fails without a reason')
    elif not is_built(lines):
        found.append('no result of the build')
    rest = lines[2:] if not error else []
    copies = [COPY.match(line).group(1) for line in rest if COPY.match(line)]
    copy = copies[0] if copies else None
    for line in rest:
        message = MESSAGE.match(line)
        known = IMAGE.match(line) or COPY.match(line) or EFFECTS.match(line)
        if known or line.startswith(('note [', 'outcome ')) or is_asked_about(line, lines):
            continue
        if not message or not is_expected(step, message.group(1), message.group(3), copy, damaged):
            found.append(line)
    if error or is_built(lines):
        sets_start_order = any(is_in(step.group(2), file) for file in apriori_files)
        found += wrong_in_outcome(step, lines, copy, sets_start_order)
    return ['%s: %s' % (lines[0][2:], line) for line in found]


def unexplained(snapshot, log):
    """What a user would have to be told is a bug"""
    damaged = set(DAMAGED.findall(snapshot))
    apriori_files = APRIORI_FILE.findall(snapshot)
    found = [line for lines in steps_of(log) for line in unexplained_in(lines, damaged, apriori_files)]
    if not log.endswith('done\n'):
        found.append('the log has no end')
    return found


def not_built(log):
    """How many changes an image has no room for, by the reason"""
    counts = collections.Counter()
    for lines in steps_of(log):
        error = ERROR.match(lines[1]) if len(lines) > 1 else None
        if error and int(error.group(1)) in EXPECTED_ERRORS:
            counts[EXPECTED_ERRORS[int(error.group(1))]] += 1
        counts['would get another size'] += is_read_as_short(lines)
    return ['%s %d' % pair for pair in sorted(counts.items()) if pair[1]]


def steps_by_name(log):
    """The lines of each build behind its name, which counts how often it came before"""
    steps, seen = {}, collections.Counter()
    for lines in steps_of(log):
        steps[(lines[0][2:], seen[lines[0]])] = lines[1:]
        seen[lines[0]] += 1
    return steps


def verdict_on(old, new):
    """What became of a change that both logs have, and the line that shows it"""
    failed, fails = (bool(lines) and bool(ERROR.match(lines[0])) for lines in (old, new))
    images = [[line for line in lines if IMAGE.match(line)] for lines in (old, new)]
    if failed != fails:
        verdict = 'fails now' if fails else 'built now'
    elif fails:
        verdict = 'the same' if old == new else 'fails for another reason'
    else:
        verdict = 'the same' if images[0] == images[1] else 'another image'
    return verdict, '' if verdict == 'the same' or not new else new[0]


def compared(old_log, new_log):
    """What became of every change of two logs of one image, in their order: (verdict, change, new line). A check
    only judges what was built, so a refusal that got worse shows nowhere else"""
    old, new = steps_by_name(old_log), steps_by_name(new_log)
    found = []
    for step in list(new) + [step for step in old if step not in new]:
        if step in old and step in new:
            verdict, line = verdict_on(old[step], new[step])
        else:
            verdict, line = 'only in the %s log' % ('new' if step in new else 'old'), ''
        found.append((verdict, step[0], line))
    return found
