"""Tests of make_crafted.py: the images build the same every time, with valid checksums where they should
have them, and corpus-based images are skipped without the corpus. Run: harness.py selftest"""
import contextlib
import hashlib
import io
import json
import os
import shutil
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import cbfsimage  # noqa: E402
import make_crafted  # noqa: E402


def build(corpus):
    saved = sys.argv
    sys.argv = ['make_crafted.py', corpus]
    out = io.StringIO()
    try:
        with contextlib.redirect_stdout(out):
            make_crafted.main()
    finally:
        sys.argv = saved
    images = os.path.join(corpus, 'crafted', 'images')
    hashes = {}
    for name in sorted(os.listdir(images)):
        with open(os.path.join(images, name), 'rb') as f:
            hashes[name] = hashlib.sha256(f.read()).hexdigest()
    return hashes, out.getvalue()


class Images(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.corpus = tempfile.mkdtemp()
        cls.hashes, cls.log = build(cls.corpus)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.corpus)

    def test_every_image_but_the_corpus_based_ones_is_written(self):
        self.assertGreaterEqual(len(self.hashes), 20)
        self.assertNotIn('crafted-insyde-range-hash-mismatch.bin', self.hashes)
        self.assertIn('crafted-insyde-range-hash-mismatch.bin: skipped', self.log)
        self.assertIn('crafted-evsa-extended-entry-size-0.bin: skipped', self.log)

    def test_images_are_the_same_every_time(self):
        other = tempfile.mkdtemp()
        try:
            self.assertEqual(build(other)[0], self.hashes)
        finally:
            shutil.rmtree(other)


class BaseImages(unittest.TestCase):
    """The images some crafted ones are made from are named in the corpus, never in the script"""
    def setUp(self):
        self.corpus = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.corpus)
        os.makedirs(os.path.join(self.corpus, 'crafted'))
        self.write('corpus.json', [{'name': 'one.bin', 'sha256': '11' * 32},
                                   {'name': 'two.bin', 'sha256': '22' * 32}])

    def write(self, name, content):
        with open(os.path.join(self.corpus, name), 'w') as f:
            json.dump(content, f)

    def test_a_base_image_is_found_by_the_file_of_the_corpus(self):
        self.write(make_crafted.BASE_IMAGES, {'evsa': '22' * 32})
        found = make_crafted.corpus_image(self.corpus, 'evsa')
        self.assertEqual(found, os.path.join(self.corpus, 'images', 'two.bin'))

    def test_an_image_nothing_names_is_not_there(self):
        self.assertIsNone(make_crafted.corpus_image(self.corpus, 'evsa'))
        self.write(make_crafted.BASE_IMAGES, {'insyde': '22' * 32, 'evsa': '33' * 32})
        self.assertIsNone(make_crafted.corpus_image(self.corpus, 'flash-map-variable'))
        self.assertIsNone(make_crafted.corpus_image(self.corpus, 'evsa'))


class Options(unittest.TestCase):
    def run_main(self, *args):
        saved, sys.argv = sys.argv, ['make_crafted.py'] + list(args)
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out):
                make_crafted.main()
        finally:
            sys.argv = saved
        return out.getvalue()

    def test_help_prints_the_usage_and_writes_nothing(self):
        cwd = os.getcwd()
        work = tempfile.mkdtemp()
        try:
            os.chdir(work)
            self.assertIn('--try NAME', self.run_main('--help'))
            self.assertIn('--worst-case NAME OUT', self.run_main('-h'))
            with self.assertRaises(SystemExit) as e:
                self.run_main('--hepl')
            self.assertIn('unknown option --hepl', str(e.exception))
            self.assertEqual(os.listdir(work), [])
        finally:
            os.chdir(cwd)
            shutil.rmtree(work)

    def test_try_prints_the_snapshot_tools_output(self):
        builds = tempfile.mkdtemp()
        try:
            tool = os.path.join(builds, 'plain', 'uefitool_snapshot')
            os.makedirs(os.path.dirname(tool))
            with open(tool, 'w') as f:
                f.write('#!/bin/sh\necho "$@"\n')
            os.chmod(tool, 0o755)
            os.environ['UEFITOOL_BUILDS'] = builds
            # Before it, builders() names the images it can't make without the corpus
            out = self.run_main('--try', 'crafted-bf-work-budget.bin', '--brute-force').strip().split('\n')[-1]
            self.assertTrue(out.startswith('--brute-force '), out)
            self.assertTrue(out.endswith('/crafted-bf-work-budget.bin'), out)
        finally:
            del os.environ['UEFITOOL_BUILDS']
            shutil.rmtree(builds)


class Builders(unittest.TestCase):
    def test_volume_header_checksum(self):
        v = make_crafted.volume([make_crafted.ffs_file(make_crafted.OTHER_GUID, 0x07, b'')])
        self.assertEqual(v[0x28:0x2C], b'_FVH')
        self.assertEqual(sum(struct.unpack('<36H', v[:0x48])) & 0xFFFF, 0)
        self.assertEqual(len(v), 0x2000)

    def test_file_header_checksum_and_size(self):
        f = make_crafted.ffs_file(make_crafted.OTHER_GUID, 0x07, b'abcd')
        self.assertEqual(int.from_bytes(f[20:23], 'little'), 28)
        header = bytearray(f[:24])
        header[17] = header[23] = 0  # the file checksum and state don't count
        self.assertEqual(sum(header) & 0xFF, 0)

    def test_sections_align_to_four_bytes(self):
        s = make_crafted.sections(make_crafted.section(0x19, b'x'), make_crafted.section(0x19, b'yy'))
        self.assertEqual(s, b'\x05\0\0\x19x\0\0\0\x06\0\0\x19yy')

    def test_microcode_worst_case_sizes_match_its_header(self):
        u = make_crafted.microcode_update(16, 3)
        self.assertEqual(len(u), 48 + 16 + 20 + 3 * 12)
        self.assertEqual(struct.unpack_from('<II', u, 28), (16, len(u)))
        self.assertEqual(struct.unpack_from('<I', u, 48 + 16)[0], 3)

    def test_junk_is_the_same_for_a_seed(self):
        self.assertEqual(len(make_crafted.junk(100)), 100)
        self.assertEqual(make_crafted.junk(100), make_crafted.junk(100))
        self.assertNotEqual(make_crafted.junk(100, 1), make_crafted.junk(100))
        self.assertIn('bf-junk-64m', make_crafted.WORST_CASES)

    def test_coreboot_files_fill_the_first_of_two_areas(self):
        image = make_crafted.coreboot_adjoining_areas()
        first, second = cbfsimage.file_systems(image)
        self.assertEqual((first.end, second.end), (second.start, len(image)))
        self.assertEqual([[f.name for f in system.files] for system in (first, second)],
                         [['img/drivers'], ['config', 'fallback/payload', '', 'bootblock']])
        self.assertEqual([cbfsimage.unpacked(image, f)[1] for f in first.files + second.files], [[]] * 5)

    def test_extended_section_header(self):
        s = make_crafted.ext_section(0x19, b'abc')
        self.assertEqual(s[:4], b'\xff\xff\xff\x19')
        self.assertEqual(struct.unpack_from('<I', s, 4)[0], 11)


if __name__ == '__main__':
    unittest.main()
