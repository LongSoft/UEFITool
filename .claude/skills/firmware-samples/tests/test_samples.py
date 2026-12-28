"""Tests of samples.py: unpacking choices, candidates and picking.
Run: harness.py selftest (uefitool-harness)"""
import argparse
import contextlib
import io
import json
import lzma
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
from unittest import mock

# samples.py reads its folders from the environment when it is imported; no unpackers are installed there
ROOT = tempfile.mkdtemp()
os.environ['UEFITOOL_CORPUS'] = os.path.join(ROOT, 'corpus')
os.environ['UEFITOOL_CORPUS_TOOLS'] = os.path.join(ROOT, 'tools')
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import samples  # noqa: E402


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)


class Files(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # The sources that a corpus knows; a test that changes them writes them again
        cls.projects = os.path.join(os.environ['UEFITOOL_CORPUS'], 'meta', 'projects.json')
        write(cls.projects, b'{"source": "Some source"}')

    def setUp(self):
        self.dir = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.dir)

    def test_archives_by_name_or_first_bytes(self):
        write(os.path.join(self.dir, 'a.ZIP'), b'whatever')
        write(os.path.join(self.dir, 'download'), b'7z\xbc\xaf\x27\x1c' + b'\0' * 10)
        write(os.path.join(self.dir, 'image.bin'), b'\xff' * 16)
        self.assertEqual(samples.archive_kind(os.path.join(self.dir, 'a.ZIP')), 'zip')
        self.assertEqual(samples.archive_kind(os.path.join(self.dir, 'download')), '7z')
        self.assertIsNone(samples.archive_kind(os.path.join(self.dir, 'image.bin')))

    def test_rar_goes_to_unar_and_installers_to_every_unpacker(self):
        write(os.path.join(self.dir, 'download'), b'Rar!\x1a\x07\x00' + b'\0' * 10)
        write(os.path.join(self.dir, 'a.zip'), b'PK\x03\x04')
        sample = os.path.join(self.dir, 'user-0-laptop')
        write(os.path.join(sample, 'dl', 'bios.exe'), b'MZ' + b'\0' * 100)
        calls = []
        saved, samples.run = samples.run, lambda cmd, cwd=None, timeout=1800: calls.append(cmd)
        try:
            samples.extract(os.path.join(self.dir, 'download'), os.path.join(self.dir, 'out1'))
            samples.extract(os.path.join(self.dir, 'a.zip'), os.path.join(self.dir, 'out2'))
            self.assertEqual([c[0] for c in calls], ['unar', '7zz'])
            del calls[:]
            with contextlib.redirect_stdout(io.StringIO()):
                samples.cmd_unpack(argparse.Namespace(roots=[self.dir]))
        finally:
            samples.run = saved
        tools = [os.path.basename(c[0]) for c in calls]
        for tool in ('innoextract', '7zz', 'unar'):
            self.assertIn(tool, tools)
        unar_call = next(c for c in calls if c[0] == 'unar')
        self.assertEqual(unar_call[-1], os.path.join(sample, 'dl', 'bios.exe'))

    def test_shell_packages_go_to_7zz_and_tar_is_found_by_magic(self):
        write(os.path.join(self.dir, 'payload'), b'\0' * 0x101 + b'ustar\x0000' + b'\0' * 100)
        self.assertEqual(samples.archive_kind(os.path.join(self.dir, 'payload')), 'tar')
        sample = os.path.join(self.dir, 'user-0-server')
        write(os.path.join(sample, 'dl', 'BIOS_LN64.BIN'), b'#!/bin/sh\n' + b'\x1f\x8b\x08' + b'\0' * 100)
        calls = []
        saved, samples.run = samples.run, lambda cmd, cwd=None, timeout=1800: calls.append(cmd)
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                samples.cmd_unpack(argparse.Namespace(roots=[self.dir]))
        finally:
            samples.run = saved
        self.assertEqual(calls[0][0], '7zz')
        self.assertEqual(calls[0][-1], os.path.join(sample, 'dl', 'BIOS_LN64.BIN'))
        self.assertFalse(os.path.exists(os.path.join(sample, 'x', 'BIOS_LN64.BIN')))

    def test_lzss_literals_and_overlapping_references(self):
        # 'a', 'b', then 3 bytes from ring position FEEh, where 'a' went: the copy reads what it writes
        self.assertEqual(bytes(samples.lzss(b'\x03ab\xee\xf0')), b'ababa')

    def test_thinkpad_fl1_unpacks_the_image_and_names_it_after_the_bios_id(self):
        image = bytearray(0x2000)
        image[:4] = b'\x5a\xa5\xf0\x0f'
        image[6] = 4  # regions at 40h
        image[0x40:0x48] = bytes.fromhex('00000000' '01000100')  # descriptor 0-FFFh, BIOS 1000h-1FFFh
        packed = b''.join(b'\xff' + bytes(image[i:i + 8]) for i in range(0, len(image), 8))
        header = (b'BCPVPD\0\0' + b'\0' * 0x26 + b'ABCD12WW').ljust(samples.FL1_HEADER, b'\0')
        write(os.path.join(self.dir, '$01B9000.FL1'), header + packed + b'\xff' + b'settings')
        samples.thinkpad_fl1(os.path.join(self.dir, '$01B9000.FL1'), os.path.join(self.dir, 'out'))
        with open(os.path.join(self.dir, 'out', 'ABCD12WW.bin'), 'rb') as f:
            self.assertEqual(f.read(), bytes(image))

    def test_dell_rbut_cuts_each_image_out_of_the_lzma_data(self):
        def image(regions):
            data = bytearray(0x2000)
            data[0x10:0x14] = samples.DESCRIPTOR
            data[0x16] = 4  # regions at 40h
            data[0x40:0x40 + len(regions)] = regions
            return bytes(data)
        main = image(bytes.fromhex('00000000' '01000100'))  # descriptor and BIOS, up to 1FFFh
        chip1 = image(bytes.fromhex('00000000' '01000100' '00000000' '00000000' '02000300'))  # PDR 2000h-3FFFh
        header = b'$RBUT' + b'\0' * (samples.RBUT_HEADER - 5)
        blob = header + main + b'\0' * 8 + b'Append:BlobRBio\0' + b'\0' * 4 + chip1 + b'Append:DpiFlsh2\0' * 4
        cap = bytes.fromhex('edd5cb6d2de8444cbda17194199ad92a') + b'\0' * 0x44 + header
        write(os.path.join(self.dir, 'R440.cap'), cap + lzma.compress(blob, format=lzma.FORMAT_ALONE))
        samples.dell_rbut(os.path.join(self.dir, 'R440.cap'), os.path.join(self.dir, 'out'))
        for n, expected in ((1, main), (2, chip1)):
            with open(os.path.join(self.dir, 'out', 'R440-%d.bin' % n), 'rb') as f:
                self.assertEqual(f.read(), expected)

    def test_dell_rbut_cuts_amd_images_by_the_records_behind_them(self):
        def record(name, data):
            return (b'Append:' + name).ljust(16, b'\0') + struct.pack('<I', 0x20 + len(data)) + data + b'\0' * 12
        first, second = b'\xff' * 0x20000 + b'\xaa\x55\xaa\x55' + b'\1' * 0xFFFC, b'\2' * 0x10000
        # The last character of the signature is the size of the header
        for signature, size in ((b'$RBUT', 0x54), (b'$RBUl', 0x6C)):
            with self.subTest(signature=signature):
                header = signature.ljust(size, b'\0')
                blob = (header + first + b'checksum' + record(b'BlobRBio', second)
                        + record(b'DpiFlsh2', b'\3' * 0x40) + record(b'BlobRLoc', b''))
                path, out = os.path.join(self.dir, 'R7415.cap'), os.path.join(self.dir, 'out-%x' % size)
                write(path, b'\0' * 0x54 + header + lzma.compress(blob, format=lzma.FORMAT_ALONE))
                samples.dell_rbut(path, out)
                self.assertEqual(sorted(os.listdir(out)), ['R7415-1.bin', 'R7415-2.bin'])
                for n, expected in ((1, first), (2, second)):
                    with open(os.path.join(out, 'R7415-%d.bin' % n), 'rb') as f:
                        self.assertEqual(f.read(), expected)

    def test_dell_rbut_leaves_out_data_without_an_image(self):
        header, err = b'$RBUT'.ljust(0x54, b'\0'), io.StringIO()
        path, out = os.path.join(self.dir, 'bad.cap'), os.path.join(self.dir, 'out')
        # No record behind the data, and one behind less than the smallest flash image
        for data in (b'\1' * 0x10000, b'\1' * 0x100 + b'checksum' + b'Append:BlobRBio\0' + b'\0' * 16):
            write(path, header + lzma.compress(header + data, format=lzma.FORMAT_ALONE))
            with contextlib.redirect_stderr(err):
                samples.dell_rbut(path, out)
            self.assertFalse(os.path.exists(out))
        self.assertEqual(err.getvalue().count('no flash image'), 2)
        # Records without a size or cut off end the list, and what came before them is whole
        for size in (0, 0x20020):
            data = b'\1' * 0x10000 + b'checksum' + b'Append:BlobRBio\0' + struct.pack('<I', size) + b'\2' * 0x10000
            self.assertEqual(samples.dell_flash_images(header + data, len(header)), [b'\1' * 0x10000])

    def test_a_flash_image_behind_controller_firmware_is_cut_out(self):
        flash = bytearray(0x3000)
        flash[0x10:0x14] = samples.DESCRIPTOR
        flash[0x16] = 4  # regions at 40h
        flash[0x40:0x48] = bytes.fromhex('00000000' '01000200')  # descriptor 0-FFFh, BIOS 1000h-2FFFh
        blank = bytearray(flash)
        blank[0x44:0x48] = bytes.fromhex('ff7f0000')  # no BIOS region
        path, out = os.path.join(self.dir, 'UPDATE.FD'), os.path.join(self.dir, 'UPDATE.FD.x')
        for data, found in ((b'\x02' * 0x21000 + flash + b'tail', (0x21000, 0x3000)),
                            (flash + b'\x02' * 0xD000 + flash, None),  # a flash image itself
                            (b'\x02' * 0x1000 + flash, None),  # behind a capsule's header
                            (b'\x02' * 0x10000 + flash[:-1], None), (b'\x02' * 0x10000 + blank, None),
                            (b'\x02' * 0x101000 + flash, None)):
            write(path, bytes(data))
            self.assertEqual(samples.flash_behind_firmware(path), found)
        write(path, b'\x02' * 0x10000 + bytes(flash) + b'tail')
        samples.cut_flash(path, out)
        with open(os.path.join(out, 'UPDATE-flash.bin'), 'rb') as f:
            self.assertEqual(f.read(), bytes(flash))

    def test_surface_capsules_are_unpacked_and_damaged_ones_named(self):
        path, out = os.path.join(self.dir, 'update.bin'), os.path.join(self.dir, 'update.bin.x')
        region = b'\0' * 0x10 + b'$FPT' + b'\x33' * 0x100
        payload = b'MSS1' + (0x10).to_bytes(4, 'little') + b'\0' * 8 + region
        image = (1).to_bytes(4, 'little') + b'\0' * 20 + len(payload).to_bytes(4, 'little') + b'\0' * 4 + payload
        head = bytes.fromhex('edd5cb6d2de8444cbda17194199ad92a') + (0x1C).to_bytes(4, 'little') + b'\0' * 8
        head += bytes.fromhex('01000000' '0000' '0100' '1000000000000000')
        write(path, head + image)
        self.assertTrue(samples.is_surface_capsule(path))
        samples.unpack_surface_capsule(path, out)
        with open(os.path.join(out, 'update-me.bin'), 'rb') as f:
            self.assertEqual(f.read(), region)
        shutil.rmtree(out)
        write(path, head + image.replace(region, b'UCUH\x03' + region[5:]))
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            samples.unpack_surface_capsule(path, out)
        self.assertIn('UCUH version 3', err.getvalue())
        self.assertFalse(os.path.exists(out))

    @staticmethod
    def hp_package(payloads):
        # The part count, a zero preamble up to 200h, then per part its type GUID, header length 120h, 0, the
        # part's size with the header, a version and a signature, then the payload
        data = len(payloads).to_bytes(4, 'little').ljust(0x200, b'\0')
        for i, payload in enumerate(payloads):
            guid = bytes([0x11 * (i + 1)] * 4) + bytes(range(12))
            header = guid + (0x120).to_bytes(4, 'little') + bytes(4) + (0x120 + len(payload)).to_bytes(4, 'little')
            data += (header + (7).to_bytes(4, 'little')).ljust(0x120, b'\xa5') + payload
        return data

    def test_hp_package_writes_each_part_named_after_the_package_its_index_and_guid(self):
        package = self.hp_package([b'bios' * 0x100, b'\xff' * 16 + b'$FPT' + b'me' * 0x40])
        write(os.path.join(self.dir, 'T96_01250000.bin'), package)
        self.assertTrue(samples.is_hp_package(os.path.join(self.dir, 'T96_01250000.bin')))
        samples.hp_package(os.path.join(self.dir, 'T96_01250000.bin'), os.path.join(self.dir, 'out'))
        self.assertEqual(sorted(os.listdir(os.path.join(self.dir, 'out'))),
                         ['T96_01250000-part00-11111111-0100-0302-0405-060708090A0B.bin',
                          'T96_01250000-part01-22222222-0100-0302-0405-060708090A0B.bin'])
        part = os.path.join(self.dir, 'out', 'T96_01250000-part01-22222222-0100-0302-0405-060708090A0B.bin')
        with open(part, 'rb') as f:
            self.assertEqual(f.read(), b'\xff' * 16 + b'$FPT' + b'me' * 0x40)

    def test_hp_package_whose_sizes_dont_add_up_writes_nothing(self):
        package = self.hp_package([b'bios' * 0x100, b'me' * 0x40])
        write(os.path.join(self.dir, 'cut.bin'), package[:-1])
        self.assertTrue(samples.is_hp_package(os.path.join(self.dir, 'cut.bin')))
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            samples.hp_package(os.path.join(self.dir, 'cut.bin'), os.path.join(self.dir, 'out'))
        self.assertFalse(os.path.exists(os.path.join(self.dir, 'out')))
        self.assertIn("don't add up", err.getvalue())

    def test_data_in_the_preamble_or_another_header_length_is_no_hp_package(self):
        package = bytearray(self.hp_package([b'bios' * 0x100]))
        package[0x100] = 1
        write(os.path.join(self.dir, 'preamble.bin'), bytes(package))
        self.assertFalse(samples.is_hp_package(os.path.join(self.dir, 'preamble.bin')))
        package[0x100] = 0
        package[0x211] = 0  # a header length of 20h
        write(os.path.join(self.dir, 'header.bin'), bytes(package))
        self.assertFalse(samples.is_hp_package(os.path.join(self.dir, 'header.bin')))

    def test_unpack_opens_archives_found_inside_unpacked_ones(self):
        sample = os.path.join(self.dir, 'user-0-server')
        write(os.path.join(sample, 'dl', 'outer.zip'), b'PK\x03\x04')
        calls = []

        def fake_run(cmd, cwd=None, timeout=1800):
            calls.append(cmd)
            if cmd[0] == '7zz' and cmd[-1].endswith('outer.zip'):  # outer.zip holds a tar without a name
                write(os.path.join(cmd[-2][2:], 'payload'), b'\0' * 0x101 + b'ustar' + b'\0' * 10)
        saved, samples.run = samples.run, fake_run
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                samples.cmd_unpack(argparse.Namespace(roots=[self.dir]))
        finally:
            samples.run = saved
        opened = [c[-1] for c in calls if c[0] == '7zz']
        self.assertEqual([os.path.basename(p) for p in opened], ['outer.zip', 'payload'])

    def test_unpack_opens_programs_carrying_an_archive_and_leaves_plain_ones(self):
        sample = os.path.join(self.dir, 'dell-0-me-updater')
        write(os.path.join(sample, 'dl', 'outer.zip'), b'PK\x03\x04')
        calls = []

        def fake_run(cmd, cwd=None, timeout=1800):
            calls.append(cmd)
            if cmd[0] == '7zz' and cmd[1] == 'x' and cmd[-1].endswith('outer.zip'):
                write(os.path.join(cmd[-2][2:], 'ME Firmware Payload.bin'), b'MZ' + b'\0' * 0x40)
                write(os.path.join(cmd[-2][2:], 'GetMeVer.exe'), b'MZ' + b'\0' * 0x40)
            if cmd[:3] == ['7zz', 'l', '-slt']:
                listing = 'Type = 7z\nOffset = 151040\n' if 'Payload' in cmd[-1] else 'Type = PE\n'
                return subprocess.CompletedProcess(cmd, 0, '--\nPath = %s\n%s' % (cmd[-1], listing), '')
        saved, samples.run = samples.run, fake_run
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                samples.cmd_unpack(argparse.Namespace(roots=[self.dir]))
        finally:
            samples.run = saved
        opened = [os.path.basename(c[-1]) for c in calls if c[:2] == ['7zz', 'x']]
        self.assertEqual(opened, ['outer.zip', 'ME Firmware Payload.bin'])

    def test_pictures_by_name_or_first_bytes(self):
        write(os.path.join(self.dir, 'shot'), b'\x89PNG\r\n\x1a\n')
        write(os.path.join(self.dir, 'x.jpeg'), b'')
        self.assertTrue(samples.is_picture(os.path.join(self.dir, 'shot')))
        self.assertTrue(samples.is_picture(os.path.join(self.dir, 'x.jpeg')))

    def test_unpack_skips_folders_in_dl_and_links_plain_files(self):
        sample = os.path.join(self.dir, 'source-12-board')
        write(os.path.join(sample, 'dl', 'board.rom'), b'\xff' * 0x10000)
        write(os.path.join(sample, 'dl', 'Tools', 'megadl'), b'tool')
        err = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
            samples.cmd_unpack(argparse.Namespace(roots=[self.dir]))
        self.assertTrue(os.path.exists(os.path.join(sample, 'x', 'board.rom')))
        self.assertFalse(os.path.exists(os.path.join(sample, 'x', 'Tools')))
        self.assertIn('not installed, skipped', err.getvalue())
        self.assertIn('skipped folder %s' % os.path.join(sample, 'dl', 'Tools'), err.getvalue())

    def test_stage_copies_files_and_zips_folders(self):
        write(os.path.join(self.dir, 'in', 'board.rom'), b'rom')
        write(os.path.join(self.dir, 'in', 'Package', 'sub', 'image.bin'), b'image')
        folder = os.path.join(self.dir, 'tag-0-board')
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_stage(argparse.Namespace(sources=[os.path.join(self.dir, 'in', 'board.rom'),
                                                          os.path.join(self.dir, 'in', 'Package') + '/'],
                                                 folder=folder))
        self.assertEqual(sorted(os.listdir(os.path.join(folder, 'dl'))), ['Package.zip', 'board.rom'])
        with zipfile.ZipFile(os.path.join(folder, 'dl', 'Package.zip')) as z:
            self.assertEqual(z.namelist(), ['Package/sub/image.bin'])
            self.assertEqual(z.getinfo('Package/sub/image.bin').compress_type, zipfile.ZIP_STORED)

    def test_tag_adds_a_project_once(self):
        path = os.path.join(os.environ['UEFITOOL_CORPUS'], 'meta', 'projects.json')
        samples.write_json(path, {'zeta': 'Z'})
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                samples.cmd_tag(argparse.Namespace(tag='alpha', description='A downloads'))
                samples.cmd_tag(argparse.Namespace(tag='alpha', description='A downloads'))
            self.assertEqual(samples.read_json(path), {'alpha': 'A downloads', 'zeta': 'Z'})
            for tag, description in (('alpha', 'other'), ('Bad-Tag', 'x')):
                with self.assertRaises(SystemExit):
                    samples.cmd_tag(argparse.Namespace(tag=tag, description=description))
        finally:
            os.remove(path)

    def test_snapshot_facts_find_no_firmware_and_leaked_keys(self):
        root_only = ('## tree\n[0] Image / UEFI | UEFI image\n  offset=0h base=0h compressed=0\n'
                     '  header=0 body=10000h:0 tail=0\n[0.0] Padding / Empty (0xFF) | Padding\n'
                     '  offset=0h base=0h compressed=0\n  header=0 body=10000h:0 tail=0\n'
                     '## messages\n[0] parseRawArea: Stores not found\n## result\nparse=39\n')
        self.assertEqual(samples.snapshot_facts(root_only), (True, 1, []))
        with_volume = root_only.replace('Padding / Empty (0xFF) | Padding', 'Volume / FFSv2 | X').replace(
            'Stores not found', 'signed with a leaked key (debug)')
        self.assertEqual(samples.snapshot_facts(with_volume), (False, 1, ['parseRawArea: signed with a leaked key '
                                                                          '(debug)']))

    def test_wanted_formats_find_ecc_signed_manifests(self):
        security = ('## security\n| Key manifest signature: valid\n'
                    '| Boot policy signature: not verified, it isn\'t supported\n'
                    '| Unsupported type: scheme 001Bh, SM3, 256-bit ECC key\n## result\nparse=0\n')
        self.assertEqual(samples.wanted_formats(security), ['Boot Guard manifest signed with SM2'])
        ecdsa = security.replace('001Bh, SM3', '0018h, SHA256')
        self.assertEqual(samples.wanted_formats(ecdsa), ['Boot Guard manifest signed with ECDSA'])
        self.assertEqual(samples.wanted_formats(ecdsa + security), ['Boot Guard manifest signed with ECDSA',
                                                                    'Boot Guard manifest signed with SM2'])
        self.assertEqual(samples.wanted_formats('## security\n| Key manifest signature: valid\n'
                                                '| Signature scheme: 0016h\n'), [])

    def test_collect_keeps_new_images_only(self):
        image = b'\x5a\xa5\xf0\x0f' + b'\xff' * 0x10000
        known = b'_FVH' + b'\xff' * 0x10000
        x = os.path.join(self.dir, 'chipsec-3-dump', 'x')
        write(os.path.join(x, 'image.bin'), image)
        write(os.path.join(x, 'copy.bin'), image)
        write(os.path.join(x, 'known.bin'), known)
        write(os.path.join(x, 'screenshot'), b'\x89PNG' + b'\0' * 0x10000)
        write(os.path.join(x, 'tool.bin'), b'MZ' + b'\0' * 0x10000)
        write(os.path.join(x, 'small.bin'), b'\xff' * 100)
        write(os.path.join(x, 'notes.txt'), b'a' * 0x10000)
        write(os.path.join(x, 'Ding.wav'), b'RIFF' + b'\0' * 0x10000)
        write(os.path.join(x, 'payload'), b'\0' * 0x101 + b'ustar' + b'\0' * 0x10000)
        corpus = os.environ['UEFITOOL_CORPUS']
        os.makedirs(corpus, exist_ok=True)
        samples.write_json(os.path.join(corpus, 'corpus.json'), [dict(sha256=samples.hashlib.sha256(known)
                                                                      .hexdigest())])
        out = os.path.join(self.dir, 'candidates.txt')
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_collect(argparse.Namespace(roots=[self.dir], out=out, exclude=[]))
        self.assertEqual([os.path.basename(p) for p in samples.read_list(out)], ['copy.bin'])

    def test_collect_keeps_files_up_to_the_largest_image_size(self):
        x = os.path.join(self.dir, 'dump-1-board', 'x')
        write(os.path.join(x, 'largest.bin'), b'\x5a' + b'\xff' * (0x20000 - 1))
        write(os.path.join(x, 'larger.bin'), b'\x5b' + b'\xff' * 0x20000)
        corpus = os.environ['UEFITOOL_CORPUS']
        os.makedirs(corpus, exist_ok=True)
        samples.write_json(os.path.join(corpus, 'corpus.json'), [])
        out = os.path.join(self.dir, 'candidates.txt')
        largest = samples.MAX_IMAGE
        samples.MAX_IMAGE = 0x20000
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                samples.cmd_collect(argparse.Namespace(roots=[self.dir], out=out, exclude=[]))
        finally:
            samples.MAX_IMAGE = largest
        self.assertEqual([os.path.basename(p) for p in samples.read_list(out)], ['largest.bin'])

    def test_largest_image_size_holds_two_chips_and_a_header(self):
        # A descriptor maps up to 128 MB over two chips, and a capsule header adds to it
        self.assertGreaterEqual(samples.MAX_IMAGE, 0x8000000 + 0x1000)

    def test_rehint_updates_stale_hints_only(self):
        corpus = os.environ['UEFITOOL_CORPUS']
        write(os.path.join(corpus, 'extracted', 'a.cap'), bytes.fromhex('edd5cb6d2de8444cbda17194199ad92a') +
              b'\0' * 0x1000)
        write(os.path.join(corpus, 'extracted', 'b.bin'), b'_FVH' + b'\0' * 0x1000)
        entries = [dict(path='extracted/a.cap', size=0x1010, hints=[]),
                   dict(path='extracted/b.bin', size=0x1004, hints=['fv']),
                   dict(path='extracted/gone.bin', size=0x1004, hints=['ifd'])]
        samples.write_json(os.path.join(corpus, 'meta', 'manifest_test.json'), dict(entries=entries, errors=[]))
        with contextlib.redirect_stdout(io.StringIO()) as out:
            samples.cmd_rehint(argparse.Namespace())
        self.assertIn('manifest_test.json', out.getvalue())
        manifest = samples.read_json(os.path.join(corpus, 'meta', 'manifest_test.json'))
        hints = [e['hints'] for e in manifest['entries']]
        self.assertEqual(hints, [['fmp_capsule'], ['fv'], ['ifd']])

    def test_pick_names_files_after_their_sample_folder(self):
        # Unpackers give every output of a package the same name, so the folder's label tells them apart
        source = os.path.join(self.dir, 'source-12-board', 'x', 'odd name (1).bin')
        write(source, b'data')
        listing = os.path.join(self.dir, 'list.txt')
        samples.write_list(listing, [source])
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))
        corpus = os.environ['UEFITOOL_CORPUS']
        picked = os.path.join(corpus, 'downloads', 'projects-picked', 'source-12-board-odd_name_1_.bin')
        self.assertTrue(os.path.exists(picked))
        recorded = samples.read_json(os.path.join(corpus, 'meta', 'projects-picked-sources.json'))
        self.assertEqual(recorded, [['source-12-board-odd_name_1_.bin', source]])

    def test_pick_refuses_a_folder_whose_tag_no_source_has(self):
        # Such a folder, named after a date, gave the files names that can never change again
        source = os.path.join(self.dir, 'round-2026-12', 'source-16-board', 'x', 'image.bin')
        write(source, b'data')
        listing = os.path.join(self.dir, 'list.txt')
        samples.write_list(listing, [source])
        self.addCleanup(samples.write_json, self.projects, {'source': 'Some source'})
        sources = os.path.join(os.environ['UEFITOOL_CORPUS'], 'meta', 'projects-picked-sources.json')
        self.addCleanup(os.remove, sources)
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))
        self.assertIn(['source-16-board-image.bin', source], samples.read_json(sources))
        samples.write_json(self.projects, {'other': 'Another source'})
        with self.assertRaisesRegex(SystemExit, 'samples.py tag.*source-16-board/x/image.bin'):
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))

    def test_pick_leaves_out_a_windows_program_and_says_what_to_do(self):
        paths = [os.path.join(self.dir, 'source-17-board', 'x', name) for name in ('update.fd', 'image.bin')]
        write(paths[0], b'MZ' + bytes(100))
        write(paths[1], b'image')
        listing = os.path.join(self.dir, 'list.txt')
        samples.write_list(listing, paths)
        sources = os.path.join(os.environ['UEFITOOL_CORPUS'], 'meta', 'projects-picked-sources.json')
        self.addCleanup(os.remove, sources)
        with contextlib.redirect_stdout(io.StringIO()) as out:
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))
        self.assertIn('left out, a Windows program: take the image out of it: ' + paths[0], out.getvalue())
        self.assertEqual([n for n, _ in samples.read_json(sources)], ['source-17-board-image.bin'])

    def test_a_corpus_can_begin_with_nothing(self):
        corpus = os.path.join(self.dir, 'corpus')
        image = os.path.join(self.dir, 'source-18-board', 'x', 'board.bin')
        write(image, bytes(16) + samples.DESCRIPTOR + bytes(range(256)) * 512)
        listing = os.path.join(self.dir, 'list.txt')
        import harness
        saved = samples.CORPUS, samples.record_new, harness.require_current
        self.addCleanup(lambda: [setattr(samples, 'CORPUS', saved[0]), setattr(samples, 'record_new', saved[1]),
                                 setattr(harness, 'require_current', saved[2])])
        recorded = []
        samples.CORPUS = corpus
        samples.record_new = lambda names, as_built=False: recorded.extend(names)
        harness.require_current = lambda *args: None
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_tag(argparse.Namespace(tag='source', description='Some source'))
            samples.cmd_collect(argparse.Namespace(roots=[self.dir], out=listing, exclude=[]))
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))
            samples.cmd_curate(argparse.Namespace(as_built=False))
        self.assertEqual(recorded, ['source-18-board-board.bin'])
        self.assertEqual(os.listdir(os.path.join(corpus, 'images')), recorded)

    def own_corpus(self):
        """A corpus of this test alone, with one image. Curating it asks for no builds and records nothing"""
        import harness
        corpus = os.path.join(self.dir, 'corpus')
        for place, name, value in ((samples, 'CORPUS', corpus), (harness, 'require_current', lambda *args: None),
                                   (samples, 'record_new', lambda names, as_built=False: None)):
            patch = mock.patch.object(place, name, value)
            patch.start()
            self.addCleanup(patch.stop)
        write(os.path.join(corpus, 'meta', 'projects.json'), b'{"source": "Some source"}')
        self.pick_image(corpus, 'source-19-board-board.bin', 1)
        self.curate()
        return corpus

    def pick_image(self, corpus, name, fill):
        path = os.path.join(corpus, 'downloads', 'projects-picked', name)
        if os.path.exists(path):
            os.remove(path)  # The image of the corpus is a link to the same data
        write(path, bytes(16) + samples.DESCRIPTOR + bytes([fill]) * 0x2000)
        return path

    def curate(self):
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_curate(argparse.Namespace(as_built=False))

    def test_an_old_name_with_another_file_stops_every_curate(self):
        # The second one compared with the list that the first one had left behind, and passed
        corpus = self.own_corpus()
        listed = samples.read_json(os.path.join(corpus, 'corpus.json'))
        self.pick_image(corpus, 'source-19-board-board.bin', 2)
        for _ in range(2):
            with self.assertRaisesRegex(SystemExit, "renamed or changed.*source-19-board-board.bin"):
                self.curate()
            self.assertEqual(samples.read_json(os.path.join(corpus, 'corpus.json')), listed)
            image = os.path.join(corpus, 'images', 'source-19-board-board.bin')
            self.assertEqual(samples.sha256(image), listed[0]['sha256'])

    def test_a_failed_unpacking_stops_the_curate_with_its_reason(self):
        corpus = self.own_corpus()
        os.chmod(self.pick_image(corpus, 'source-20-board-board.bin', 2), 0)
        with self.assertRaisesRegex(SystemExit, r'(?s)unpack\.py failed.*Permission denied.*source-20-board'):
            self.curate()
        self.assertEqual(os.listdir(os.path.join(corpus, 'images')), ['source-19-board-board.bin'])

    def test_pick_keeps_two_files_whose_names_differ_in_case_only(self):
        # Many disks take both names for one file, and the second image was written over the first
        paths = [os.path.join(self.dir, 'source-21-board', *parts) for parts in (('a', 'BIOS.BIN'),
                                                                                 ('b', 'bios.bin'))]
        for path in paths:
            write(path, path.encode())
        corpus, listing = self.own_corpus(), os.path.join(self.dir, 'list.txt')
        samples.write_list(listing, paths)
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))
        picked = samples.read_json(os.path.join(corpus, 'meta', 'projects-picked-sources.json'))
        self.assertEqual([p for _, p in picked], paths)
        self.assertEqual(len({n.lower() for n, _ in picked}), 2)
        for name, path in picked:
            self.assertEqual(samples.sha256(os.path.join(corpus, 'downloads', 'projects-picked', name)),
                             samples.sha256(path))

    def test_curate_names_the_new_files_that_it_left_out(self):
        output = ('left out: downloads/projects-picked/old.bin (no firmware signature)\n'
                  'left out: downloads/projects-picked/new.bin (no firmware signature)\n12 images\n')
        self.assertEqual(samples.newly_left_out(output, {'downloads/projects-picked/old.bin'}),
                         ['downloads/projects-picked/new.bin (no firmware signature)'])

    def test_pick_leaves_out_an_excluded_file_and_says_why(self):
        # Curating leaves such a file out without a word, so the image was missing with no reason in sight
        paths = [os.path.join(self.dir, 'source-14-board', 'x', name) for name in ('tool.bin', 'image.bin')]
        for path in paths:
            write(path, path.encode())
        corpus = os.environ['UEFITOOL_CORPUS']
        excluded = os.path.join(corpus, 'exclude.json')
        samples.write_json(excluded, {samples.sha256(paths[0]): 'a flashing tool'})
        sources = os.path.join(corpus, 'meta', 'projects-picked-sources.json')
        self.addCleanup(os.remove, excluded)
        self.addCleanup(os.remove, sources)
        listing = os.path.join(self.dir, 'list.txt')
        samples.write_list(listing, paths)
        with contextlib.redirect_stdout(io.StringIO()) as out:
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))
        self.assertIn('left out, a flashing tool: ' + paths[0], out.getvalue())
        self.assertEqual([n for n, _ in samples.read_json(sources)], ['source-14-board-image.bin'])

        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_pick(argparse.Namespace(list=listing, again=True))
        self.assertEqual(samples.read_json(excluded), {})
        self.assertIn('source-14-board-tool.bin', [n for n, _ in samples.read_json(sources)])

    def test_pick_skips_a_file_it_picked_before_unless_it_changed(self):
        path = os.path.join(self.dir, 'source-15-board', 'x', 'image.bin')
        write(path, b'first')
        listing = os.path.join(self.dir, 'list.txt')
        samples.write_list(listing, [path])
        sources = os.path.join(os.environ['UEFITOOL_CORPUS'], 'meta', 'projects-picked-sources.json')
        self.addCleanup(os.remove, sources)
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))
        with contextlib.redirect_stdout(io.StringIO()) as out:
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))
        self.assertIn('already picked: ' + path, out.getvalue())
        self.assertEqual([n for n, p in samples.read_json(sources) if p == path], ['source-15-board-image.bin'])
        write(path, b'second')
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))
        self.assertEqual(len([p for _, p in samples.read_json(sources) if p == path]), 2)

    def test_new_images_are_recorded_on_the_corpus_backends_and_a_failure_names_them(self):
        log = os.path.join(self.dir, 'args')
        fake = os.path.join(self.dir, 'harness.py')
        saved = samples.HARNESS
        self.addCleanup(setattr, samples, 'HARNESS', saved)
        samples.HARNESS = fake
        for code in (0, 1):
            with open(fake, 'w') as f:
                f.write('import sys\nopen(%r, "w").write(" ".join(sys.argv[1:]))\nsys.exit(%d)\n' % (log, code))
            if code:
                with self.assertRaises(SystemExit) as stop:
                    samples.record_new(['a.bin', 'b.bin'])
                self.assertIn('no baselines yet: a.bin b.bin', str(stop.exception))
            else:
                samples.record_new(['a.bin'])
            with open(log) as f:
                self.assertIn('--backends ' + ','.join(samples.corpus_backends()), f.read())
        self.assertIn('qt', samples.corpus_backends())

    def test_text_is_no_image(self):
        for data, expected in ((b'Intel HEX records\r\n' * 9, True), (b'', False), (b'\xFF' * 99, False),
                               (b'text ' * 18 + b'\0' * 10, False)):
            path = os.path.join(self.dir, 'file')
            write(path, data)
            self.assertEqual(samples.unpack.is_text(path), expected, data[:9])

    def test_pick_keeps_the_extension_of_a_long_name(self):
        # A name cut at its end lost ".cab", and the cabinet then went in as an image
        source = os.path.join(self.dir, 'source-13-board', 'x', 'a' * 64 + '-Lenovo-ThinkPad-' + 'b' * 40 + '.cab')
        write(source, b'data')
        listing = os.path.join(self.dir, 'list.txt')
        samples.write_list(listing, [source])
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_pick(argparse.Namespace(list=listing, again=False))
        corpus = os.environ['UEFITOOL_CORPUS']
        sources = os.path.join(corpus, 'meta', 'projects-picked-sources.json')
        self.addCleanup(os.remove, sources)  # the corpus folder is shared with the other pick test
        name = samples.read_json(sources)[-1][0]
        self.assertEqual(len(name), 110)
        self.assertTrue(name.startswith('source-13-board-aaaa'))
        self.assertTrue(name.endswith('.cab'))
        self.assertTrue(os.path.exists(os.path.join(corpus, 'downloads', 'projects-picked', name)))


def tearDownModule():
    shutil.rmtree(ROOT)


if __name__ == '__main__':
    unittest.main()
