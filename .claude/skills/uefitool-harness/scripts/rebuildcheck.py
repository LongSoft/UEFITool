"""Compares the log of an image built anew (uefitool_snapshot --build-log) with the snapshot of the same image.
The builder and the parser calculate the same fields with code of their own. So every field the builder changed
must be one the parser calls invalid, with the same two values, and the other way around. A field can also change
because something it covers did, which the log names. The hashes in the snapshot say which fields have to stay as
they are. harness.py rebuild-check calls this.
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
    ('FIT', 'FIT checksum'): 'Checksum',
}
# The fields that cover the data of their item, so a change of the items in it changes them. The checksum of HP's
# blocks make the words of their volume sum to zero, and that of a FIT the bytes of all its entries
OVER_DATA = ('File data checksum', 'Section checksum', 'Volume CRC32', 'HP version block checksum',
             'HP $HCS block checksum', 'FIT checksum')
# The checksums of a volume that a block in it holds, by the type of the block: the field, and where in the block
# its 4 bytes lie. The version block is always the last one of its volume, so PLACES has its field as well
IN_BLOCKS = {
    'HP version block': ('HP version block checksum', 0x1C),
    'HP volume block': ('HP $HCS block checksum', 0x04),
}
# The others follow from fields of the same item alone
OVER_FIELDS = {
    'File header checksum': ('File size',),
    'File tail': ('File header checksum', 'File data checksum'),
    'Volume header checksum': ('Volume length', 'Volume used space', 'Volume CRC32'),
}
# Where a field lies in its item, and its width. The tail counts from the end, and the fields of FROM_HEADER_END
# from the end of the header
PLACES = {
    'File header checksum': (0x10, 1),
    'File data checksum': (0x11, 1),
    'File tail': (-2, 2),
    'Section checksum': (0x18, 4),
    'Volume CRC32': (0x08, 4),
    'Volume used space': (0x0C, 4),
    'Volume header checksum': (0x32, 2),
    'HP version block checksum': (-4, 4),
    'FIT checksum': (0x0F, 1),
    # AMD's Zlib header of 100h bytes ends the header of its section, and states the size of the stream at 14h
    'Compressed size': (0x14 - 0x100, 4),
}
FROM_HEADER_END = ('Compressed size',)
# All fields whose place is known
PLACED = tuple(dict.fromkeys((*PLACES, *(field for field, _ in IN_BLOCKS.values()))))
# A compressed BIOS binary has the same header in its body
PSP_PLACES = {'Compressed size': (0x14, 4)}
# The header of a file of older Phoenix firmware has its fields in another order
PHOENIX_VOLUME = ('Volume', 'Phoenix')
PHOENIX_PLACES = {'File header checksum': (2, 1), 'File data checksum': (3, 1)}
LARGE_SECTION = 0xFFFFFF  # bytes, and from that size on the header has 4 more in front of the checksum
# The log names at most as many hashes over a field
MAX_NAMED_HASHES = 16

FIELD = re.compile(r'^\[([0-9.]+)\] ([^:]+): (?:([0-9A-F]+)h, was ([0-9A-F]+)h|'
                   r'kept ([0-9A-F]+)h, calculated ([0-9A-F]+)h)(.*)$')
RIGHT_NOW = re.compile(r'^\[([0-9.]+)\] ([^:]+): ([0-9A-F]+)h is right now(.*)$')
CAUSE = re.compile(r'^, as \[([0-9.]+)\] changed$')
COVERED = re.compile(r'^, covered by (\[[0-9.]+\](?:, \[[0-9.]+\])*)$')
PACKED = re.compile(r'^\[([0-9.]+)\] Unpacked data: changed at [0-9A-F]+h, packed data kept(.*)$')
STATE = re.compile(r"^\[([0-9.]+)\] Copied, its state isn't valid$")
BLOCKED = re.compile(r"^\[([0-9.]+)\] Copied, its ([^']+) can't follow a change(.*)$")
HEADER = re.compile(r'^\[([0-9.]+)\] Header copied, it states [0-9A-F]+h bytes of a volume of [0-9A-F]+h$')
# The messages on volumes that have another size than their header states, whose header is copied
OTHER_SIZE = re.compile(r'Volume size stored in header [0-9A-F]+h (?:is cut short by|runs into the next volume|'
                        r'cuts through a range of)')
VALUE = re.compile(r'^([^:]+): ([0-9A-F]+)h(?: \(\d+\))?, (?:valid|invalid, should be ([0-9A-F]+)h)')
NAMED_STATE = re.compile(r'^State: [0-9A-F]+h \(')
WRONG_TAIL = re.compile(r'Invalid file tail value ([0-9A-F]+)h')
# AMD's Zlib header states the size of the stream, which fills the body of its section. The message has no value
WRONG_AMD_ZLIB_SIZE = 'AMD Zlib-compressed section with invalid compressed size'
INTEGRITY = re.compile(r'^integrity .*result=(\S+) group=(\d+) range=([0-9A-F]+)h\+([0-9A-F]+)h$')
SIGNATURE = re.compile(r'^signature-block group=(\d+) range=([0-9A-F]+)h\+([0-9A-F]+)h$')
DROPPED = 'pin reason=not-understood cause=records-dropped'
UNCHANGED_IMAGE = '# Image: the same'
CHANGED_IMAGE = re.compile(r'^# Image: (\d+ bytes changed)$')
NEW_MESSAGE = re.compile(r'^new message: (.*)$')
# The block map of a damaged volume can run on into bytes that were changed, so its size is another wrong one
BLOCK_MAP = re.compile(r'^\[[0-9.]+\] error VOL-003: ')

# The header of a GUIDed section, without the CRC32 that follows it in one with a checksum
GUIDED_HEADER_SIZE = 0x18


def is_below(path, parent):
    return path.startswith(parent + '.')


def parents(path):
    """The paths of the items above one, from the innermost outwards"""
    while '.' in path:
        path = path.rsplit('.', 1)[0]
        yield path


class Changes:
    """What the log changed so far: its lines go from the innermost items outwards. No change in unpacked data
    gets past the item it was unpacked from, as the packed data stays"""
    def __init__(self, items):
        # The data of an item that goes on at another place of the image isn't packed
        self.packed = {i['path'] for i in items if i['uncompressed'] is not None
                       and not any(r.startswith('split-item ') for r in i['records'])}
        self.fields, self.items, self.above = {}, set(), set()

    def add(self, path, field, value):
        self.fields[path, field] = value
        self.items.add(path)
        for parent in parents(path):
            # Those above it are known already
            if parent in self.above:
                break
            self.above.add(parent)
            if parent in self.packed:
                break

    def reaches(self, change, path):
        """Whether the log changed an item, and with it bytes in the data of one above it"""
        return change in self.items and self.would_reach(change, path)

    def would_reach(self, change, path):
        """Whether a change of an item changes bytes in the data of one above it, unpacked or not"""
        for parent in parents(change):
            if parent == path:
                return True
            if parent in self.packed:
                return False
        return False

    def are_under(self, path, field):
        """Whether something changed that the field covers"""
        if field in OVER_DATA:
            return path in self.above and path not in self.packed
        return any((path, other) in self.fields for other in OVER_FIELDS.get(field, ()))

    def is_cause(self, change, path, field):
        """Whether the log can name the change as the reason for another value of the field"""
        is_own = change == path and field not in OVER_DATA
        return self.are_under(path, field) and (is_own or self.reaches(change, path))


def protected_bytes(items):
    """[(start, end, path)] of the image bytes that hashes and signatures cover, with the item that holds each, in
    the order of the tree. A hash that is wrong protects nothing"""
    found = []
    for item in items:
        groups = set()
        for m in filter(None, map(INTEGRITY.match, item['records'])):
            if m.group(1) != 'invalid':
                groups.add(m.group(2))
                start = int(m.group(3), 16)
                found.append((start, start + int(m.group(4), 16), item['path']))
        for m in filter(None, map(SIGNATURE.match, item['records'])):
            if m.group(1) in groups:
                start = int(m.group(2), 16)
                found.append((start, start + int(m.group(3), 16), item['path']))
        # What was left out can be a hash over any bytes
        if DROPPED in item['records']:
            found.append((0, float('inf'), item['path']))
    return found


def place_block_fields(items):
    """Notes in each volume where the checksums lie that blocks in it hold, and in these blocks whose they are. Not
    every block has one, and one among data that nobody knows isn't at the end of its volume"""
    by_path = {i['path']: i for i in items}
    for item in items:
        volume = by_path.get(item['path'].rpartition('.')[0], {'type': ''})
        is_found = item['type'] in IN_BLOCKS and volume['type'].startswith('Volume')
        if is_found and any(line.startswith('Checksum: ') for line in item['info']):
            field, offset = IN_BLOCKS[item['type']]
            volume.setdefault('block_fields', {})[field] = (item['offset'] + offset, 4)
            item['volume_field'] = (volume['path'], field)


