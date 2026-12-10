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
    ## fit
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


if __name__ == '__main__':
    unittest.main()
