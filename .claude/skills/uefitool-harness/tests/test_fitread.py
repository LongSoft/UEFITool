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


class Counts(unittest.TestCase):
    """More or fewer updates, and with them entries of the table"""
    ADDED = make_crafted.plain_update(0x906ED, 0x400)

    def setUp(self):
        self.old = image(FIRST + SECOND + ROOM, [0, 0x400])
        self.table = self.old.index(b'_FIT_   ')
        self.name = 'FIT at %Xh' % self.table

    def wrong(self, new, added=ADDED, old=None):
        return fitread.wrong_with_other_count(old or self.old, new, BODY, added)

    def test_a_new_entry_beside_the_old_one_leads_to_the_new_update(self):
        body = FIRST + self.ADDED + SECOND + ROOM[:0x400]
        self.assertEqual(self.wrong(image(body, [0, 0x400, 0x800])), [])
        # Behind the wrong entry, with the address of the old update, and without a new entry
        for offsets, text in (([0, 0x800, 0x400], 'entry 2 of the %s leads to other bytes'),
                              ([0, 0, 0x800], 'entry 2 of the %s leads to other bytes'),
                              ([0, 0x800], 'the %s has 2 entries instead of 3')):
            with self.subTest(offsets=offsets):
                self.assertIn(text % self.name, self.wrong(image(body, offsets)))

    def test_the_entry_of_a_removed_update_is_gone(self):
        body = SECOND + ROOM + ROOM[:0x400]
        self.assertEqual(self.wrong(image(body, [0]), None), [])
        self.assertEqual(self.wrong(image(body, [0, 0x400]), None),
                         ['the %s has 2 entries instead of 1' % self.name])
        self.assertEqual(self.wrong(image(FIRST + ROOM + ROOM[:0x400], [0]), None),
                         ['entry 1 of the %s leads to other bytes' % self.name])

    def test_a_new_update_at_a_listed_empty_place_needs_no_entry(self):
        old = image(FIRST + SECOND + ROOM, [0, 0x400, 0xC00])
        new = image(FIRST + SECOND + ROOM[:0x400] + self.ADDED, [0, 0x400, 0xC00])
        self.assertEqual(self.wrong(new, old=old), [])
        self.assertEqual(self.wrong(new, SECOND, old), ['the %s has 3 entries instead of 4' % self.name])

    def test_an_unused_entry_makes_room_and_the_others_keep_their_order(self):
        def with_unused(data, number):
            out, at = bytearray(data), self.table + number * 16
            out[at:at + 16] = bytes(14) + b'\x7f\0'
            return bytes(out)
        old = with_unused(image(FIRST + SECOND + ROOM, [0, 0x400, 0]), 3)
        body = FIRST + self.ADDED + SECOND + ROOM[:0x400]
        self.assertEqual(self.wrong(image(body, [0, 0x400, 0x800]), old=old), [])
        self.assertEqual(self.wrong(with_unused(image(body, [0, 0x400, 0x800, 0]), 4), old=old),
                         ['the %s has 4 entries instead of 3' % self.name])

    def test_a_new_entry_states_a_size_only_if_the_one_beside_it_does(self):
        def with_sizes(data, sizes):
            out = bytearray(data)
            for number, size in enumerate(sizes, 1):
                out[self.table + number * 16 + 8] = size
            return bytes(out)
        body = FIRST + self.ADDED + SECOND + ROOM[:0x400]
        old, new = with_sizes(self.old, (0x40, 0x40)), image(body, [0, 0x400, 0x800])
        self.assertEqual(self.wrong(with_sizes(new, (0x40, 0x40, 0x40)), old=old), [])
        text = ['the new entry 2 of the %s states a wrong size' % self.name]
        self.assertEqual(self.wrong(with_sizes(new, (0x40, 0, 0x40)), old=old), text)
        self.assertEqual(self.wrong(with_sizes(new, (0, 0x40, 0))), text)

    def test_a_table_that_grows_over_data_is_found(self):
        old = bytearray(self.old)
        old[self.table + 3 * 16] = 0x55
        new = image(FIRST + self.ADDED + SECOND + ROOM[:0x400], [0, 0x400, 0x800])
        self.assertEqual(self.wrong(new, old=bytes(old)), ['the %s grew over data' % self.name])

    def test_the_table_of_a_copy_follows_only_its_own_updates(self):
        room = b'\xff' * 0x20000
        new = image(FIRST + self.ADDED + SECOND + ROOM[:0x400], [0, 0x400, 0x800])
        without_pointer = self.old[:-0x40] + bytes(0x40)
        main = 0x30000 + BODY
        self.assertEqual(fitread.wrong_with_other_count(without_pointer + room + self.old,
                                                        without_pointer + room + new, main, self.ADDED), [])
        self.assertEqual(len(fitread.wrong_with_other_count(without_pointer + room + self.old,
                                                            new[:-0x40] + bytes(0x40) + room + new, main,
                                                            self.ADDED)), 1)

    def test_a_checksum_stays_wrong_only_if_it_is_as_wrong_as_it_was(self):
        checksum = self.table + 15

        def table(data, count, error, reserved=0, marked=()):
            """An image whose table has a checksum that is wrong by so much, and a reserved byte in some entries"""
            out = bytearray(data)
            for number in marked:
                out[self.table + number * 16 + 11] = reserved
            out[self.table + 14] |= fitread.CHECKSUM_VALID
            out[checksum] = 0
            out[checksum] = (error - sum(out[self.table:self.table + (count + 1) * 16])) % 256
            return bytes(out)
        grown = image(FIRST + self.ADDED + SECOND + ROOM[:0x400], [0, 0x400, 0x800])
        text = ['the checksum of the %s is wrong' % self.name]
        # The new entry gives the checksum another right value, so one that was wrong has to be corrected
        value = (table(grown, 3, 0)[checksum] - table(self.old, 2, 0)[checksum]) % 256
        self.assertNotEqual(value, 0)
        self.assertEqual(self.wrong(table(grown, 3, 0), old=table(self.old, 2, 1)), [])
        self.assertEqual(self.wrong(table(grown, 3, 1), old=table(self.old, 2, 1)), text)
        # A reserved byte that the new entry has as well makes up for the difference: the right value is the same
        old, new = (self.old, 2), (grown, 3)
        right, wrong = (table(*old, error, value, [1]) for error in (0, 1))
        self.assertEqual(table(*new, 0, value, [1, 2])[checksum], right[checksum])
        self.assertEqual(self.wrong(table(*new, 0, value, [1, 2]), old=wrong), [])
        self.assertEqual(self.wrong(table(*new, 1, value, [1, 2]), old=wrong), [])
        self.assertEqual(self.wrong(table(*new, 2, value, [1, 2]), old=wrong), text)
        self.assertEqual(self.wrong(table(*new, 1, value, [1, 2]), old=right), text)

    def test_a_table_in_data_that_is_not_taken_apart_stays(self):
        table = self.old[self.table:self.table + 0x30]
        new = image(FIRST + self.ADDED + SECOND + ROOM[:0x400], [0, 0x400, 0x800])
        old_with, new_with = (table + b'\xff' * 0xFFD0 + i for i in (self.old, new))
        main = 0x10000 + BODY
        self.assertEqual(fitread.wrong_with_other_count(old_with, new_with, main, self.ADDED),
                         ['the FIT at 0h has 2 entries instead of 3'])
        shown = {0x10000 + self.table}
        self.assertEqual(fitread.wrong_with_other_count(old_with, new_with, main, self.ADDED, shown), [])


if __name__ == '__main__':
    unittest.main()
