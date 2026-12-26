"""Reads the signed ELF files of Qualcomm boards from an image's bytes alone, for tests of the parser. It is
written from the pages of the formats and shares no code with the parser, so what both get wrong is wrong in the
pages.

A file counts if one of its segments has the hashes of the others, or if it lies right in front of one that does.
differences() compares the files, segments, hashes, signers and results with those in a snapshot.
"""
import collections
import hashlib
import re
import struct
import subprocess

import elfsigned
import hashread
import snapread

MAGIC = re.compile(rb'\x7fELF[\x01\x02]\x01')
IS_64 = 2  # In the byte behind the signature
KIND_SHIFT, KIND_MASK, HASHES = 24, 7, 2
MAX_SEGMENTS, MAX_COVERED = 128, 4  # More segments than that, or more data in them than so many files, are none
NAMED_SEGMENTS = 4                  # A joined item names up to so many
SIZES = {32: 'sha256', 48: 'sha384'}
# The words of the header with the sizes of a signature and its certificates
OLD, NEW = {'qualcomm': (2, 3), 'vendor': (7, 9)}, {'qualcomm': (6, 7), 'vendor': (8, 9)}
SIGNERS = {3: {'vendor': (7, 9)}, 5: OLD, 6: OLD, 7: NEW, 8: {'qualcomm': (6, 7), 'vendor': (10, 11)}}
HEADERS = {3: 10, 5: 10, 6: 12, 7: 10, 8: 14}  # Words
TABLE_SIZE = 5
OWNERS = ('qualcomm', 'vendor')
SECONDS = 600
HASH_RECORD, WORDS = 'qualcomm-segment-hash', {True: 'valid', False: 'invalid'}

Segment = collections.namedtuple('Segment', 'number kind offset size address')
Group = collections.namedtuple('Group', 'offset size numbers is_hashes')
# results is {number of the segment: whether its hash is right}, places has the (start, end) of these hashes in
# the image, and signers is {who: (name, whether the signature is right, and the certificates)}
Hashes = collections.namedtuple('Hashes', 'version software algorithm results places signers')

# The lines about one image, and how much of each kind it has
Result = collections.namedtuple('Result', 'path findings counts')


class File:
    def __init__(self, place, headers_size, segments):
        self.place, self.headers_size, self.segments = place, headers_size, segments
        self.end = place + max([headers_size] + [s.offset + s.size for s in segments if s.size])

    def is_headers(self, segment):
        return segment.offset == 0 and segment.size == self.headers_size

    def groups(self):
        """The segments with data as items: those that share bytes are one"""
        found = []
        with_data = [s for s in self.segments if s.size and not self.is_headers(s)]
        for s in sorted(with_data, key=lambda s: s.offset):
            if found and s.offset < found[-1].offset + found[-1].size:
                last = found.pop()
                end = max(last.offset + last.size, s.offset + s.size)
                numbers = tuple(sorted((*last.numbers, s.number)))
                found.append(Group(last.offset, end - last.offset, numbers, False))
            else:
                found.append(Group(s.offset, s.size, (s.number,), s.kind == HASHES))
        return found

    def hashes(self, image):
        """What the segment with the hashes says, or None if it has no table that fits"""
        own = next((g for g in self.groups() if g.is_hashes), None)
        if own is None:
            return None
        return read_hashes(own, image, self)


def read(image, place):
    """The ELF file at a place, or None"""
    is_64 = image[place + 4:place + 5] == bytes([IS_64])
    form, entry = ('<16x2HI3QI6H', '<2I6Q') if is_64 else ('<16x2H5I6H', '<8I')
    if place + struct.calcsize(form) > len(image):
        return None
    fields = struct.unpack_from(form, image, place)
    table, header_size, entry_size, count = fields[4], fields[7], fields[8], fields[9]
    size = struct.calcsize(entry)
    end = place + table + count * size
    if entry_size != size or header_size != struct.calcsize(form):
        return None
    if not 0 < count <= MAX_SEGMENTS or end > len(image):
        return None
    segments = []
    for number in range(count):
        words = struct.unpack_from(entry, image, place + table + number * size)
        # Offset, physical address, size in the file and flags
        offset, address, length, flags = (words[i] for i in ((2, 4, 5, 1) if is_64 else (1, 3, 4, 6)))
        segments.append(Segment(number, flags >> KIND_SHIFT & KIND_MASK, offset, length, address))
    return File(place, table + count * size, segments)


def is_whole(file, image):
    """Whether the file is all there, and none of its segments starts in its headers"""
    data = sum(s.size for s in file.segments)
    return (file.end <= len(image) and data <= MAX_COVERED * (file.end - file.place)
            and all(s.offset >= file.headers_size or file.is_headers(s) for s in file.segments if s.size))


