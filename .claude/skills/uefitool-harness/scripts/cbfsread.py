"""What a build does to the files of coreboot's file systems, from its log and the snapshot of the image before it.
A packed file can get another size there, move into an empty file and leave one behind. This follows the lines of
the log about that, and finds what doesn't make up a file system: files that run into each other, places between
the boundaries, and room without a file. replacecheck.py asks it about these lines and the bytes they explain.
"""
import re

import rebuildcheck, snapread

SYSTEM, FILE, SEGMENT = 'CBFS', 'CBFS file', 'CBFS payload segment'
ALIGNMENT = 0x40
# Where the header of a file states how many bytes of data it has
DATA_SIZE = 0x08, 0x0C
# The parser counts the first bytes of the data of these to the header
WITH_HEADER_IN_DATA = ('Payload', 'Stage (old)')
CAUSE = r'(?:, as \[([0-9.]+)\] changed)?$'
NEW_SIZE = re.compile(r'^\[([0-9.]+)\] Data size: ([0-9A-F]+)h, was ([0-9A-F]+)h' + CAUSE)
NEW_SEGMENT = re.compile(r'^\[([0-9.]+)\] Segment: ([0-9A-F]+)h bytes at ([0-9A-F]+)h, '
                         r'was ([0-9A-F]+)h at ([0-9A-F]+)h' + CAUSE)
MOVED = re.compile(r'^\[([0-9.]+)\] Moved from ([0-9A-F]+)h to ([0-9A-F]+)h'
                   r'(?: of the part at ([0-9A-F]+)h)?' + CAUSE)
NEW_EMPTY = re.compile(r'^\[([0-9.]+)\] Has an empty file of ([0-9A-F]+)h bytes at ([0-9A-F]+)h now' + CAUSE)


