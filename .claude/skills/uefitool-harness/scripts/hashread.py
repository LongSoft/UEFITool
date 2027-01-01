"""The hashes in an image that nobody signed, found from its snapshot without the builder. The parser says where
each hash is stored and what it covers. One that is right, and that no other hash or signature covers, can be
calculated anew after a change, and so can one that only such hashes cover. A hash in a copy of a volume counts as
covered by what covers it in the volume, and one in a boot block by what covers its place in another one. What
covers all of a flash descriptor doesn't keep its hash, and that of a file of coreboot follows its data in any
case, as the size of these can change. Neither does the signature of a table with the hashes of segments, as some
boards start without a right one, but none with a wrong hash. replacecheck.py expects just these to change.
"""
import re

import rebuildcheck

STORED = re.compile(r'^stored-hash group=(\d+) offset=([0-9A-F]+)h algorithm=([0-9A-F]+)h form=(\d+)$')
# A hash that names no range has no numbers here
INTEGRITY = re.compile(r'^integrity mechanism=(\S+) algorithm=\S+ result=(\S+) group=(\d+) '
                       r'range=(?:unknown|([0-9A-F]+)h\+([0-9A-F]+)h)$')
COPY = re.compile(r'^volume-copy base=([0-9A-F]+)h ')
# The volume top file, which ends a boot block
TOP_FILE = re.compile(r'^file .*\bguid=1BA0062E-C779-4582-8566-336AE8F78F09$')
# How many bytes a hash has, by the number of its algorithm
SIZES = {'4': 20, 'B': 32, 'C': 48, 'D': 64}
MAX_LEVELS = 4
# A flash descriptor has its hash in itself, and in each backup copy with the same bytes
DESCRIPTOR = '2'
COREBOOT_FILE = '4'
SEGMENT_HASH, SEGMENTS_SIGNATURE = 'qualcomm-segment-hash', 'qualcomm-signature'
# The mechanisms that are signatures, whether or not a record tells where their own bytes lie
SIGNATURES = re.compile(r'-signature$|^(?:hp|controller)-ranges$')
DESCRIPTOR_SIZE, DESCRIPTOR_HASH = 0x1000, 0x320


def overlap(left, right):
    return any(a < d and c < b for a, b in left for c, d in right)


def inside(changes, start, end):
    """The parts of the changes in a range, by their places in it"""
    return [(max(a, start) - start, min(b, end) - start) for a, b in changes if a < end and start < b]


class Entry:
    """The hashes in one item for the same bytes: where they lie, and what each group of ranges covers. An entry
    that stands for several identical volumes has a group for each"""
    def __init__(self, path, groups, covered, form):
        self.path, self.groups, self.covered, self.places, self.copies = path, groups, covered, [], []
        self.is_descriptor, self.is_with_file = form == DESCRIPTOR, form == COREBOOT_FILE

    def is_over(self, changes):
        """Whether it covers a change, and the same one in each volume it stands for"""
        if self.is_descriptor:
            return self.is_same_descriptor(changes)
        volumes = []
        for ranges in self.covered:
            start, found = 0, []
            for first, last in ranges:
                found += [(a + start, b + start) for a, b in inside(changes, first, last)]
                start += last - first
            volumes.append(found)
        return bool(volumes[0]) and all(found == volumes[0] for found in volumes)

    def is_same_descriptor(self, changes):
        """Whether the descriptor changed, and the copy with this hash in the same way but for the hash"""
        def changed(start):
            hash_end = DESCRIPTOR_HASH + SIZES['B']
            return (inside(changes, start, start + DESCRIPTOR_HASH),
                    inside(changes, start + hash_end, start + DESCRIPTOR_SIZE))
        main = changed(self.covered[0][0][0])
        return any(main) and main == changed(self.places[0][0] - DESCRIPTOR_HASH)

    def is_kept_by(self, ranges):
        """Whether it can't change as something covers these ranges"""
        if self.is_with_file or not overlap(self.places + self.copies, ranges):
            return False
        if not self.is_descriptor:
            return True
        start, end = self.covered[0][0]
        for a, b in sorted(ranges):
            if a <= start < b:
                start = b
        return start < end


def signatures_of_segment(entry, mechanisms, signed, live):
    """The groups that break with any change to the segment of this hash: the signatures of its table, and those
    over all of the segment"""
    if not any(mechanisms[g] == SEGMENT_HASH for g in entry.groups):
        return set()
    start, end = entry.covered[0][0]
    return {g for g in signed & set(live) if mechanisms.get(g) == SEGMENTS_SIGNATURE
            or any(a <= start and end <= b for a, b in live[g])}


def in_copies(place, volumes):
    """The same place in the copies of the volumes around it"""
    return [(place[0] - start + copy, place[1] - start + copy) for start, end, copy in volumes
            if start <= place[0] and place[1] <= end]


def in_boot_blocks(place, ends):
    """The same place in the other boot blocks, which hold what is closer to their end than they are apart"""
    end = min((e for e in ends if e >= place[1]), default=None)
    if end is None:
        return []
    return [(place[0] - end + other, place[1] - end + other) for other in ends
            if end - place[0] <= abs(other - end)]


def renewable(items):
    """The entries whose hashes can be calculated anew"""
    live, results, stored, volumes, ends = {}, {}, {}, [], set()
    mechanisms, signed = {}, set()
    for item in items:
        if rebuildcheck.DROPPED in item['records']:
            return []
        for m in filter(None, map(INTEGRITY.match, item['records'])):
            results[m.group(3)], mechanisms[m.group(3)] = m.group(2), m.group(1)
            if SIGNATURES.search(m.group(1)):
                signed.add(m.group(3))
            ranges = live.setdefault(m.group(3), [])
            if m.group(4):
                ranges.append((int(m.group(4), 16), int(m.group(4), 16) + int(m.group(5), 16)))
        for m in filter(None, map(COPY.match, item['records'])):
            end = item['base'] + item['header'] + item['body'] + item['tail']
            volumes.append((item['base'], end, int(m.group(1), 16)))
        if item['base'] is not None and any(map(TOP_FILE.match, item['records'])):
            ends.add(item['base'] + item['header'] + item['body'] + item['tail'])
        for m in filter(None, map(STORED.match, item['records'])):
            if item['base'] is not None:
                key = item['path'], item['base'] + int(m.group(2), 16), m.group(3)
                stored.setdefault((*key, m.group(4)), []).append(m.group(1))
    entries = {}
    for (path, start, algorithm, form), groups in stored.items():
        if all(results.get(g) == 'valid' for g in groups):
            key = path, frozenset(groups)
            entry = entries.setdefault(key, Entry(path, set(groups), [list(live[g]) for g in groups], form))
            entry.places.append((start, start + SIZES[algorithm]))
            entry.copies += in_copies(entry.places[-1], volumes) + in_boot_blocks(entry.places[-1], ends)
    for item in items:
        for m in filter(None, map(rebuildcheck.SIGNATURE.match, item['records'])):
            start = int(m.group(2), 16)
            live.setdefault(m.group(1), []).append((start, start + int(m.group(3), 16)))
    live = {group: ranges for group, ranges in live.items() if results.get(group) != 'invalid'}
    left, found = list(entries.values()), []
    for _ in range(MAX_LEVELS):
        free = []
        for entry in left:
            own = entry.groups | signatures_of_segment(entry, mechanisms, signed, live)
            if not any(g not in own and entry.is_kept_by(ranges) for g, ranges in live.items()):
                free.append(entry)
        found += free
        left = [e for e in left if e not in free]
        for entry in free:
            for group in entry.groups:
                live.pop(group, None)
    return found
