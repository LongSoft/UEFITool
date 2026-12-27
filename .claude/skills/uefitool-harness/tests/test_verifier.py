"""Tests of scripts/verifier.py and the program it builds. Run: python3 tests/test_verifier.py"""
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import unittest.mock
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import bootcode  # noqa: E402
import hashimages  # noqa: E402
import manifests  # noqa: E402
import verifier  # noqa: E402
from verifier import Verdict  # noqa: E402

FOUR_GB = 0x100000000
SIZE = 0x10000
FILES = 0x8000  # Where the tests put the files with hashes
AMI_HASH = FILES + 28  # Behind the headers of the file and its section
DELL_HASH = FILES + 5 + 8
AMI = uuid.UUID('CBC91F44-A4BC-4A5B-8696-703451D0B053')
# Builds that end with an error where the compiler has a warning
WITHOUT_WARNINGS = unittest.mock.patch.object(verifier, 'WARNINGS', (*verifier.WARNINGS, '-Werror'))
ALGORITHMS = {4: 'sha1', 0xB: 'sha256', 0xC: 'sha384', 0xD: 'sha512'}


def sha256(data):
    return hashlib.sha256(data).digest()


def address(offset, size=SIZE):
    return FOUR_GB - size + offset


def ami_file(data):
    file = bootcode.ffs_file(1, bootcode.FREEFORM_TYPE, bootcode.section(bootcode.RAW_SECTION, data))
    return bootcode.finished(AMI.bytes_le + file[16:])


def ami_version_3(digest, ranges, reserved):
    """Three segments and the nested volume, of which the first are used"""
    ranges = list(ranges) + [(0, 0)] * (4 - len(ranges))
    segments, nested = ranges[:3], ranges[3]
    return digest + struct.pack('<8I', *[a for a, _ in segments], *[s for _, s in segments], *nested) + reserved


