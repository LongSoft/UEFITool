"""The file systems of coreboot in the bytes of an image, read as coreboot goes through them, without the parser or
a snapshot. tasks-check compares those of an image with those of the one the builder saved: which files are there,
what their packed data unpacks to, the hashes in them, and the signatures of verified boot over them.
"""
import collections
import hashlib
import lzma
import re
import struct

import vendorhashes

try:
    from compression import zstd
except ImportError:  # Before Python 3.14
    zstd = None

# data is where the data begins, end where it ends. The attributes are {tag: bytes}
File = collections.namedtuple('File', 'start name type data end attributes')
System = collections.namedtuple('System', 'start files end')

MAGIC, HEADER, ALIGNMENT = b'LARCHIVE', '>IIII', 64
FIXED_SIZE = len(MAGIC) + struct.calcsize(HEADER)
EMPTY = (0, 0xFFFFFFFF)
OLD_STAGE, PAYLOAD = 0x10, 0x20
COMPRESSION, HASH, STAGE = b'BCZL', b'hsaH', b'StgH'
LZMA, LZ4, ZSTD, SHA256 = 1, 2, 3, 2
STAGE_HEADER, SEGMENT, LAST_SEGMENT = '<IQQII', '>4sIIQII', b'ENTR'
STAGE_ATTRIBUTE = '>QII'
MAX_LC_LP = 3  # What coreboot has room for
LZ4_SIGNATURE, LZ4_HEADER_SIZE = b'\x04\x22\x4d\x18', 7
# The largest size of a block by what follows the signature: the flags for independent blocks, which are the only
# ones that coreboot takes, a code of the size and a checksum of both
LZ4_HEADERS = {b'\x60\x40\x82': 0x10000, b'\x60\x50\xfb': 0x40000, b'\x60\x60\x51': 0x100000,
               b'\x60\x70\x73': 0x400000}
LZ4_STORED = 1 << 31  # In the size of a block
# It copies so many bytes at a time, and relies on so many bytes of text at the end of a block, and on so many
# behind the start of the last match
LZ4_STEP, LZ4_LAST_TEXT, LZ4_LAST_MATCH = 8, 5, 12
HEADERS_HASH = re.compile(re.escape(b'\xadMdtHsh\x15' + struct.pack('>I', SHA256)))
HASH_SIZE = 32
FLASH_MAP, AREA = '<8sBBQI32sH', '<II32sH'
KEY_BLOCK = b'CHROMEOS'
KEY_BLOCK_SIZE, DATA_KEY, BODY_SIGNATURE = 16, 80, 80
# The size of a key and the hash of what it signs, by the number of the algorithm
ALGORITHMS = {number: (size, name) for number, (size, name) in enumerate(
    (size, name) for size in (128, 256, 512, 1024) for name in ('sha1', 'sha256', 'sha512'))}
EXPONENT = 65537
BROKEN_SIGNATURE = re.compile(r'Verified boot signature covers the change at ([0-9A-F]+)h')


def read_file(image, start):
    """The file with its header at a place, None without one"""
    if image[start:start + len(MAGIC)] != MAGIC or start + FIXED_SIZE > len(image):
        return None
    size, kind, first, offset = struct.unpack_from(HEADER, image, start + len(MAGIC))
    if offset < FIXED_SIZE or start + offset + size > len(image):
        return None
    name = image[start + FIXED_SIZE:start + (first or offset)].split(b'\0')[0].decode('latin-1')
    attributes = {}
    while first and first + 8 <= offset:
        tag, length = struct.unpack_from('>4sI', image, start + first)
        if length < 8 or first + length > offset:
            break
        attributes[tag] = image[start + first + 8:start + first + length]
        first += length
    return File(start, name, kind, start + offset, start + offset + size, attributes)