def files(image):
    """The files that count, in their order. One whose start is a leftover in another one, and whose own end lies
    behind that segment, is none"""
    found = {}
    for match in MAGIC.finditer(image):
        file = read(image, match.start())
        if file and is_whole(file, image):
            found[file.place] = file
    marked = {place for place, file in found.items() if any(s.kind == HASHES and s.size for s in file.segments)}
    chosen = [f for place, f in sorted(found.items()) if place in marked or f.end in marked]
    whole, around = [], []
    for file in chosen:
        if not any(start <= file.place < end < file.end for start, end in around):
            whole.append(file)
            around += [(file.place + g.offset, file.place + g.offset + g.size) for g in file.groups()]
    return whole


def cut(data, sizes):
    """The parts of these sizes, one behind the other, or None if they don't fit"""
    parts, at = [], 0
    for size in sizes:
        parts.append(data[at:at + size])
        at += size
    return parts if at <= len(data) else None


def read_hashes(own, image, file):
    data = image[file.place + own.offset:file.place + own.offset + own.size]
    version = struct.unpack_from('<2I', data)[1] if len(data) >= 8 else None
    count = HEADERS.get(version)
    if count is None or len(data) < 4 * count:
        return None
    words = list(struct.unpack_from('<%dI' % count, data))
    signers = dict(SIGNERS[version])
    if version == 5 and not words[2]:
        del signers['qualcomm']  # What looks like the size of its certificates can be an address
    metadata = words[2:5] if version > 6 else [0, *words[10:12]] if version == 6 else [0, 0, 0]
    pairs = [words[i] for who in OWNERS for i in signers.get(who, ())]
    if version == 8:
        pairs[2:2] = words[8:10]
    parts = cut(data[4 * count:], metadata + [words[TABLE_SIZE]] + pairs)
    size, rest = divmod(words[TABLE_SIZE], len(file.segments))
    if parts is None or rest or size not in SIZES:
        return None
    table, results, places = parts[3], {}, {}
    first = file.place + own.offset + 4 * count + sum(metadata)
    for s in file.segments:
        if s.size and s.kind != HASHES:
            start = file.place + s.offset
            digest = hashlib.new(SIZES[size], image[start:start + s.size]).digest()
            results[s.number] = digest == table[s.number * size:(s.number + 1) * size]
            places[s.number] = (first + s.number * size, first + (s.number + 1) * size)
    signed = dict(zip([who for who in OWNERS if who in signers], zip(parts[4::2], parts[5::2])))
    if version == 8:
        signed['vendor'] = (parts[8], parts[9])
    found, signer = {}, None
    for who, (signature, chain) in signed.items():
        chain = elfsigned.certificates(chain)
        signer = chain[0] if chain else signer
        if any(signature) and chain:
            text = signed_text(words, parts[:3], table, version, who)
            is_right = elfsigned.is_signed(chain[0], signature, text)
            found[who] = (chain[0].name, is_right, elfsigned.is_chained(chain))
    if version >= 6:
        own = parts[0] if version > 6 else parts[2] or parts[1]
        software = struct.unpack_from('<3I', own)[2] if len(own) >= 12 else None
    else:
        software = signer.ids[0] & 0xFFFFFFFF if signer and signer.ids else None
    return Hashes(version, software, SIZES[size], results, places, found)


def signed_text(words, metadata, table, version, who):
    """What one of the two signs: everything up to the table, as if the other one had not signed. The vendor signs
    version 5 as it is"""
    other, words, metadata = OWNERS[1 - OWNERS.index(who)], list(words), list(metadata)
    if version != 5 or who == 'qualcomm':
        for i in SIGNERS[version].get(other, ()):
            words[i] = 0
        metadata[1 + OWNERS.index(other)] = bytes(len(metadata[1 + OWNERS.index(other)]))
    return struct.pack('<%dI' % len(words), *words) + b''.join(metadata) + table


def name_of(numbers):
    """The name of the item for these segments"""
    if len(numbers) == 1:
        return 'Segment %d' % numbers
    shown, more = numbers, ''
    if len(numbers) > NAMED_SEGMENTS:
        shown, more = numbers[:NAMED_SEGMENTS - 1], '%d more' % (len(numbers) - NAMED_SEGMENTS + 1)
    texts = [str(n) for n in shown] + ([more] if more else [])
    return 'Segments %s and %s' % (', '.join(texts[:-1]), texts[-1])


def field(item, name):
    return next((line[len(name) + 2:] for line in item['info'] if line.startswith(name + ': ')), None)


