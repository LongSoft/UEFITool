"""Makes the hash files that vendors put into their firmware, for boottest.py: over a range of an image, as a
vendor's build tool makes them when all else is done. They follow the documents of the formats."""
import collections
import hashlib
import struct
import uuid

import bootcode

AMI_FILE = uuid.UUID('CBC91F44-A4BC-4A5B-8696-703451D0B053')
PHOENIX_FILE = uuid.UUID('389CC6F2-1EA8-467B-AB8A-78E769AE2A15')
LENOVO_FILE = uuid.UUID('F57757FC-2603-404F-AAE2-34C6232388E8')
VOLUME_GUID = uuid.UUID('8C8CE578-8A3D-4F1C-9935-896185C32DD3')  # Of a volume with files of version 2
VOLUME_HEADER_SIZE, BLOCK_SIZE = 0x48, 0x1000
VOLUME_LENGTH, VOLUME_HEADER_LENGTH, VOLUME_SUM, VOLUME_BLOCKS = 0x20, 0x30, 0x32, 0x38
VOLUME_ATTRIBUTES = 0x4FEFF
FILE_ALIGNMENT = 8
RAW_DATA = 28  # Where the data of a raw section begin in a file with nothing else
DELL_HASHES = ('sha1', 'sha256', 'sha384', 'sha512')
DELL_SIGNATURE = b'__MHTS__'
PHOENIX_SIGNATURE = b'$HASHTBL'
INSYDE_SIGNATURE, INSYDE_HEADER_SIZE, INSYDE_ENTRY_SIZE = b'HFDM', 28, 84
INSYDE_CHECKSUM, INSYDE_HASH = 19, 52
INSYDE_MODIFIABLE = 1
NAME_SECTION = 0x15

# A hash in a file or an image: whose it is by the name of the parser's record, where it lies, and its size
Hash = collections.namedtuple('Hash', 'mechanism offset size')
HashFile = collections.namedtuple('HashFile', 'content hashes')


def with_bytes(image, offset, content):
    return image[:offset] + content + image[offset + len(content):]


