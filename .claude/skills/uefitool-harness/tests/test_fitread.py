"""Tests of fitread.py. Run: harness.py selftest"""
import os
import struct
import sys
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import fitread  # noqa: E402
import make_crafted  # noqa: E402

BODY = 0x1000  # Of the file with the updates, in each volume of these images
FIRST, SECOND, LARGER = (make_crafted.plain_update(*update)
                         for update in ((0x906EA, 0x400), (0x906EB, 0x400), (0x906EA, 0x800)))
ROOM = b'\xff' * 0x800


def image(body, offsets):
    return make_crafted.volume_with_updates(body, offsets)


class Reading(unittest.TestCase):
    def test_a_fit_is_found_by_its_pointer_and_its_entries_lead_to_the_updates(self):
        for prefix in (b'', b'\x11' * 0x810):  # As behind the header of a capsule
            data = prefix + image(FIRST + SECOND + ROOM, [0, 0x400])
            fit, = fitread.fits_of(data)
            self.assertEqual((fit.top, fit.swap), (len(data), 0))
            self.assertEqual([(e.type, e.offset) for e in fit.entries],
                             [(1, len(prefix) + BODY), (1, len(prefix) + BODY + 0x400)])

    def test_data_behind_the_last_block_changes_nothing(self):  # Such as the signature of a capsule
        data = image(FIRST + ROOM, [0])
        fit, = fitread.fits_of(data + b'\x22' * 0x818)
        self.assertEqual((fit.top, fit.entries[0].offset), (len(data), BODY))

    def test_the_second_boot_block_is_read_as_after_a_top_swap(self):
        block = image(FIRST + SECOND + ROOM, [0, 0x400])
        data = block + block
        top, second = fitread.fits_of(data)
        self.assertEqual((top.top, top.swap, second.top, second.swap), (0x20000, 0, 0x10000, 0x10000))
        self.assertEqual([e.offset for e in top.entries], [0x10000 + BODY, 0x10000 + BODY + 0x400])
        self.assertEqual([e.offset for e in second.entries], [BODY, BODY + 0x400])

    def test_a_table_without_a_pointer_is_none(self):
        data = bytearray(image(FIRST + ROOM, [0]))
        struct.pack_into('<I', data, len(data) - 0x40, 0)
        self.assertEqual(fitread.fits_of(bytes(data)), [])
        self.assertEqual(fitread.fits_of(b'_FIT_   '), [])

    def test_zeros_in_front_of_a_table_are_no_pointer_to_it(self):
        data = bytearray(image(FIRST + ROOM, [0]))
        table = data.index(b'_FIT_   ')
        data[table - 0x60:table] = bytes(0x60)
        self.assertEqual([fit.top for fit in fitread.fits_of(bytes(data))], [len(data)])

    def test_a_number_that_looks_like_another_pointer_gives_no_second_table(self):
        data = bytearray(image(FIRST + ROOM, [0]))
        table, place = data.index(b'_FIT_   '), 0x8000
        struct.pack_into('<I', data, place, 2 ** 32 - 0x40 - (place - table))
        self.assertEqual([fit.top for fit in fitread.fits_of(bytes(data))], [len(data)])

    def test_an_address_outside_of_the_image_has_no_offset(self):
        data = bytearray(image(FIRST + ROOM, [0]))
        entry = data.index(b'_FIT_   ') + 16
        struct.pack_into('<Q', data, entry, 0xFF000000)
        self.assertIsNone(fitread.fits_of(bytes(data))[0].entries[0].offset)

    def test_the_size_of_an_update_is_the_one_it_states(self):
        self.assertEqual(fitread.update_size(FIRST + SECOND, 0), 0x400)
        self.assertEqual(fitread.update_size(FIRST + SECOND, 0x400), 0x400)
        self.assertEqual(fitread.update_size(ROOM, 0), 0)
        self.assertEqual(fitread.update_size(FIRST, len(FIRST) - 4), 0)


