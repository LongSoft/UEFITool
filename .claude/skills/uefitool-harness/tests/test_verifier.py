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
import verifier  # noqa: E402
from verifier import Verdict  # noqa: E402

FOUR_GB = 0x100000000
SIZE = 0x10000
FILES = 0x8000  # Where the tests put the files with hashes
AMI_HASH = FILES + 28  # Behind the headers of the file and its section
DELL_HASH = FILES + 5 + 8
AMI = uuid.UUID('CBC91F44-A4BC-4A5B-8696-703451D0B053')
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
        cls.program = verifier.program(cls.dir, sanitized=True)

    def verdicts(self, image, top=None):
        path = os.path.join(self.dir, 'image.bin')
        with open(path, 'wb') as f:
            f.write(image)
        return verifier.run(self.program, path, len(image) if top is None else top)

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


class Driver(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)

    @unittest.skipUnless(verifier.linker(), 'no lld-link')
    def test_drivers_for_both_processors(self):
        for machine in (bootcode.X64, bootcode.ARM64):
            with self.subTest(machine=machine):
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
