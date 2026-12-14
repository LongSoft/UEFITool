"""Tests of make_amd_seeds.py, with the crafted AMD image of the harness skill as the corpus.
Run: harness.py selftest (uefitool-harness)"""
import contextlib
import io
import json
import os
import shutil
import struct
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'scripts'))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'uefitool-harness', 'scripts'))
import make_amd_seeds  # noqa: E402
import make_crafted  # noqa: E402


class Helpers(unittest.TestCase):
    def test_fletcher32(self):
        self.assertEqual(make_amd_seeds.fletcher32(b'abcdef'), 0x56502D2A)

    def test_rom_sizes_are_powers_of_two(self):
        self.assertEqual(make_amd_seeds.pow2(1), 0x10000)
        self.assertEqual(make_amd_seeds.pow2(0x10001), 0x20000)
        self.assertEqual(make_amd_seeds.pow2(0x8000000), 0x2000000)

    def test_empty_volume_has_a_valid_header(self):
        v = make_amd_seeds.empty_volume()
        self.assertEqual(v[0x28:0x2C], b'_FVH')
        self.assertEqual(sum(struct.unpack('<36H', v[:0x48])) & 0xFFFF, 0)


class Seeds(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp()
        os.makedirs(os.path.join(self.root, 'images'))
        with open(os.path.join(self.root, 'images', 'amd.bin'), 'wb') as f:
            f.write(make_crafted.amd_every_entry_type())
        with open(os.path.join(self.root, 'images', 'intel.bin'), 'wb') as f:
            f.write(b'\xff' * 0x10000)
        with open(os.path.join(self.root, 'corpus.json'), 'w') as f:
            json.dump([dict(name='amd.bin', hints=['amd_psp']), dict(name='intel.bin', hints=['fv'])], f)

    def tearDown(self):
        shutil.rmtree(self.root)

    def test_amd_images_become_small_seeds_with_their_tables(self):
        out_dir = os.path.join(self.root, 'seeds')
        saved = sys.argv
        sys.argv = ['make_amd_seeds.py', self.root, out_dir]
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                make_amd_seeds.main()
        finally:
            sys.argv = saved
        seeds = sorted(os.listdir(out_dir))
        self.assertTrue(seeds)
        self.assertTrue(all(s.startswith('amd-amd.bin-') for s in seeds))
        for name in seeds:
            with open(os.path.join(out_dir, name), 'rb') as f:
                seed = f.read()
            self.assertLessEqual(len(seed), make_amd_seeds.INPUT_MAX)
            self.assertIn(b'$PSP', seed)
            # Each PSP directory keeps a valid checksum over the table from offset 8
            at = seed.find(b'$PSP')
            count = struct.unpack_from('<I', seed, at + 8)[0]
            table = seed[at + 8:at + 16 + 16 * count]
            self.assertEqual(struct.unpack_from('<I', seed, at + 4)[0], make_amd_seeds.fletcher32(table))


if __name__ == '__main__':
    unittest.main()
