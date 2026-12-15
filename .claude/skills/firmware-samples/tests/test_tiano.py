"""Tests of tiano.py. Run: harness.py selftest (uefitool-harness)"""
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import tiano  # noqa: E402

TEXT = (b'An item header, body and tail never change after it is created. ' * 3 + bytes(range(40)) + b'\xff' * 60
        + b'item header body tail')
# TEXT packed in each format by a packer that gives the same bytes as EDK2's
EFI11 = bytes.fromhex(
    '7800000039010000006c53b2b2337e00028002daf80f0a3dec05eaee9dd21c939b1230e223c2c0db06096006103bdc1aa9d03108'
    'd1fb470ea7e0138c29379872774789184ee480b8afaf1aa1bd848f42543dc3fdf952e64d9d3e851a54ea55ad5e0b166d5bb976f5'
    'fc187163c90c51e519b3e8d3ab5ecf3fb7d20f83fec6c000')
TIANO = bytes.fromhex(
    '7800000039010000006c53b2b2337e00028002daf80f0a3dec05eaee9dd21c939b1230e223c2c0db0604b003081dee0d54e81884'
    '68fda38753f009c6149bcc393ba3c48c2772405c57d78d50dec247a12a1ee1fefca97326ce9f428d2a752ad6af058b36addcbb7a'
    'fe0c38b1e48628f28cd9f469d5af679fdbe907c1ff636000')


class Tiano(unittest.TestCase):
    def test_a_stream_unpacks_in_its_format(self):
        self.assertEqual(tiano.unpack(EFI11, tiano.EFI11), TEXT)
        self.assertEqual(tiano.unpack(TIANO, tiano.TIANO), TEXT)

    def test_only_the_format_of_a_stream_reads_it(self):
        self.assertEqual(tiano.readings(EFI11), [('EFI 1.1', TEXT)])
        self.assertEqual(tiano.readings(TIANO), [('Tiano', TEXT)])

    def test_a_stream_shorter_than_its_header_says_is_damaged(self):
        with self.assertRaisesRegex(tiano.Damaged, 'shorter'):
            tiano.unpack(EFI11[:-1], tiano.EFI11)
        self.assertEqual(tiano.readings(EFI11[:6]), [])

    def test_codes_that_end_before_the_data_is_complete_are_damaged(self):
        longer = EFI11[:4] + struct.pack('<I', len(TEXT) + 100) + EFI11[8:]
        with self.assertRaises(tiano.Damaged):
            tiano.unpack(longer, tiano.EFI11)

    def test_a_block_without_symbols_is_damaged(self):
        empty = struct.pack('<II', 4, 10) + b'\0' * 4
        with self.assertRaisesRegex(tiano.Damaged, 'empty'):
            tiano.unpack(empty, tiano.TIANO)


if __name__ == '__main__':
    unittest.main()
