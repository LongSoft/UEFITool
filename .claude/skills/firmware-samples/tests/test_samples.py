"""Tests of samples.py: issue dumps, links, unpacking choices, candidates and picking.
Run: harness.py selftest (uefitool-harness)"""
import argparse
import contextlib
import io
import json
import lzma
import os
import shutil
import sys
import tempfile
import unittest
import zipfile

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


class Discourse(unittest.TestCase):
    def test_attachments_are_relative_links_made_full(self):
        page = dict(post_stream=dict(posts=[
            dict(post_number=7, cooked='<p><a class="attachment" href="/uploads/short-url/abc.rar">'
                                       'ME&amp;TXE.rar</a> <a href="https://example.com/x.zip">x.zip</a></p>'),
            dict(post_number=8, cooked='<p>no files</p>')]))
        self.assertEqual(samples.discourse_attachments(page, 'https://forum.example.com'),
                         [('ME&TXE.rar', 7, 'https://forum.example.com/uploads/short-url/abc.rar')])

    def test_links_to_other_sites_come_with_their_post(self):
        page = dict(post_stream=dict(posts=[
            dict(post_number=3, cooked='<p>Board 7 dumps: <a href="https://drive.example.net/f/1">dump</a>, '
                                       '<a class="attachment" href="/uploads/short-url/a.zip">a.zip</a>, '
                                       '<a href="https://forum.example.com/t/9">other topic</a>, '
                                       '<a href="https://img.example.net/p.png">shot</a></p>')]))
        self.assertEqual(samples.discourse_links(page, 'https://forum.example.com'),
                         [('https://drive.example.net/f/1', 3, 'dump',
                           'Board 7 dumps: dump , a.zip , other topic , shot')])


class Issues(unittest.TestCase):
    def test_paginated_output_is_one_value_per_page(self):
        self.assertEqual(samples.json_values('[1, 2]\n[3][]\n'), [[1, 2], [3], []])

    def test_comments_join_their_issue(self):
        issues = [dict(number=2, title='PR', state='closed', body=None, pull_request={}),
                  dict(number=1, title='Bug', state='open', body='text')]
        comments = [dict(issue_url='https://api.github.com/repos/o/r/issues/1', body='later',
                         created_at='2024-02-01T00:00:00Z'),
                    dict(issue_url='https://api.github.com/repos/o/r/issues/1', body='first',
                         created_at='2024-01-01T00:00:00Z')]
        out = samples.issues_with_comments(issues, comments)
        self.assertEqual([i['number'] for i in out], [1, 2])
        self.assertEqual([c['body'] for c in out[0]['comments']], ['first', 'later'])
        self.assertEqual((out[0]['state'], out[1]['pull_request'], out[1]['body']), ('OPEN', True, ''))


class Links(unittest.TestCase):
    def test_parentheses_in_file_names_stay_and_markdown_ones_go(self):
        text = ('See https://download.example.com/BIOS/A320M-HDV%20R4.0(3.40)ROM.zip. '
                'and [dump](https://example.com/dump.bin), (https://example.com/x.rom)')
        self.assertEqual(samples.urls(text), ['https://download.example.com/BIOS/A320M-HDV%20R4.0(3.40)ROM.zip',
                                              'https://example.com/dump.bin', 'https://example.com/x.rom'])

    def test_firmware_links_attachments_and_wide_mode(self):
        issue = dict(number=7, body='https://github.com/user-attachments/files/123/dump.zip\n'
                                    'https://github.com/user-attachments/assets/abc-def\n'
                                    'https://github.com/o/r/blob/main/x.bin\n'
                                    'https://drive.example.com/file/d/xyz/view',
                     comments=[dict(body='https://example.com/image.ROM')])
        self.assertEqual(samples.issue_links(issue), ['https://github.com/user-attachments/files/123/dump.zip',
                                                      'https://example.com/image.ROM'])
        self.assertIn('https://drive.example.com/file/d/xyz/view', samples.issue_links(issue, wide=True))
        self.assertNotIn('https://github.com/user-attachments/assets/abc-def', samples.issue_links(issue, True))


class Files(unittest.TestCase):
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

    def test_pictures_by_name_or_first_bytes(self):
        write(os.path.join(self.dir, 'shot'), b'\x89PNG\r\n\x1a\n')
        write(os.path.join(self.dir, 'x.jpeg'), b'')
        self.assertTrue(samples.is_picture(os.path.join(self.dir, 'shot')))
        self.assertTrue(samples.is_picture(os.path.join(self.dir, 'x.jpeg')))

    def test_unpack_skips_folders_in_dl_and_links_plain_files(self):
        sample = os.path.join(self.dir, 'fwupd-12-board')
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
        root_only = ('## tree\n[0] Image / UEFI | UEFI image\n  offset=0h base=0h fixed=1 compressed=0 marking=0\n'
                     '  header=0 body=10000h:0 tail=0\n[0.0] Padding / Empty (0xFF) | Padding\n'
                     '  offset=0h base=0h fixed=0 compressed=0 marking=0\n  header=0 body=10000h:0 tail=0\n'
                     '## messages\n[0] parseRawArea: Stores not found\n## result\nparse=39\n')
        self.assertEqual(samples.snapshot_facts(root_only), (True, 1, []))
        with_volume = root_only.replace('Padding / Empty (0xFF) | Padding', 'Volume / FFSv2 | X').replace(
            'Stores not found', 'signed with a leaked key (debug)')
        self.assertEqual(samples.snapshot_facts(with_volume), (False, 1, ['parseRawArea: signed with a leaked key '
                                                                          '(debug)']))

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
        source = os.path.join(self.dir, 'fwupd-12-board', 'x', 'odd name (1).bin')
        write(source, b'data')
        listing = os.path.join(self.dir, 'list.txt')
        samples.write_list(listing, [source])
        with contextlib.redirect_stdout(io.StringIO()):
            samples.cmd_pick(argparse.Namespace(list=listing))
        corpus = os.environ['UEFITOOL_CORPUS']
        picked = os.path.join(corpus, 'downloads', 'projects-picked', 'fwupd-12-board-odd_name_1_.bin')
        self.assertTrue(os.path.exists(picked))
        recorded = samples.read_json(os.path.join(corpus, 'meta', 'projects-picked-sources.json'))
        self.assertEqual(recorded, [['fwupd-12-board-odd_name_1_.bin', source]])


def tearDownModule():
    shutil.rmtree(ROOT)


if __name__ == '__main__':
    unittest.main()
