"""Tests of hashread.py: which hashes of a snapshot can be calculated anew. Run: harness.py selftest"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import hashread  # noqa: E402
import rebuildcheck  # noqa: E402


def item(path, base, *records):
    return {'path': path, 'base': base, 'records': list(records)}


def covers(group, start, size, result='valid', mechanism='x'):
    return 'integrity mechanism=%s algorithm=Bh result=%s group=%d range=%Xh+%Xh' % (
        mechanism, result, group, start, size)


def stores(group, offset=0, algorithm='B', form=1):
    return 'stored-hash group=%d offset=%Xh algorithm=%sh form=%d' % (group, offset, algorithm, form)


class Renewable(unittest.TestCase):
    def check(self, expected, *items):
        found = hashread.renewable(list(items))
        self.assertEqual([(e.path, e.places) for e in found], expected)
        return found

    def test_a_right_hash_that_nothing_covers_is_one(self):
        self.check([('0', [(0x104, 0x124)])], item('0', 0x100, covers(1, 0, 0x80), stores(1, 4)))
        self.check([], item('0', 0x100, covers(1, 0, 0x80, 'invalid'), stores(1, 4)))
        self.check([], item('0', 0x100, covers(1, 0, 0x80)))
        self.check([], item('0', None, covers(1, 0, 0x80), stores(1, 4)))
        self.check([], item('0', 0x100, covers(1, 0, 0x80), stores(1, 4), rebuildcheck.DROPPED))

    def test_what_covers_a_hash_keeps_it_unless_that_is_wrong(self):
        known = item('0', 0x100, covers(1, 0, 0x80), stores(1))
        for result, expected in (('valid', []), ('not-verified', []), ('invalid', [('0', [(0x100, 0x120)])])):
            self.check(expected, known, item('1', 0x300, covers(2, 0x11F, 1, result)))
        self.check([('0', [(0x100, 0x120)])], known, item('1', 0x300, covers(2, 0x120, 1)))
        self.check([], known, item('1', 0x300, covers(2, 0x200, 1), 'signature-block group=2 range=110h+1h'))

    def test_the_hash_of_a_coreboot_file_follows_its_data_also_under_a_signature(self):
        known = item('0', 0x100, covers(1, 0x140, 0x80), stores(1, 0x18, form=4))
        self.check([('0', [(0x118, 0x138)])], known, item('1', 0x300, covers(2, 0x100, 0x100)))

    def test_the_signature_of_the_table_doesnt_keep_the_hash_of_a_segment(self):
        # A segment of 80h bytes at 1000h, with its hash in a table at 100h that is signed
        known = item('0', 0x100, covers(1, 0x1000, 0x80, mechanism='qualcomm-segment-hash'), stores(1))
        signed = item('1', 0x200, covers(2, 0x100, 0x40, mechanism='qualcomm-signature'),
                      'signature-block group=2 range=200h+80h')
        free = [('0', [(0x100, 0x120)])]
        self.check(free, known, signed)
        self.check([], known, item('1', 0x200, covers(2, 0x100, 0x40), 'signature-block group=2 range=200h+80h'))
        self.check([], known, signed, item('2', 0x300, covers(3, 0x100, 0x40)))
        self.check([], known, signed, item('2', 0x3000, covers(3, 0x100, 0xF80)))
        # Another signature keeps it, unless it covers the segment too
        for start, size, expected in ((0x100, 0xF80, free), (0x100, 0xF7F, []), (0x1000, 0x80, free)):
            # That of a capsule has no record of the place of its own bytes
            for mechanism in ('hp-ranges', 'fmp-signature'):
                self.check(expected, known, signed, item('2', 0x3000, covers(3, start, size, mechanism=mechanism)))
        # Any other hash is kept by both
        self.check([], item('0', 0x100, covers(1, 0x1000, 0x80), stores(1)), signed)

    def test_what_covers_a_hash_in_a_volume_keeps_the_one_in_its_copy(self):
        copy = dict(item('0', 0x100, 'volume-copy base=1100h relocated=0'), header=0x10, body=0x1F0, tail=0)
        known = item('0.0', 0x180, covers(1, 0, 0x80), stores(1))
        for start, expected in ((0x1180, []), (0x119F, []), (0x11A0, [('0.0', [(0x180, 0x1A0)])])):
            self.check(expected, copy, known, item('1', 0x3000, covers(2, start, 0x10)))

    def test_what_covers_a_hash_in_a_boot_block_keeps_the_one_in_the_other_block(self):
        top = 'file emptyByte=FFh guid=1BA0062E-C779-4582-8566-336AE8F78F09'
        ends = [dict(item(path, end - 0x40, top), header=0x18, body=0x28, tail=0)
                for path, end in (('5', 0x1800), ('6', 0x2000))]
        # Blocks of 800h bytes end at 1800h and 2000h
        for place, start, is_kept in ((0x1100, 0x1900, True), (0x1900, 0x1100, True), (0x1100, 0x1920, False),
                                      (0xF00, 0x1700, False), (0xFF0, 0x17F0, False), (0x1000, 0x1800, True)):
            expected = [] if is_kept else [('0', [(place, place + 0x20)])]
            self.check(expected, *ends, item('0', place, covers(1, 0, 0x80), stores(1)),
                       item('1', 0x3000, covers(2, start, 0x10)))

    def test_a_hash_under_one_that_can_be_made_anew_is_one_too(self):
        self.check([('1', [(0x300, 0x314)]), ('0', [(0x100, 0x120)])],
                   item('0', 0x100, covers(1, 0, 0x80), stores(1)),
                   item('1', 0x300, covers(2, 0x100, 0x100), stores(2, algorithm='4')))
        # Two that cover each other are none
        self.check([], item('0', 0x100, covers(1, 0x300, 0x80), stores(1)),
                   item('1', 0x300, covers(2, 0x100, 0x80), stores(2)))

    def test_the_hashes_of_one_entry_belong_together(self):
        found = self.check([('0', [(0x100, 0x120), (0x120, 0x150)])],
                           item('0', 0x100, covers(1, 0, 0x80), stores(1), stores(1, 0x20, 'C')))
        self.assertTrue(found[0].is_over([(0x7F, 0x90)]))
        self.assertFalse(found[0].is_over([(0x80, 0x90)]))

    def test_what_covers_all_of_a_flash_descriptor_doesnt_keep_its_hash(self):
        descriptor = item('0', 0, covers(1, 0, 0x1000), stores(1, 0x320, form=2))
        found = [('0', [(0x320, 0x340)])]
        self.check(found, descriptor, item('1', 0x5000, covers(2, 0, 0x4000)))
        self.check([], descriptor, item('1', 0x5000, covers(2, 1, 0x4000)))
        self.check(found, descriptor, item('1', 0x5000, covers(2, 0x330, 0x4000), covers(2, 0, 0x330)))

    def test_the_backup_copy_of_a_descriptor_needs_the_same_change(self):
        main, backup = self.check([('0', [(0x320, 0x340)]), ('1', [(0x1320, 0x1340)])],
                                  item('0', 0, covers(1, 0, 0x1000), stores(1, 0x320, form=2)),
                                  item('1', 0x1000, stores(1, 0x320, form=2)))
        for changes, expected in (([(0xFFF, 0x1000)], (True, False)), ([(0x1FFF, 0x2000)], (False, False)),
                                  ([(0xFFF, 0x1000), (0x1FFF, 0x2000)], (True, True)),
                                  # Only one of them has its new hash yet
                                  ([(0x320, 0x340), (0xFFF, 0x1000), (0x1FFF, 0x2000)], (True, True)),
                                  ([(0xFFF, 0x1000), (0x1FFE, 0x2000)], (True, False))):
            self.assertEqual((main.is_over(changes), backup.is_over(changes)), expected)

    def test_an_entry_for_two_volumes_needs_the_same_change_in_both(self):
        found = self.check([('0', [(0x400, 0x420)])],
                           item('0', 0x400, covers(1, 0, 0x80), covers(2, 0x200, 0x80), stores(1), stores(2)))
        self.assertTrue(found[0].is_over([(0x10, 0x20), (0x210, 0x220)]))
        self.assertFalse(found[0].is_over([(0x10, 0x20)]))
        self.assertFalse(found[0].is_over([(0x10, 0x20), (0x211, 0x221)]))


if __name__ == '__main__':
    unittest.main()
