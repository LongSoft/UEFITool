"""Compares the log of replaced items (uefitool_snapshot --replace-log) with the snapshot of the same image.
The tool changes one byte in an item of each kind, all in one build, parses the result and puts the bytes back.
So the only bytes that may change are those and the fields over them, and no field may be wrong now that wasn't
before. The hashes and signatures of both images are compared here too, one by one, and the builder has to name
the same effects. A hash that no signature covers is calculated anew, and has none (hashread.py). The checksum of
an ACPI or Video BIOS table follows a change in it if it was right. With the bytes put back the image is as it was,
but for fields that had been wrong.

A second build does the same to one item in the packed data of each compression. The packed bytes differ all over
after a change, so the data of each packed section is compared with what it was too. Data that gets too long for
its place with the change is listed, and isn't a fault. A compressed BIOS binary can get another size, which its
header states, and the section and the file around it with it. So can a file of coreboot, which can move for that
(cbfsread.py). harness.py replace-check calls this.
"""
import bisect
import collections
import re

import cbfsread, hashread, rebuildcheck, snapread

REPLACED = re.compile(r'^\[([0-9.]+)\] byte at ([0-9A-F]+)h$')
REPLACED_IN_DATA = re.compile(r'^\[([0-9.]+)\] last byte of the body, in the data of \[([0-9.]+)\]$')
BYTES_BEHIND = re.compile(r'^\[([0-9.]+)\] (?:Grown into the empty padding behind it, ([0-9A-F]+)h of its '
                          r'([0-9A-F]+)h bytes|Leaves ([0-9A-F]+)h more empty bytes behind it)(, as .* changed)$')
PACKED_AGAIN = re.compile(r'^\[([0-9.]+)\] Packed again(, as \[[0-9.]+\] changed)$')
NEW_HASH = re.compile(r'^\[([0-9.]+)\] [^:]+: calculated anew, ([0-9a-f]{8})\.\.\., was ([0-9a-f]{8})\.\.\.'
                      r', as \[([0-9.]+)\] changed$')
DATA = re.compile(r'^\[([0-9.]+)\] data$')
TOO_LARGE = re.compile(r"^\[([0-9.]+)\] (?:needs [0-9A-F]+h more|gets another size|can't be packed)"
                       r" in \[([0-9.]+)\]$")
SPLIT = re.compile(r'^split-item firstSize=([0-9A-F]+)h restBase=([0-9A-F]+)h$')
FILE_SYSTEM = re.compile(r'^volume ffsVersion=[1-9]')
ITEM = re.compile(r'^\[([0-9.]+)\] (put back|own bytes)$')
RANGE = re.compile(r'^([0-9A-F]+)h\+([0-9A-F]+)h$')
BODY = re.compile(r'^\[([0-9.]+)\] Body replaced$')
EFFECT = re.compile(r'^([a-z-]+) \[([0-9.]+|-)\] (?:group=(\d+) )?(.*)$')
INTEGRITY = re.compile(r'^integrity mechanism=(\S+) algorithm=(\S+) result=(\S+) group=(\d+) '
                       r'range=(?:unknown|([0-9A-F]+)h\+([0-9A-F]+)h)$')
ERROR = re.compile(r'^(?:replace|back|own|packed) error ')
# The ends of the effects on a hash, by what became of it
# A hash that stands for several volumes names one that doesn't have the change
OTHER_VOLUME = r"(?:\. It stands for the volume at ([0-9A-F]+)h too, which doesn't have this change)?"
CHANGED = {'covered': re.compile(r' covers the change at ([0-9A-F]+)h%s$' % OTHER_VOLUME),
           'own': re.compile(r' itself changed at ([0-9A-F]+)h$')}
NO_RANGE = " doesn't say what it covers"
EFFECTS_NOW = {'invalid': ' is wrong now', 'not-verified': " can't be verified any more",
               'gone': " isn't found any more"}
