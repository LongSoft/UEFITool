"""Tests of intel_bio.py. Run: harness.py selftest (uefitool-harness)"""
import hashlib
import lzma
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import intel_bio  # noqa: E402

TOP = 0x100000000
FLASH = 0x100000
ID = b'ABCDE10X.86A.0%d.2000.0101.1200'
MAIN, SPARE, MICROCODE = TOP - 0x60000, TOP - 0x40000, TOP - 0x80000
CEDARVIEW = TOP - 0x30000
DRIVER = '11111111'


def padded(data, alignment):
    return data + b'\xff' * (-len(data) % alignment)


def section(kind, data):
    return (len(data) + 4).to_bytes(3, 'little') + bytes((kind,)) + data


def packed(data):
    """A section packed with LZMA, as the updater keeps the parts of the ME region"""
    data = section(0x19, data)
    body = struct.pack('<IB', len(data), 2) + data[:4] + lzma.compress(data, format=lzma.FORMAT_ALONE)
    return section(intel_bio.SECTION_COMPRESSED, body)


def file(name, kind, contents):
    start = struct.pack('<I', int(name, 16)) + b'\0' * 12 + b'\0\0' + bytes((kind, 0))
    return start + (len(contents) + 24).to_bytes(3, 'little') + b'\xf8' + contents


def volume(files, size=None):
    data = b''.join(padded(entry, 8) for entry in files)
    size = size or len(data) + 72
    header = b'\0' * 32 + struct.pack('<Q', size) + b'_FVH' + b'\0' * 4 + struct.pack('<H', 72)
    return (header.ljust(72, b'\0') + data).ljust(size, b'\xff')


def linked(address, size, rest=b''):
    """A volume with one startup module, linked for its place when the volume is at the address"""
    place = 72 + 24 + 4
    module = b'VZ'.ljust(16, b'\0') + struct.pack('<Q', address + place) + rest
    return volume([file(DRIVER, 6, section(intel_bio.SECTION_TE, module))], size)


def boot_block(*addresses):
    return linked(TOP - 0x10000, 0x10000, b''.join(struct.pack('<I', address) for address in addresses))


def me_parts(partition=0x400):
    start = bytearray(b'\x5a' * 0x800)
    start[16:24] = b'$FPT' + struct.pack('<I', 2)
    start[48:60] = b'EFFS' + b'\0' * 4 + struct.pack('<I', 0x200)
    start[80:92] = b'FTPR' + b'\0' * 4 + struct.pack('<I', partition)
    return bytes(start), bytes(start[partition:]) + b'\x77' * 0x300


def update(version=2, boot=None, microcode=True, extra=(), damaged=False):
    """An update whose larger half is the one to use"""
    areas = (MICROCODE - 0x10000, MICROCODE - 1, MICROCODE, MICROCODE + 0xFFFF) if microcode else ()
    boot = boot or boot_block(MAIN, MAIN + 0x10000, *areas)
    main = linked(MAIN, 0x10000, ID % (100 + version))
    files = [file(intel_bio.BOOT, 2, section(0x17, boot)),
             file(intel_bio.MAIN[0], 2, section(0x17, linked(SPARE, 0x10000, ID % (100 + version)))),
             file(intel_bio.MAIN[1], 2, section(0x17, main)),
             file(intel_bio.DXE[1], 2, section(0x17, volume([], 0x3000))),
             file(intel_bio.RESET, 2, section(0x19, b'\xea' * 16))]
    if microcode:
        knows = bytes.fromhex(intel_bio.MICROCODE)[::-1] + struct.pack('<I', MICROCODE)
        files += [file(intel_bio.MICROCODE, 2, section(0x19, b'\x11' * 0x10000)),
                  file(DRIVER, intel_bio.FILE_DRIVER, section(0x10, knows))]
    halves = [volume([]), volume(files + list(extra))]
    outer = b''
    for half in halves:
        signature = b'signature' + hashlib.sha1(half).digest()
        if damaged:
            half = half[:-1] + b'\0'
        start = 20 + 4 + len(signature)
        body = b'\0' * 16 + struct.pack('<2H', start, 2) + signature + half
        outer += padded(file('22222222', 11, section(2, body)), 8)
    text = (ID % (100 + version)).decode().encode('utf-16-le')
    return intel_bio.CAPSULE.bytes_le + b'\0' * 64 + text + volume([outer])


