"""The vendor hashes that are right in an image, found in its bytes alone, without the parser or a snapshot.
AMI, Dell, Insyde, Lenovo and Phoenix keep hashes of volumes or ranges, Intel one of the flash descriptor, and
Qualcomm those of the segments of ELF files.
tasks-check compares those of an image with those of the one the builder saved.

Only a hash that is right is one: what the bytes around it say it covers has to have it. So nothing here has to
judge whether something is a table of hashes, and data that only looks like one does no harm.
"""
import collections
import hashlib
import re
import struct
import uuid

import elfread

# covers has the (start, end) of the ranges that are hashed one after another
Hash = collections.namedtuple('Hash', 'kind algorithm place covers')

FOUR_GB, BLANK = 0x100000000, 0xFFFFFFFF
FILE_HEADER, SECTION_HEADER, RAW_SECTION = 24, 4, 0x19
VOLUME_SIGNATURE, SMALLEST_VOLUME = 0x28, 0x48
SHA256_SIZE = 32
AMI_FILES = ('CBC91F44-A4BC-4A5B-8696-703451D0B053', '98DB68E0-5AB6-4A48-80C8-EAC6C51180FC',
             'E869E15D-9A95-433E-88AA-ECF0962D21D2')
AMI_V2_RANGE, AMI_V2_SIZE, AMI_V3_SIZES = 40, 80, (80, 112)
LENOVO_FILES = ('F57757FC-2603-404F-AAE2-34C6232388E8', '9073C955-F663-4CFE-9C04-136E0CAF2836')
DELL_HASHES = ('sha1', 'sha256', 'sha384', 'sha512')
# The offset, size and attributes in an entry of Insyde's map, with the hash behind them
INSYDE_HEADER, INSYDE_ENTRY, INSYDE_ENTRY_START, INSYDE_MODIFIABLE = '<4sIIIBBBBQ', '<QQI', 32, 1
MAX_ENTRIES = 256
PAGE, BLOCK = 0x1000, 0x10
DESCRIPTOR_SIGNATURE, DESCRIPTOR_SIGNATURE_START = b'\x5a\xa5\xf0\x0f', 0x10
DESCRIPTOR_HASH = 0x320, 0x340


def offsets(image, wanted):
    return [m.start() for m in re.finditer(re.escape(wanted), image)]


