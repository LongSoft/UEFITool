"""Tests of info_audit.py on a synthetic snapshot. Run: harness.py selftest"""
import gzip
import os
import shutil
import sys
import tempfile
import textwrap
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import info_audit  # noqa: E402

SNAPSHOT = textwrap.dedent('''\
    # uefitool_snapshot v1
    ## tree
    [0] Image / UEFI | UEFI image
      offset=0h base=0h
      | Full size: 10h (16)
      | Destination: FFFFFFFFFXh
      | Attributes: 1h ()
      | Size: 20h (16)
      | Alignment bytes: 4
      | 
      | Found by brute-force search
    ## messages
    [0] parseSections: bytes should all be 0x00
    ## security
    ''')


def rule(title):
    return next(rx for t, rx in info_audit.RULES if t == title)


class Shapes(unittest.TestCase):
    def test_numbers_guids_and_dumps_become_placeholders(self):
        self.assertEqual(info_audit.shape('Size: 20h (32), GUID 8C8CE578-8A3D-4F1C-9935-896185C32DD3'),
                         'Size: <H> (<D>), GUID <GUID>')
        self.assertEqual(info_audit.shape('00 11 22 FF'), '<HEXDUMP>')

    def test_rules_catch_format_leftovers(self):
        self.assertTrue(rule('hex with X inside').search('Destination: FFFFFFFFFXh'))
        self.assertTrue(rule('empty or unbalanced parens').search('Attributes: 1h ()'))
        self.assertTrue(rule('trailing space').search('Alignment bytes: 4 '))
        self.assertTrue(rule('0x prefix').search('should all be 0x00'))
        self.assertFalse(rule('0x prefix').search('Size: 10h (16)'))


class Labels(unittest.TestCase):
    def test_labels_written_as_words_pass(self):
        for label in ('Full size', 'GUID', 'Region ID', 'CRC32 checksum', 'Header CRC32', 'Checksum #2',
                      'Number of entries', 'Boot1 partition size', 'Code sub-partition', 'GUIDs in store',
                      'BIOS directory file at offset 1BA6000h', 'CPU_ID', 'Platform_ID', 'GbE region offset',
                      'DevExp1 region offset', "Volume's base", 'PSP L2 location', 'VT-d BAR',
                      'TempRamInit offset', 'Post-IBB hash (SHA384)', 'Boot policy public key hash (Qx+Qy, SM3)',
                      'OS SINIT data version', 'uSWID version', 'xHCI firmware pointer', 'PcdTpm2HashMask'):
            self.assertIsNone(info_audit.label_fault(label), label)

    def test_other_labels_name_the_word_at_fault(self):
        for label, word in (('NumBlocks', 'NumBlocks'), ('FileSystem GUID', 'FileSystem'), ('Full Size', 'Size'),
                            ('size', 'size'), ('Region id', 'id'), ('Region Id', 'Id'), ('Guid', 'Guid'),
                            ('cpu_id', 'cpu_id'), ('Platform_id', 'Platform_id'), ('PubKey index', 'PubKey'),
                            ('Ibb segments', 'Ibb'), ('Boot Policy signature', 'Policy')):
            self.assertEqual(info_audit.label_fault(label), word, label)


class LongLines(unittest.TestCase):
    def test_a_line_over_the_limit_is_at_fault(self):
        limit = info_audit.MAX_INFO_LINE
        self.assertFalse(info_audit.too_long('Entry: ' + 'x' * (limit - 7)))
        self.assertTrue(info_audit.too_long('Entry: ' + 'x' * (limit - 6)))
        self.assertTrue(info_audit.too_long('Image hash: ' + 'AB' * 32 + ', valid'))
        self.assertTrue(info_audit.too_long('  Module: E58809F8-FBC1-48E2-883A-A30FDC4B441E, not valid at all'))

    def test_one_hash_a_dump_and_texts_of_the_image_are_not(self):
        for line in ('Image hash: ' + 'AB' * 32, '  Stored hash: ' + 'ab' * 48, ' '.join(['0F'] * 32),
                     'SPI settings: ' + ' '.join(['00'] * 16), 'Version string: ' + 'v1.2, ' * 20,
                     '  Compiler:     ' + 'clang 3.0 ' * 8,
                     'First message: Version %x.%02x.%04x. Copyright (C) 2012 American Megatrends, Inc.',
                     '  PcdFrontPageFormSetGuid: E58809F8-FBC1-48E2-883A-A30FDC4B441E',
                     '  PcdUefiVariableDefaultPlatformLangCodes: en-US;ja-JP;zh-Hans',
                     'String 12: ' + 'An SMBIOS string ' * 4):
            self.assertFalse(info_audit.too_long(line), line)


