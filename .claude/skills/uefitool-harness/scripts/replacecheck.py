"""Compares the log of replaced items (uefitool_snapshot --replace-log) with the snapshot of the same image.
The tool changes one byte in an item of each kind, all in one build, parses the result and puts the bytes back.
So the only bytes that may change are those and the fields over them, the parser has to find all of these fields
right, and every hash that isn't valid any more must be one the builder named. With the bytes put back the image
is as it was, but for fields that had been wrong. harness.py replace-check calls this.
"""
import re

import rebuildcheck, snapread

REPLACED = re.compile(r'^\[([0-9.]+)\] byte at ([0-9A-F]+)h$')
ITEM = re.compile(r'^\[([0-9.]+)\] (put back|own bytes)$')
RANGE = re.compile(r'^([0-9A-F]+)h\+([0-9A-F]+)h$')
BODY = re.compile(r'^\[([0-9.]+)\] Body replaced$')
EFFECT = re.compile(r'^([a-z-]+) \[([0-9.]+|-)\] (.*)$')
HASH = re.compile(r'^\[([0-9.]+)\] ([^:]+): (\S+)$')
ERROR = re.compile(r'^(?:replace|back|own) error ')
# The effect on a hash whose ranges hold no change
STORED_VALUE = " isn't right any more"
# The name of an item with a key
KEY = re.compile(r'\bkey\b', re.IGNORECASE)
# What the parser says about a checksum that is wrong
WRONG_FIELD = re.compile(r'Invalid (?:file (?:header checksum|data checksum|tail)|volume checksum|volume header '
                         r'checksum|section checksum|.*CRC32)')
MESSAGE_PLACE = re.compile(r'^\S+ \S+ at ([0-9A-F]+)h: ')
SECTIONS = ('replaced', 'build', 'changed', 'effects', 'hashes', 'back', 'parsed', 'own', 'result')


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


class Comparison:
    def __init__(self, snapshot, parts):
        items = snapread.parse(snapshot)
        self.by_path = {i['path']: i for i in items}
        self.values, self.invalid = rebuildcheck.stored_fields(items)
        self.parts, self.parsed = parts, snapread.sections(snapshot).get('result', [''])[0].split(' ')[0]
        self.protected = rebuildcheck.protected_bytes(items)
        self.replaced = {m.group(1): int(m.group(2), 16)
                         for m in map(REPLACED.match, parts['replaced']) if m}
        self.over = {p for path in self.replaced for p in rebuildcheck.parents(path)}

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
        return found, places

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

    def effects(self):
        """Hashes that broke without a word, those that are still valid and called broken, and new messages about
        the fields that were to be put right"""
        found = []
        effects = [m.groups() for m in map(EFFECT.match, self.parts['effects']) if m]
        announced = {path for kind, path, _ in effects if kind in ('breaks-hash', 'may-break-hash')}
        broken = {m.group(1): m.group(3) for m in map(HASH.match, self.parts['hashes']) if m}
        has_other_tree = any(kind == 'other-tree' for kind, _, _ in effects)
        for path, now in broken.items():
            # A hash whose item became another one is told as that
            if path not in announced and not (now in ('gone', 'not-verified') and has_other_tree):
                found.append('the hash of [%s] is %s now, and no effect says so' % (path, now))
        found += ['%s [%s] %s, and none of its items changed' % (kind, path, text) for kind, path, text in effects
                  if kind == 'breaks-hash' and text.endswith(STORED_VALUE) and not self.can_break(path, text)]
        found += ['the hash of [%s] is called broken, and is still valid' % path
                  for kind, path, _ in effects
                  if kind == 'breaks-hash' and path not in broken and not self.can_stay_valid(path)]
        for kind, path, text in effects:
            # With other items in the tree, the parser can find some with wrong fields of their own
            if kind == 'new-message' and WRONG_FIELD.search(text) and (
                    not has_other_tree or self.is_over_change(path, text)):
                found.append('%s [%s] %s' % (kind, path, text))
        return found

    def can_break(self, path, text):
        """Whether a hash can break without a change in its ranges: when its value changed, which lies in its
        item, or the key of a signature, which has an item of its own. Any other covers more bytes than its record
        says"""
        return path in self.replaced or path in self.over or (
            'signature' in text and any(KEY.search(self.by_path[p]['name']) for p in self.replaced))

    def can_stay_valid(self, path):
        """Whether the hashes of an item cover changes in packed data alone. A hash of the unpacked data stays
        right when the byte changes nothing there, as the last one often does"""
        ranges = [(start, end) for start, end, holder in self.protected if holder == path]
        under = [p for p, offset in self.replaced.items() if any(start <= offset < end for start, end in ranges)]
        return bool(under) and all(self.by_path[p]['uncompressed'] is not None for p in under)

    def is_over_change(self, path, text):
        """Whether the item of a message was there before, and is one that was replaced or holds one"""
        place = MESSAGE_PLACE.search(text)
        item = self.by_path.get(path)
        return bool(place and item) and item['base'] == int(place.group(1), 16) and (
            path in self.over or path in self.replaced)

    def differences(self, label, ranges, paths):
        """The bytes that aren't as they were when some items have their old bytes. The fields of these and of the
        items around them are right then, so one that had been wrong differs"""
        around = {p for path in paths for p in (path, *rebuildcheck.parents(path))}
        places, found = self.corrected_places(around), []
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

    def own_bytes(self):
        """Each item stands in front of what differs with its own bytes in its place"""
        found, item = [], None
        for line in filter(None, self.parts['own']):
            m = ITEM.match(line)
            if m:
                item = m.group(1)
            else:
                found += self.differences('own bytes', [line], [item] if item else [])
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
    found += comparison.changed_bytes(places) + comparison.effects()
    # An image can be recognized by an item that was changed
    has_other_root = any(line.startswith('other-tree [0] ') for line in parts['effects'])
    if parts['parsed'][0] != comparison.parsed and not has_other_root:
        found.append('the changed image is parsed with ' + ' '.join(parts['parsed']))
    return errors + found + comparison.put_back() + comparison.own_bytes()
