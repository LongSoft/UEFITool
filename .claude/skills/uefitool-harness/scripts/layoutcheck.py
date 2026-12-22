"""Reads the log of size changes (uefitool_snapshot --layout-log). The tool grows, shrinks, removes and doubles
files and sections of an image, each in a build of its own, parses the result and compares both trees without the
builder's help. It writes what it can't explain as a problem, and every message that is new as it is.

A build may fail for a lack of room or an item that has to stay, and has to say so then. A new message is fine only
when the change asks for it: a hash over the change, a second file of the same name, data that isn't whole any
more, or the copy of a doubled item at its place. harness.py layout-check calls this.
"""
import collections
import re

STEP = re.compile(r'^# (grow by [0-9A-F]+h|shrink|remove|double) \[([0-9.]+)\] (file|section) '
                  r'in (the image|packed data)$')
ERROR = re.compile(r'^error (\d+) missing ([0-9A-F]+)h$')
MESSAGE = re.compile(r'^message \[([0-9.]+|-)\] (warning|error) (.*)$')
BUILT = re.compile(r'^built moved=\d+ linked=\d+ notLinked=\d+ grown=\d+$')
COPY = re.compile(r'^copy \[([0-9.]+)\]$')  # Where the copy of a doubled item is
# The errors that a change of size can end in, by their number in ReplaceErrors
OTHER_SIZE, NOT_PACKABLE, NO_ROOM, SIZE_TOO_LARGE, HAS_TO_STAY, LINKED_TWO_WAYS = 2, 5, 6, 7, 10, 11
EXPECTED_ERRORS = {OTHER_SIZE: 'has to keep its size', NOT_PACKABLE: "can't be packed", NO_ROOM: 'lacks room',
                   SIZE_TOO_LARGE: 'too large for its header', HAS_TO_STAY: 'would move what has to stay',
                   LINKED_TWO_WAYS: 'would link code by a guess'}
# What a hash or signature covers, or a range that can't be verified any more, as the item that gave its
# addresses is gone
HASHES = re.compile(r'\b(?:hash|hashes|signature|signed|verified)\b', re.I)
DUPLICATE = re.compile(r'\bduplicate GUID\b')
# Data that is read as a whole, so that it is wrong with bytes more or less
WHOLE_DATA = re.compile(r'\b(?:Apriori file has size|Unaligned volume)\b')


def is_in(path, holder):
    return path == holder or path.startswith(holder + '.')


def around(path):
    return path.rpartition('.')[0]


def is_expected(step, path, text, copy):
    """Whether a change like this one brings such a message"""
    operation, item = step.group(1), step.group(2)
    if HASHES.search(text):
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


def steps_of(log):
    """The lines of each build, with the one that names it"""
    steps = []
    for line in log.splitlines():
        if line.startswith('# '):
            steps.append([line])
        elif steps and line != 'done':
            steps[-1].append(line)
    return steps


def unexplained_in(lines):
    step = STEP.match(lines[0])
    if not step:
        return ['unknown step: ' + lines[0]]
    found = []
    error = ERROR.match(lines[1]) if len(lines) > 1 else None
    if error:
        if int(error.group(1)) not in EXPECTED_ERRORS:
            found.append(lines[1])
        if len(lines) < 3:
            found.append('the build fails without a reason')
    elif len(lines) < 2 or not BUILT.match(lines[1]):
        found.append('no result of the build')
    rest = lines[2:] if not error else []
    copies = [COPY.match(line).group(1) for line in rest if COPY.match(line)]
    copy = copies[0] if copies else None
    for line in rest:
        message = MESSAGE.match(line)
        if COPY.match(line):
            continue
        if not message or not is_expected(step, message.group(1), message.group(3), copy):
            found.append(line)
    return ['%s: %s' % (lines[0][2:], line) for line in found]


def unexplained(_, log):
    """What a user would have to be told is a bug"""
    found = [line for lines in steps_of(log) for line in unexplained_in(lines)]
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
    return ['%s %d' % pair for pair in sorted(counts.items())]