class Scan(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.snaps = os.path.join(self.dir, 'nonqt')
        os.makedirs(self.snaps)
        with gzip.open(os.path.join(self.snaps, 'image.bin.snap.gz'), 'wt') as f:
            f.write(SNAPSHOT)

    def tearDown(self):
        shutil.rmtree(self.dir)

    def test_scan_reads_infos_and_messages_and_finds_mismatches(self):
        templates, _, labels, _, _, hits = info_audit.scan(os.path.join(self.snaps, 'image.bin.snap.gz'))
        self.assertIn('message\tparseSections: bytes should all be 0x00', templates)
        self.assertEqual(labels['Full size'], 1)
        self.assertIn('hex and decimal disagree', hits)  # 20h is not 16
        self.assertEqual(len(hits['hex and decimal disagree']), 1)  # 10h (16) agrees
        # An info that ended in a line break shows as an empty line once text is appended to it
        self.assertEqual(list(hits['empty info line']), ['info\tImage / UEFI'])

    def test_audit_writes_its_reports(self):
        out = os.path.join(self.dir, 'out')
        hits = info_audit.audit(out, [self.snaps], log=lambda _: None)
        self.assertIn('hex with X inside', hits)
        for name in ('templates.txt', 'labels.txt', 'words.txt', 'anomalies.txt'):
            self.assertTrue(os.path.getsize(os.path.join(out, name)) > 0, name)

    def test_only_info_labels_are_judged(self):
        # A message starts with the name of its function, which is no label
        with gzip.open(os.path.join(self.snaps, 'image.bin.snap.gz'), 'wt') as f:
            f.write(SNAPSHOT.replace('  | Alignment bytes: 4', '  | NumBlocks: 4'))
        hits = info_audit.audit(os.path.join(self.dir, 'out'), [self.snaps], log=lambda _: None)
        self.assertEqual([line for _, _, line in hits[info_audit.LABELS].values()], ['NumBlocks: 4'])

    def test_every_label_of_a_security_line_is_judged(self):
        rows = ('## security\n| Total size: 4h, KmSvn: 1h\n'
                '| Key manifest public key hash (modulus only, SHA256): 00\n| OBB Hash (SHA256): 00\n'
                '| Flags: 0h, VendorId: 8086h, Device ID: 1h\n| 0123456789ABCDEF\n')
        with gzip.open(os.path.join(self.snaps, 'image.bin.snap.gz'), 'wt') as f:
            f.write(SNAPSHOT.replace('## security\n', rows))
        hits = info_audit.audit(os.path.join(self.dir, 'out'), [self.snaps], log=lambda _: None)
        self.assertEqual(sorted(hits[info_audit.LABELS]),
                         ['security\tKmSvn', 'security\tOBB Hash (SHA256)', 'security\tVendorId'])
        diff = os.path.join(self.dir, 'c.diff')
        with open(diff, 'w') as f:
            f.write(''.join('+' + line + '\n' for line in rows.splitlines()) + '-| OldName: 1\n')
        self.assertEqual(info_audit.wrong_labels(diff),
                         {'KmSvn': 'KmSvn', 'OBB Hash (SHA256)': 'Hash', 'VendorId': 'VendorId'})

    def test_wrong_labels_of_a_check_come_from_added_lines_and_new_snapshots(self):
        diff, snap = os.path.join(self.dir, 'a.diff'), os.path.join(self.dir, 'b.snap')
        with open(diff, 'w') as f:
            f.write('-  | OldName: 1\n   | KeptName: 1\n+  | NewName: 1\n+  | Full size: 1h (1)\n'
                    '+[0] parseVolumeHeader: text\n')
        with open(snap, 'w') as f:
            f.write(SNAPSHOT.replace('Alignment bytes', 'AlignmentBytes'))
        self.assertEqual(info_audit.wrong_labels(diff), {'NewName': 'NewName'})
        self.assertEqual(info_audit.wrong_labels(snap), {'AlignmentBytes': 'AlignmentBytes'})

    def test_long_lines_are_found_in_infos_only(self):
        words = 'word ' * 20
        with gzip.open(os.path.join(self.snaps, 'image.bin.snap.gz'), 'wt') as f:
            f.write(SNAPSHOT.replace('  | Alignment bytes: 4', '  | Alignment bytes: ' + words + 'end')
                    .replace('## security\n', '## security\n| Key: ' + words + 'end\n'))
        hits = info_audit.audit(os.path.join(self.dir, 'out'), [self.snaps], log=lambda _: None)
        self.assertEqual([line for _, _, line in hits[info_audit.LONG].values()],
                         ['Alignment bytes: ' + words + 'end'])
        diff = os.path.join(self.dir, 'd.diff')
        with open(diff, 'w') as f:
            f.write('-  | Old: %s\n   | Kept: %s\n+  | New: %s\n+  | Short: 1\n+| Key: %s\n' % ((words,) * 4))
        self.assertEqual(info_audit.long_lines(diff), {'New': 'New: ' + words.rstrip()})


if __name__ == '__main__':
    unittest.main()
