"""Tests of vendorhashes.py: the vendor hashes that are right in an image, found in its bytes.
Run: harness.py selftest"""
import hashlib
import os
import struct
import sys
import unittest
import uuid

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import make_crafted  # noqa: E402
import elfimages  # noqa: E402
import vendorhashes  # noqa: E402

SHA256 = 'sha256'


def changed(image, *places):
    out = bytearray(image)
    for place in places:
        out[place] ^= 0xFF
    return bytes(out)


def found(image):
    return sorted((h.kind, h.algorithm, h.covers) for h in vendorhashes.right_hashes(image))


def insyde_map(volume):
    """A volume, a map with an entry for it and another that is marked as modifiable, and a top volume"""
    header = struct.pack('<4sIIIBBBBQ', b'HFDM', 28 + 2 * 84, 28, 84, 0, 4, 0, 0, 0x100000000 - 0x13000)
    entry = b'T' * 16 + b'I' * 16 + struct.pack('<QQ', 0, len(volume))
    digest = hashlib.sha256(volume).digest()
    entries = entry + struct.pack('<I', 0) + digest + entry + struct.pack('<I', 1) + digest
    return volume + (header + entries).ljust(0x1000, b'\xff') + make_crafted.top_volume([], 0xFFFFFFFF)


def ami_v3(volume, short=False):
    """A volume with a hash over its second half and then its first one, and a top volume with the hash file"""
    half, base = len(volume) // 2, 0x100000000 - 0x10000 - len(volume)
    digest = hashlib.sha256(volume[half:] + volume[:half]).digest()
    if short:  # Without a nested volume, whose fields are blank then
        body = digest + struct.pack('<6I', base + half, base, 0, half, half, 0) + b'\xff' * 24
    else:
        body = digest + struct.pack('<8I', base + half, 0, 0, half, 0, 0, base, half) + b'\xff' * 48
    file = make_crafted.ffs_file(make_crafted.AMI_HASH_FILES[0], 2, make_crafted.raw_section(body))
    return volume + make_crafted.top_volume([make_crafted.filled(file)], 0xFFFFFFFF)


def hashed_descriptor():
    """A descriptor with its hash and the same copy behind it"""
    image = bytearray(make_crafted.descriptor({1: (2, 3)}))
    image[0x320:0x340] = b'\xff' * 32
    swapped = b''.join(image[i:i + 4][::-1] for i in range(0, 0x1000, 4))
    image[0x320:0x340] = hashlib.sha256(swapped).digest()[::-1]
    return bytes(image) * 2 + b'\xff' * 0x2000


