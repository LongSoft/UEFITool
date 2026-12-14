"""Tests of surface_capsule.py. Run: harness.py selftest (uefitool-harness)"""
import hashlib
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import surface_capsule  # noqa: E402

TOP = 0x100000000
STARTUP, OTHER, MICROCODE = 0x20000, 0x8000, 0x10000


def capsule(payload, signed=True):
    """An FMP capsule of one payload, behind a PKCS7 signature or none"""
    signature = struct.pack('<QIHH', 1, 0x20, 0x0200, 0x0EF1) + surface_capsule.PKCS7 + b'\xa5' * 8
    image = (signature if signed else b'') + payload
    header = struct.pack('<I', 2) + b'\0' * 20 + struct.pack('<I', len(image)) + b'\0' * 12
    body = struct.pack('<IHHQ', 1, 0, 1, 0x10) + header + image
    return surface_capsule.FMP + struct.pack('<3I', 0x1C, 0, 0x1C + len(body)) + body


def microcode():
    """An update at the start of its part, the rest blank"""
    header = struct.pack('<6I', 1, 0x10, 0x01012020, 0x306C3, 0, 1) + b'\x11' * 0x40
    return header.ljust(MICROCODE, b'\xff')


def startup(entries, records=b''):
    """A part that ends at 4 GB: records at 100h, a FIT at 1000h, and the pointer to it 40h before the end"""
    data = bytearray(b'\x90' * STARTUP)
    data[0x100:0x100 + len(records)] = records
    fit = b'_FIT_   ' + struct.pack('<I', len(entries) + 1) + b'\0' * 4
    for address, size, kind in entries:
        fit += struct.pack('<QI', address, size) + bytes((0, 1, kind, 0))
    data[0x1000:0x1000 + len(fit)] = fit
    data[STARTUP - 0x40:STARTUP - 0x3C] = struct.pack('<I', TOP - STARTUP + 0x1000)
    return bytes(data)


def bios(version, parts, tags=()):
    """The BIOS in parts, in the order given"""
    if version == 1:
        header = 8 + 8 * len(parts)
        offset, table = 0, b''
        for part in parts:
            table += struct.pack('<2I', offset, len(part))
            offset += len(part)
        start = b'UCUH' + bytes((1, header, 0, 0))
    else:
        offset, table = 8 + 12 * len(parts), b''
        for part, tag in zip(parts, tags):
            table += tag + struct.pack('<2I', offset, len(part))
            offset += len(part)
        start = b'UCUH' + bytes((2, 8, 0, len(parts)))
    return b'MSS1' + struct.pack('<3I', 0x10, 1, 0) + start + table + b''.join(parts)


class SurfaceCapsule(unittest.TestCase):
    other = b'\x22' * OTHER

    def hashed(self, *bases):
        digest = hashlib.sha256(self.other).digest()
        return b''.join(struct.pack('<2I', base, OTHER) + digest for base in bases)

    def test_each_part_goes_to_the_places_its_hash_and_the_fit_name(self):
        # The second place of the startup part is right below the first, and no table names it
        first, second, update = TOP - 0x50000, TOP - 0x60000, TOP - 0x70000
        part = startup([(update, 0, 1), (first, OTHER, 7), (second, OTHER, 7)], self.hashed(first))
        name, image = surface_capsule.unpack(capsule(bios(1, [part, self.other, microcode()])))
        self.assertEqual((name, len(image)), ('flash.bin', 0x70000))
        at = lambda address, size: image[address - update:address - update + size]
        self.assertEqual(at(TOP - STARTUP, STARTUP), part)
        self.assertEqual(at(TOP - 2 * STARTUP, STARTUP), part)
        self.assertEqual(at(first, OTHER), self.other)
        self.assertEqual(at(second, OTHER), self.other)
        self.assertEqual(at(update, MICROCODE), microcode())
        self.assertEqual(at(first + OTHER, OTHER), b'\xff' * OTHER)

    def test_the_second_layout_lists_copies_in_the_startup_part(self):
        first, second = TOP - 0x50000, TOP - 0x60000
        records = self.hashed(first) + b'\0' * 0x10
        for copy, base in ((0, first), (1, second)):
            records += struct.pack('<3I', copy, base, OTHER) + b'CDXE'
        part = startup([], records)
        body = bios(2, [part, self.other], (b'CPEI', b'CDXE'))
        name, image = surface_capsule.unpack(capsule(body, signed=False))
        self.assertEqual((name, len(image)), ('flash.bin', 0x60000))
        self.assertEqual(image[:OTHER], self.other)
        self.assertEqual(image[0x10000:0x10000 + OTHER], self.other)
        self.assertEqual(image[-STARTUP:], part)
        # Nothing names a second place of the startup part in this layout
        self.assertEqual(image[-2 * STARTUP:-STARTUP], b'\xff' * STARTUP)

    def test_a_part_without_a_place_or_over_another_is_an_error(self):
        with self.assertRaisesRegex(ValueError, 'no place known'):
            surface_capsule.unpack(capsule(bios(1, [startup([]), self.other])))
        with self.assertRaisesRegex(ValueError, 'overlap'):
            surface_capsule.unpack(capsule(bios(1, [startup([], self.hashed(TOP - STARTUP)), self.other])))
        with self.assertRaisesRegex(ValueError, 'runs past'):
            surface_capsule.unpack(capsule(bios(1, [startup([]), self.other])[:-1]))

    def test_an_me_image_comes_out_whole_and_other_firmware_not_at_all(self):
        head = b'MSS1' + struct.pack('<3I', 0x10, 1, 0)
        region = b'\0' * 0x10 + b'$FPT' + b'\x33' * 0x100
        self.assertEqual(surface_capsule.unpack(capsule(head + region)), ('me.bin', region))
        self.assertIsNone(surface_capsule.unpack(capsule(head + b'\x44' * 0x100)))
        self.assertIsNone(surface_capsule.unpack(capsule(b'\x44' * 0x100)))
        self.assertIsNone(surface_capsule.unpack(b'\xff' * 0x100))
        self.assertIsNone(surface_capsule.unpack(capsule(head + region)[:-0x80]))


if __name__ == '__main__':
    unittest.main()