WRONG_CHECKSUM = re.compile(r'^([^:]*[Cc]hecksum[^:]*): (?:.*, )?invalid(?:,|$)')
# The checksums that the builder calculates, which have a check of their own
FIELD_LABELS = {(kind, label) for (kind, _), label in rebuildcheck.LABELS.items()}
CHECKSUM_EFFECT = re.compile(r'^(.*?) of ".*": .*invalid')
# Where the checksum of a table lies in it. A Video BIOS table can have the header of its block in front, so there
# it counts from the end of the headers
TABLES = {'ACPI table': lambda item: 0x09, 'Video BIOS table': lambda item: item['header'] - 0x16}
TABLE_CHECKSUM = re.compile(r'^Checksum: ([0-9A-F]+)h, (valid|invalid|not set)')
# These are told by the item that holds them, as what they cover can get another size and place
BY_HOLDER = ('cbfs-file-hash', 'cbfs-headers-hash')
# From the best result to the worst
RESULTS = ('valid', 'not-verified', 'invalid', 'gone')
# Where a file and a section state their sizes, and in how many bytes
SIZES = {'File size': (0x14, 3), 'Section size': (0, 3)}
# Where the length of a volume lies in it, and its width
VOLUME_LENGTH = 0x20, 8
# The fields that follow a new hash in the data of their item
OVER_NEW_HASH = [f for f in rebuildcheck.PLACED if f in rebuildcheck.OVER_DATA
                 or set(rebuildcheck.OVER_FIELDS.get(f, ())).intersection(rebuildcheck.OVER_DATA)]
# The name of an item with a key, and the line of the security info about one that lies in no item of its own. Only
# HP's keys do
KEY = re.compile(r'\bkey\b', re.IGNORECASE)
KEY_PLACE = re.compile(r'^\| Public key: at base ([0-9A-F]+)h$')
KEY_SIZE = 0x100
SECTIONS = ('replaced', 'build', 'changed', 'effects', 'items', 'wrong tails', 'back', 'parsed', 'own', 'result')
# The sections of the second build have this in front of their names
PACKED = 'packed '
PACKED_SECTIONS = ('replaced', 'build', 'changed', 'data', 'effects', 'items', 'wrong tails', 'parsed')


def in_range(m):
    """(start, end) of a line with a range"""
    start = int(m.group(1), 16)
    return start, start + int(m.group(2), 16)


def is_inside(start, end, places):
    """Whether all bytes from start to end lie in the places, which can touch each other"""
    for first, last in sorted(places):
        if first <= start < last:
            start = last
        if start >= end:
            return True
    return start >= end


class Changes:
    """The ranges that changed in the image, which can be very many in packed data"""
    def __init__(self, lines):
        self.ranges = sorted(in_range(m) for m in filter(None, map(RANGE.match, lines)))
        self.ends = [end for _, end in self.ranges]

    def are_in(self, ranges):
        for start, end in ranges:
            first = bisect.bisect_right(self.ends, start)
            if first < len(self.ranges) and self.ranges[first][0] < end:
                return True
        return False


class Hash:
    """A hash or signature: the item that holds it, what tells it from others, the bytes it covers and its own"""
    def __init__(self, path, result):
        self.path, self.result = path, result
        self.kind, self.covered, self.own, self.has_no_range, self.base = None, [], [], False, None

    @property
    def key(self):
        if self.kind[0] in BY_HOLDER:
            return self.kind, self.base
        return self.kind, tuple(sorted(self.covered))

    def is_told(self, part, kind, text, changes):
        """Whether an effect names a change in the bytes the hash covers or in its own"""
        m = CHANGED[part].search(text)
        place = m and int(m.group(1), 16)
        return bool(m) and changes.are_in([(place, place + 1)]) and any(
            start <= place < end for start, end in getattr(self, part)) and (
            kind == ('breaks-hash' if self.result == 'valid' and part == 'covered' else 'may-break-hash'))


def hashes_of(items, bases=()):
    """{group: Hash} of all items, some of which have another base now"""
    found = {}
    for item in items:
        for m in filter(None, map(INTEGRITY.match, item['records'])):
            known = found.setdefault(m.group(4), Hash(item['path'], m.group(3)))
            known.kind = m.group(1), m.group(2)
            known.base = bases[item['path']] if item['path'] in bases else item['base']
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
    """The kinds of the items with bytes of their own in the image, one of each of which is replaced. The builder
    turns down changes of the free space of a volume with files, as it lays that out anew"""
    parents = {i['path'].rsplit('.', 1)[0] for i in items if '.' in i['path']}
    with_files = {i['path'] for i in items if any(FILE_SYSTEM.match(r) for r in i['records'])}
    removed = {i['path'] for i in items if i.get('action') == 'Remove'}
    return {(i['type'], i['subtype']) for i in items
            if i['base'] is not None and i['body'] and i['path'] not in parents
            and not any(r.startswith('split-item-rest ') for r in i['records'])
            and not (i['type'] == 'Free space' and i['path'].rpartition('.')[0] in with_files)
            and not removed.intersection((i['path'], *rebuildcheck.parents(i['path'])))}