def file_systems(image):
    """Each goes on from its first file for as long as there is another one at the next boundary, up to the end of
    the innermost area of a flash map that it begins in"""
    out = []
    areas = [place for areas in areas_of(image) for place in areas.values()]
    for start in vendorhashes.offsets(image, MAGIC):
        if out and start < out[-1].end:
            continue
        around = [(end - first, end) for first, end in areas if first <= start < end]
        last = min(around)[1] if around else len(image)
        files, place = [], start
        file = read_file(image, place)
        while file and place < last:
            files.append(file)
            place = start + -(-(file.end - start) // ALIGNMENT) * ALIGNMENT
            file = read_file(image, place)
        if files:
            out.append(System(start, files, place))
    return out


def streams_of(image, file):
    """[(whether it is packed, where it begins, where it ends, the size it states, whether it is exactly that)]"""
    method, size = struct.unpack('>II', file.attributes.get(COMPRESSION, bytes(8))[:8])
    if method:
        return [(method, file.data, file.end, size, True)]
    if file.type == OLD_STAGE:
        method, _, _, length, size = struct.unpack_from(STAGE_HEADER, image, file.data)
        start = file.data + struct.calcsize(STAGE_HEADER)
        return [(method, start, start + length, size, False)]
    out, entry = [], file.data
    while file.type == PAYLOAD and entry + struct.calcsize(SEGMENT) <= file.end:
        kind, method, offset, _, length, size = struct.unpack_from(SEGMENT, image, entry)
        if kind == LAST_SEGMENT:
            break
        if length:
            out.append((method, file.data + offset, file.data + offset + length, size, False))
        entry += struct.calcsize(SEGMENT)
    return out


def lz4_length(block, at, length):
    """A length that goes on in the bytes at a place if it is 15, and the place behind them"""
    more = 255 if length == 15 else 0
    while more == 255:
        more = block[at]
        at += 1
        length += more
    return length, at


def unlz4_block(block, out):
    """Appends the data of a block"""
    start, at, last_match = len(out), 0, None
    while True:
        token = block[at]
        text, at = lz4_length(block, at + 1, token >> 4)
        if at + text > len(block):
            raise IndexError
        out += block[at:at + text]
        at += text
        if at == len(block):
            break
        last_match = len(out)
        distance = block[at] | block[at + 1] << 8
        length, at = lz4_length(block, at + 2, token & 15)
        length += 4
        if not 0 < distance <= len(out) - start:
            raise ValueError('refers to bytes in front of its block')
        repeated = out[-distance:]
        out += (repeated * (length // distance + 1))[:length]
    if last_match is not None and (text < LZ4_LAST_TEXT or len(out) - last_match < LZ4_LAST_MATCH):
        raise ValueError('has a match too near to the end of a block')


def copy_block(ram, at, end, to):
    """Unpacks the block between two places of the memory to another place in it, as coreboot copies it. Returns
    the end of the data, None if coreboot gives up"""
    while at < end and to + LZ4_STEP <= at:
        token = ram[at]
        text, at = lz4_length(ram, at + 1, token >> 4)
        if at + text > end:
            return None
        if at + text == end:
            ram[to:to + text] = ram[at:end]
            return to + text
        copied = max(-(-text // LZ4_STEP), 1) * LZ4_STEP
        ram[to:to + copied] = ram[at:at + copied]
        at, to = at + text, to + text
        distance = ram[at] | ram[at + 1] << 8
        match, at = lz4_length(ram, at + 2, token & 15)
        match += 4
        # One step before the loop, and at least one in it
        copied = max(-(-match // LZ4_STEP), 2) * LZ4_STEP
        if not 0 < distance <= to or to + copied > len(ram):
            return None
        ram[to:to + copied] = (ram[to - distance:to] * (copied // distance + 1))[:copied]
        to += match
    return None


def unpacks_over_itself(frame, data, memory):
    """Whether the data come out right when the frame lies at the end of the memory and is unpacked to its start"""
    spare = 2 * LZ4_STEP  # For the steps at the end, which coreboot makes smaller
    if memory >= len(data) + len(frame) + spare:
        return True  # They don't meet
    at, to = memory - len(frame) + LZ4_HEADER_SIZE, 0
    ram = bytearray(at - LZ4_HEADER_SIZE) + frame + bytes(spare)
    try:
        while to <= at:
            field, = struct.unpack_from('<I', ram, at)
            at, end = at + 4, at + 4 + field % LZ4_STORED
            if field == 0:
                return ram[:to] == data
            if end > memory:
                return False
            if field >= LZ4_STORED:
                ram[to:to + end - at] = ram[at:end]
                to += end - at
            else:
                to = copy_block(ram, at, end, to)
                if to is None:
                    return False
            at = end
    except (IndexError, struct.error):  # Lengths that were overwritten lead out of the memory
        pass
    return False


def unlz4(frame, memory=None):
    """The data of an LZ4 frame, by the rules that coreboot's unpacker has. With a size of memory, the frame lies
    at the end of it and is unpacked to its start. Raises a ValueError that says what is wrong"""
    if memory is not None and len(frame) > memory:
        raise ValueError('is larger than its memory')
    if frame[:len(LZ4_SIGNATURE)] != LZ4_SIGNATURE:
        raise ValueError('has no signature of LZ4')
    largest = LZ4_HEADERS.get(frame[len(LZ4_SIGNATURE):LZ4_HEADER_SIZE])
    if largest is None:
        raise ValueError('has a wrong header')
    out, at = bytearray(), LZ4_HEADER_SIZE
    try:
        while True:
            field, = struct.unpack_from('<I', frame, at)
            at += 4
            if field == 0:
                break
            size, before = field % LZ4_STORED, len(out)
            if at + size > len(frame):
                raise IndexError
            if field >= LZ4_STORED:
                out += frame[at:at + size]
            else:
                unlz4_block(frame[at:at + size], out)
            if len(out) - before > largest:
                raise ValueError('has a block that is larger than its header says')
            at += size
    except (IndexError, struct.error):
        raise ValueError('ends in the middle') from None
    if at != len(frame):
        raise ValueError('has %d bytes behind its end' % (len(frame) - at))
    if memory is not None and not unpacks_over_itself(frame, out, memory):
        raise ValueError('overwrites itself in %Xh bytes of memory' % memory)
    return bytes(out)


def unlzma(stream):
    """The data of an LZMA stream that coreboot can unpack. Raises a ValueError that says what is wrong"""
    if stream[0] % 9 + stream[0] // 9 % 5 > MAX_LC_LP:
        raise ValueError("has a stream that coreboot doesn't unpack")
    unpacker = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE)
    try:
        data = unpacker.decompress(stream)
    except lzma.LZMAError:
        data = None
    if data is None or not unpacker.eof and len(data) != int.from_bytes(stream[5:13], 'little'):
        raise ValueError("can't be unpacked")
    return data


def unzstd(stream):
    """The data of a Zstandard stream. Raises a ValueError that says what is wrong"""
    if zstd is None:
        raise ValueError("can't be checked before Python 3.14")
    try:
        return zstd.decompress(stream)
    except zstd.ZstdError:
        raise ValueError("can't be unpacked") from None


UNPACKERS = {LZMA: unlzma, LZ4: unlz4, ZSTD: unzstd}


def stage_memory(file, size):
    """How much memory a stage has, None for other files. That of an old one is the size beside its stream"""
    if file.type == OLD_STAGE:
        return size
    attribute = file.attributes.get(STAGE, b'')
    if len(attribute) < struct.calcsize(STAGE_ATTRIBUTE):
        return None
    return struct.unpack_from(STAGE_ATTRIBUTE, attribute)[2]


def unpacked(image, file):
    """(the unpacked data of each packed stream in a file, what is wrong about the file)"""
    out, wrong = [], []
    stored = file.attributes.get(HASH)
    if stored and stored[:4] == struct.pack('>I', SHA256):
        if stored[4:4 + HASH_SIZE] != hashlib.sha256(image[file.data:file.end]).digest():
            wrong.append('%s has a wrong hash' % file.name)
    last = file.data
    for method, start, end, size, is_exact in streams_of(image, file):
        if start < last or end > file.end:
            wrong.append('%s has data outside of it' % file.name)
            continue
        last = end
        if method not in UNPACKERS:
            continue
        # Only LZ4 is unpacked over itself
        memory = [stage_memory(file, size)] if method == LZ4 else []
        try:
            data = UNPACKERS[method](image[start:end], *memory)
        except ValueError as fault:
            wrong.append('%s %s' % (file.name, fault))
            continue
        if len(data) > size or is_exact and len(data) != size:
            wrong.append('%s unpacks to %Xh bytes, not %Xh' % (file.name, len(data), size))
        out.append(data)
    return out, wrong


def right_headers_hashes(image, systems):
    """The places of the hashes over the headers of all files in one of the file systems"""
    right = {hashlib.sha256(b''.join(image[f.start:f.data] for f in system.files if f.type not in EMPTY)).digest()
             for system in systems}
    return [m.end() for m in HEADERS_HASH.finditer(image) if image[m.end():m.end() + HASH_SIZE] in right]


def areas_of(image):
    """{name: (start, end)} of each flash map, with the places in the image"""
    for start in vendorhashes.offsets(image, b'__FMAP__'):
        if start + struct.calcsize(FLASH_MAP) > len(image):
            continue
        _, major, _, _, size, _, count = struct.unpack_from(FLASH_MAP, image, start)
        entries = start + struct.calcsize(FLASH_MAP)
        if major != 1 or size > len(image) or entries + count * struct.calcsize(AREA) > len(image):
            continue
        areas = {}
        for n in range(count):
            offset, length, name, _ = struct.unpack_from(AREA, image, entries + n * struct.calcsize(AREA))
            areas[name.split(b'\0')[0].decode('latin-1')] = offset, offset + length
        # The flash can lie behind something else in the image
        base = start - areas.get('FMAP', (start, ))[0]
        yield {name: (base + a, base + b) for name, (a, b) in areas.items()}


def signed_places(image):
    """The (start, end) of the files under each right signature of verified boot, by the key beside it"""
    out = []
    for areas in areas_of(image):
        for slot in 'AB':
            block, files = areas.get('VBLOCK_' + slot), areas.get('FW_MAIN_' + slot)
            if not block or not files or image[block[0]:block[0] + len(KEY_BLOCK)] != KEY_BLOCK:
                continue
            key = block[0] + DATA_KEY
            offset, _, algorithm, _ = struct.unpack_from('<QQQQ', image, key)
            size, name = ALGORITHMS.get(algorithm, (0, None))
            modulus = int.from_bytes(image[key + offset + 8:key + offset + 8 + size], 'little')
            field = block[0] + struct.unpack_from('<Q', image, block[0] + KEY_BLOCK_SIZE)[0] + BODY_SIGNATURE
            if not modulus or field + 24 > len(image):
                continue
            offset, length, signed = struct.unpack_from('<QQQ', image, field)
            signature = int.from_bytes(image[field + offset:field + offset + length], 'big')
            digest = hashlib.new(name, image[files[0]:files[0] + signed]).digest()
            if length == size and pow(signature, EXPONENT, modulus).to_bytes(size, 'big').endswith(digest):
                out.append((files[0], files[0] + signed))
    return sorted(set(out))


def without_hashes(image, start, end):
    """The bytes from start to end without the values of the hashes over headers in them"""
    first, *others = HEADERS_HASH.split(image[start:end])
    return b''.join([first] + [part[HASH_SIZE:] for part in others])


def wrong_after(old, new, changed):
    """What is wrong about an image after a change in the packed data of the file at a place"""
    before, after = file_systems(old), file_systems(new)
    if [(s.start, s.end) for s in before] != [(s.start, s.end) for s in after]:
        return ['the file systems have other places']
    out = []
    for system, now in zip(before, after):
        for file in system.files:
            size = file.end - file.start
            if file.type in EMPTY:
                continue
            if file.start != changed:
                if without_hashes(old, file.start, file.end) != without_hashes(new, file.start, file.start + size):
                    out.append("%s isn't as it was" % file.name)
                continue
            found = [f for f in now.files if (f.name, f.type) == (file.name, file.type)]
            count = len([f for f in system.files if (f.name, f.type) == (file.name, file.type)])
            if len(found) != count:
                out.append('%s is there %d times' % (file.name, len(found)))
            elif count == 1:
                out += wrong_file(old, file, new, found[0])
        out += ['the empty file at %Xh holds data' % f.start for f in now.files
                if f.type in EMPTY and new[f.data:f.end].strip(b'\xff')]
    right = right_headers_hashes(new, after)
    return out + ['the hash over the headers is wrong now' for place in right_headers_hashes(old, before)
                  if place not in right]


def wrong_signatures(old, new, text):
    """What is wrong about the signatures of verified boot after a change, for which the builder printed a text.
    Its questions name the first changed byte under each signature"""
    asked = [int(place, 16) for place in BROKEN_SIGNATURE.findall(text)]
    right = signed_places(new)
    return ['the signature over %Xh to %Xh is wrong now, and nothing asked about it' % (start, end)
            for start, end in signed_places(old)
            if (start, end) not in right and not any(start <= place < end for place in asked)]


def wrong_file(old, file, new, now):
    """What is wrong about the changed file"""
    (data, faults), (data_now, faults_now) = unpacked(old, file), unpacked(new, now)
    out = [fault for fault in faults_now if fault not in faults]
    if not out and list(map(len, data)) != list(map(len, data_now)):
        out.append('%s unpacks to other sizes' % file.name)
    if data == data_now:
        out.append("%s hasn't changed" % file.name)
    return out