def parsers_results(item):
    """{(start, size): results} of the hashes the parser recorded at an item. Segments can share their bytes"""
    found = collections.defaultdict(list)
    for m in filter(None, map(hashread.INTEGRITY.match, item['records'])):
        if m.group(1) == HASH_RECORD and m.group(4):
            found[int(m.group(4), 16), int(m.group(5), 16)].append(m.group(2))
    return found


def hash_differences(file, hashes, item):
    """A line for each thing about the hashes and signatures that the two see in another way"""
    if hashes is None:
        return [] if field(item, 'Hashes') else ['the table of hashes: none, but the parser read one']
    lines, theirs = [], parsers_results(item)
    software = (field(item, 'Software ID') or '').split(' ')[0]
    own = '' if hashes.software is None else '%Xh' % hashes.software
    for what, mine, parsers in (('version', str(hashes.version), field(item, 'Version')),
                                ('software ID', own, software)):
        if mine != parsers:
            lines.append('%s: %s, but the parser says %s' % (what, mine or 'none', parsers or 'none'))
    for number, is_right in hashes.results.items():
        segment = file.segments[number]
        place = (file.place + segment.offset, segment.size)
        result = theirs[place].pop(0) if theirs[place] else 'nothing'
        if result != WORDS[is_right]:
            lines.append('hash of segment %d: %s, but the parser says %s' % (number, WORDS[is_right], result))
    lines += ['a hash over %Xh+%Xh that is none' % place for place, left in theirs.items() if left]
    for who in OWNERS:
        name, is_right, is_chained = hashes.signers.get(who, (None, None, None))
        label = who.capitalize() + "'s "
        for what, mine in (('signer', name or None), ('signature', WORDS.get(is_right)),
                           ('certificates', WORDS.get(is_chained))):
            parsers = field(item, label + what)
            if mine != (None if parsers == 'none' else parsers):
                lines.append('%s%s: %s, but the parser says %s' % (label, what, mine, parsers))
    return lines


def file_differences(file, image, items, item):
    lines = []
    if snapread.size(item) != file.end - file.place:
        lines.append('its size is %Xh, but the parser says %Xh' % (file.end - file.place, snapread.size(item)))
    depth = item['depth'] + 1
    below = [i for i in snapread.subtree(items, item) if i['depth'] == depth and 'segment' in i['type']]
    theirs = {(i['offset'], snapread.size(i), i['name'], i['type'] == 'Hash segment') for i in below}
    mine = {(g.offset, g.size, name_of(g.numbers), g.is_hashes) for g in file.groups()}
    lines += ['%s at %Xh+%Xh is not in the tree' % (name, *place) for *place, name, _ in sorted(mine - theirs)]
    lines += ['%s at %Xh+%Xh is not in the file' % (name, *place) for *place, name, _ in sorted(theirs - mine)]
    table = next((i for i in below if i['type'] == 'Hash segment'), None)
    if table and any(g.is_hashes for g in file.groups()):
        lines += hash_differences(file, file.hashes(image), table)
    return lines


def differences(image, items):
    """A line for each difference between the files in the bytes and those in a snapshot of the image. The ones in
    packed data have no place there"""
    theirs = {i['base']: i for i in items if i['type'] == 'Qualcomm image' and i['base'] is not None}
    lines = []
    for file in files(image):
        item = theirs.pop(file.place, None)
        found = file_differences(file, image, items, item) if item else ['the parser has no item for it']
        lines += ['ELF file at %Xh: %s' % (file.place, line) for line in found]
    return lines + ['ELF file at %Xh: only the parser has it' % place for place in sorted(theirs)]


def count(image, found):
    """How many files, tables, hashes and signers these files have"""
    counts = collections.Counter(files=len(found))
    for hashes in filter(None, (file.hashes(image) for file in found)):
        counts['tables'] += 1
        for is_right in hashes.results.values():
            counts['%s hashes' % ('right' if is_right else 'wrong')] += 1
        for _, is_right, is_chained in hashes.signers.values():
            counts['%s signatures' % ('right' if is_right and is_chained else 'wrong')] += 1
    return counts


def check(job):
    """The Result for (command of the snapshot tool, image). One without the start of an ELF file isn't parsed"""
    command, path = job
    with open(path, 'rb') as f:
        image = f.read()
    found = files(image)
    if not found and not MAGIC.search(image):
        return Result(path, [], collections.Counter())
    done = subprocess.run([*command, path], capture_output=True, text=True, errors='replace', timeout=SECONDS)
    if done.returncode:
        return Result(path, ['the parser ended with %d' % done.returncode], count(image, found))
    return Result(path, differences(image, snapread.parse(done.stdout)), count(image, found))