def field_offset(item, field):
    """Where a field lies in its item and its width, None for one that isn't known or has no room in it"""
    if field in item.get('block_fields', ()):
        return item['block_fields'][field]
    if field not in PLACES:
        return None
    offset, width = PLACES[field]
    if item['type'] == 'File' and item['holder'] == PHOENIX_VOLUME:
        offset, width = PHOENIX_PLACES.get(field, (offset, width))
    if item['type'] == 'PSP file':
        offset, width = PSP_PLACES.get(field, (offset, width))
    elif field in FROM_HEADER_END:
        offset += item['header'] or 0
    elif offset < 0:
        offset += snapread.size(item)
    if field == 'Section checksum' and snapread.size(item) >= LARGE_SECTION:
        offset += 4
    if offset < 0:
        return None
    return offset, width


def protectors(protected, item, field):
    """The paths of the items whose hashes cover some bytes of a field, each once"""
    place = field_offset(item, field)
    if item['base'] is None or place is None:
        return []
    offset, width = place
    start = item['base'] + offset
    return list(dict.fromkeys(p for first, last, p in protected if first < start + width and start < last))


def stored_fields(items):
    """{(path, the field as the log names it): (stored, calculated)} of the fields the parser tells the value of,
    without a calculated value for the valid ones, and those of them that are invalid"""
    place_block_fields(items)
    values, invalid = {}, {}
    for item in items:
        for line in item['info']:
            m = VALUE.match(line)
            path = item['path']
            field = m and next((f for (kind, f), label in LABELS.items()
                                if kind == item['type'] and label == m.group(1)), None)
            if m and 'volume_field' in item and m.group(1) == 'Checksum':
                path, field = item['volume_field']
            # A CRC32 behind the header lies in the data it covers, so no value of it is right
            if not field or item['type'] == 'Section' and item['header'] <= GUIDED_HEADER_SIZE:
                continue
            values[path, field] = int(m.group(2), 16)
            if m.group(3):
                invalid[path, field] = (int(m.group(2), 16), int(m.group(3), 16))
        for text in item['messages']:
            m = WRONG_TAIL.search(text)
            if m:
                invalid[item['path'], 'File tail'] = (int(m.group(1), 16), None)
            if WRONG_AMD_ZLIB_SIZE in text:
                invalid[item['path'], 'Compressed size'] = (None, item['body'] or 0)
    return values, invalid