class Reader:
    def __init__(self, image):
        self.image, self.digests, self.found = image, {}, []
        self.volumes = []
        for signature in offsets(image, b'_FVH'):
            start = signature - VOLUME_SIGNATURE
            size = struct.unpack_from('<Q', image, start + 0x20)[0] if start >= 0 else 0
            if SMALLEST_VOLUME <= size <= len(image) - start:
                self.volumes.append((start, start + size))
        # An address counts from the 4 GB border, which is the end of the image or of a volume in it
        self.tops = sorted({len(image)} | {end for _, end in self.volumes})

    def digest(self, algorithm, covers):
        key = algorithm, covers
        if key not in self.digests:
            new = hashlib.new(algorithm)
            for start, end in covers:
                new.update(memoryview(self.image)[start:end])
            self.digests[key] = new.digest()
        return self.digests[key]

    def add(self, kind, algorithm, start, covers):
        """Adds the hash that is stored at a place if it is the one of these ranges. Returns whether it is"""
        end = start + hashlib.new(algorithm).digest_size
        if not covers or any(a < 0 or a >= b or b > len(self.image) for a, b in covers):
            return False
        if self.image[start:end] != self.digest(algorithm, covers):
            return False
        self.found.append(Hash(kind, algorithm, (start, end), covers))
        return True

    def at_addresses(self, kind, start, ranges):
        """Adds a hash of ranges that are given by address and size, with the first border that makes it right. A
        copy of the boot block has its own hashes, so the borders behind the hash come first, the nearest one
        before the others"""
        used = [(address, size) for address, size in ranges if size not in (0, BLANK)]
        for top in sorted(self.tops, key=lambda t: (t <= start, t)):
            covers = tuple((address - FOUR_GB + top, address - FOUR_GB + top + size) for address, size in used)
            if self.add(kind, 'sha256', start, covers):
                return

    def raw_sections(self, guids):
        """(start, end) of the data of the raw section that each file with one of these names begins with"""
        for guid in guids:
            for file in offsets(self.image, uuid.UUID(guid).bytes_le):
                start = file + FILE_HEADER
                header = self.image[start:start + SECTION_HEADER]
                if len(header) == SECTION_HEADER and header[3] == RAW_SECTION:
                    yield start + SECTION_HEADER, start + int.from_bytes(header[:3], 'little')

    def read_ami(self):
        for start, end in self.raw_sections(AMI_FILES):
            if end > len(self.image):
                continue
            if end - start == AMI_V2_SIZE:
                for entry in range(start, end, AMI_V2_RANGE):
                    self.at_addresses('ami', entry, [struct.unpack_from('<II', self.image, entry + SHA256_SIZE)])
            if end - start in AMI_V3_SIZES:
                values = struct.unpack_from('<8I', self.image, start + SHA256_SIZE)
                self.at_addresses('ami', start, [*zip(values[:3], values[3:6]), values[6:]])

    def read_insyde(self):
        for start in offsets(self.image, b'HFDM'):
            if start + struct.calcsize(INSYDE_HEADER) > len(self.image):
                continue
            _, size, first, step, _, _, _, _, base = struct.unpack_from(INSYDE_HEADER, self.image, start)
            fields = INSYDE_ENTRY_START + struct.calcsize(INSYDE_ENTRY)
            if step < fields + SHA256_SIZE or start + size > len(self.image):
                continue
            for entry in range(start + first, start + size - step + 1, step)[:MAX_ENTRIES]:
                values = struct.unpack_from(INSYDE_ENTRY, self.image, entry + INSYDE_ENTRY_START)
                offset, length, attributes = values
                if not attributes & INSYDE_MODIFIABLE:
                    self.at_addresses('insyde', entry + fields, [(base + offset, length)])

    def read_phoenix(self):
        for start in offsets(self.image, b'$HASHTBL'):
            entries = start + 12
            count = int.from_bytes(self.image[start + 8:entries], 'little')
            for algorithm, size in (('sha256', 32), ('sha384', 48)):
                if count <= MAX_ENTRIES and entries + count * (size + 8) <= len(self.image):
                    places = [entries + i * (size + 8) for i in range(count)]
                    self.read_phoenix_entries(algorithm, size, places)

    def read_phoenix_entries(self, algorithm, size, places):
        """The offsets of all entries count from the start of a flash. It is where most hashes are right, as an
        area can be there twice. An image can also hold two equal flashes, and a table is for the one around it.
        A start in front of the image that cuts off some of the ranges is none, if the image has room for all"""
        entries = [(place, *struct.unpack_from('<II', self.image, place + size)) for place in places]
        has_room = all(offset + length <= len(self.image) for _, offset, length in entries)
        first = min((offset for _, offset, _ in entries), default=0) if has_room else len(self.image)
        for wanted in sorted(entries, key=lambda e: e[2]):
            bases = {0} | {start - wanted[1] for start, _ in self.volumes if start - wanted[1] >= -first}
            bases = [b for b in bases
                     if self.has_hash(algorithm, size, wanted, b) and not self.is_blank(b, wanted)]
            if bases:
                break
        else:
            return
        right = {base: [e for e in entries if self.has_hash(algorithm, size, e, base)] for base in bases}
        base = max(bases, key=lambda b: (len(right[b]), b <= places[0], b))
        for place, offset, length in right[base]:
            self.add('phoenix', algorithm, place, ((base + offset, base + offset + length), ))

    def has_hash(self, algorithm, size, entry, base):
        place, start, length = entry[0], base + entry[1], entry[2]
        if start < 0 or length == 0 or start + length > len(self.image):
            return False
        return self.digest(algorithm, ((start, start + length), )) == self.image[place:place + size]

    def is_blank(self, base, entry):
        start = base + entry[1]
        return self.image.count(b'\xff', start, start + entry[2]) == entry[2]

    def read_dell(self):
        sizes = [hashlib.new(name).digest_size for name in DELL_HASHES]
        for table in offsets(self.image, b'__MHTS__'):
            entry = table + 8
            while self.image[entry:entry + sizes[0]].strip(b'\xff') and entry < table + MAX_ENTRIES * sum(sizes):
                self.of_volumes('dell', entry, zip(DELL_HASHES, sizes))
                entry += sum(sizes)

    def read_lenovo(self):
        for start, _ in self.raw_sections(LENOVO_FILES):
            self.of_volumes('lenovo', start, [('sha256', SHA256_SIZE)])

    def of_volumes(self, kind, start, algorithms):
        """Adds hashes that stand one after another, for each volume that has them"""
        for name, size in algorithms:
            for volume in self.volumes:
                self.add(kind, name, start, (volume, ))
            start += size

    def read_descriptors(self):
        """The hash is over the descriptor with blank bytes in the place of the hash, in words of the other byte
        order, and is stored the other way round"""
        first, last = DESCRIPTOR_HASH
        for signature in offsets(self.image, DESCRIPTOR_SIGNATURE):
            start = signature - DESCRIPTOR_SIGNATURE_START
            data = bytearray(self.image[start:start + PAGE]) if start >= 0 else b''
            if start % PAGE or len(data) != PAGE:
                continue
            stored, data[first:last] = bytes(data[first:last]), b'\xff' * (last - first)
            words = struct.unpack('<%dI' % (PAGE // 4), data)
            if hashlib.sha256(struct.pack('>%dI' % len(words), *words)).digest()[::-1] == stored:
                self.found.append(Hash('descriptor', 'sha256', (start + first, start + last),
                                       ((start, start + PAGE), )))

    def read_segments(self):
        for file in elfread.files(self.image):
            hashes = file.hashes(self.image)
            for number, (start, _) in hashes.places.items() if hashes else ():
                segment = file.segments[number]
                place = file.place + segment.offset
                self.add('segment', hashes.algorithm, start, ((place, place + segment.size), ))


def right_hashes(image):
    reader = Reader(image)
    for read in (reader.read_ami, reader.read_insyde, reader.read_phoenix, reader.read_dell, reader.read_lenovo,
                 reader.read_descriptors, reader.read_segments):
        read()
    return list(dict.fromkeys(reader.found))


def changes(old, new):
    """The blocks that differ in two images of the same size, as a list of (start, end)"""
    out = []
    for page in range(0, len(old), PAGE):
        if old[page:page + PAGE] == new[page:page + PAGE]:
            continue
        for start in range(page, min(page + PAGE, len(old)), BLOCK):
            if old[start:start + BLOCK] == new[start:start + BLOCK]:
                continue
            if out and out[-1][1] == start:
                out[-1] = out[-1][0], start + BLOCK
            else:
                out.append((start, start + BLOCK))
    return out


def has_grown(h, new, found):
    """Whether a hash of AMI's covers more of the same volume now, with nothing but blank bytes behind that"""
    if h.kind != 'ami' or len(h.covers) != 1:
        return False
    start, end = h.covers[0]
    around = [volume for volume in Reader(new).volumes if volume[0] <= start and end <= volume[1]]
    if not around:
        return False
    # The outermost one, as a file can have one of its own
    volume_end = max(around, key=lambda volume: volume[1] - volume[0])[1]
    for other in found:
        if (other.kind, other.place, len(other.covers)) != (h.kind, h.place, 1):
            continue
        new_start, new_end = other.covers[0]
        behind = new[new_end:volume_end]
        if new_start == start and new_end > end and behind == b'\xff' * len(behind):
            return True
    return False


def wrong_after(old, new, renewable, is_asked):
    """What is wrong about the hashes that were right in an image, after a change to it. renewable has the places
    of those that could be calculated anew, and is_asked says whether the builder asked about broken hashes"""
    found = right_hashes(new)
    still = {(h.kind, h.algorithm, h.covers) for h in found}
    out = []
    for h in right_hashes(old):
        if (h.kind, h.algorithm, h.covers) in still or has_grown(h, new, found):
            continue
        name = 'the %s hash at %Xh' % (h.kind, h.place[0])
        start, end = h.place
        if h.place in renewable:
            out.append(name + ' could be calculated anew, and is wrong now')
        elif old[start:end] not in new:
            out.append(name + ' was written anew, and is wrong')
        elif not is_asked:
            out.append(name + ' is wrong now, and nothing asked about it')
    return list(dict.fromkeys(out))
