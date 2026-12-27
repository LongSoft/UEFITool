"""Tests of unpack.py: safe unpacking and the manifest. Run: harness.py selftest (uefitool-harness)"""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

SCRIPTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts')
sys.path.insert(0, SCRIPTS)
import unpack  # noqa: E402

FIRMWARE = b'\0' * 0x28 + b'_FVH' + b'\xff' * 0x1000


class Unpack(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.downloads = os.path.join(self.dir, 'downloads')
        os.makedirs(self.downloads)

    def tearDown(self):
        shutil.rmtree(self.dir)

    def run_unpack(self):
        manifest = os.path.join(self.dir, 'manifest.json')
        r = subprocess.run([sys.executable, '-I', os.path.join(SCRIPTS, 'unpack.py'), self.downloads,
                            os.path.join(self.dir, 'extracted'), manifest], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(manifest) as f:
            return json.load(f)

    def test_magic(self):
        path = os.path.join(self.dir, 'x')
        for start, kind in ((b'PK\x03\x04', 'zip'), (b'Rar!\x1a\x07\x00', 'rar'), (b'MZ', 'pe'), (b'\xff', None),
                            (b'MSCF', 'cab'), (b'BZh', 'bzip2'), (b'\xfd7zXZ\x00', 'xz')):
            with open(path, 'wb') as f:
                f.write(start + b'\0' * 8)
            self.assertEqual(unpack.magic(path), kind)

    def test_zip_members_become_leaves_with_hints(self):
        with zipfile.ZipFile(os.path.join(self.downloads, '123-bios.zip'), 'w') as z:
            z.writestr('inner/BIOS.ROM', FIRMWARE)
            z.writestr('readme.txt', 'text')
        with open(os.path.join(self.downloads, '124-plain.bin'), 'wb') as f:
            f.write(FIRMWARE)
        m = self.run_unpack()
        leaves = {os.path.basename(e['path']): e for e in m['entries']}
        self.assertEqual(set(leaves), {'BIOS.ROM', 'readme.txt', '124-plain.bin'})
        self.assertEqual(leaves['BIOS.ROM']['origin'], '123-bios.zip')
        self.assertEqual(leaves['BIOS.ROM']['chain'], ['inner/BIOS.ROM'])
        self.assertEqual(leaves['BIOS.ROM']['hints'], ['fv'])
        self.assertEqual(m['errors'], [])

    def test_an_me_manifest_at_the_start_is_a_hint_and_elsewhere_none(self):
        # ME 6 and 7 update images start with a manifest: header type 4, then $MN2 at 1Ch
        manifest = b'\x04\0\0\0' + b'\0' * 0x18 + b'$MN2' + b'\0' * 0x100
        path = os.path.join(self.dir, 'me.bin')
        for data, found in ((manifest, ['me_manifest']), (b'\0' * 0x10 + manifest, []),
                            (b'\x05' + manifest[1:], [])):
            with open(path, 'wb') as f:
                f.write(data)
            self.assertEqual(unpack.hints(path), found)

    def test_the_flash_of_a_thunderbolt_controller_is_a_hint_and_its_labels_alone_are_none(self):
        # The labels also stand in the ME region of images, where no pointer leads to them
        firmware = bytearray(b'\xff' * 0x800)
        struct.pack_into('<I', firmware, 0x75, 0x610)
        struct.pack_into('<I', firmware, 0x10E, 0x210)
        firmware[0x200:0x208] = b'DROM    '
        firmware[0x600:0x608] = b'ARC PARM'
        blank = b'\xff' * 0x1000
        first = b'\0\x20\0' + b'\xff' * 0xFFD
        other = firmware.replace(b'ARC PARM', b'ARC CACH')
        path = os.path.join(self.dir, 'chip.bin')
        for data, found in ((first + blank + firmware, ['thunderbolt']),
                            (blank + first + firmware, ['thunderbolt']),
                            (b'\0' * 0x1000 + first + firmware, ['thunderbolt']), (blank * 2 + firmware, []),
                            (first + blank + other, []), (first + blank + firmware[:0x100], []),
                            (first + blank + firmware[:0x400], []), (b'\0\x20', []), (b'', [])):
            with open(path, 'wb') as f:
                f.write(data)
            self.assertEqual(unpack.hints(path), found)

    def test_a_cabinet_stays_one_leaf_that_names_its_kind(self):
        # Curate refuses archive leaves, so a cabinet with firmware inside never becomes an image itself
        with open(os.path.join(self.downloads, 'source-1-firmware.cab'), 'wb') as f:
            f.write(b'MSCF' + b'\0' * 0x40 + FIRMWARE)
        m = self.run_unpack()
        self.assertEqual([(os.path.basename(e['path']), e['magic']) for e in m['entries']],
                         [('source-1-firmware.cab', 'cab')])

    def test_nothing_lands_outside_the_extracted_folder(self):
        with zipfile.ZipFile(os.path.join(self.downloads, '125-evil.zip'), 'w') as z:
            z.writestr('../../escaped.bin', FIRMWARE)
        self.run_unpack()
        for root, _, files in os.walk(self.dir):
            for f in files:
                path = os.path.join(root, f)
                self.assertTrue(path.startswith(os.path.join(self.dir, 'extracted')) or
                                path.startswith(self.downloads) or f == 'manifest.json', path)

    def test_safe_zip_refuses_parent_paths(self):
        path = os.path.join(self.dir, 'evil.zip')
        with zipfile.ZipFile(path, 'w') as z:
            z.writestr('a/../../x', b'')
        with self.assertRaises(ValueError):
            unpack.safe_zip(path, os.path.join(self.dir, 'out'))



class Hints(unittest.TestCase):
    def test_capsule_guids_count_at_the_start_only(self):
        fmp = bytes.fromhex('edd5cb6d2de8444cbda17194199ad92a')
        path = os.path.join(tempfile.mkdtemp(), 'f.cap')
        try:
            with open(path, 'wb') as f:
                f.write(fmp + b'\0' * 0x1000)
            self.assertEqual(unpack.hints(path), ['fmp_capsule'])
            with open(path, 'wb') as f:
                f.write(b'\0' * 16 + fmp + b'\0' * 0x1000)
            self.assertEqual(unpack.hints(path), [])
        finally:
            shutil.rmtree(os.path.dirname(path))


class Hints(unittest.TestCase):
    def hints_of(self, data):
        with tempfile.NamedTemporaryFile() as f:
            f.write(data)
            f.flush()
            return unpack.hints(f.name)

    def test_an_elf_file_with_the_hashes_of_its_segments_is_firmware(self):
        def elf(is_64, kind, size):
            if is_64:
                header = b'\x7fELF\2\1'.ljust(32, b'\0') + struct.pack('<QQIHHH', 64, 0, 0, 64, 56, 2) + bytes(6)
                entry = struct.pack('<II6Q', 0, kind << 24, 0x100, 0, 0, size, 0, 0)
            else:
                header = b'\x7fELF\1\1'.ljust(28, b'\0') + struct.pack('<IIIHHH', 52, 0, 0, 52, 32, 2) + bytes(6)
                entry = struct.pack('<8I', 0, 0x100, 0, 0, size, 0, kind << 24, 0)
            return header + bytes(len(entry)) + entry
        for is_64 in (False, True):
            self.assertEqual(self.hints_of(elf(is_64, 2, 8)), ['qualcomm'])
            self.assertEqual(self.hints_of(b'loader' + elf(is_64, 2, 8)), ['qualcomm'])
            self.assertEqual(self.hints_of(elf(is_64, 2, 0)), [])
            self.assertEqual(self.hints_of(elf(is_64, 0, 8)), [])
            self.assertEqual(self.hints_of(elf(is_64, 2, 8)[:-1]), [])

    def test_a_coreboot_image_without_volumes_is_firmware(self):
        self.assertEqual(self.hints_of(bytes(0x40) + b'LARCHIVE' + bytes(0x40)), ['cbfs'])
        self.assertEqual(self.hints_of(b'__FMAP__' + bytes(0x40)), [])

    def test_a_pfr_capsule_is_firmware_by_the_start_of_its_file(self):
        block = b'\x19\xfd\xea\xb6' + bytes(0x40)
        self.assertEqual(self.hints_of(block), ['pfr_capsule'])
        self.assertEqual(self.hints_of(bytes(4) + block), [])


if __name__ == '__main__':
    unittest.main()