def volume_with(files, size):
    """A volume with these files and free space behind them"""
    head = bytearray(bytes(16) + VOLUME_GUID.bytes_le + struct.pack(
        '<Q4sI3HBB4I', size, b'_FVH', VOLUME_ATTRIBUTES, VOLUME_HEADER_SIZE, 0, 0, 0, 2,
        size // BLOCK_SIZE, BLOCK_SIZE, 0, 0))
    struct.pack_into('<H', head, VOLUME_SUM, -sum(struct.unpack('<36H', head)) & 0xffff)
    content = bytes(head)
    for file in files:
        content += b'\xff' * (-len(content) % FILE_ALIGNMENT) + file
    if len(content) > size:
        raise ValueError('the files need %Xh bytes, and the volume has %Xh' % (len(content), size))
    return content + b'\xff' * (size - len(content))


def with_gap(image, start, gap):
    """An image whose volume at this place is so much smaller, with blank bytes behind it"""
    size, = struct.unpack_from('<Q', image, start + VOLUME_LENGTH)
    header_size, = struct.unpack_from('<H', image, start + VOLUME_HEADER_LENGTH)
    block, = struct.unpack_from('<I', image, start + VOLUME_BLOCKS + 4)
    end = start + size - gap
    if image[end:end + gap].strip(b'\xff'):
        raise ValueError('the last %Xh bytes of the volume at %Xh are not free' % (gap, start))
    head = bytearray(image[start:start + header_size])
    struct.pack_into('<Q', head, VOLUME_LENGTH, size - gap)
    struct.pack_into('<I', head, VOLUME_BLOCKS, (size - gap) // block)
    struct.pack_into('<H', head, VOLUME_SUM, 0)
    struct.pack_into('<H', head, VOLUME_SUM, -sum(struct.unpack('<%dH' % (header_size // 2), head)) & 0xffff)
    return with_bytes(image, start, bytes(head))


def named(guid, file):
    return bootcode.finished(guid.bytes_le + file[16:])


def ami_file(data):
    section = bootcode.section(bootcode.RAW_SECTION, data)
    return named(AMI_FILE, bootcode.ffs_file(0, bootcode.FREEFORM_TYPE, section))


def ami_v2(image, covered, address):
    """A hash for each of two parts of the range. They have other sizes, as the lower one of two equal ranges is a
    backup, and a wrong hash of it no error"""
    start, size = covered
    first = size // 4
    data = b''.join(hashlib.sha256(image[place:end]).digest() + struct.pack('<2I', address + place, end - place)
                    for place, end in ((start, start + first), (start + first, start + size)))
    return HashFile(ami_file(data), [Hash('ami-v2', RAW_DATA, 32), Hash('ami-v2', RAW_DATA + 40, 32)])


def ami_v3(image, covered, address):
    """The long form, with one hash over a small segment and a large one"""
    start, size = covered
    first, second = size // 16, size - size // 16
    data = hashlib.sha256(image[start:start + size]).digest()
    data += struct.pack('<8I', address + start, address + start + first, 0, first, second, 0, 0, 0)
    return HashFile(ami_file(data + b'\xff' * 48), [Hash('ami-v3', RAW_DATA, 32)])


def dell_table(image, covered, _):
    """All four hashes of a volume"""
    data = image[covered[0]:sum(covered)]
    entry = b''.join(hashlib.new(name, data).digest() for name in DELL_HASHES)
    file = bootcode.ffs_file(0x30, bootcode.RAW_TYPE, DELL_SIGNATURE + entry + b'\xff' * len(entry))
    return HashFile(file, [Hash('dell-volume-hash', bootcode.HEADER_SIZE + len(DELL_SIGNATURE), len(entry))])


def phoenix_file(image, covered, _):
    """A hash for each half. The offsets count from the first volume, as nothing says how large the flash is"""
    start, size = covered
    half = size // 2
    table = b''.join(hashlib.sha256(image[place:place + half]).digest() + struct.pack('<2I', place, half)
                     for place in (start, start + half))
    data = PHOENIX_SIGNATURE + struct.pack('<I', 2) + table
    first = bootcode.HEADER_SIZE + len(data) - len(table)
    return HashFile(named(PHOENIX_FILE, bootcode.ffs_file(0, bootcode.RAW_TYPE, data)),
                    [Hash('phoenix', first, 32), Hash('phoenix', first + 40, 32)])


def lenovo_file(image, covered, _):
    digest = hashlib.sha256(image[covered[0]:sum(covered)]).digest()
    sections = bootcode.section(bootcode.RAW_SECTION, digest)
    sections += bootcode.section(NAME_SECTION, 'ObbDigest\0'.encode('utf-16-le'))
    return HashFile(named(LENOVO_FILE, bootcode.ffs_file(0, bootcode.FREEFORM_TYPE, sections)),
                    [Hash('lenovo-obb-digest', RAW_DATA, 32)])


def insyde_map(image, covered, address):
    """A map with an area for each half, and one that can change and has a wrong hash. It lies between volumes, not
    in a file"""
    start, size = covered
    half = size // 2
    content, hashes = b'', []
    for place, attributes in ((start, 0), (start + half, 0), (start, INSYDE_MODIFIABLE)):
        digest = bytes(32) if attributes else hashlib.sha256(image[place:place + half]).digest()
        if not attributes:
            hashes.append(Hash('insyde', INSYDE_HEADER_SIZE + len(content) + INSYDE_HASH, 32))
        content += VOLUME_GUID.bytes_le + bytes(16) + struct.pack('<2QI', place, half, attributes) + digest
    sizes = INSYDE_HEADER_SIZE + len(content), INSYDE_HEADER_SIZE, INSYDE_ENTRY_SIZE
    head = bytearray(INSYDE_SIGNATURE + struct.pack('<3I4BQ', *sizes, 0, 1, 0, 0, address))
    head[INSYDE_CHECKSUM] = -sum(head) & 0xff
    return HashFile(bytes(head) + content, hashes)


def hash_files(image, covered, address):
    """The files of all formats for this (offset, size), which is a volume. Without an address of the image only
    those that state none"""
    makers = (dell_table, lenovo_file)
    if address is not None:
        makers = (ami_v2, ami_v3, phoenix_file, dell_table, lenovo_file)
    return [make(image, covered, address) for make in makers]


def places(image, files):
    """Where the hashes of these files lie in an image that holds them, from the first on. A tool that put them in
    can have changed their headers"""
    found = []
    for file in files:
        start = image.index(file.content[bootcode.HEADER_SIZE:]) - bootcode.HEADER_SIZE
        found += [one._replace(offset=start + one.offset) for one in file.hashes]
    return sorted(found, key=lambda place: place.offset)


def with_old_hashes(image, old, files):
    """An image with the hashes that another one has at the same places"""
    for place in places(old, files):
        image = with_bytes(image, place.offset, old[place.offset:place.offset + place.size])
    return image