def wrong_checksums(item):
    """The labels of the checksums that the info of an item calls invalid"""
    return {m.group(1).strip() for m in map(WRONG_CHECKSUM.match, item['info']) if m}


def shape(item):
    """What an item has in common with the one at its path in the other image, when it is still the same"""
    return tuple(item[key] for key in ('type', 'subtype', 'offset', 'base', 'header', 'body', 'tail'))


def table_checksum(item):
    """(the place of the checksum in a table, its value, "valid", "invalid" or "not set"), None without one"""
    found = next(filter(None, map(TABLE_CHECKSUM.match, item['info'])), None)
    if item['type'] not in TABLES or not found:
        return None
    return TABLES[item['type']](item), int(found.group(1), 16), found.group(2)


class Comparison:
    """One build of an image. A place is (the packed item in whose data it lies, start, end), with None for the
    image"""
    def __init__(self, snapshot, parts):
        items = snapread.parse(snapshot)
        self.items = items
        self.by_path = {i['path']: i for i in items}
        self.values, self.invalid = rebuildcheck.stored_fields(items)
        sections = snapread.sections(snapshot)
        self.parts, self.parsed = parts, sections.get('result', [''])[0].split(' ')[0]
        self.keys = {int(m.group(1), 16) for m in filter(None, map(KEY_PLACE.match, sections.get('security', ())))}
        self.protected = rebuildcheck.protected_bytes(items)
        self.replaced = {m.group(1): (None, int(m.group(2), 16), int(m.group(2), 16) + 1)
                         for m in map(REPLACED.match, parts['replaced']) if m}
        for m in filter(None, map(REPLACED_IN_DATA.match, parts['replaced'])):
            holder, start = self.start(m.group(1))
            item = self.by_path[m.group(1)]
            end = start + (item['header'] or 0) + (item['body'] or 0)
            self.replaced[m.group(1)] = holder, end - 1, end
        self.over = {p for path in self.replaced for p in rebuildcheck.parents(path)}
        self.moves = cbfsread.Moves(items, parts['build'], self.replaced)
        # The packed items around the changes, whose bodies are packed again
        self.packed = {holder for path in self.replaced for holder in self.holders(path)}
        # How many bytes more each compressed BIOS binary among them has
        self.grown = {m.group(1): int(m.group(3), 16) - int(m.group(4), 16)
                      for m in filter(None, map(rebuildcheck.FIELD.match, parts['build']))
                      if m.group(2) == 'Compressed size' and m.group(3) and m.group(1) in self.packed
                      and self.by_path[m.group(1)]['type'] == 'PSP file'}
        # Those with nothing around them that can get another size too
        self.loose = {path for path, size in self.grown.items()
                      if size and self.by_path[path.rsplit('.', 1)[0]]['type'] != 'Section'}
        self.changes = Changes(parts['changed'])
        self.renewable = hashread.renewable(items)
        self.new_hashes = self.hashes_over(self.changes, self.replaced)
        checksums = {path: table_checksum(self.by_path[path]) for path in self.replaced}
        self.tables = {path: checksum for path, checksum in checksums.items() if checksum}
        self.new_groups = {group for e in self.new_hashes for group in e.groups}
        self.causes = set(self.replaced) | {e.path for e in self.new_hashes}
        self.over |= {p for e in self.new_hashes for p in rebuildcheck.parents(e.path)}
        self.effects = [m.groups() for m in map(EFFECT.match, parts['effects']) if m]
        # The parents of the items that aren't the same in the changed image
        self.other_trees = {path.rpartition('.')[0] for kind, path, _, _ in self.effects if kind == 'other-tree'}
        self.other_trees |= {path for kind, path, _, _ in self.effects if kind == 'other-tree'}
        # The places of the checksums that a replaced byte lies in, and that got their right value again
        self.written_over = []
        # Volumes with another size than they state keep their header, unless they are replaced as a whole
        self.other_size = {i['path'] for i in items if any(map(rebuildcheck.OTHER_SIZE.search, i['messages']))}

    def hashes_over(self, changes, replaced):
        """The entries whose hashes follow some changes. One in an item that is replaced has the bytes it was
        given, but the hashes of a flash descriptor and of a file of coreboot are calculated for the new bytes"""
        return [e for e in self.renewable if changes.are_in(sum(e.covered, [])) and e.is_over(changes.ranges)
                and (e.is_descriptor or e.is_with_file or not set(replaced).intersection(
                    (e.path, *rebuildcheck.parents(e.path))))]

    def start(self, path):
        """(the packed item in whose data an item lies or None, where it begins there or in the image)"""
        item = self.by_path[path]
        if item['base'] is not None:
            return None, item['base']
        start = item['offset']
        for holder in rebuildcheck.parents(path):
            if self.by_path[holder]['uncompressed'] is not None:
                # The offsets in it count from its header on
                return holder, start - (self.by_path[holder]['header'] or 0)
            start += self.by_path[holder]['offset']
        return None, start

    def holders(self, path):
        """The packed items around an item, from the innermost outwards"""
        holder = self.start(path)[0]
        while holder:
            yield holder
            holder = self.start(holder)[0]

    def field_place(self, path, field):
        """The place of a field, None for one that isn't known"""
        place = SIZES.get(field) or rebuildcheck.field_offset(self.by_path[path], field)
        if place is None:
            return None
        holder, start = self.start(path)
        offset, width = place
        return holder, start + offset, start + offset + width

    def is_written_over(self, place):
        """Whether a replaced byte lies in a field"""
        holder, start, end = place
        return any(where == holder and start <= first < end for where, first, _ in self.replaced.values())

    def has_size_of_binary(self, path, field, new, old):
        """Whether the size that an item states differs by as many bytes as the compressed BIOS binary in it"""
        if path in self.grown:
            return field == 'Compressed size'
        return field in SIZES and new - old in [size for binary, size in self.grown.items()
                                                if rebuildcheck.is_below(binary, path)]

    def explains_bytes_behind(self, line):
        """Whether a compressed BIOS binary that lies in no file took or left as many bytes as its size says"""
        path, taken, room, left, rest = line.groups()
        cause = rebuildcheck.CAUSE.match(rest)
        if not cause or cause.group(1) not in self.replaced or path not in self.loose:
            return False
        if not rebuildcheck.is_below(cause.group(1), path):
            return False
        if left:
            return self.grown[path] == -int(left, 16)
        return self.grown[path] == int(taken, 16) <= int(room, 16)

    def table_place(self, path):
        """The place of the checksum of a table"""
        holder, start = self.start(path)
        place = start + self.tables[path][0]
        return holder, place, place + 1

    def packed_places(self):
        """The places of the bytes that are packed again"""
        for path in self.packed:
            holder, start = self.start(path)
            start += self.by_path[path]['header'] or 0
            end = start + (self.by_path[path]['body'] or 0) + max(self.grown.get(path, 0), 0)
            first_end, rest = self.cut(path)
            if first_end is None or not start < first_end < end:
                yield holder, start, end
            else:
                yield holder, start, first_end
                yield holder, rest, rest + end - first_end

    def cut(self, path):
        """Where split data around an item ends at its first place, and where it goes on. None for both without"""
        for parent in rebuildcheck.parents(path):
            for m in filter(None, map(SPLIT.match, self.by_path[parent]['records'])):
                if self.by_path[path]['base'] is not None:
                    return self.by_path[parent]['base'] + int(m.group(1), 16), int(m.group(2), 16)
        return None, None

    def corrected_places(self, paths):
        """The places of the fields that can change when all of those in some items are right: the ones that had
        been wrong, and the ones that cover one of these"""
        fields = set()
        for path, _ in self.invalid:
            if path in paths:
                fields |= {(p, f) for p in (path, *rebuildcheck.parents(path)) for f in rebuildcheck.PLACED}
        return self.places_in_image(fields)

    def new_hash_places(self, changes, replaced):
        """The places of the hashes that follow some changes, and of the fields over them"""
        return self.hash_places(self.hashes_over(changes, replaced))

    def hash_places(self, entries):
        """The places of some hashes, and of the fields over them"""
        fields = {(p, f) for e in entries for p in (e.path, *rebuildcheck.parents(e.path)) for f in OVER_NEW_HASH}
        return sum((e.places for e in entries), self.places_in_image(fields))

    def places_in_image(self, fields):
        """The places of those fields that don't lie in packed data"""
        found = [self.field_place(path, field) for path, field in fields if path in self.by_path]
        return [place[1:] for place in found if place and place[0] is None]

    def build_lines(self):
        """The lines of the build that can't be right, and the places of the fields it changed"""
        found, named, changed, packed = list(self.moves.found), set(), set(), set()
        places = [(None, *place) for place in self.moves.places]
        right_tables = {p for p, (_, _, state) in self.tables.items() if state == 'valid'}
        corrected, with_bytes_behind = set(), set()
        hashes = collections.Counter()
        for line in self.parts['build']:
            if not line or line in self.moves.lines:
                continue
            body = BODY.match(line)
            field = rebuildcheck.FIELD.match(line)
            right_now = rebuildcheck.RIGHT_NOW.match(line)
            packed_again = PACKED_AGAIN.match(line)
            new_hash = NEW_HASH.match(line)
            bytes_behind = BYTES_BEHIND.match(line)
            if bytes_behind:
                with_bytes_behind.add(bytes_behind.group(1))
                if not self.explains_bytes_behind(bytes_behind):
                    found.append(line)
            elif new_hash:
                hashes[new_hash.group(1)] += 1
                if new_hash.group(4) not in self.over | self.causes or new_hash.group(2) == new_hash.group(3):
                    found.append(line)
            elif packed_again:
                path, cause = packed_again.group(1), rebuildcheck.CAUSE.match(packed_again.group(2))
                packed.add(path)
                if cause.group(1) not in self.replaced or path not in self.holders(cause.group(1)):
                    found.append(line)
            elif body:
                named.add(body.group(1))
                if body.group(1) not in self.replaced:
                    found.append(line)
            elif field and field.group(1) in right_tables and field.group(2) == 'Checksum':
                path = field.group(1)
                corrected.add(path)
                place = self.table_place(path)
                places.append(place)
                cause = rebuildcheck.CAUSE.match(field.group(7))
                values = field.group(3) and [int(field.group(n), 16) for n in (3, 4)]
                if not values or not cause or cause.group(1) != path or values[1] != self.tables[path][1] \
                        or values[0] == values[1]:
                    found.append(line)
            elif field and field.group(5) is None:
                path, name, rest = field.group(1), field.group(2), field.group(7)
                known = self.invalid.get((path, name))
                cause = rebuildcheck.CAUSE.match(rest)
                place = path in self.by_path and self.field_place(path, name)
                follows = cause and cause.group(1) in self.causes
                if place and self.is_written_over(place):
                    # The change gave it another value, and the builder the right one
                    is_right = follows and self.values.get((path, name)) != int(field.group(4), 16)
                    self.written_over.append(place)
                else:
                    # One that was right names the change it follows, and one that was wrong doesn't
                    is_right = follows if known is None else not rest and known[0] == int(field.group(4), 16)
                is_explained = is_right and path in self.over | self.causes
                # A field over others of its item follows only these, and not the data
                is_explained = is_explained and (name in rebuildcheck.OVER_DATA or any(
                    (path, other) in changed for other in rebuildcheck.OVER_FIELDS.get(name, ()))
                    or self.has_size_of_binary(path, name, int(field.group(3), 16), int(field.group(4), 16)))
                changed.add((path, name))
                if place:
                    places.append(place)
                if not is_explained or not place:
                    found.append(line)
            elif right_now:
                if (right_now.group(1), right_now.group(2)) not in self.invalid:
                    found.append(line)
            else:
                found.append(line)
        expected = collections.Counter()
        for entry in self.new_hashes:
            expected[entry.path] += len(entry.places)
            places += [(None, *place) for place in entry.places]
        found += ['[%s] has %d new hashes, not %d' % (path, hashes[path], expected[path])
                  for path in sorted(set(hashes) | set(expected)) if hashes[path] != expected[path]]
        found += ['[%s] Checksum was not corrected' % path for path in sorted(right_tables - corrected)]
        found += ['[%s] was not replaced' % path for path in self.replaced if path not in named]
        found += ['[%s] was not packed again' % path for path in sorted(self.packed - packed)]
        found += ['[%s] has another size, and the log has no line for the bytes behind it' % path
                  for path in sorted(self.loose - with_bytes_behind)]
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

    def kinds_left_out(self):
        """The kinds of items with bytes in the image of which none was replaced"""
        kinds = leaf_kinds(self.items) - {(self.by_path[p]['type'], self.by_path[p]['subtype'])
                                          for p in self.replaced if p in self.by_path}
        return ['no item of the kind %s / %s was replaced' % kind for kind in sorted(kinds)]

    def changed_bytes(self, places):
        """What changed outside the replaced bytes and the fields, and the bytes that should have changed"""
        found, ranges, holder = [], [], None
        allowed = places + list(self.replaced.values()) + list(self.packed_places())
        seen = {None}
        for line in filter(None, self.parts['changed'] + self.parts.get('data', [])):
            data, m = DATA.match(line), RANGE.match(line)
            if data:
                holder = data.group(1)
                seen.add(holder)
                continue
            if m:
                ranges.append((holder, *in_range(m)))
            if not m or not is_inside(*in_range(m), [p[1:] for p in allowed if p[0] == holder]):
                found.append('%s: %s' % ('changed in [%s]' % holder if holder else 'changed', line))
        found += ['[%s] the byte at %Xh is the same' % (path, start)
                  for path, (holder, start, end) in self.replaced.items()
                  if not is_inside(start, end, [r[1:] for r in ranges + self.written_over if r[0] == holder])]
        return found + ['the data of [%s] is missing' % path for path in sorted(self.packed - seen)]

    def hash_effects(self):
        """The effects on hashes that the two images don't show, and those that the builder says nothing about"""
        before = hashes_of(self.items, self.moves.bases)
        volumes = {(known.path, known.kind, start) for known in before.values() for start, _ in known.covered}
        after = collections.defaultdict(list)
        for known in hashes_of(snapread.parse('## tree\n' + '\n'.join(self.parts['items']))).values():
            after[known.key].append(known)
        told = {group: (kind, path, text) for kind, path, group, text in self.effects if group}
        found, by_key = [], collections.defaultdict(list)
        for group, known in before.items():
            kind, path, text = told.get(group, (None, known.path, ''))
            if group in self.new_groups:
                results = [now.result for now in after.get(known.key, ())] or ['gone']
                if kind or 'valid' not in results:
                    found.append('the %s hash of [%s] is new, %s now, and the effect is %s' % (
                        known.kind[0], known.path, ' '.join(results), kind))
                continue
            if known.result == 'invalid':
                if kind:
                    found.append('%s [%s] %s, and it was wrong before' % (kind, path, text))
                continue
            # The parser tells whether a change to the bytes of a signature breaks it, if it can verify it
            part = 'covered' if self.changes.are_in(known.covered) else 'own'
            if part == 'covered' or known.result == 'not-verified' and self.changes.are_in(known.own):
                m = CHANGED['covered'].search(text)
                other = m and m.group(2) and (known.path, known.kind, int(m.group(2), 16))
                if not known.is_told(part, kind, text, self.changes):
                    found.append('the %s hash of [%s] has a change, and the effect is %s %s' % (
                        known.kind[0], known.path, kind, text))
                elif other and (other not in volumes or other[2] in [start for start, _ in known.covered]):
                    found.append('the %s hash of [%s] has nothing at %sh, and the effect says so' % (
                        known.kind[0], known.path, m.group(2)))
            elif known.has_no_range and self.changes.ranges:
                if kind != 'may-break-hash' or not text.endswith(NO_RANGE):
                    found.append('the %s hash of [%s] names no range, and the effect is %s %s' % (
                        known.kind[0], known.path, kind, text))
            else:
                by_key[known.key].append((known, kind, text))
        for group in set(told) - set(before):
            found.append('%s [%s] %s, and there is no such hash' % told[group])
        for key, hashes in by_key.items():
            found += self.stored_value_effects(hashes, after.get(key, []))
        return found + self.still_valid(before, after)

    def stored_value_effects(self, hashes, after):
        """Compares the hashes of the same bytes, which didn't change, from the best result to the worst. The
        parser can show another item with the right hash once the one in a replaced item is wrong"""
        hashes = sorted(hashes, key=lambda h: RESULTS.index(h[0].result))
        bases = {known.base for known, _, _ in hashes}
        was_replaced = any(known.path in self.replaced for known, _, _ in hashes)
        results = [now.result for now in after if now.base in bases or not was_replaced]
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

    def still_valid(self, before, after):
        """Hashes over a change that are as right as before it, so they cover less than their records say"""
        over = collections.defaultdict(list)
        new = collections.Counter(known.key for group, known in before.items() if group in self.new_groups)
        for group, known in before.items():
            if group not in self.new_groups and known.result == 'valid' and self.changes.are_in(known.covered):
                over[known.key].append(known)
        return ['the %s hash of [%s] covers a change, and is still valid' % (known[0].kind[0], known[0].path)
                for key, known in over.items()
                if [now.result for now in after.get(key, ())].count('valid') > new[key]
                and not self.can_stay_valid(known[0].path)]

    def other_effects(self):
        """The effects on recovery paths that differ from what the two images show"""
        split = {i['path'] for i in self.items if any(r.startswith('split-item ') for r in i['records'])}
        expected = collections.Counter()
        for item in self.items:
            count = sum(r.startswith('recovery-path ') for r in item['records'])
            if count and item['base'] is not None and self.changes.are_in(
                    [(item['base'], item['base'] + snapread.size(item))]):
                expected[item['path']] += count
        named = collections.Counter(path for kind, path, _, _ in self.effects if kind == 'recovery-path')
        return ['[%s] has %d effects on recovery paths, not %d' % (path, named[path], expected[path])
                for path in sorted(set(expected) | set(named)) if expected[path] != named[path]
                # An item across the cut of split data lies at two places
                and not split.intersection(rebuildcheck.parents(path))]

    def checksum_effects(self):
        """The checksums that only an info says are wrong now, and the effects that tell of them, where one is
        without the other. Another one of the same kind that was wrong can be taken for one of them. An item is
        known by its name, as its place can change, or by its place, as another item can hold its name"""
        after = snapread.parse('## tree\n' + '\n'.join(self.parts['items']))
        was_wrong = {(i['type'], i['subtype'], i['name'], label)
                     for i in self.items for label in wrong_checksums(i)}
        was_wrong_here = {(i['path'], i['type'], i['subtype'], label)
                          for i in self.items for label in wrong_checksums(i)}
        with_message = {path for kind, path, _, _ in self.effects if kind == 'new-message'}
        expected = {(i['path'], label) for i in after for label in wrong_checksums(i)
                    if i['path'] not in with_message and (i['type'], label) not in FIELD_LABELS
                    and (i['type'], i['subtype'], i['name'], label) not in was_wrong
                    and (i['path'], i['type'], i['subtype'], label) not in was_wrong_here}
        named = {(path, m.group(1)) for kind, path, _, text in self.effects if kind == 'wrong-checksum'
                 for m in [CHECKSUM_EFFECT.match(text)] if m}
        is_wrong = {(i['path'], label) for i in after for label in wrong_checksums(i)}
        return (['[%s] %s is wrong now, and no effect says so' % key for key in sorted(expected - named)]
                + ['[%s] %s is not wrong now, but an effect says so' % key for key in sorted(named - is_wrong)])

    def can_break(self, path, text):
        """Whether a hash can break without a change in its ranges: when its value changed, which lies in its
        item, or the key of a signature. With other items in the tree it can be gone too. Any other covers more
        bytes than its record says"""
        if path in self.replaced or path in self.over or 'signature' in text and self.has_other_key():
            return True
        is_wrong = text.endswith(EFFECTS_NOW['invalid'])
        return not is_wrong and bool(self.other_trees.intersection((path, *rebuildcheck.parents(path))))

    def has_other_key(self):
        """Whether a replaced byte lies in a key, which mostly has an item of its own"""
        return any(KEY.search(self.by_path[path]['name']) for path in self.replaced) or any(
            holder is None and key <= start < key + KEY_SIZE
            for holder, start, _ in self.replaced.values() for key in self.keys)

    def other_result(self):
        """The result of parsing the changed image, when it isn't that of the image. One that is recognized by an
        item that was changed can have any"""
        has_other_root = any(line.startswith('other-tree [0] ') for line in self.parts['effects'])
        if self.parts['parsed'][0] == self.parsed or has_other_root:
            return []
        return ['the changed image is parsed with ' + ' '.join(self.parts['parsed'])]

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
        under = [p for p, (holder, offset, _) in self.replaced.items()
                 if not holder and any(start <= offset < end for start, end in ranges)]
        return bool(under) and all(self.by_path[p]['uncompressed'] is not None for p in under)

    def differences(self, label, ranges, paths, extra=()):
        """The bytes that aren't as they were when some items have their old bytes. The fields of these and of the
        items around them are right then, so one that had been wrong differs, and a hash over it that no signature
        covers"""
        around = {p for path in paths for p in (path, *rebuildcheck.parents(path))}
        places = self.corrected_places(around) + self.new_hash_places(Changes(ranges), paths) + list(extra)
        found = []
        for line in ranges:
            m = RANGE.match(line)
            if not m or not is_inside(*in_range(m), places):
                found.append('%s: %s' % (label, line))
        return found

    def put_back(self):
        lines = list(filter(None, self.parts['back']))
        items = [m.group(1) for m in map(ITEM.match, lines) if m]
        # A change can make a wrong table right by chance. The old byte is a change to a right one then
        after = snapread.parse('## tree\n' + '\n'.join(self.parts['items']))
        still_wrong = {i['path'] for i in after if wrong_checksums(i)}
        extra = [self.table_place(path) for path, (_, _, state) in self.tables.items()
                 if state != 'valid' and path not in still_wrong]
        # A change to a table of ranges can lay one that can't be verified over a new hash. The builder keeps that
        # hash then, and asks about it
        unsure = sum((h.covered for h in hashes_of(after).values() if h.result == 'not-verified'), [])
        kept = [e for e in self.new_hashes
                if any(start < last and first < end for start, end in e.places for first, last in unsure)]
        return self.differences('put back', [l for l in lines if not ITEM.match(l)], items,
                                [place[1:] for place in extra if place[0] is None] + self.hash_places(kept))

    def new_header(self, path):
        """The places of the length and the checksum of a volume that states another size, and gets them anew"""
        base = self.by_path[path]['base'] if path in self.other_size else None
        if base is None:
            return []
        checksum = self.field_place(path, 'Volume header checksum')
        return [(base + VOLUME_LENGTH[0], base + sum(VOLUME_LENGTH)), checksum[1:]]

    def unexplained(self):
        """What the replaced items and their effects have that the two images don't explain"""
        found, places = self.build_lines()
        return (found + self.changed_bytes(places) + self.hash_effects() + self.other_effects()
                + self.checksum_effects() + self.other_result())

    def own_bytes(self):
        """Each item stands in front of what differs with its own bytes in its place"""
        ranges, item = collections.defaultdict(list), None
        for line in filter(None, self.parts['own']):
            m = ITEM.match(line)
            if m:
                item = m.group(1)
            else:
                ranges[item].append(line)
        return [line for path, lines in ranges.items()
                for line in self.differences('own bytes', lines, [path] if path else [], self.new_header(path))]


def too_large(log):
    """The lines about packed data that has no room for the change"""
    return list(filter(TOO_LARGE.match, snapread.sections(log).get(PACKED + 'too large', [])))


def unexplained_in_packed(snapshot, parts):
    """The same for the build with changes in packed data, which is missing when no change fits or there is none"""
    parts = {name[len(PACKED):]: part for name, part in parts.items() if name.startswith(PACKED)}
    found = [line for line in filter(None, parts.get('too large', ())) if not TOO_LARGE.match(line)]
    if 'replaced' not in parts:
        return found
    missing = [p for p in PACKED_SECTIONS if p not in parts]
    if missing:
        return found + ['the log has no section ' + ', '.join(PACKED + p for p in missing)]
    return found + Comparison(snapshot, parts).unexplained()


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
    return (errors + comparison.unexplained() + comparison.kinds_left_out() + comparison.put_back()
            + comparison.own_bytes() + unexplained_in_packed(snapshot, parts))
