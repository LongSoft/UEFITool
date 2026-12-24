"""Tests of scripts/hashimages.py. Run: python3 tests/test_hashimages.py"""
import os
import shutil
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import bootcode  # noqa: E402
import hashimages  # noqa: E402
import manifests  # noqa: E402
import verifier  # noqa: E402

FOUR_GB = 1 << 32
BOOT_GUARD = ('key-manifest-signature', 'boot-policy-signature', 'boot-guard-ibb', 'boot-policy-key')
VOLUME, SIZE = 0x4000, 0x8000


def image_with(files, first):
    return first + hashimages.volume_with([f.content for f in files], SIZE - len(first))


def first_volume():
    """One with a file that doesn't repeat itself"""
    return hashimages.volume_with([bootcode.data_file(1, bootcode.RAW_TYPE, 0x3000)], VOLUME)


class Program(unittest.TestCase):
    """What the program finds in the images shows that the files are as the formats want them"""
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.mkdtemp()
        cls.addClassCleanup(shutil.rmtree, cls.dir)
        cls.program = verifier.program(cls.dir)

    def verdicts(self, image):
        path = os.path.join(self.dir, 'image.bin')
        with open(path, 'wb') as f:
            f.write(image)
        return verifier.run(self.program, path, len(image))


@unittest.skipUnless(verifier.compiler(), 'no C compiler in the PATH')
class HashFiles(Program):
    def test_files_at_4_gb(self):
        first = first_volume()
        files = hashimages.hash_files(first, (0, VOLUME), FOUR_GB - SIZE)
        found = self.verdicts(image_with(files, first))
        self.assertEqual([v.mechanism for v in found], ['ami-v2', 'ami-v2', 'ami-v3', 'phoenix', 'phoenix',
                                                        'dell-volume-hash', 'lenovo-obb-digest'])
        self.assertTrue(all(v.is_right for v in found))

    def test_files_without_addresses(self):
        first = first_volume()
        found = self.verdicts(image_with(hashimages.hash_files(first, (0, VOLUME), None), first))
        self.assertEqual([(v.mechanism, v.is_right) for v in found],
                         [('dell-volume-hash', True), ('lenovo-obb-digest', True)])

    def test_map_of_areas(self):
        """It lies between two volumes, and only the areas that can't change have a hash that counts"""
        first = first_volume()
        content = hashimages.insyde_map(first, (0, VOLUME), FOUR_GB - SIZE).content
        found = self.verdicts(first + content + hashimages.volume_with([], SIZE - VOLUME - len(content)))
        self.assertEqual([(v.mechanism, v.is_right) for v in found], [('insyde', True)] * 2)
        self.assertEqual([v.ranges for v in found], [((0, VOLUME // 2),), ((VOLUME // 2, VOLUME // 2),)])

    def test_every_hash_is_at_its_place(self):
        """With other bytes there, and nowhere else, it is wrong"""
        first = first_volume()
        files = hashimages.hash_files(first, (0, VOLUME), FOUR_GB - SIZE)
        image = image_with(files, first)
        places = hashimages.places(image, files)
        self.assertEqual(len(places), 7)
        for place in places:
            with self.subTest(place=place):
                changed = bytes(byte ^ 1 for byte in image[place.offset:place.offset + place.size])
                other = hashimages.with_bytes(image, place.offset, changed)
                self.assertEqual([(v.place, v.mechanism) for v in self.verdicts(other) if not v.is_right],
                                 [(place.offset, place.mechanism)])

    def test_places_are_in_the_order_of_the_image(self):
        first = first_volume()
        files = hashimages.hash_files(first, (0, VOLUME), FOUR_GB - SIZE)
        places = hashimages.places(image_with(files, first), files[::-1])
        self.assertEqual(places, hashimages.places(image_with(files, first), files))
        self.assertEqual([p.offset for p in places], sorted(p.offset for p in places))

    def test_hashes_of_another_image(self):
        first, other = first_volume(), hashimages.volume_with([], VOLUME)
        files = hashimages.hash_files(first, (0, VOLUME), FOUR_GB - SIZE)
        old = image_with(files, first)
        new = image_with(hashimages.hash_files(other, (0, VOLUME), FOUR_GB - SIZE), other)
        self.assertTrue(all(v.is_right for v in self.verdicts(new)))
        stale = hashimages.with_old_hashes(new, old, files)
        self.assertEqual([v.is_right for v in self.verdicts(stale)], [False] * 7)
        self.assertEqual(stale[:VOLUME], other)


@unittest.skipUnless(verifier.compiler() and manifests.has_openssl(), 'no C compiler or no openssl in the PATH')
class SignedImages(Program):
    """An open image has a boot block without the hash files, a sealed one has them in it"""
    BLOCK = (0x100, 0x200)

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.keys = tempfile.mkdtemp(dir=cls.dir)
        with manifests.new_key(cls.keys) as key:
            cls.images = [cls.signed(is_sealed, key) for is_sealed in (False, True)]

    @classmethod
    def signed(cls, is_sealed, key):
        first = first_volume()
        cls.files = hashimages.hash_files(first, (0, VOLUME), FOUR_GB - SIZE)
        rooms = [hashimages.HashFile(room, []) for room in hashimages.rooms()]
        image = image_with([*cls.files, *rooms], first)
        covered = [cls.BLOCK, *(hashimages.ranges(image, cls.files) if is_sealed else [])]
        return hashimages.with_manifests(image, covered, FOUR_GB - SIZE, key)

    def wrong(self, image):
        return sorted({v.mechanism for v in self.verdicts(image) if not v.is_right})

    def test_all_is_right(self):
        for image in self.images:
            found = self.verdicts(image)
            self.assertEqual([str(v) for v in found if not v.is_right], [])
            self.assertEqual(len(found), 7 + 2 + 1 + 3)
            self.assertEqual({v.mechanism for v in found[7:]}, set(BOOT_GUARD))

    def test_what_the_boot_block_covers(self):
        for image, broken in zip(self.images, ([], ['boot-guard-ibb'])):
            for place in hashimages.places(image, self.files):
                byte = bytes([image[place.offset] ^ 1])
                changed = hashimages.with_bytes(image, place.offset, byte)
                self.assertEqual(self.wrong(changed), sorted([place.mechanism, *broken]))

    def test_other_signed_data(self):
        """The data are in the boot block, and nothing but its signature covers the key manifest"""
        for image in self.images:
            for guid, content, broken in ((hashimages.DATA_FILE, hashimages.data_room(b'other'), 'boot-guard-ibb'),
                                          (hashimages.KEY_MANIFEST_FILE, hashimages.next_key_manifest(image),
                                           'key-manifest-signature')):
                start, size = hashimages.room(image, guid)
                self.assertEqual(len(content), size)
                self.assertEqual(self.wrong(hashimages.with_bytes(image, start, content)), [broken])

    def test_nothing_is_left_of_the_key(self):
        self.assertEqual(os.listdir(self.keys), [])


class Volumes(unittest.TestCase):
    def test_gap_behind_a_volume(self):
        """The volume has a right header, and all else is as it was"""
        image = b'\1' * 0x1000 + hashimages.volume_with([bootcode.data_file(1, 1, 0x100)], 0x4000) + b'\2' * 0x1000
        new = hashimages.with_gap(image, 0x1000, 0x1000)
        self.assertEqual(new[:0x1000] + new[0x5000:], image[:0x1000] + image[0x5000:])
        self.assertEqual(new[0x1000:0x4000], hashimages.volume_with([bootcode.data_file(1, 1, 0x100)], 0x3000))
        self.assertEqual(new[0x4000:0x5000], b'\xff' * 0x1000)

    def test_gap_without_free_space(self):
        image = hashimages.volume_with([bootcode.data_file(1, 1, 0x1800)], 0x2000)
        with self.assertRaises(ValueError):
            hashimages.with_gap(image, 0, 0x1000)

    def test_files_that_do_not_fit(self):
        with self.assertRaises(ValueError):
            hashimages.volume_with([b'\0' * 0x1000], 0x1000)


if __name__ == '__main__':
    unittest.main()
