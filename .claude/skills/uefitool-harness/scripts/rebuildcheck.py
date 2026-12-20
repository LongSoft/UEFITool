"""Compares the log of an image built anew (uefitool_snapshot --build-log) with the snapshot of the same image.
The builder and the parser calculate the same fields with code of their own. So every field the builder changed
must be one the parser calls invalid, with the same two values, and the other way around. A field can also change
because something below it did, which the log names. harness.py rebuild-check calls this.
"""
import re

import snapread

# The fields of the log that can be wrong by themselves, and their labels in the info of an item. The tail of a
# file has no line there, only a message. A volume's "Length" is the one of its blocks
LABELS = {
    ('File', 'File header checksum'): 'Header checksum',
    ('File', 'File data checksum'): 'Data checksum',
    ('Section', 'Section checksum'): 'Checksum',
    ('Volume', 'Volume header checksum'): 'Checksum',
}
FIELD = re.compile(r'^\[([0-9.]+)\] ([^:]+): (?:([0-9A-F]+)h, was ([0-9A-F]+)h|'
                   r'kept ([0-9A-F]+)h, calculated ([0-9A-F]+)h)(.*)$')
CAUSE = re.compile(r'^, as \[([0-9.]+)\] changed$')
COVERED = re.compile(r'^, covered by \[[0-9.]+\](?:, \[[0-9.]+\])*$')
PACKED = re.compile(r'^\[([0-9.]+)\] Unpacked data: changed at [0-9A-F]+h, packed data kept(.*)$')
STATE = re.compile(r"^\[([0-9.]+)\] Copied, its state isn't valid$")
HEADER = re.compile(r'^\[([0-9.]+)\] Header copied, it states [0-9A-F]+h bytes of a volume of [0-9A-F]+h$')
TOO_LONG = re.compile(r'Volume size stored in header [0-9A-F]+h (?:is cut short by|runs into the next volume)')
INVALID = re.compile(r'^([^:]+): ([0-9A-F]+)h(?: \(\d+\))?, invalid, should be ([0-9A-F]+)h')
NAMED_STATE = re.compile(r'^State: [0-9A-F]+h \(')
WRONG_TAIL = re.compile(r'Invalid file tail value ([0-9A-F]+)h')
WHOLE_IMAGE = re.compile(r'^# Image: (?:the same|\d+ bytes changed)$')
NEW_MESSAGE = re.compile(r'^new message: (.*)$')
# The block map of a damaged volume can run on into bytes that were changed, so its size is another wrong one
BLOCK_MAP = re.compile(r'^\[[0-9.]+\] error VOL-003: ')

# The header of a GUIDed section, without the CRC32 that follows it in one with a checksum
GUIDED_HEADER_SIZE = 0x18


def is_below(path, parent):
    return path.startswith(parent + '.')


class Changes:
    """The items whose fields changed, and those whose packed data stayed, which no change in them gets past"""
    def __init__(self):
        self.changed, self.packed = set(), set()

    def reaches(self, change, path):
        """Whether the change of one item changes the bytes of another one, or of itself"""
        if change not in self.changed or change != path and not is_below(change, path):
            return False
        return not any(is_below(change, p) and (p == path or is_below(p, path)) for p in self.packed)

    def any_in(self, path):
        return any(self.reaches(c, path) for c in self.changed)


def invalid_fields(items):
    """{(path, the field as the log names it): (stored, calculated)} of the fields the parser calls invalid.
    The calculated value is None where the snapshot doesn't say it"""
    fields = {}
    for item in items:
        # A file that has a name in place of a GUID is one of an older Phoenix volume, with a header of another
        # format, which the builder takes as it is
        if item['type'] == 'File' and any(line.startswith('File name: ') for line in item['info']):
            continue
        for line in item['info']:
            m = INVALID.match(line)
            # A CRC32 behind the header lies in the data it covers, so no value of it is right
            if not m or item['type'] == 'Section' and item['header'] <= GUIDED_HEADER_SIZE:
                continue
            for (kind, field), label in LABELS.items():
                if kind == item['type'] and label == m.group(1):
                    fields[item['path'], field] = (int(m.group(2), 16), int(m.group(3), 16))
        for text in item['messages']:
            m = WRONG_TAIL.search(text)
            if m:
                fields[item['path'], 'File tail'] = (int(m.group(1), 16), None)
    return fields


def unexplained(snapshot, log):
    """The lines of a build log that the snapshot of the image doesn't explain, and the invalid fields of the
    snapshot that the log says nothing about"""
    parts = snapread.sections(log)
    if 'build' not in parts or 'result' not in parts:
        return ['the build log is incomplete']
    found = [line[2:] for line in log.split('\n')[1:2] if not WHOLE_IMAGE.match(line)]
    for m in filter(None, map(NEW_MESSAGE.match, parts['result'])):
        block_map = BLOCK_MAP.match(m.group(1))
        if not block_map or '\n' + block_map.group(0) not in snapshot:
            found.append(m.group(0))
    # Most images have nothing to compare, and reading the items of their large snapshots takes the longest
    if not any(parts['build']) and ', invalid' not in snapshot and not WRONG_TAIL.search(snapshot):
        return found
    items = snapread.parse(snapshot)
    by_path = {i['path']: i for i in items}
    expected = invalid_fields(items)
    changes, copied = Changes(), set()
    for line in filter(None, parts['build']):
        m = STATE.match(line)
        if m:
            copied.add(m.group(1))
            if not any(NAMED_STATE.match(i) for i in by_path.get(m.group(1), {'info': []})['info']):
                found.append(line)
            continue
        m = HEADER.match(line)
        if m:
            expected.pop((m.group(1), 'Volume header checksum'), None)
            if not any(TOO_LONG.search(text) for text in by_path.get(m.group(1), {'messages': []})['messages']):
                found.append(line)
            continue
        m = PACKED.match(line)
        if m:
            cause = CAUSE.match(m.group(2))
            if not cause or cause.group(1) == m.group(1) or not changes.reaches(cause.group(1), m.group(1)):
                found.append(line)
            changes.packed.add(m.group(1))
            continue
        m = FIELD.match(line)
        if not m or not explained(m, expected, changes):
            found.append(line)
        if m and m.group(3):
            changes.changed.add(m.group(1))
    for (path, field), (stored, calculated) in sorted(expected.items()):
        # A file that is copied whole keeps all that is wrong in it, and a change below a wrong checksum can
        # make it right
        is_copied = path in copied or any(is_below(path, c) for c in copied)
        if not is_copied and not changes.any_in(path):
            found.append('[%s] %s: %Xh is invalid, and the log has no line for it' % (path, field, stored))
    return found


def explained(m, expected, changes):
    """Whether the line of a field says what the snapshot lets expect. Takes the field out of the expected ones"""
    path, field, rest = m.group(1), m.group(2), m.group(7)
    stored, value = int(m.group(4) or m.group(5), 16), int(m.group(3) or m.group(6), 16)
    known = expected.pop((path, field), None)
    is_over_change = changes.any_in(path)
    cause = CAUSE.match(rest)
    if cause:
        # It was right for the bytes as they were
        return known is None and changes.reaches(cause.group(1), path)
    is_kept = m.group(5) is not None
    if is_kept != bool(COVERED.match(rest)) or not is_kept and rest:
        return False
    if known is None:
        # It was right for the bytes as they were, and stays although some below it changed
        return is_kept and is_over_change
    # The parser calculated it over the bytes as they were, so a change below leads to another value
    return known[0] == stored and (known[1] in (None, value) or is_over_change)
