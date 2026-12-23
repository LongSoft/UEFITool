"""The hashes in an image that nobody signed, found from its snapshot without the builder. The parser says where
each hash is stored and what it covers. One that is right, and that no other hash or signature covers, can be
calculated anew after a change, and so can one that only such hashes cover. A hash in a copy of a volume counts as
covered by what covers it in the volume. replacecheck.py expects just these to change.
"""
import re

import rebuildcheck

STORED = re.compile(r'^stored-hash group=(\d+) offset=([0-9A-F]+)h algorithm=([0-9A-F]+)h form=(\d+)$')
# A hash that names no range has no numbers here
INTEGRITY = re.compile(r'^integrity mechanism=(\S+) algorithm=\S+ result=(\S+) group=(\d+) '
                       r'range=(?:unknown|([0-9A-F]+)h\+([0-9A-F]+)h)$')
COPY = re.compile(r'^volume-copy base=([0-9A-F]+)h ')
# How many bytes a hash has, by the number of its algorithm
SIZES = {'4': 20, 'B': 32, 'C': 48, 'D': 64}
MAX_LEVELS = 4


def overlap(left, right):
    return any(a < d and c < b for a, b in left for c, d in right)


class Entry:
    """The hashes in one item for the same bytes: where they lie, and what each group of ranges covers. An entry
    that stands for several identical volumes has a group for each"""
    def __init__(self, path, groups, covered):
        self.path, self.groups, self.covered, self.places, self.copies = path, groups, covered, [], []

    def is_over(self, changes):
        """Whether it covers a change, and the same one in each volume it stands for"""
        inside = []
        for ranges in self.covered:
            start, found = 0, []
            for first, last in ranges:
                found += [(max(a, first) - first + start, min(b, last) - first + start)
                          for a, b in changes if a < last and first < b]
                start += last - first
            inside.append(found)
        return bool(inside[0]) and all(found == inside[0] for found in inside)


def in_copies(place, volumes):
    """The same place in the copies of the volumes around it"""
    return [(place[0] - start + copy, place[1] - start + copy) for start, end, copy in volumes
            if start <= place[0] and place[1] <= end]


def renewable(items):
    """The entries whose hashes can be calculated anew"""
    live, results, stored, volumes = {}, {}, {}, []
    for item in items:
        if rebuildcheck.DROPPED in item['records']:
            return []
        for m in filter(None, map(INTEGRITY.match, item['records'])):
            results[m.group(3)] = m.group(2)
            ranges = live.setdefault(m.group(3), [])
            if m.group(4):
                ranges.append((int(m.group(4), 16), int(m.group(4), 16) + int(m.group(5), 16)))
        for m in filter(None, map(COPY.match, item['records'])):
            end = item['base'] + item['header'] + item['body'] + item['tail']
            volumes.append((item['base'], end, int(m.group(1), 16)))
        for m in filter(None, map(STORED.match, item['records'])):
            if item['base'] is not None:
                key = item['path'], item['base'] + int(m.group(2), 16), m.group(3)
                stored.setdefault(key, []).append(m.group(1))
    entries = {}
    for (path, start, algorithm), groups in stored.items():
        if all(results.get(g) == 'valid' for g in groups):
            key = path, frozenset(groups)
            entry = entries.setdefault(key, Entry(path, set(groups), [list(live[g]) for g in groups]))
            entry.places.append((start, start + SIZES[algorithm]))
            entry.copies += in_copies(entry.places[-1], volumes)
    for item in items:
        for m in filter(None, map(rebuildcheck.SIGNATURE.match, item['records'])):
            start = int(m.group(2), 16)
            live.setdefault(m.group(1), []).append((start, start + int(m.group(3), 16)))
    live = {group: ranges for group, ranges in live.items() if results.get(group) != 'invalid'}
    left, found = list(entries.values()), []
    for _ in range(MAX_LEVELS):
        free = [e for e in left
                if not any(g not in e.groups and overlap(e.places + e.copies, r) for g, r in live.items())]
        found += free
        left = [e for e in left if e not in free]
        for entry in free:
            for group in entry.groups:
                live.pop(group, None)
    return found