class Formats(unittest.TestCase):
    volume = make_crafted.volume([make_crafted.ffs_file(make_crafted.OTHER_GUID, 2,
                                                        make_crafted.raw_section(b'data' * 4))])
    size = len(volume)

    def check(self, image, expected, place):
        """The hashes of an image, which are gone when a byte they cover is another"""
        self.assertEqual(found(image), sorted(expected))
        self.assertEqual(found(changed(image, place)), [])

    def test_insyde_maps_have_a_hash_for_each_area_that_firmware_does_not_change(self):
        self.check(insyde_map(self.volume), [('insyde', SHA256, ((0, self.size), ))], 0x100)

    def test_ami_version_3_has_one_hash_over_all_its_ranges(self):
        half = self.size // 2
        for short in (False, True):
            self.check(ami_v3(self.volume, short), [('ami', SHA256, ((half, 2 * half), (0, half)))], 0x100)

    def test_the_map_in_a_copy_of_the_bios_is_about_that_copy(self):
        image = insyde_map(self.volume)
        size = len(image)
        both = [('insyde', SHA256, ((start, start + self.size), )) for start in (0, size)]
        self.assertEqual(found(image * 2), both)
        # A range that only the main one has is the same for both
        self.assertEqual(set(found(b'\xff' * self.size + image[self.size:] + image)), {both[1]})

    def test_a_descriptor_has_a_hash_in_each_copy(self):
        image = hashed_descriptor()
        self.assertEqual(found(image), [('descriptor', SHA256, ((0, 0x1000), )),
                                        ('descriptor', SHA256, ((0x1000, 0x2000), ))])
        self.assertEqual(len(found(changed(image, 0x100))), 1)

    def test_a_hash_file_can_have_the_hash_of_another_one(self):
        image = make_crafted.hash_over_a_hash_file()
        halves = [('ami', SHA256, ((0, 0x1000), )), ('ami', SHA256, ((0x1000, 0x2000), ))]
        volumes = [('ami', SHA256, ((0, 0x2000), )), ('ami', SHA256, ((0x2000, 0x4000), ))]
        self.assertEqual(found(image), sorted(halves + volumes))
        self.assertEqual(found(changed(image, 0x100)), sorted([halves[1], volumes[1]]))

    def test_dells_hashes_are_those_of_each_volume_that_has_them(self):
        image = make_crafted.hashes_of_two_equal_volumes()
        names = ('sha1', 'sha256', 'sha384', 'sha512')
        both = [('dell', name, ((start, start + 0x2000), )) for name in names for start in (0, 0x2000)]
        self.assertEqual(found(image), sorted(both))
        self.assertEqual(found(changed(image, 0x100)), sorted(both[1::2]))

    def test_lenovos_digest_is_the_one_of_a_volume(self):
        for guid, rest in zip(make_crafted.LENOVO_DIGEST_FILES, (b'', b'\xff' * 48)):
            digest = make_crafted.raw_section(hashlib.sha256(self.volume).digest() + rest)
            file = make_crafted.filled(make_crafted.ffs_file(guid, 2, digest))
            self.check(self.volume + make_crafted.volume([file]), [('lenovo', SHA256, ((0, self.size), ))], 0x100)

    def test_phoenix_can_list_a_range_twice_and_the_blank_hash_counts_for_nothing(self):
        image = make_crafted.phoenix_range_listed_twice()
        self.check(image, [('phoenix', SHA256, ((0, 0x2000), ))], 0x100)

    def test_each_of_two_equal_flashes_has_its_own_phoenix_hashes(self):
        image = make_crafted.phoenix_range_listed_twice()
        size = len(image)
        self.assertEqual(found(image * 2), [('phoenix', SHA256, ((0, 0x2000), )),
                                            ('phoenix', SHA256, ((size, size + 0x2000), ))])

    def test_the_flash_begins_in_front_of_the_image_only_if_that_keeps_all_phoenix_ranges(self):
        image = make_crafted.phoenix_range_listed_twice()
        table = image.index(b'$HASHTBL') + 12
        digest = image[table:table + 32]
        for other, expected in ((0x3000, [('phoenix', SHA256, ((0, 0x2000), ))]), (0, [])):
            entries = digest + struct.pack('<II', 0x1000, 0x2000) + bytes(32) + struct.pack('<II', other, 0x1000)
            with self.subTest(other=other):
                self.assertEqual(found(image[:table] + entries + image[table + len(entries):]), expected)

    def test_a_blank_range_has_a_hash_too(self):
        image = make_crafted.phoenix_range_listed_twice()
        table = image.index(b'$HASHTBL') + 12
        blank = len(image) - 0x4000, 0x1000
        entry = hashlib.sha256(b'\xff' * blank[1]).digest() + struct.pack('<II', *blank)
        image = image[:table + 40] + entry + image[table + 80:]
        self.assertEqual([h[2] for h in found(image)], [((0, 0x2000), ), ((blank[0], sum(blank)), )])

    def test_the_segments_of_a_signed_elf_file(self):
        file = elfimages.signed_image(others=((0, b'one', 0x1000), (0, b'two', 0x2000)))
        image = bytes(0x100) + file
        found = [h for h in vendorhashes.right_hashes(image) if h.kind == 'segment']
        self.assertEqual([(h.algorithm, h.covers) for h in found[1:]],
                         [('sha384', ((0x1100, 0x1103), )), ('sha384', ((0x2100, 0x2103), ))])
        self.assertEqual(image[slice(*found[1].place)], hashlib.sha384(b'one').digest())
        changed = image.replace(b'one', b'One')
        self.assertEqual(vendorhashes.wrong_after(image, changed, set(), True), [])
        self.assertEqual(len(vendorhashes.wrong_after(image, changed, {found[1].place}, True)), 1)

    def test_an_image_without_hashes_has_none(self):
        self.assertEqual(found(self.volume), [])
        self.assertEqual(found(b'$HASHTBL' + b'\xff' * 8 + b'HFDM__MHTS__'), [])