class Comparison:
    """The fields of one image, and what the lines of its log say about them"""
    def __init__(self, items):
        self.by_path = {i['path']: i for i in items}
        self.values, self.invalid = stored_fields(items)
        self.changes, self.protected = Changes(items), protected_bytes(items)
        self.copied = set()
        self.has_changed_image = False

    def info(self, path, key):
        return self.by_path.get(path, {}).get(key, [])

    def calculated(self, path, field, known, changed):
        """The value the builder has to calculate with the changes given, None if the snapshot can't tell"""
        if field == 'File tail':
            # The inverse of the two checksums in the header, as they are now
            header, data = (changed.get((path, f), self.values.get((path, f)))
                            for f in ('File header checksum', 'File data checksum'))
            return None if header is None or data is None else ~(data << 8 | header) & 0xFFFF
        # The parser calculated it over the bytes as they were
        return None if known is None or changed and self.changes.are_under(path, field) else known[1]

    def is_named(self, path, field, rest):
        """Whether a line names all items whose hashes cover a field, and there are some"""
        covered = COVERED.match(rest)
        if not covered or path not in self.by_path:
            return False
        named = re.findall(r'[0-9.]+', covered.group(1))
        hashes = protectors(self.protected, self.by_path[path], field)
        return named == hashes or len(named) == MAX_NAMED_HASHES and set(named) < set(hashes)

    def is_correctable(self, path, field):
        """Whether the builder writes an invalid field: not under a hash, in a file with an invalid state, or in a
        header that states another size"""
        if (path, field) not in self.invalid or protectors(self.protected, self.by_path[path], field):
            return False
        if field == 'Volume header checksum' and any(map(OTHER_SIZE.search, self.info(path, 'messages'))):
            return False
        return not any(NAMED_STATE.match(line) for p in (path, *parents(path)) for line in self.info(p, 'info'))

    def would_follow(self, path, field):
        """Whether something can be corrected that the field covers"""
        if field in OVER_DATA:
            return path not in self.changes.packed and any(
                self.changes.would_reach(p, path) and self.is_correctable(p, f) for p, f in self.invalid)
        return any(self.is_correctable(path, other) or self.would_follow(path, other)
                   for other in OVER_FIELDS.get(field, ()))

    def is_field_explained(self, m):
        """Whether the line of a field says what the snapshot lets expect. The field is no longer an open one"""
        path, field, rest = m.group(1), m.group(2), m.group(7)
        is_kept = m.group(5) is not None
        stored, value = int(m.group(4) or m.group(5), 16), int(m.group(3) or m.group(6), 16)
        known = self.invalid.pop((path, field), None)
        if not is_kept:
            self.changes.add(path, field, value)
        if path not in self.by_path:
            return False
        if known and known[0] not in (None, stored):
            return False
        if is_kept:
            # One that a change below gives another value can't stay: the whole item has to
            return bool(known) and self.calculated(path, field, known, {}) in (None, value) and self.is_named(
                path, field, rest)
        item = self.by_path[path]
        self.has_changed_image = self.has_changed_image or item['base'] is not None
        if self.calculated(path, field, known, self.changes.fields) not in (None, value):
            return False
        if protectors(self.protected, item, field):
            return False
        cause = CAUSE.match(rest)
        if cause:
            # It was right for the bytes as they were
            return known is None and self.changes.is_cause(cause.group(1), path, field)
        return known is not None and not rest

    def is_right_now_explained(self, m):
        """Whether a change below a field the parser calls invalid can have made it right"""
        path, field, cause = m.group(1), m.group(2), CAUSE.match(m.group(4))
        known = self.invalid.pop((path, field), None)
        if not known or not cause or known[0] != int(m.group(3), 16):
            return False
        return self.changes.is_cause(cause.group(1), path, field)

    def is_explained(self, line):
        m = STATE.match(line)
        if m:
            self.copied.add(m.group(1))
            return any(map(NAMED_STATE.match, self.info(m.group(1), 'info')))
        m = BLOCKED.match(line)
        if m:
            self.copied.add(m.group(1))
            return self.is_named(*m.groups()) and self.would_follow(m.group(1), m.group(2))
        m = HEADER.match(line)
        if m:
            self.invalid.pop((m.group(1), 'Volume header checksum'), None)
            return any(map(OTHER_SIZE.search, self.info(m.group(1), 'messages')))
        m = PACKED.match(line)
        if m:
            cause = CAUSE.match(m.group(2))
            return bool(cause) and self.changes.reaches(cause.group(1), m.group(1))
        m = RIGHT_NOW.match(line)
        if m:
            return self.is_right_now_explained(m)
        m = FIELD.match(line)
        return bool(m) and self.is_field_explained(m)

    def without_line(self):
        """What the log should have said. A file that is copied whole keeps all that is wrong in it"""
        return ['[%s] %s%s is invalid, and the log has no line for it' % (
                    path, field, '' if stored is None else ': %Xh' % stored)
                for (path, field), (stored, _) in sorted(self.invalid.items())
                if path not in self.copied and not self.copied.intersection(parents(path))]