def cedarview(*addresses):
    """The Cedarview microcode and the driver that writes it, which names the addresses"""
    named = b''.join(struct.pack('<I', address) for address in addresses)
    return [file(intel_bio.CEDARVIEW, 2, section(0x19, b'\x51' * 0x2C00)),
            file(intel_bio.CEDARVIEW_WRITER, intel_bio.FILE_DRIVER, section(0x10, named + b'\0\x10\0\0'))]


def dump(version=1, main=MAIN):
    """A flash image with a descriptor, an ME region of 1000h bytes, and data in all the rest"""
    image = bytearray(b'\xd0' * FLASH)
    image[0x10:0x18] = bytes.fromhex('5aa5f00f') + b'\0\0\x04\0'
    image[0x40:0x4C] = struct.pack('<6H', 0, 0, 2, 0xFF, 1, 1)
    old = linked(main, 0x10000, ID % (100 + version))
    place = main - TOP + FLASH
    image[place:place + len(old)] = old
    return bytes(image)


def place(address):
    return address - TOP + FLASH


class IntelBio(unittest.TestCase):
    def test_parts_go_where_the_update_says(self):
        image, lines = intel_bio.convert(update(), dump())
        self.assertEqual(len(image), FLASH)
        self.assertEqual(image[place(MAIN):][:0x10000], linked(MAIN, 0x10000, ID % 102))
        self.assertEqual(image[place(MAIN) + 0x10000:][:0x3000], volume([], 0x3000))
        self.assertEqual(image[place(MICROCODE):][:0x10000], b'\x11' * 0x10000)
        self.assertEqual(image[-0x10010:-0x10000], b'\xea' * 16)
        self.assertIn(b'VZ', image[-0x10000:])
        self.assertIn('main volume: replaced', '\n'.join(lines))

    def test_data_of_the_board_stays(self):
        image, _ = intel_bio.convert(update(), dump())
        self.assertEqual(image[:place(MICROCODE)], dump()[:place(MICROCODE)])
        self.assertEqual(image[place(MICROCODE) + 0x10000:place(MAIN)], b'\xd0' * 0x10000)

    def test_the_old_dxe_volume_is_erased(self):
        image, _ = intel_bio.convert(update(), dump())
        self.assertEqual(set(image[place(MAIN) + 0x13000:-0x10010]), {0xFF})

    def test_a_dump_of_another_layout_keeps_nothing_of_its_bios(self):
        image, lines = intel_bio.convert(update(), dump(main=MAIN - 0x10000))
        self.assertEqual(set(image[place(MICROCODE) + 0x10000:place(MAIN)]), {0xFF})
        self.assertEqual(image[:place(MICROCODE)], dump()[:place(MICROCODE)])
        self.assertIn('another layout', '\n'.join(lines))

    def test_an_update_without_a_microcode_area(self):
        image, _ = intel_bio.convert(update(microcode=False), dump())
        self.assertEqual(image[:place(MAIN)], dump()[:place(MAIN)])

    def test_the_first_dxe_volume_is_preferred(self):
        other = volume([], 0x4000)
        extra = [file(intel_bio.DXE[0], 2, section(0x17, other))]
        image, _ = intel_bio.convert(update(extra=extra), dump())
        self.assertEqual(image[place(MAIN) + 0x10000:][:0x4000], other)

    def test_the_me_region_is_written_only_when_asked_for(self):
        start, code = me_parts()
        extra = [file(intel_bio.ME_START, 2, packed(start)), file(intel_bio.ME_CODE, 2, packed(code))]
        kept, lines = intel_bio.convert(update(extra=extra), dump())
        self.assertEqual(kept[0x1000:0x2000], b'\xd0' * 0x1000)
        self.assertIn('ME region: kept', '\n'.join(lines))
        image, _ = intel_bio.convert(update(extra=extra), dump(), with_me=True)
        self.assertEqual(image[0x1000:0x2000], (start[:0x400] + code).ljust(0x1000, b'\xff'))

    def test_me_parts_that_do_not_fit_together_are_not_used(self):
        start, code = me_parts()
        extra = [file(intel_bio.ME_START, 2, packed(start)),
                 file(intel_bio.ME_CODE, 2, packed(b'\x66' + code[1:]))]
        _, lines = intel_bio.convert(update(extra=extra), dump(), with_me=True)
        self.assertIn('ME region: none in the update', '\n'.join(lines))

    def refused(self, reason, *args):
        with self.assertRaises(intel_bio.Refused) as raised:
            intel_bio.convert(*args)
        self.assertIn(reason, str(raised.exception))

    def test_a_damaged_update_is_refused(self):
        self.refused('damaged', update(damaged=True), dump())

    def test_something_else_is_refused(self):
        self.refused('not an Intel BIOS update', dump(), dump())
        self.refused('the dump has no BIOS ID', update(), b'\xff' * FLASH)

    def test_a_dump_of_another_board_is_refused(self):
        self.refused('the dump is of FGHIJ10X.86A', update(), dump().replace(b'ABCDE10X', b'FGHIJ10X'))

    def test_a_dump_with_data_behind_the_bios_is_refused(self):
        self.refused('does not end with the dump', update(), dump() + b'\xff' * 64)

    def test_addresses_the_boot_block_does_not_name_are_refused(self):
        self.refused('names 0 of the main volumes', update(boot=boot_block(MAIN + 0x10000)), dump())
        both = boot_block(MAIN, MAIN + 0x10000, SPARE, SPARE + 0x10000)
        self.refused('names 2 of the main volumes', update(boot=both), dump())
        self.refused('names 0 of the main volumes', update(boot=boot_block(MAIN)), dump())
        self.refused('0 places for the microcode', update(boot=boot_block(MAIN, MAIN + 0x10000)), dump())

    def test_the_main_volume_is_the_one_with_a_dxe_volume_behind_it(self):
        areas = (MICROCODE - 0x10000, MICROCODE - 1, MICROCODE, MICROCODE + 0xFFFF)
        image, _ = intel_bio.convert(update(boot=boot_block(SPARE, MAIN, MAIN + 0x10000, *areas)), dump())
        self.assertEqual(image[place(MAIN):][:0x10000], linked(MAIN, 0x10000, ID % 102))

    def test_a_dump_without_a_descriptor_is_all_bios(self):
        plain = b'\xd0' * 0x10 + b'\xff' * 4 + dump()[0x14:0x40] + b'\xd0' * 0x10 + dump()[0x50:]
        image, lines = intel_bio.convert(update(), plain)
        self.assertEqual(image[place(MAIN):][:0x10000], linked(MAIN, 0x10000, ID % 102))
        self.assertEqual(image[:place(MICROCODE)], plain[:place(MICROCODE)])
        self.assertIn('ME region: the dump has none', lines)

    def test_the_cedarview_microcode_goes_where_its_writer_says(self):
        image, lines = intel_bio.convert(update(extra=cedarview(CEDARVIEW)), dump())
        self.assertEqual(image[place(CEDARVIEW):][:0x2C00], b'\x51' * 0x2C00)
        self.assertTrue(any('Cedarview microcode' in line for line in lines))
        self.refused('2 places for the Cedarview microcode',
                     update(extra=cedarview(CEDARVIEW, CEDARVIEW + 0x1000)), dump())
        self.refused('0 places for the Cedarview microcode', update(extra=cedarview()), dump())

    def test_a_volume_linked_for_two_addresses_is_refused(self):
        starts = [b'VZ'.ljust(16, b'\0') + struct.pack('<Q', address) for address in (MAIN, SPARE)]
        modules = [file(DRIVER, 6, section(intel_bio.SECTION_TE, start)) for start in starts]
        self.refused('linked for 2 addresses', update(boot=volume(modules, 0x10000)), dump())

    def test_a_boot_block_elsewhere_is_refused(self):
        self.refused('does not end at 4 GB', update(boot=linked(TOP - 0x20000, 0x10000)), dump())

    def test_only_the_driver_that_writes_the_microcode_counts(self):
        other = file(DRIVER, intel_bio.FILE_DRIVER, section(0x10, struct.pack('<I', MICROCODE - 0x10000)))
        image, _ = intel_bio.convert(update(extra=[other]), dump())
        self.assertEqual(image[place(MICROCODE):][:0x10000], b'\x11' * 0x10000)

    def test_parts_outside_of_the_bios_region_are_refused(self):
        small = bytearray(dump())
        small[0x44:0x46] = struct.pack('<H', 0x90)
        self.refused('more than the BIOS region', update(), bytes(small))

    def test_parts_that_overlap_are_refused(self):
        large = [file(intel_bio.DXE[0], 2, section(0x17, volume([], 0x40000)))]
        self.refused('overlaps the part before it', update(extra=large), dump())

    def test_an_me_region_that_does_not_fit_is_refused(self):
        start, code = me_parts()
        extra = [file(intel_bio.ME_START, 2, packed(start)),
                 file(intel_bio.ME_CODE, 2, packed(code + b'\x77' * 0x1000))]
        self.refused('larger than the one of the dump', update(extra=extra), dump())


if __name__ == '__main__':
    unittest.main()