def volume(size, content):
    """A volume with a header as firmware has it, and one other byte in it"""
    head = bytearray(b'\0' * 16 + b'G' * 16 + struct.pack('<Q4sI3HBB', size, b'_FVH', 0x4FEFF, 0x48, 0, 0, 0, 2)
                     + struct.pack('<4I', size // 0x100, 0x100, 0, 0))
    struct.pack_into('<H', head, 0x32, -sum(struct.unpack('<36H', head)) & 0xffff)
    return bytes(head) + bytes([content]) * (size - len(head))


def dell_entry(data):
    return b''.join(hashlib.new(name, data).digest() for name in ALGORITHMS.values())


def with_bytes(image, offset, data):
    return image[:offset] + data + image[offset + len(data):]


def changed(image, offset):
    return with_bytes(image, offset, bytes([image[offset] ^ 1]))


@unittest.skipUnless(verifier.compiler(), 'no C compiler in the PATH')
class Program(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.mkdtemp()
        cls.addClassCleanup(shutil.rmtree, cls.dir)
        with WITHOUT_WARNINGS:
            cls.program = verifier.program(cls.dir, sanitized=True)

    def verdicts(self, image, top=None, swap=0):
        path = os.path.join(self.dir, 'image.bin')
        with open(path, 'wb') as f:
            f.write(image)
        return verifier.run(self.program, path, len(image) if top is None else top, swap)

    def image(self):
        """Bytes that differ everywhere, so a range at another place has another hash"""
        return b''.join(hashlib.sha512(struct.pack('<I', i)).digest() for i in range(SIZE // 64))


class Digests(Program):
    def digest(self, path, algorithm, ranges):
        numbers = ['%x' % n for pair in ranges for n in pair]
        return subprocess.run([self.program, '--digest', path, '%x' % algorithm, *numbers], check=True,
                              capture_output=True, text=True).stdout.strip()

    def test_digests_of_all_sizes(self):
        image = self.image()
        path = os.path.join(self.dir, 'data.bin')
        with open(path, 'wb') as f:
            f.write(image)
        for algorithm, name in ALGORITHMS.items():
            for size in (0, 1, 55, 56, 63, 64, 65, 111, 112, 127, 128, 1000):
                with self.subTest(name=name, size=size):
                    self.assertEqual(self.digest(path, algorithm, [(5, size)]),
                                     hashlib.new(name, image[5:5 + size]).hexdigest())
                    half = size // 2
                    both = image[5:5 + half] + image[3000:3000 + size - half]
                    self.assertEqual(self.digest(path, algorithm, [(5, half), (3000, size - half)]),
                                     hashlib.new(name, both).hexdigest())


class AmiFile(Program):
    def with_file(self, data):
        return with_bytes(self.image(), FILES, ami_file(data))

    def test_version_2(self):
        image = self.image()
        image = self.with_file(sha256(image[:0x1000]) + struct.pack('<2I', address(0), 0x1000)
                               + sha256(image[0x2000:0x2800]) + struct.pack('<2I', address(0x2000), 0x800))
        first, second = ((0, 0x1000),), ((0x2000, 0x800),)
        right = [Verdict('ami-v2', True, AMI_HASH, first), Verdict('ami-v2', True, AMI_HASH + 40, second)]
        self.assertEqual(self.verdicts(image), right)
        self.assertEqual(self.verdicts(changed(image, 0x2345)),
                         [right[0], right[1]._replace(is_right=False)])

    def test_version_2_with_one_range(self):
        """Its blank entry ends like the short form of version 3"""
        image = self.image()
        image = self.with_file(sha256(image[:0x1000]) + struct.pack('<2I', address(0), 0x1000) + b'\xff' * 40)
        self.assertEqual(self.verdicts(image), [Verdict('ami-v2', True, AMI_HASH, ((0, 0x1000),))])

    def test_version_3(self):
        image = self.image()
        places = [(0x100, 0x20), (0x1000, 0x800), (0x4000, 0x1000)]
        digest = sha256(b''.join(image[o:o + s] for o, s in places))
        ranges = [(address(o), s) for o, s in places]
        for reserved in (b'\xff' * 16, b'\xff' * 48, b'\0' * 48):
            with self.subTest(reserved=len(reserved)):
                signed = self.with_file(ami_version_3(digest, ranges, reserved))
                right = Verdict('ami-v3', True, AMI_HASH, tuple(places))
                self.assertEqual(self.verdicts(signed), [right])
                self.assertEqual(self.verdicts(changed(signed, 0x4fff)), [right._replace(is_right=False)])

    def test_version_3_with_a_nested_volume(self):
        image = self.image()
        data = ami_version_3(sha256(image[:0x20] + image[0x200:0x300]),
                             [(address(0), 0x20), (0, 0), (0, 0), (address(0x200), 0x100)], b'\xff' * 16)
        self.assertEqual(self.verdicts(self.with_file(data)),
                         [Verdict('ami-v3', True, AMI_HASH, ((0, 0x20), (0x200, 0x100)))])

    def test_blank_ranges_are_not_used(self):
        image = self.image()
        blank = (0xFFFFFFFF, 0xFFFFFFFF)
        data = ami_version_3(sha256(image[:0x20]), [(address(0), 0x20), (0, 0), (0, 0), blank], b'\xff' * 16)
        self.assertEqual(self.verdicts(self.with_file(data)), [Verdict('ami-v3', True, AMI_HASH, ((0, 0x20),))])

    def test_backup_of_the_boot_block(self):
        """The firmware only keeps it during an update, so its hash can be wrong as long as that of the boot block,
        which lies above it, is right"""
        image = self.image()
        backup, block, other = (0x1000, 0x800), (0x2000, 0x800), (0x1000, 0x400)
        right = sha256(image[0x2000:0x2800])
        for first, second, verdicts in ((backup, block, [None, True]), (block, backup, [True, None]),
                                        (other, block, [False, True])):
            with self.subTest(first=first, second=second):
                data = b''.join((right if place == block else b'\1' * 32)
                                + struct.pack('<2I', address(place[0]), place[1]) for place in (first, second))
                signed = self.with_file(data)
                self.assertEqual([v.is_right for v in self.verdicts(signed)], verdicts)
                self.assertEqual([v.is_right for v in self.verdicts(changed(signed, 0x2345))], [False, False])

    def test_file_in_an_image_with_bytes_behind_its_top(self):
        image = self.image()
        data = ami_version_3(sha256(image[:0x20]), [(address(0), 0x20)], b'\xff' * 16)
        self.assertEqual(self.verdicts(self.with_file(data) + b'\0' * 0x100, SIZE),
                         [Verdict('ami-v3', True, AMI_HASH, ((0, 0x20),))])

    def test_ranges_of_one_place(self):
        """Digests are remembered, and those of another size are others"""
        image = self.image()
        image = self.with_file(sha256(image[:0x1000]) + struct.pack('<2I', address(0), 0x1000)
                               + sha256(image[:0x800]) + struct.pack('<2I', address(0), 0x800))
        self.assertEqual([v.is_right for v in self.verdicts(image)], [True, True])

    def test_guid_in_other_data(self):
        self.assertEqual(self.verdicts(with_bytes(self.image(), FILES, AMI.bytes_le)), [])

    def test_header_with_a_wrong_checksum(self):
        image = self.with_file(ami_version_3(b'\1' * 32, [(address(0), 0x20)], b'\xff' * 16))
        self.assertEqual(len(self.verdicts(image)), 1)
        self.assertEqual(self.verdicts(changed(image, FILES + bootcode.HEADER_SUM)), [])

    def test_ranges_outside_of_the_image(self):
        digest = b'\1' * 32
        for range_ in ((address(0) - 0x10, 0x20), (address(SIZE - 0x10), 0x20), (0xFFFFFFF0, 0xFFFFFFF0),
                       (0x10, 0x10)):
            with self.subTest(range_=range_):
                self.assertEqual(self.verdicts(self.with_file(ami_version_3(digest, [range_], b'\xff' * 16))), [])
                one = digest + struct.pack('<2I', *range_)
                self.assertEqual(self.verdicts(self.with_file(one + one)), [])

    def test_file_cut_off(self):
        file = ami_file(ami_version_3(b'\1' * 32, [(address(0), 0x20)], b'\xff' * 16))
        for size in range(1, len(file)):
            self.assertEqual(self.verdicts(self.image()[:0x100] + file[:size]), [])


class DellTable(Program):
    SIGNATURE = b'__MHTS__'

    def with_table(self, *entries):
        """Two volumes, and a table with these entries"""
        image = with_bytes(self.image(), 0, volume(0x1000, 1))
        image = with_bytes(image, 0x2000, volume(0x800, 2))
        return with_bytes(image, FILES + 5, self.SIGNATURE + b''.join(entries) + b'\xff' * 0x200)

    def test_hashes_of_one_volume(self):
        image = self.with_table(dell_entry(volume(0x800, 2)))
        self.assertEqual(self.verdicts(image), [Verdict('dell-volume-hash', True, DELL_HASH, ((0x2000, 0x800),))])
        self.assertEqual(self.verdicts(changed(image, 0x27ff)),
                         [Verdict('dell-volume-hash', False, DELL_HASH, ())])

    def test_each_of_the_four_hashes_counts(self):
        entry = dell_entry(volume(0x800, 2))
        for offset in (0, 20, 52, 100, len(entry) - 1):
            with self.subTest(offset=offset):
                self.assertEqual(self.verdicts(self.with_table(changed(entry, offset))),
                                 [Verdict('dell-volume-hash', False, DELL_HASH, ())])

    def test_entry_for_two_volumes(self):
        image = with_bytes(self.with_table(dell_entry(volume(0x800, 2))), 0x3000, volume(0x800, 2))
        self.assertEqual(self.verdicts(image),
                         [Verdict('dell-volume-hash', True, DELL_HASH, ((0x2000, 0x800), (0x3000, 0x800)))])

    def test_several_entries(self):
        entries = [dell_entry(data) for data in (volume(0x1000, 1), b'another', volume(0x800, 2))]
        self.assertEqual([(v.is_right, v.place) for v in self.verdicts(self.with_table(*entries))],
                         [(True, DELL_HASH), (False, DELL_HASH + 164), (True, DELL_HASH + 2 * 164)])

    def test_signature_without_hashes(self):
        for entry in (b'\xff' * 164, b'\0' * 164, dell_entry(b'x')[:100] + b'\x11' * 8 + dell_entry(b'x')[108:]):
            with self.subTest(entry=entry[:2]):
                self.assertEqual(self.verdicts(self.with_table(entry)), [])

    def test_table_cut_off(self):
        image = self.with_table(dell_entry(volume(0x800, 2)))
        for size in (4, 8, 9, 171):
            self.assertEqual(self.verdicts(image[:FILES + 5 + size]), [])

    def test_volume_with_a_wrong_checksum(self):
        image = changed(self.with_table(), 0x2030 + 2)
        image = with_bytes(image, FILES + 5 + 8, dell_entry(image[0x2000:0x2800]))
        self.assertEqual(self.verdicts(image), [Verdict('dell-volume-hash', False, DELL_HASH, ())])

    def test_volumes_larger_than_the_image(self):
        for size in (0x10000000000, 0xFFFFFFFFFFFFFF00):
            head = bytearray(volume(0x800, 2))
            struct.pack_into('<Q', head, 0x20, size)
            struct.pack_into('<H', head, 0x32, 0)
            struct.pack_into('<H', head, 0x32, -sum(struct.unpack_from('<36H', head)) & 0xffff)
            image = with_bytes(self.with_table(dell_entry(b'another')), 0x2000, bytes(head))
            self.assertEqual(self.verdicts(image), [Verdict('dell-volume-hash', False, DELL_HASH, ())])


def volumes_and(content):
    """Two volumes, and other bytes behind them"""
    image = b''.join(hashlib.sha512(struct.pack('<I', i)).digest() for i in range(SIZE // 64))
    image = with_bytes(with_bytes(image, 0, volume(0x1000, 1)), 0x2000, volume(0x800, 2))
    return with_bytes(image, FILES, content)


class InsydeMap(Program):
    """The areas are the two volumes and a part of the second one"""
    AREAS = ((0, 0x1000), (0x2000, 0x800), (0x2100, 0x100))
    ENTRY_HASH = 52
    ENTRY_SIZE = 84

    def map_of(self, image, attributes=(0, 0, 0), entry_format=0, base=None):
        entries = b''
        for (offset, size), attribute in zip(self.AREAS, attributes):
            entries += bytes(32) + struct.pack('<2QI', offset, size, attribute)
            entries += sha256(image[offset:offset + size])
        head = bytearray(struct.pack('<4s3I4BQ', b'HFDM', 28 + len(entries), 28, self.ENTRY_SIZE, entry_format,
                                     1, 0, 0, address(0) if base is None else base))
        head[19] = -sum(head) & 0xff
        return bytes(head) + entries

    def place(self, n):
        return FILES + 28 + n * self.ENTRY_SIZE + self.ENTRY_HASH

    def test_areas(self):
        image = volumes_and(self.map_of(volumes_and(b'')))
        right = [Verdict('insyde', True, self.place(n), (area,)) for n, area in enumerate(self.AREAS)]
        self.assertEqual(self.verdicts(image), right)
        self.assertEqual([v.is_right for v in self.verdicts(changed(image, 0x2150))], [True, False, False])
        # Only the manifests of a second boot block are read as after a top swap. A copy of an area in the other
        # block would make a wrong hash look right
        self.assertEqual(self.verdicts(image, swap=0x4000), [])

    def test_areas_that_can_change(self):
        image = volumes_and(self.map_of(volumes_and(b''), attributes=(1, 0, 1)))
        self.assertEqual([v.place for v in self.verdicts(image)], [self.place(1)])

    def test_maps_that_are_none(self):
        content, unknown = self.map_of(volumes_and(b'')), self.map_of(volumes_and(b''), entry_format=1)
        for name, other in (('checksum', changed(content, 19)), ('entries', unknown), ('signature', content[1:])):
            with self.subTest(name=name):
                self.assertEqual(self.verdicts(volumes_and(other)), [])

    def test_damaged_maps(self):
        content = self.map_of(volumes_and(b''))
        for size in (4, 27, 28, 28 + 83, 28 + 84):
            self.assertEqual(self.verdicts(volumes_and(b'')[:FILES] + content[:size]), [])
        for base in (0, address(0) - 0x10000, 0xFFFFFFFFFFFFFFF0):
            self.assertEqual(self.verdicts(volumes_and(self.map_of(volumes_and(b''), base=base))), [])


class PhoenixFile(Program):
    GUID = uuid.UUID('389CC6F2-1EA8-467B-AB8A-78E769AE2A15')
    HASH = FILES + 24 + 12
    RANGES = ((0, 0x1000), (0x2000, 0x700))

    def file(self, image, ranges, algorithm='sha256', start=0):
        table = b'$HASHTBL' + struct.pack('<I', len(ranges))
        for offset, size in ranges:
            data = image[start + offset:start + offset + size]
            table += hashlib.new(algorithm, data).digest() + struct.pack('<2I', offset, size)
        file = bootcode.ffs_file(1, bootcode.RAW_TYPE, table)
        return bootcode.finished(self.GUID.bytes_le + file[16:])

    def flash_map(self, *ends):
        """Maps with an area that ends at each of these offsets from the start of the flash"""
        return b''.join(b'_FLASH_MAP' + struct.pack('<HI', 1, 0) + bytes(20)
                        + struct.pack('<QII', 0, 0x100, end - 0x100) for end in ends)

    def test_both_algorithms(self):
        for algorithm, step in (('sha256', 40), ('sha384', 56)):
            with self.subTest(algorithm=algorithm):
                image = volumes_and(self.file(volumes_and(b''), self.RANGES, algorithm))
                right = [Verdict('phoenix', True, self.HASH + n * step, (r,)) for n, r in enumerate(self.RANGES)]
                self.assertEqual(self.verdicts(image), right)
                self.assertEqual([v.is_right for v in self.verdicts(changed(image, 0x2600))], [True, False])

    def test_offsets_without_a_flash_map(self):
        """They count from the first volume"""
        shift = 0x300
        image = b'\x55' * shift + volumes_and(self.file(volumes_and(b''), self.RANGES))
        self.assertEqual([(v.is_right, v.ranges) for v in self.verdicts(image)],
                         [(True, ((o + shift, s),)) for o, s in self.RANGES])

    def test_offsets_with_a_flash_map(self):
        """They count from the start of the flash, which ends with the image"""
        plain = volumes_and(b'')
        start = 0x1800
        file = self.file(plain, ((0x800, 0x800),), start=start)
        image = with_bytes(volumes_and(file), 0x9000, self.flash_map(SIZE - start))
        self.assertEqual([(v.is_right, v.ranges) for v in self.verdicts(image)], [(True, ((0x2000, 0x800),))])

    def test_flash_maps_that_disagree(self):
        """They aren't used"""
        file = self.file(volumes_and(b''), self.RANGES)
        image = with_bytes(volumes_and(file), 0x9000, self.flash_map(SIZE - 0x1800, 0x4000))
        self.assertEqual([v.is_right for v in self.verdicts(image)], [True, True])

    def test_flash_in_a_raw_file(self):
        """Without a clear size its offsets count from the first volume in that file, not in the image. The file
        can lie behind another one, and be one with a long size"""
        flash = b'\x55' * 0x100 + volumes_and(self.file(volumes_and(b''), self.RANGES))
        large = bytearray(bootcode.ffs_file(1, bootcode.RAW_TYPE, bytes(8) + flash))
        large[bootcode.ATTRIBUTES] |= 1
        struct.pack_into('<Q', large, bootcode.HEADER_SIZE, len(large))
        for name, file in (('short', bootcode.ffs_file(1, bootcode.RAW_TYPE, flash)),
                           ('long', with_bytes(bootcode.finished(bytes(large)), bootcode.SIZE, bytes(3)))):
            for maps in (b'', self.flash_map(SIZE - 0x1800, 0x4000)):
                with self.subTest(name=name, maps=bool(maps)):
                    files = [bootcode.data_file(2, bootcode.RAW_TYPE, 0x123), file]
                    image = b'\x55' * 0x80 + hashimages.volume_with(files, 0x20000)
                    start = image.index(flash) + 0x100
                    image = with_bytes(image, start + 0x9000, maps)
                    self.assertEqual([(v.is_right, v.ranges) for v in self.verdicts(image)],
                                     [(True, ((o + start, s),)) for o, s in self.RANGES])

    def test_file_that_states_the_size_of_its_table(self):
        """The end of the table lies behind it"""
        file = bytearray(self.file(volumes_and(b''), self.RANGES))
        struct.pack_into('<I', file, 20, file[23] << 24 | len(file) - 24)
        image = volumes_and(bootcode.finished(bytes(file)))
        self.assertEqual([v.is_right for v in self.verdicts(image)], [True, True])

    def test_range_listed_twice(self):
        """The second time with a hash from before its data were there"""
        file = bytearray(self.file(volumes_and(b''), (self.RANGES[0], self.RANGES[0])))
        for hashed, is_right in ((b'\xff' * 0x1000, None), (b'\xff' * 0xfff, False), (bytes(0x1000), False)):
            file[24 + 12 + 40:24 + 12 + 72] = sha256(hashed)
            self.assertEqual([v.is_right for v in self.verdicts(volumes_and(bytes(file)))], [True, is_right])

    def test_damaged_tables(self):
        file = self.file(volumes_and(b''), self.RANGES)
        for count in (0xFFFFFFFF, 0x10000):
            other = bytearray(file)
            struct.pack_into('<I', other, 24 + 8, count)
            self.assertEqual(self.verdicts(volumes_and(bytes(other))), [])
        for ranges in (((0x1000, SIZE),), ((0xFFFFFFF0, 0x20),)):
            self.assertEqual(self.verdicts(volumes_and(self.file(volumes_and(b''), ranges))), [])
        for size in (1, 24, 35, 36, 60):
            self.assertEqual(self.verdicts(volumes_and(b'')[:FILES] + file[:size]), [])


class LenovoDigest(Program):
    NAMES = ('F57757FC-2603-404F-AAE2-34C6232388E8', '9073C955-F663-4CFE-9C04-136E0CAF2836')

    def file(self, guid, digest, rest=b'', is_name_first=False):
        name = bootcode.section(0x15, 'ObbDigest\0'.encode('utf-16-le'))
        parts = [bootcode.section(bootcode.RAW_SECTION, digest + rest), name]
        if is_name_first:
            parts.reverse()
        sections = parts[0] + bytes(-len(parts[0]) % 4) + parts[1]
        file = bootcode.ffs_file(1, bootcode.FREEFORM_TYPE, sections)
        return bootcode.finished(uuid.UUID(guid).bytes_le + file[16:])

    def test_both_files(self):
        digest = sha256(volume(0x800, 2))
        for guid, rest in zip(self.NAMES, (b'', struct.pack('<2I', address(0x2000), 0x800) + b'\xff' * 40)):
            with self.subTest(guid=guid):
                image = volumes_and(self.file(guid, digest, rest))
                right = Verdict('lenovo-obb-digest', True, FILES + 28, ((0x2000, 0x800),))
                self.assertEqual(self.verdicts(image), [right])
                wrong = right._replace(is_right=False, ranges=())
                self.assertEqual(self.verdicts(changed(image, 0x27ff)), [wrong])

    def test_name_in_front_of_the_digest(self):
        image = volumes_and(self.file(self.NAMES[0], sha256(volume(0x800, 2)), is_name_first=True))
        self.assertEqual([(v.is_right, v.place) for v in self.verdicts(image)], [(True, FILES + 24 + 24 + 4)])

    def test_two_volumes(self):
        file = self.file(self.NAMES[0], sha256(volume(0x800, 2)))
        image = with_bytes(volumes_and(file), 0x3000, volume(0x800, 2))
        self.assertEqual([v.ranges for v in self.verdicts(image)], [((0x2000, 0x800), (0x3000, 0x800))])

    def test_volume_in_another_one(self):
        """Only the outer one counts"""
        inner = volume(0x200, 3)
        outer = volume(0x800, 2)[:0x100] + inner + volume(0x800, 2)[0x300:]
        for data, is_right in ((inner, False), (outer, True)):
            image = with_bytes(volumes_and(self.file(self.NAMES[0], sha256(data))), 0x2000, outer)
            self.assertEqual([v.is_right for v in self.verdicts(image)], [is_right])

    def test_files_without_a_digest(self):
        for digest, rest in ((b'\xff' * 32, b''), (b'\1' * 31, b''), (b'\1' * 32, b'\1')):
            image = volumes_and(self.file(self.NAMES[0], digest, rest))
            self.assertEqual(self.verdicts(image), [])


@unittest.skipUnless(manifests.has_openssl(), 'openssl is not in the PATH')
class BootGuard(Program):
    """Images with a FIT, a key manifest and a boot policy, signed with keys that openssl makes for each run"""
    FIT, KEY_MANIFEST, POLICY = 0x4000, 0x5000, 0x6000
    SEGMENTS = ((0, 0x1000, 0), (0x2000, 0x800, 0), (0x3000, 0x100, 1))
    OLD = {'scheme': manifests.RSASSA, 'algorithm': manifests.SHA256}

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.keys = {name: manifests.TestKey(cls.dir, name, bits, exponent) for name, bits, exponent in
                    (('small', 2048, 65537), ('large', 3072, 65537), ('old', 2048, 17), ('other', 2048, 65537))}

    def key_manifest(self, key='small', policy_key='small'):
        return manifests.key_manifest(0x10, self.keys[key], self.keys[policy_key], **self.OLD)

    def policy(self, image, segments=SEGMENTS):
        return manifests.boot_policy(0x10, image, segments, address(0), self.keys['small'], **self.OLD)

    def fit(self, *entries, count=None):
        return manifests.fit([(kind, address(offset)) for kind, offset in entries], count)

    def image(self, make_manifest, make_policy, fit=None):
        """The manifests over the bytes of an image in which their places are still empty"""
        image = volumes_and(b'')
        image = with_bytes(image, self.POLICY, make_policy(image))
        image = with_bytes(image, self.KEY_MANIFEST, make_manifest())
        image = with_bytes(image, self.FIT, fit or self.fit((0xB, self.KEY_MANIFEST), (0xC, self.POLICY)))
        return with_bytes(image, SIZE - 0x40, struct.pack('<I', address(self.FIT)))

    def version_1(self, **options):
        return self.image(lambda: self.key_manifest(**options), self.policy)

    def version_2(self, scheme=manifests.RSAPSS):
        key = self.keys['large']
        return self.image(lambda: manifests.key_manifest(0x21, key, key, scheme),
                          lambda image: manifests.boot_policy(0x23, image, self.SEGMENTS, address(0), key, scheme))

    def words(self, image):
        return [(v.mechanism, v.is_right) for v in self.verdicts(image)]

    def assert_wrong(self, image, *wrong):
        self.assertEqual(sorted({m for m, is_right in self.words(image) if not is_right}), sorted(wrong))

    def test_version_1(self):
        found = self.verdicts(self.version_1())
        ranges = ((0, 0x1000), (0x2000, 0x800))
        self.assertEqual([(v.mechanism, v.is_right, v.ranges) for v in found if 'signature' not in v.mechanism],
                         [('boot-policy-key', True, ()), ('boot-guard-ibb', True, ranges)])
        signed = {v.mechanism: (v.is_right, v.place, v.ranges) for v in found if 'signature' in v.mechanism}
        for mechanism, start, size in (('key-manifest-signature', self.KEY_MANIFEST, 16 + 32),
                                       ('boot-policy-signature', self.POLICY, 16 + 133 + 3 * 12)):
            self.assertEqual(signed[mechanism], (True, start + size, ((start, size),)))

    def test_version_2(self):
        for scheme in (0x14, 0x16):
            with self.subTest(scheme=scheme):
                self.assertEqual(sorted(self.words(self.version_2(scheme))),
                                 [('boot-guard-ibb', True)] * 3 + [('boot-policy-key', True),
                                  ('boot-policy-signature', True), ('key-manifest-signature', True)])

    def test_changed_bytes(self):
        for image in (self.version_1(), self.version_2()):
            self.assert_wrong(changed(image, 0x2400), 'boot-guard-ibb')
            self.assert_wrong(changed(image, 0x3080))  # In a segment with other flags
            self.assert_wrong(changed(image, self.KEY_MANIFEST + 9), 'key-manifest-signature')
            self.assert_wrong(changed(image, self.POLICY + 14), 'boot-policy-signature')

    def test_changed_signatures(self):
        """A bit in the modulus of the policy's key also makes the hash of that key wrong"""
        image = self.version_1()
        modulus = self.KEY_MANIFEST + 48 + 10
        for offset in (modulus + 3, modulus + 256 + 7, modulus + 256 + 7 + 255):
            self.assert_wrong(changed(image, offset), 'key-manifest-signature')
        place = image.index(self.keys['small'].modulus, self.POLICY)
        self.assert_wrong(changed(image, place + 100), 'boot-policy-key', 'boot-policy-signature')

    def test_key_of_another_policy(self):
        self.assert_wrong(self.version_1(policy_key='other'), 'boot-policy-key')

    def test_exponent_17(self):
        """Older modules use it whatever the key states"""
        self.assert_wrong(self.version_1(key='old'))
        self.assertEqual(len(self.words(self.version_1(key='old'))), 4)

    def test_several_manifests(self):
        """They count if all have the same bytes, and once. A place with something else in it has other bytes"""
        entries = (0xB, self.KEY_MANIFEST), (0xB, 0x7000), (0xC, self.POLICY)
        image = with_bytes(self.version_1(), self.FIT, self.fit(*entries))
        same = with_bytes(image, 0x7000, self.key_manifest())
        self.assertEqual(len(self.words(same)), 4)
        self.assert_wrong(same)
        other = with_bytes(image, 0x7000, self.key_manifest(policy_key='other'))
        self.assertEqual(sorted(self.words(other)), [('boot-guard-ibb', True), ('boot-policy-signature', True)])
        for order in (entries, (entries[1], entries[0], entries[2])):
            blank = with_bytes(with_bytes(image, 0x7000, b'\xff' * 0x400), self.FIT, self.fit(*order))
            self.assertEqual(sorted(self.words(blank)), sorted(self.words(other)))

    def test_second_boot_block(self):
        """A top swap exchanges the two blocks below 4 GB, so an address in one leads to the other. A segment in
        both would be taken apart"""
        block = 0x4000
        segments = (0, 0x1000, 0), (0x8400, 0x800, 0), (0xC000, 0x800, 0)
        for places, ranges in ((segments, ((0, 0x1000), (0xC400, 0x800), (0x8000, 0x800))),
                               (((0xBC00, 0x800, 0),), None)):
            image = self.image(self.key_manifest, lambda image: self.policy(image, places))
            image = image[:-2 * block] + image[-block:] + image[-2 * block:-block]
            self.assertEqual(self.verdicts(image), [])
            found = {v.mechanism: (v.is_right, v.ranges) for v in self.verdicts(image, swap=block)}
            self.assertEqual(found.pop('boot-guard-ibb', None), ranges and (True, ranges))
            self.assertEqual([is_right for is_right, _ in found.values()], [True] * 3)

    def test_damaged_manifests(self):
        """The program comes to its end, with its checks for memory errors, and says nothing of what isn't there"""
        segments = (0, 0x1000, 0), (0xF000, 0x2000, 0)
        outside = self.image(self.key_manifest, lambda image: self.policy(image, segments))
        self.assertNotIn('boot-guard-ibb', [m for m, _ in self.words(outside)])
        many = with_bytes(self.version_1(), self.version_1().index(b'__IBBS__') + 132, b'\xff')
        self.verdicts(many)
        image = self.version_2()
        for offset in (0, 1, 0x7fff, 0xffff):
            self.verdicts(with_bytes(image, self.KEY_MANIFEST + 12, struct.pack('<H', offset)))
            self.verdicts(with_bytes(image, self.POLICY + 12, struct.pack('<H', offset)))
        entries = (0xB, self.KEY_MANIFEST), (0xC, self.POLICY)
        self.verdicts(with_bytes(image, self.FIT, self.fit(*entries, count=0xffffff)))
        for pointer in (0, address(SIZE - 8), 0xFFFFFFFF):
            self.assertEqual(self.verdicts(with_bytes(image, SIZE - 0x40, struct.pack('<I', pointer))), [])
        for size in range(0, 0x700, 37):  # Manifests that end with the image
            for place, kind in ((self.KEY_MANIFEST, 0xB), (self.POLICY, 0xC)):
                part = image[place:place + size]
                start = SIZE - 0x40 - len(part)
                cut = with_bytes(with_bytes(image, start, part), self.FIT, self.fit((kind, start)))
                self.verdicts(cut)


class Driver(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)

    @unittest.skipUnless(shutil.which('clang') and verifier.linker(), 'no clang or lld-link')
    def test_drivers_for_both_processors(self):
        for machine in (bootcode.X64, bootcode.ARM64):
            with self.subTest(machine=machine), WITHOUT_WARNINGS:
                code = verifier.driver(machine, 0x9000000, 0xFFC84000, 0x37C000, self.dir)
                header = struct.unpack_from('<I', code, 0x3C)[0]
                self.assertEqual(code[header:header + 4], b'PE\0\0')
                self.assertEqual(struct.unpack_from('<H', code, header + 4)[0], machine)
                self.assertEqual(struct.unpack_from('<H', code, header + 24 + 68)[0], bootcode.BOOT_SERVICE_DRIVER)
                self.assertLess(len(code), 0x10000)

    def test_no_driver_without_a_linker(self):
        with unittest.mock.patch.object(verifier, 'linker', return_value=None):
            self.assertIsNone(verifier.driver(bootcode.X64, 0, 0, 0x1000, self.dir))


class Lines(unittest.TestCase):
    def test_all_lines(self):
        text = ('boot\r\n[verify ami-v3 right 8Ch 0h+20h,1000h+800h]\r\nother\n'
                '[verify dell-volume-hash wrong 9000h -]\r\n[verify done 2]\r\n')
        self.assertEqual(verifier.verdicts(text), [Verdict('ami-v3', True, 0x8C, ((0, 0x20), (0x1000, 0x800))),
                                                   Verdict('dell-volume-hash', False, 0x9000, ())])

    def test_unused(self):
        self.assertEqual(verifier.verdicts('[verify ami-v2 unused 8Ch 0h+20h]\n[verify done 1]'),
                         [Verdict('ami-v2', None, 0x8C, ((0, 0x20),))])

    def test_no_hashes(self):
        self.assertEqual(verifier.verdicts('[verify done 0]'), [])

    def test_text_without_its_end(self):
        for text in ('', '[verify ami-v3 right 8Ch 0h+20h]', '[verify ami-v3 right 8Ch 0h+20h]\n[verify done 2]'):
            with self.subTest(text=text):
                self.assertIsNone(verifier.verdicts(text))


if __name__ == '__main__':
    unittest.main()
