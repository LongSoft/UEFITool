"""Tests of cbfsread.py: python3 -I -m unittest discover -s .claude/skills/uefitool-harness/tests"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import cbfsread, snapread

# A file system of 1000h bytes at 10000h: a packed file, one that stays, an empty one, a payload, and a second part
# behind another item, which only has an empty file
SYSTEM = '''## tree
[0] Image / Raw | Image
  offset=0h base=0h compressed=0
  header=0 body=20000h tail=0
[0.0] CBFS /  | CBFS | COREBOOT
  offset=10000h base=10000h compressed=0
  header=0 body=1000h tail=0
[0.0.0] CBFS file / FSP | CBFS file | fspm.bin
  offset=0h base=10000h compressed=1
  header=40h body=1B0h tail=10h uncompressed=1000h
[0.0.0.0] Volume / FFSv2 | Volume
  offset=40h base=- compressed=1
  header=48h body=FB8h tail=0
[0.0.1] CBFS file / Raw | CBFS file | config
  offset=200h base=10200h compressed=0
  header=40h body=40h tail=0
[0.0.2] CBFS file / Empty | CBFS file
  offset=280h base=10280h compressed=0
  header=1Ch body=564h tail=0
[0.0.3] CBFS file / Payload | CBFS file | payload
  offset=800h base=10800h compressed=0
  header=70h body=780h tail=10h
[0.0.3.0] CBFS payload segment / Code | CBFS payload segment
  offset=70h base=10870h compressed=1
  header=0 body=780h tail=0 uncompressed=2000h
[0.0.3.0.0] Volume / FFSv2 | Volume
  offset=0h base=- compressed=1
  header=48h body=1FB8h tail=0
[0.1] PSP file / PSP directory | PSP file
  offset=11000h base=11000h compressed=0
  header=0 body=1000h tail=0
[0.2] CBFS /  | CBFS | COREBOOT
  offset=12000h base=12000h compressed=0
  header=0 body=400h tail=0
[0.2.0] CBFS file / Empty | CBFS file
  offset=0h base=12000h compressed=0
  header=1Ch body=3E4h tail=0
## messages
'''
CAUSE = ', as [0.0.0.0] changed'
IN_PAYLOAD = ', as [0.0.3.0.0] changed'


def read(*lines, changed=('0.0.0.0', '0.0.3.0.0')):
    return cbfsread.Moves(snapread.parse(SYSTEM), lines, changed)


class Moves(unittest.TestCase):
    def explains(self, *lines):
        moves = read(*lines)
        self.assertEqual(moves.found, [])
        self.assertEqual(moves.lines, set(lines))
        return sorted(moves.places)

    def finds(self, text, *lines, **options):
        found = read(*lines, **options).found
        self.assertTrue(any(text in line for line in found), found)

    def test_a_file_that_gets_smaller_in_its_last_bytes_leaves_no_empty_file(self):
        places = self.explains('[0.0.0] Data size: 1A0h, was 1B0h' + CAUSE)
        # Its data size, and its data up to the next file
        self.assertEqual(places, [(0x10008, 0x1000C), (0x10040, 0x10200)])

    def test_a_file_that_gets_smaller_leaves_an_empty_file_behind_it(self):
        places = self.explains('[0.0.0] Data size: 100h, was 1B0h' + CAUSE,
                               '[0.0] Has an empty file of C0h bytes at 140h now' + CAUSE)
        self.assertEqual(places, [(0x10008, 0x1000C), (0x10040, 0x10200)])

    def test_a_header_in_front_of_the_data_counts_to_their_size(self):
        lines = ['[0.0.3] Data size: 7B8h, was 7B0h' + IN_PAYLOAD]
        for subtype, expected in (('Payload', []), ('Stage (old)', []), ('Stage', lines), ('Raw', lines)):
            tree = snapread.parse(SYSTEM.replace('/ Payload |', '/ %s |' % subtype))
            self.assertEqual(cbfsread.Moves(tree, lines, ['0.0.3.0.0']).found, expected, subtype)

    def test_room_that_nothing_accounts_for_is_found(self):
        self.finds('[0.0] nothing is in the 80h bytes at 140h now',
                   '[0.0.0] Data size: 100h, was 1B0h' + CAUSE,
                   '[0.0] Has an empty file of 40h bytes at 1C0h now' + CAUSE)
        self.finds('[0.0] nothing is in the C0h bytes at 140h now', '[0.0.0] Data size: 100h, was 1B0h' + CAUSE)

    def test_a_file_that_grows_has_to_move(self):
        self.finds('fspm.bin at 0h ends in config', '[0.0.0] Data size: 1F0h, was 1B0h' + CAUSE)
        places = self.explains('[0.0.0] Data size: 1F0h, was 1B0h' + CAUSE,
                               '[0.0.0] Moved from 0h to 280h' + CAUSE,
                               '[0.0] Has an empty file of 200h bytes at 0h now' + CAUSE,
                               '[0.0] Has an empty file of 340h bytes at 4C0h now' + CAUSE)
        self.assertEqual(places, [(0x10000, 0x10200), (0x10280, 0x10800)])

    def test_a_file_can_move_to_another_part_of_its_file_system(self):
        places = self.explains('[0.0.0] Data size: 1F0h, was 1B0h' + CAUSE,
                               '[0.0.0] Moved from 0h to 0h of the part at 12000h' + CAUSE,
                               '[0.0] Has an empty file of 200h bytes at 0h now' + CAUSE,
                               '[0.2] Has an empty file of 1C0h bytes at 240h now' + CAUSE)
        self.assertEqual(places, [(0x10000, 0x10200), (0x12000, 0x12400)])
        self.finds('Moved from 0h to 0h of the part at 13000h',
                   '[0.0.0] Moved from 0h to 0h of the part at 13000h' + CAUSE)

    def test_a_place_between_the_boundaries_is_found(self):
        self.finds('fspm.bin at 290h is between two boundaries', '[0.0.0] Moved from 0h to 290h' + CAUSE,
                   '[0.0] Has an empty file of 200h bytes at 0h now' + CAUSE)

    def test_two_files_at_one_place_are_found(self):
        self.finds('fspm.bin at 280h ends in empty file',
                   '[0.0.0] Moved from 0h to 280h' + CAUSE,
                   '[0.0] Has an empty file of 200h bytes at 0h now' + CAUSE,
                   '[0.0] Has an empty file of 540h bytes at 2C0h now' + CAUSE)

    def test_a_segment_of_another_size_changes_its_entry_and_its_file(self):
        places = self.explains(
            '[0.0.3.0] Segment: 770h bytes at 38h, was 780h at 38h' + IN_PAYLOAD,
            '[0.0.3] Data size: 7A8h, was 7B8h' + IN_PAYLOAD)
        self.assertEqual(places, [(0x10808, 0x1080C), (0x10838, 0x11000)])
        self.finds('[0.0.3.0] Segment: 770h bytes',
                   '[0.0.3.0] Segment: 770h bytes at 38h, was 790h at 38h' + IN_PAYLOAD)
        self.finds('[0.0.3.0] Segment: 770h bytes',
                   '[0.0.3.0] Segment: 770h bytes at 38h, was 780h at 48h' + IN_PAYLOAD,
                   '[0.0.3] Data size: 7A8h, was 7B8h' + IN_PAYLOAD)

    def test_sizes_and_places_that_the_file_didnt_have_are_found(self):
        self.finds('[0.0.0] Data size', '[0.0.0] Data size: 1A0h, was 1C0h' + CAUSE)
        self.finds('[0.0.0] Moved', '[0.0.0] Moved from 40h to 280h' + CAUSE)

    def test_a_line_names_a_change_in_its_file_system(self):
        self.finds('[0.0.0] Data size', '[0.0.0] Data size: 1A0h, was 1B0h, as [0.0.1] changed')
        self.finds('[0.0.0] Data size', '[0.0.0] Data size: 1A0h, was 1B0h')
        self.finds('[0.0.0] Data size', '[0.0.0] Data size: 1A0h, was 1B0h' + IN_PAYLOAD)

    def test_lines_about_other_items_are_left_to_others(self):
        moves = read('[0.0.1] Body replaced', '[0.1] Moved from 0h to 40h' + CAUSE)
        self.assertEqual((moves.lines, moves.found, moves.places), (set(), [], []))


if __name__ == '__main__':
    unittest.main()