def unexplained_result(status, result, snapshot):
    """The lines about the image as a whole that can't be right: its size, bytes that changed in no field, hashes
    that come out differently, and what the parser says about the result"""
    found = [l for l in result if l.startswith('build=') and not l.startswith('build=0 ')]
    if CHANGED_IMAGE.match(status):
        again = [l for l in result if l.startswith('Parsed again: ')]
        parsed = re.search(r'^parse=\d+ \((.*)\)$', snapshot, re.MULTILINE)
        if not again:
            found.append('the changed image was not parsed again')
        elif not parsed or not again[0].startswith('Parsed again: %s, ' % parsed.group(1)):
            found += again
    elif status != UNCHANGED_IMAGE:
        found.append(status[2:])
    found += [l for l in result if l.startswith('other hash: ')]
    for m in filter(None, map(NEW_MESSAGE.match, result)):
        block_map = BLOCK_MAP.match(m.group(1))
        if not block_map or '\n' + block_map.group(0) not in snapshot:
            found.append(m.group(0))
    return found


def unexplained(snapshot, log):
    """The lines of a build log that the snapshot of the image doesn't explain, and the invalid fields of the
    snapshot that the log says nothing about"""
    parts = snapread.sections(log)
    if 'build' not in parts or not any(l.startswith('build=') for l in parts.get('result', [])):
        return ['the build log is incomplete']
    status = log.split('\n')[1]
    found = unexplained_result(status, parts['result'], snapshot)
    lines = list(filter(None, parts['build']))
    changed = CHANGED_IMAGE.match(status)
    if changed and not lines:
        found.append('the image changed, and the log has no line for it')
    # Most images have nothing to compare, and reading the items of their large snapshots takes the longest
    is_wrong = ', invalid' in snapshot or WRONG_TAIL.search(snapshot) or WRONG_AMD_ZLIB_SIZE in snapshot
    if not lines and not is_wrong:
        return found
    comparison = Comparison(snapread.parse(snapshot))
    found += [line for line in lines if not comparison.is_explained(line)] + comparison.without_line()
    if status == UNCHANGED_IMAGE and comparison.has_changed_image:
        found.append('a field in the image changed, and the image is the same')
    return found