class GrownRange(unittest.TestCase):
    """AMI's hash covers a volume up to a place behind its last file, and that place goes with the file"""
    SIZE, FILES = 0x4000, 0x48

    def image(self, end, covered, start=0):
        """A volume with files up to a place, and behind it the hash of the part that is covered"""
        volume = bytearray(b'\xff' * self.SIZE)
        volume[:self.FILES] = bytes(self.FILES)
        struct.pack_into('<Q4s', volume, 0x20, self.SIZE, b'_FVH')
        volume[self.FILES:end] = b'f' * (end - self.FILES)
        address = 0x100000000 - self.SIZE - 0x1000 + start
        entry = hashlib.sha256(volume[start:covered]).digest() + struct.pack('<II', address, covered - start)
        section = struct.pack('<I', 0x19000000 | 4 + 80) + entry + b'\xff' * 40
        file = uuid.UUID(vendorhashes.AMI_FILES[0]).bytes_le + bytes(8) + section
        return bytes(volume + file + b'\xff' * (0x1000 - len(file)))

    def check(self, new, count, start=0):
        old = self.image(0x1100, 0x1400, start)
        places = {h.place for h in vendorhashes.right_hashes(old)}
        self.assertEqual(len(places), 1)
        self.assertEqual(len(vendorhashes.wrong_after(old, new, places, False)), count)

    def test_a_range_that_grew_with_the_files_is_no_finding(self):
        self.check(self.image(0x1180, 0x1400), 0)
        self.check(self.image(0x2100, 0x2400), 0)

    def test_it_can_begin_in_the_volume(self):
        self.check(self.image(0x2100, 0x2400, 0x164), 0, 0x164)
        self.check(self.image(0x2500, 0x2400, 0x164), 1, 0x164)

    def test_one_that_shrank_or_starts_elsewhere_or_leaves_a_file_out_is(self):
        self.check(self.image(0x900, 0xC00), 1)
        self.check(self.image(0x2100, 0x2400, start=0x100), 1)
        self.check(self.image(0x2500, 0x2400), 1)


class After(unittest.TestCase):
    """What a change made of the hashes. The one that is right again is made by hand here"""
    old = hashed_descriptor()

    def check(self, new, expected, places=(), asked=False):
        self.assertEqual(vendorhashes.wrong_after(self.old, new, set(places), asked), expected)

    def renewed(self):
        image = bytearray(changed(self.old, 0x104, 0x1104))
        for start in (0, 0x1000):
            image[start + 0x320:start + 0x340] = b'\xff' * 32
            part = image[start:start + 0x1000]
            swapped = b''.join(part[i:i + 4][::-1] for i in range(0, 0x1000, 4))
            image[start + 0x320:start + 0x340] = hashlib.sha256(swapped).digest()[::-1]
        return bytes(image)

    def test_hashes_that_are_right_again_are_no_findings(self):
        self.check(self.old, [])
        self.check(self.renewed(), [], places=[(0x320, 0x340), (0x1320, 0x1340)])

    def test_an_old_hash_over_new_data_is_one_unless_the_builder_asked_about_it(self):
        old_hash = changed(self.old, 0x104)
        self.check(old_hash, ['the descriptor hash at 320h is wrong now, and nothing asked about it'])
        self.check(old_hash, [], asked=True)

    def test_one_that_could_have_followed_is_one_in_any_case(self):
        old_hash = changed(self.old, 0x104)
        text = 'the descriptor hash at 320h could be calculated anew, and is wrong now'
        self.check(old_hash, [text], places=[(0x320, 0x340)], asked=True)

    def test_a_hash_that_was_written_and_is_wrong_is_one_in_any_case(self):
        new = changed(self.old, 0x104, 0x320, 0x1104, 0x1320)
        self.check(new, ['the descriptor hash at 320h was written anew, and is wrong',
                         'the descriptor hash at 1320h was written anew, and is wrong'], asked=True)


if __name__ == '__main__':
    unittest.main()