class Sizes(unittest.TestCase):
    def test_all_sums_of_an_update_of_another_size_are_right(self):
        old = make_crafted.microcode_update(0x800 - 48 - 20 - 3 * 12, 3)  # With three extended signatures
        self.assertEqual(len(old), 0x800)
        for change in (0x400, -0x400):
            new = fitread.resized(old, change)
            words = struct.unpack('<%dI' % (len(new) // 4), new)
            self.assertEqual((len(new), words[8]), (0x800 + change, 0x800 + change))
            self.assertEqual(sum(words) % 2 ** 32, 0)
            table = words[12 + words[7] // 4:]
            self.assertEqual((len(table), table[0], sum(table) % 2 ** 32), (14, 3, 0))
            for signature, platforms, checksum in (table[5:8], table[8:11], table[11:]):
                alone = (*words[:3], signature, checksum, words[5], platforms, *words[7:12 + words[7] // 4])
                self.assertEqual(sum(alone) % 2 ** 32, 0)

    def test_an_update_that_states_no_sizes_gets_them(self):
        old = bytearray(make_crafted.plain_update(0x6A0, 0x800))
        struct.pack_into('<II', old, 28, 0, 0)
        new = fitread.resized(bytes(old), 0x400)
        self.assertEqual((len(new), struct.unpack_from('<II', new, 28)), (0xC00, (0xBD0, 0xC00)))
        self.assertIsNone(fitread.resized(FIRST, -0x400))


class Changes(unittest.TestCase):
    def setUp(self):
        self.old = image(FIRST + SECOND + ROOM, [0, 0x400, 0x1000])

    def wrong(self, new, update=LARGER):
        return fitread.wrong_after(self.old, new, BODY, update)

    def test_entries_that_follow_their_updates_are_right(self):
        self.assertEqual(self.wrong(image(LARGER + SECOND + ROOM[:0x400], [0, 0x800, 0x1000])), [])
        self.assertEqual(self.wrong(self.old, FIRST), [])

    def test_an_old_address_is_found(self):
        found = self.wrong(image(LARGER + SECOND + ROOM[:0x400], [0, 0x400, 0x1000]))
        self.assertEqual(found, ['entry 2 of the FIT at %Xh leads to other bytes'
                                 % self.old.index(b'_FIT_   ')])

    def test_the_new_update_has_to_be_there(self):
        self.assertEqual(len(self.wrong(self.old)), 1)

    def test_an_empty_place_has_to_stay_one(self):
        found = self.wrong(image(LARGER + ROOM[:0x400] + SECOND, [0, 0xC00, 0xC00]))
        self.assertEqual(len(found), 1)
        self.assertIn('entry 3', found[0])

    def test_a_wrong_checksum_and_a_table_that_is_gone_are_found(self):
        new = bytearray(image(LARGER + SECOND + ROOM[:0x400], [0, 0x800, 0x1000]))
        fit = new.index(b'_FIT_   ')
        new[fit + 14] = 0x80
        self.assertEqual(self.wrong(bytes(new)), ['the checksum of the FIT at %Xh is wrong' % fit])
        new[fit] = 0
        self.assertEqual(self.wrong(bytes(new)), ['the FIT at %Xh is gone' % fit])

    def test_the_fit_of_a_copy_leads_to_the_updates_of_the_copy(self):
        table = self.old.index(b'_FIT_   ')
        wrong = ['entry 2 of the FIT at %Xh leads to other bytes' % table]
        new = image(LARGER + SECOND + ROOM[:0x400], [0, 0x800, 0x1000])
        # The copy with new addresses for its old updates, and with old addresses for its new ones
        new_table = self.old[:table] + new[table:table + 0x40] + self.old[table + 0x40:]
        old_table = new[:table] + self.old[table:table + 0x40] + new[table + 0x40:]
        for end in (b'', bytes(0x40)):  # Most copies have no pointer at their own end
            with self.subTest(has_pointer=not end):
                def both(copy, original):
                    return copy[:len(copy) - len(end)] + end + b'\xff' * 0x20000 + original

                old, main = both(self.old, self.old), 0x30000 + BODY
                self.assertEqual(fitread.wrong_after(old, both(self.old, new), main, LARGER), [])
                self.assertEqual(fitread.wrong_after(old, both(new, self.old), BODY, LARGER), [])
                self.assertEqual(fitread.wrong_after(old, both(new_table, new), main, LARGER), wrong)
                self.assertEqual(fitread.wrong_after(old, both(old_table, self.old), BODY, LARGER), wrong)

    def test_a_copy_of_the_table_alone_leads_to_the_same_updates(self):
        new = image(LARGER + SECOND + ROOM[:0x400], [0, 0x800, 0x1000])
        table = self.old.index(b'_FIT_   ')
        old_table, new_table = self.old[table:table + 0x40], new[table:table + 0x40]
        room = b'\xff' * 0xFC0
        self.assertEqual(fitread.wrong_after(old_table + room + self.old, new_table + room + new,
                                             0x1000 + BODY, LARGER), [])
        self.assertEqual(fitread.wrong_after(old_table + room + self.old, old_table + room + new,
                                             0x1000 + BODY, LARGER),
                         ['entry 2 of the FIT at 0h leads to other bytes'])


if __name__ == '__main__':
    unittest.main()
