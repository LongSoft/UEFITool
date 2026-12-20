"""Compares the log of replaced items (uefitool_snapshot --replace-log) with the snapshot of the same image.
The tool changes one byte in an item of each kind, all in one build, parses the result and puts the bytes back.
So the only bytes that may change are those and the fields over them, and no field may be wrong now that wasn't
before. The hashes and signatures of both images are compared here too, one by one, and the builder has to name
the same effects. With the bytes put back the image is as it was, but for fields that had been wrong. harness.py
replace-check calls this.
"""
import collections
import re

import rebuildcheck, snapread

REPLACED = re.compile(r'^\[([0-9.]+)\] byte at ([0-9A-F]+)h$')
ITEM = re.compile(r'^\[([0-9.]+)\] (put back|own bytes)$')
RANGE = re.compile(r'^([0-9A-F]+)h\+([0-9A-F]+)h$')
BODY = re.compile(r'^\[([0-9.]+)\] Body replaced$')
EFFECT = re.compile(r'^([a-z-]+) \[([0-9.]+|-)\] (?:group=(\d+) )?(.*)$')
INTEGRITY = re.compile(r'^integrity mechanism=(\S+) algorithm=(\S+) result=(\S+) group=(\d+) '
                       r'range=(?:unknown|([0-9A-F]+)h\+([0-9A-F]+)h)$')
ERROR = re.compile(r'^(?:replace|back|own) error ')
# The ends of the effects on a hash, by what became of it
CHANGED = {'covered': re.compile(r' covers the change at ([0-9A-F]+)h$'),
           'own': re.compile(r' itself changed at ([0-9A-F]+)h$')}
NO_RANGE = " doesn't say what it covers"
EFFECTS_NOW = {'invalid': ' is wrong now', 'not-verified': " can't be verified any more",
               'gone': " isn't found any more"}
# From the best result to the worst
RESULTS = ('valid', 'not-verified', 'invalid', 'gone')
# Where the length of a volume lies in it, and its width
VOLUME_LENGTH = 0x20, 8
# The name of an item with a key
KEY = re.compile(r'\bkey\b', re.IGNORECASE)
SECTIONS = ('replaced', 'build', 'changed', 'effects', 'items', 'wrong tails', 'back', 'parsed', 'own', 'result')


def field_place(item, field):
    """(start, end) of a field in the image, None for one whose place isn't known"""
    if item['base'] is None or field not in rebuildcheck.PLACES:
        return None
    offset, width = rebuildcheck.PLACES[field]
    if offset < 0:
        offset += snapread.size(item)
    if field == 'Section checksum' and snapread.size(item) >= rebuildcheck.LARGE_SECTION:
        offset += 4
    return item['base'] + offset, item['base'] + offset + width


def is_inside(start, end, places):
    """Whether all bytes from start to end lie in the places, which can touch each other"""
    for first, last in sorted(places):
        if first <= start < last:
            start = last
        if start >= end:
            return True
    return start >= end


def overlap(ranges, others):
    return any(start < last and first < end for start, end in ranges for first, last in others)


class Hash:
    """A hash or signature: the item that holds it, what tells it from others, the bytes it covers and its own"""
    def __init__(self, path, result):
        self.path, self.result = path, result
        self.kind, self.covered, self.own, self.has_no_range = None, [], [], False

    @property
    def key(self):
        return self.kind, tuple(sorted(self.covered))

    def is_told(self, part, kind, text, changes):
        """Whether an effect names a change in the bytes the hash covers or in its own"""
        m = CHANGED[part].search(text)
        place = m and [(int(m.group(1), 16), int(m.group(1), 16) + 1)]
        return bool(m) and overlap(place, changes) and overlap(place, getattr(self, part)) and (
            kind == ('breaks-hash' if self.result == 'valid' and part == 'covered' else 'may-break-hash'))


def hashes_of(items):
    """{group: Hash} of all items"""
    found = {}
    for item in items:
        for m in filter(None, map(INTEGRITY.match, item['records'])):
            known = found.setdefault(m.group(4), Hash(item['path'], m.group(3)))
            known.kind = m.group(1), m.group(2)
            if m.group(5):
                start = int(m.group(5), 16)
                known.covered.append((start, start + int(m.group(6), 16)))
            else:
                known.has_no_range = True
        for m in filter(None, map(rebuildcheck.SIGNATURE.match, item['records'])):
            if m.group(1) in found:
                start = int(m.group(2), 16)
                found[m.group(1)].own.append((start, start + int(m.group(3), 16)))
    return found