def aligned(offset):
    return -(-offset // ALIGNMENT) * ALIGNMENT


def joined(ranges):
    """The ranges in order, those that touch as one"""
    found = []
    for start, end in sorted(ranges):
        if found and start <= found[-1][1]:
            found[-1] = found[-1][0], max(end, found[-1][1])
        elif start < end:
            found.append((start, end))
    return found


def numbers(m, *groups):
    return [int(m.group(n), 16) for n in groups]


class File:
    """A file where it lies now, by the base of its part of the file system and the offset in it"""
    def __init__(self, item, part):
        self.item, self.part, self.offset = item, part, item['offset']
        self.is_empty = item['subtype'] == 'Empty'
        self.name = 'empty file' if self.is_empty else item['name'].rpartition(' | ')[2]
        # Up to the end of the data. Behind that are the bytes up to the next file
        self.size = (item['header'] or 0) + (item['body'] or 0)
        self.header = item['header'] or 0


class Moves:
    """The lines of a build's log about these files, which of them can't be right, and the places in the image that
    they explain. The changed items are those with new data"""
    def __init__(self, items, lines, changed):
        self.by_path = {i['path']: i for i in items if i['base'] is not None}
        self.changed = set(changed)
        self.systems = {i['base']: i for i in self.by_path.values() if i['type'] == SYSTEM}
        self.files = {p: File(i, self.by_path[p.rpartition('.')[0]]['base']) for p, i in self.by_path.items()
                      if i['type'] == FILE and self.kind(p.rpartition('.')[0]) == SYSTEM}
        self.empty = []  # New ones: the base of the part, the offset in it and the size
        self.lines, self.found, self.touched = set(), [], set()
        ranges = []
        # The segments follow the header of their file, whose size only its own line tells
        for pattern, read in ((NEW_SIZE, self.new_size), (NEW_SEGMENT, self.new_segment),
                              (MOVED, self.moved), (NEW_EMPTY, self.new_empty)):
            for line in lines:
                m = pattern.match(line)
                if m and self.kind(m.group(1)) in (SYSTEM, FILE, SEGMENT):
                    self.lines.add(line)
                    if not read(m):
                        self.found.append(line)
        for path, file in self.files.items():
            if path in self.touched:
                ranges += self.bytes_of(file)
        ranges += [(part + start, part + start + size) for part, start, size in self.empty]
        self.places = joined(ranges)
        # Where the files are now
        self.bases = {path: self.files[path].part + self.files[path].offset for path in self.touched}
        # A file that left leaves its old part to check too
        parts = {e[0] for e in self.empty} | {self.files[p].part for p in self.touched}
        parts |= {self.by_path[p.rpartition('.')[0]]['base'] for p in self.touched}
        for part in sorted(parts):
            self.found += self.wrong_places(part)

    def kind(self, path):
        return self.by_path[path]['type'] if path in self.by_path else None

    def is_caused_in(self, path, cause):
        return cause in self.changed and (cause == path or rebuildcheck.is_below(cause, path))

    def new_size(self, m):
        path, cause = m.group(1), m.group(4)
        size, old = numbers(m, 2, 3)
        file = self.files.get(path)
        if not file or not self.is_caused_in(path, cause):
            return False
        header = file.size - old
        has_header_in_data = file.item['subtype'] in WITH_HEADER_IN_DATA and 0 < header < file.header
        if header != file.header and not has_header_in_data:
            return False
        self.touched.add(path)
        file.header, file.size = header, header + size
        return True

    def new_segment(self, m):
        path, cause = m.group(1), m.group(6)
        old, old_offset = numbers(m, 4, 5)
        segment, holder = self.by_path[path], path.rpartition('.')[0]
        file = self.files.get(holder)
        # One that follows another one of another size only gets another place
        if not file or segment['type'] != SEGMENT or old != segment['body']:
            return False
        self.touched.add(holder)
        return segment['offset'] == file.header + old_offset and self.is_caused_in(holder, cause)

    def moved(self, m):
        path, cause = m.group(1), m.group(5)
        old, offset = numbers(m, 2, 3)
        file = self.files.get(path)
        part = int(m.group(4), 16) if m.group(4) else file and file.part
        if not file or old != file.offset or not self.is_caused_in(path, cause):
            return False
        if part not in self.systems or self.systems[part]['name'] != self.systems[file.part]['name']:
            return False
        self.touched.add(path)
        file.part, file.offset = part, offset
        return True

    def new_empty(self, m):
        path, cause = m.group(1), m.group(4)
        size, offset = numbers(m, 2, 3)
        system = self.by_path[path]
        if system['type'] != SYSTEM or cause not in self.changed:
            return False
        self.empty.append((system['base'], offset, size))
        # The change can be in another part of the same file system
        return any(self.by_path[p]['type'] == SYSTEM and self.by_path[p]['name'] == system['name']
                   for p in rebuildcheck.parents(cause) if p in self.by_path)

    def bytes_of(self, file):
        """The places of a file that moved, or of what changes in one that didn't"""
        start, end = file.part + file.offset, file.part + aligned(file.offset + file.size)
        end = min(end, file.part + snapread.size(self.systems[file.part]))
        if start != file.item['base']:
            return [(start, end)]
        return [(start + DATA_SIZE[0], start + DATA_SIZE[1]), (start + file.header, end)]

    def wrong_places(self, part):
        """What keeps the files of a part from being a file system"""
        system = self.systems[part]
        label, whole = '[%s] ' % system['path'], snapread.size(system)
        new = [(f.offset, f.size, f.name) for f in self.files.values() if f.part == part and not f.is_empty]
        new += [(offset, size, 'empty file') for base, offset, size in self.empty if base == part]
        # An empty file is gone when something else took some of its bytes
        for path, file in self.files.items():
            end = file.offset + snapread.size(file.item)
            if file.part == part and file.is_empty and not any(
                    offset < end and file.offset < offset + size for offset, size, _ in new):
                new.append((file.offset, end - file.offset, file.name))
        found, position, last = [], 0, None
        for offset, size, name in sorted(new) + [(whole, 0, 'the end')]:
            if offset % ALIGNMENT and offset != whole:
                found.append('%s%s at %Xh is between two boundaries' % (label, name, offset))
            if last and last[0] + last[1] > offset:
                found.append('%s%s at %Xh ends in %s' % (label, last[2], last[0], name))
            elif position < offset:
                found.append('%snothing is in the %Xh bytes at %Xh now' % (label, offset - position, position))
            position, last = aligned(offset + size), (offset, size, name)
        return found