def leaf_kinds(items):
    """The kinds of the items with bytes of their own in the image, one of each of which is replaced"""
    parents = {i['path'].rsplit('.', 1)[0] for i in items if '.' in i['path']}
    removed = {i['path'] for i in items if i.get('action') == 'Remove'}
    return {(i['type'], i['subtype']) for i in items
            if i['base'] is not None and i['body'] and i['path'] not in parents
            and not any(r.startswith('split-item-rest ') for r in i['records'])
            and not removed.intersection((i['path'], *rebuildcheck.parents(i['path'])))}


def shape(item):
    """What an item has in common with the one at its path in the other image, when it is still the same"""
    return tuple(item[key] for key in ('type', 'subtype', 'offset', 'base', 'header', 'body', 'tail'))


class Comparison:
    def __init__(self, snapshot, parts):
        items = snapread.parse(snapshot)
        self.items = items
        self.by_path = {i['path']: i for i in items}
        self.values, self.invalid = rebuildcheck.stored_fields(items)
        self.parts, self.parsed = parts, snapread.sections(snapshot).get('result', [''])[0].split(' ')[0]
        self.protected = rebuildcheck.protected_bytes(items)
        self.replaced = {m.group(1): int(m.group(2), 16)
                         for m in map(REPLACED.match, parts['replaced']) if m}
        self.over = {p for path in self.replaced for p in rebuildcheck.parents(path)}
        self.effects = [m.groups() for m in map(EFFECT.match, parts['effects']) if m]
        # The parents of the items that aren't the same in the changed image
        self.other_trees = {path.rpartition('.')[0] for kind, path, _, _ in self.effects if kind == 'other-tree'}
        self.other_trees |= {path for kind, path, _, _ in self.effects if kind == 'other-tree'}
        # Volumes with less than they state keep their header, unless they are replaced as a whole
        self.cut_short = {i['path'] for i in items if any(map(rebuildcheck.TOO_LONG.search, i['messages']))}

    def corrected_places(self, paths):
        """The places of the fields that can change when all of those in some items are right: the ones that had
        been wrong, and the ones that cover one of these"""
        fields = set()
        for path, _ in self.invalid:
            if path in paths:
                fields |= {(p, f) for p in (path, *rebuildcheck.parents(path)) for f in rebuildcheck.PLACES}
        found = [field_place(self.by_path[path], field) for path, field in fields]
        return [place for place in found if place]

    def build_lines(self):
        """The lines of the build that can't be right, and the places of the fields it changed"""
        found, places, named, changed = [], [], set(), set()
        for line in filter(None, self.parts['build']):
            body = BODY.match(line)
            field = rebuildcheck.FIELD.match(line)
            right_now = rebuildcheck.RIGHT_NOW.match(line)
            if body:
                named.add(body.group(1))
                if body.group(1) not in self.replaced:
                    found.append(line)
            elif field and field.group(5) is None:
                path, name, rest = field.group(1), field.group(2), field.group(7)
                known = self.invalid.get((path, name))
                cause = rebuildcheck.CAUSE.match(rest)
                # One that was right names the change it follows, and one that was wrong doesn't
                is_explained = path in self.by_path and path in self.over | set(self.replaced) and (
                    known is None and cause and cause.group(1) in self.replaced
                    or known is not None and not rest and known[0] == int(field.group(4), 16))
                # A field over others of its item follows only these, and not the data
                is_explained = is_explained and (name in rebuildcheck.OVER_DATA or any(
                    (path, other) in changed for other in rebuildcheck.OVER_FIELDS.get(name, ())))
                changed.add((path, name))
                place = path in self.by_path and field_place(self.by_path[path], name)
                if place:
                    places.append(place)
                if not is_explained or not place:
                    found.append(line)
            elif right_now:
                if (right_now.group(1), right_now.group(2)) not in self.invalid:
                    found.append(line)
            else:
                found.append(line)
        found += ['[%s] was not replaced' % path for path in self.replaced if path not in named]
        kinds = leaf_kinds(self.items) - {(self.by_path[p]['type'], self.by_path[p]['subtype'])
                                          for p in self.replaced if p in self.by_path}
        found += ['no item of the kind %s / %s was replaced' % kind for kind in sorted(kinds)]
        return found + self.wrong_fields(changed), places

    def wrong_fields(self, changed):
        """The fields that are wrong in the changed image, and not in the way they were before. One that was wrong
        and covers a change is right now. An item that wasn't there before has fields of its own"""
        after = snapread.parse('## tree\n%s\n## messages\n%s\n' % ('\n'.join(self.parts['items']),
                                                                  '\n'.join(self.parts['wrong tails'])))
        same = {i['path'] for i in after
                if i['path'] in self.by_path and shape(i) == shape(self.by_path[i['path']])}
        found = []
        for (path, field), value in sorted(rebuildcheck.stored_fields(after)[1].items()):
            if path in self.by_path and (path in same or field == 'File tail') and (
                    self.invalid.get((path, field)) != value
                    or field == 'File tail' and (path, 'File data checksum') in changed):
                found.append('[%s] %s: %Xh is wrong after the change' % (path, field, value[0]))
        has_crc32 = [{i['path'] for i in items if any('hasAppleCrc32=1' in r for r in i['records'])}
                     for items in (self.items, after)]
        return found + ['[%s] Volume CRC32 is wrong after the change' % path
                        for path in sorted((has_crc32[0] - has_crc32[1]) & same)]

    def changed_bytes(self, places):
        """What changed outside the replaced bytes and the fields, and the bytes that should have changed"""
        found, ranges = [], []
        allowed = places + [(offset, offset + 1) for offset in self.replaced.values()]
        for line in filter(None, self.parts['changed']):
            m = RANGE.match(line)
            start = m and int(m.group(1), 16)
            if not m or not is_inside(start, start + int(m.group(2), 16), allowed):
                found.append('changed: ' + line)
            if m:
                ranges.append((start, start + int(m.group(2), 16)))
        return found + ['[%s] the byte at %Xh is the same' % (path, offset)
                        for path, offset in self.replaced.items() if not is_inside(offset, offset + 1, ranges)]

    def changed_ranges(self):
        found = []
        for m in filter(None, map(RANGE.match, self.parts['changed'])):
            start = int(m.group(1), 16)
            found.append((start, start + int(m.group(2), 16)))
        return found

    def hash_effects(self):
        """The effects on hashes that the two images don't show, and those that the builder says nothing about"""
        before = hashes_of(self.items)
        after = collections.defaultdict(list)
        for known in hashes_of(snapread.parse('## tree\n' + '\n'.join(self.parts['items']))).values():
            after[known.key].append(known.result)
        told = {group: (kind, path, text) for kind, path, group, text in self.effects if group}
        ranges, found, by_key = self.changed_ranges(), [], collections.defaultdict(list)
        for group, known in before.items():
            kind, path, text = told.get(group, (None, known.path, ''))
            if known.result == 'invalid':
                if kind:
                    found.append('%s [%s] %s, and it was wrong before' % (kind, path, text))
                continue
            # The parser tells whether a change to the bytes of a signature breaks it, if it can verify it
            part = 'covered' if overlap(known.covered, ranges) else 'own'
            if part == 'covered' or known.result == 'not-verified' and overlap(known.own, ranges):
                if not known.is_told(part, kind, text, ranges):
                    found.append('the %s hash of [%s] has a change, and the effect is %s %s' % (
                        known.kind[0], known.path, kind, text))
            elif known.has_no_range and ranges:
                if kind != 'may-break-hash' or not text.endswith(NO_RANGE):
                    found.append('the %s hash of [%s] names no range, and the effect is %s %s' % (
                        known.kind[0], known.path, kind, text))
            else:
                by_key[known.key].append((known, kind, text))
        for group in set(told) - set(before):
            found.append('%s [%s] %s, and there is no such hash' % told[group])
        for key, hashes in by_key.items():
            found += self.stored_value_effects(hashes, after.get(key, []))
        return found + self.still_valid(before, after, ranges)

    def stored_value_effects(self, hashes, results):
        """Compares the hashes of the same bytes, which didn't change, from the best result to the worst"""
        hashes = sorted(hashes, key=lambda h: RESULTS.index(h[0].result))
        results = sorted(results, key=RESULTS.index) + ['gone'] * len(hashes)
        expected, named, found = collections.Counter(), collections.Counter(), []
        for (known, kind, text), now in zip(hashes, results):
            if RESULTS.index(now) > RESULTS.index(known.result):
                is_broken = known.result == 'valid' and now != 'not-verified'
                expected['breaks-hash' if is_broken else 'may-break-hash', EFFECTS_NOW[now]] += 1
            if kind:
                end = next((e for e in EFFECTS_NOW.values() if text.endswith(e)), text)
                named[kind, end] += 1
                if not self.can_break(known.path, text) and not self.is_in_broken_partition(known):
                    found.append('%s [%s] %s, and none of its items changed' % (kind, known.path, text))
        if expected != named:
            found.append('the %s hash of [%s] has the effects %s, not %s' % (
                hashes[0][0].kind[0], hashes[0][0].path, sorted(named.elements()), sorted(expected.elements())))
        return found

    def still_valid(self, before, after, ranges):
        """Hashes over a change that are as right as before it, so they cover less than their records say"""
        over = collections.defaultdict(list)
        for known in before.values():
            if known.result == 'valid' and overlap(known.covered, ranges):
                over[known.key].append(known)
        return ['the %s hash of [%s] covers a change, and is still valid' % (known[0].kind[0], known[0].path)
                for key, known in over.items()
                if 'valid' in after.get(key, []) and not self.can_stay_valid(known[0].path)]

    def other_effects(self):
        """The effects on recovery paths that differ from what the two images show"""
        ranges = self.changed_ranges()
        split = {i['path'] for i in self.items if any(r.startswith('split-item ') for r in i['records'])}
        expected = collections.Counter()
        for item in self.items:
            count = sum(r.startswith('recovery-path ') for r in item['records'])
            if count and item['base'] is not None and overlap(
                    [(item['base'], item['base'] + snapread.size(item))], ranges):
                expected[item['path']] += count
        named = collections.Counter(path for kind, path, _, _ in self.effects if kind == 'recovery-path')
        return ['[%s] has %d effects on recovery paths, not %d' % (path, named[path], expected[path])
                for path in sorted(set(expected) | set(named)) if expected[path] != named[path]
                # An item across the cut of split data lies at two places
                and not split.intersection(rebuildcheck.parents(path))]

    def can_break(self, path, text):
        """Whether a hash can break without a change in its ranges: when its value changed, which lies in its
        item, or the key of a signature, which has an item of its own. With other items in the tree it can be
        gone too. Any other covers more bytes than its record says"""
        if path in self.replaced or path in self.over or (
                'signature' in text and any(KEY.search(self.by_path[p]['name']) for p in self.replaced)):
            return True
        is_wrong = text.endswith(EFFECTS_NOW['invalid'])
        return not is_wrong and bool(self.other_trees.intersection((path, *rebuildcheck.parents(path))))

    def is_in_broken_partition(self, known):
        """The parser can't verify a hash of an ME partition whose range it doesn't know. When another hash in the
        partition breaks, the partition has changed, and the parser calls this one wrong as well"""
        if known.kind[0] != 'me-partition-hash' or known.result != 'not-verified':
            return False
        partition = known.path.rsplit('.', 2)[0] + '.'
        return any(kind == 'breaks-hash' and path.startswith(partition) for kind, path, _, _ in self.effects)

    def can_stay_valid(self, path):
        """Whether the hashes of an item cover changes in packed data alone. A hash of the unpacked data stays
        right when the byte changes nothing there, as the last one often does"""
        ranges = [(start, end) for start, end, holder in self.protected if holder == path]
        under = [p for p, offset in self.replaced.items() if any(start <= offset < end for start, end in ranges)]
        return bool(under) and all(self.by_path[p]['uncompressed'] is not None for p in under)

    def differences(self, label, ranges, paths, extra=()):
        """The bytes that aren't as they were when some items have their old bytes. The fields of these and of the
        items around them are right then, so one that had been wrong differs"""
        around = {p for path in paths for p in (path, *rebuildcheck.parents(path))}
        places, found = self.corrected_places(around) + list(extra), []
        for line in ranges:
            m = RANGE.match(line)
            start = m and int(m.group(1), 16)
            if not m or not is_inside(start, start + int(m.group(2), 16), places):
                found.append('%s: %s' % (label, line))
        return found

    def put_back(self):
        lines = list(filter(None, self.parts['back']))
        items = [m.group(1) for m in map(ITEM.match, lines) if m]
        return self.differences('put back', [l for l in lines if not ITEM.match(l)], items)

    def new_header(self, path):
        """The places of the length and the checksum of a volume that states too much, and gets them anew"""
        base = self.by_path[path]['base'] if path in self.cut_short else None
        if base is None:
            return []
        checksum = field_place(self.by_path[path], 'Volume header checksum')
        return [(base + VOLUME_LENGTH[0], base + sum(VOLUME_LENGTH)), checksum]

    def own_bytes(self):
        """Each item stands in front of what differs with its own bytes in its place"""
        found, item = [], None
        for line in filter(None, self.parts['own']):
            m = ITEM.match(line)
            if m:
                item = m.group(1)
            else:
                found += self.differences('own bytes', [line], [item] if item else [], self.new_header(item))
        return found


def unexplained(snapshot, log):
    """The lines of a log of replaced items that the snapshot of the image doesn't explain"""
    parts = snapread.sections(log)
    if 'done' not in parts.get('result', ()):
        return ['the log is incomplete']
    errors = [l for part in parts.values() for l in part if ERROR.match(l)]
    parts = {name: [l for l in part if not ERROR.match(l)] for name, part in parts.items()}
    missing = [p for p in SECTIONS if p not in parts]
    if missing:
        return errors or ['the log has no section ' + ', '.join(missing)]
    comparison = Comparison(snapshot, parts)
    found, places = comparison.build_lines()
    found += comparison.changed_bytes(places) + comparison.hash_effects() + comparison.other_effects()
    # An image can be recognized by an item that was changed
    has_other_root = any(line.startswith('other-tree [0] ') for line in parts['effects'])
    if parts['parsed'][0] != comparison.parsed and not has_other_root:
        found.append('the changed image is parsed with ' + ' '.join(parts['parsed']))
    return errors + found + comparison.put_back() + comparison.own_bytes()
