"""Tests of intel_bio.py. Run: harness.py selftest (uefitool-harness)"""
import hashlib
import lzma
import os
import struct
import sys
import unittest
import uuid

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


def te(header, rest=b'', stripped=0):
    """A TE image whose header lies at the address. Without a stripped size, the image base is that address;
    with one, it is the base of the PE32 image it was made from, so the header lies at the adjusted base"""
    base = header + 0x28 - stripped if stripped else header
    return b'VZ' + b'\0' * 4 + struct.pack('<H', stripped) + b'\0' * 8 + struct.pack('<Q', base) + rest


def linked(address, size, rest=b'', stripped=(0,)):
    """A volume with a startup module for each stripped size, linked for its place when the volume is at the
    address"""
    modules, place = [], address + 72
    for size_stripped in stripped:
        entry = file(DRIVER, 6, section(intel_bio.SECTION_TE, te(place + 24 + 4, rest, size_stripped)))
        modules.append(entry)
        place += len(padded(entry, 8))
    return volume(modules, size)


ADJUSTED = (0x1C8, 0x1D0)  # Stripped sizes of TE images at their adjusted base


def boot_block(*addresses, stripped=(0,)):
    return linked(TOP - 0x10000, 0x10000, b''.join(struct.pack('<I', address) for address in addresses), stripped)


def me_parts(partition=0x400):
    start = bytearray(b'\x5a' * 0x800)
    start[16:24] = b'$FPT' + struct.pack('<I', 2)
    start[48:60] = b'EFFS' + b'\0' * 4 + struct.pack('<I', 0x200)
    start[80:92] = b'FTPR' + b'\0' * 4 + struct.pack('<I', partition)
    return bytes(start), bytes(start[partition:]) + b'\x77' * 0x300


def update(version=2, boot=None, microcode=True, extra=(), damaged=False, stripped=(0,), leave_out=()):
    """An update whose larger half is the one to use"""
    areas = (MICROCODE - 0x10000, MICROCODE - 1, MICROCODE, MICROCODE + 0xFFFF) if microcode else ()
    boot = boot or boot_block(MAIN, MAIN + 0x10000, *areas, stripped=stripped)
    main = linked(MAIN, 0x10000, ID % (100 + version), stripped)
    files = [file(intel_bio.BOOT, 2, section(0x17, boot)),
             file(intel_bio.MAIN[0], 2, section(0x17, linked(SPARE, 0x10000, ID % (100 + version), stripped))),
             file(intel_bio.MAIN[1], 2, section(0x17, main)),
             file(intel_bio.DXE[1], 2, section(0x17, volume([], 0x3000))),
             file(intel_bio.RESET, 2, section(0x19, b'\xea' * 16))]
    if microcode:
        knows = bytes.fromhex(intel_bio.MICROCODE)[::-1] + struct.pack('<I', MICROCODE)
        files += [file(intel_bio.MICROCODE, 2, section(0x19, b'\x11' * 0x10000)),
                  file(DRIVER, intel_bio.FILE_DRIVER, section(0x10, knows))]
    left_out = [struct.pack('<I', int(name, 16)) for name in leave_out]
    files = [entry for entry in files if entry[:4] not in left_out]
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


# The areas of the ROM layout in the newer updates: boot block, DXE volume, main volume, a volume without
# startup modules, and the board's own data
AREAS = [(TOP - 0x10000, 0x10000), (TOP - 0x30000, 0x20000), (TOP - 0x40000, 0x10000), (TOP - 0x48000, 0x8000),
         (TOP - 0x58000, 0x10000)]
BOOT_AREA, DXE_AREA, MAIN_AREA, PLAIN_AREA, BOARD_AREA = (address for address, _ in AREAS)
BIOS_START = 0x2000  # Of the BIOS region of dump()


def pe32(header, rest=b''):
    """A PE32 image linked for the address"""
    image = bytearray(0x80)
    image[:2] = b'MZ'
    image[0x3C:0x40] = struct.pack('<I', 0x40)
    image[0x40:0x44] = b'PE\0\0'
    image[0x58:0x5A] = struct.pack('<H', 0x10B)
    image[0x74:0x78] = struct.pack('<I', header)
    return bytes(image) + rest


def pe32_linked(address, size, rest=b''):
    """A volume with one PE32 image, linked for its place when the volume is at the address"""
    return volume([file(DRIVER, 6, section(intel_bio.SECTION_PE32, pe32(address + 72 + 24 + 4, rest)))], size)


def layout_boot(areas, marker, stripped=0, kind=intel_bio.SECTION_TE):
    """A boot block linked for the end of the flash, with a ROM layout of the areas"""
    entries = b''.join(struct.pack('<QIIII', address, place(address) - BIOS_START, size, 0, 0)
                       for address, size in areas)
    layout = section(0x18, intel_bio.ROM_LAYOUT.bytes_le + entries + b'\0' * 24)
    header = BOOT_AREA + 72 + 24 + 4
    module = te(header, marker, stripped) if kind == intel_bio.SECTION_TE else pe32(header, marker)
    return volume([file(DRIVER, 6, section(kind, module)), file('0dca793a', 2, layout)], 0x10000)


def raw(name, data):
    return file(name, 1, data)


def literal_stream(data):
    """An EFI 1.1 stream that holds every byte in a code of 8 bits"""
    bits = ''
    for start in range(0, len(data), 0xFFFF):
        block = data[start:start + 0xFFFF]
        # Number of symbols; a code for code lengths of only the value for 8; 256 symbol lengths; a code for
        # distances of only distance 0, which no symbol uses
        bits += format(len(block), '016b') + format(0, '05b') + format(10, '05b') + format(256, '09b')
        bits += format(0, '04b') * 2 + ''.join(format(byte, '08b') for byte in block)
    bits += '0' * (-len(bits) % 8 + 8)
    return struct.pack('<II', len(bits) // 8, len(data)) + int(bits, 2).to_bytes(len(bits) // 8, 'big')


def efi_packed(name, data):
    """A file of the data in a section packed with EFI compression, as the updates of NUCs keep their parts"""
    inner = section(0x19, data)
    body = struct.pack('<IB', len(inner), 1) + literal_stream(inner)
    return file(name, 2, section(intel_bio.SECTION_COMPRESSED, body))


NAMED = '764d41ac-0000-0000-0000-000000000001'


def named(name, files, size):
    """A volume with a name in its extended header, which a pad file holds"""
    data = bytearray(volume([file('ffffffff', 0xF0, uuid.UUID(name).bytes_le + struct.pack('<I', 0x14))] + files,
                            size))
    data[52:54] = struct.pack('<H', 72 + 24)
    return bytes(data)


def roml_boot(areas, marker):
    """A boot block with a table of the areas that names the volume of each, and ends with an entry for the
    whole BIOS region"""
    entries = b''
    for area in areas + [(TOP - FLASH + BIOS_START, FLASH - BIOS_START)]:
        name = uuid.UUID(area[2]).bytes_le if len(area) > 2 else b'\0' * 16
        entries += name + struct.pack('<QIIII', area[0], place(area[0]) - BIOS_START, area[1], 0, 0)
    table = b'ROML' + struct.pack('<3I', 1, 0x28, len(areas) + 1) + entries
    module = file(DRIVER, 6, section(intel_bio.SECTION_TE, te(BOOT_AREA + 72 + 24 + 4, marker)))
    return volume([module, file('12345678', 2, section(0x19, table))], 0x10000)


def layout_parts(version=2, areas=AREAS, pack=raw, boot=layout_boot):
    return [pack(intel_bio.BOOT, boot(areas, b'%d' % version)),
            pack('5ba2dcf0', linked(MAIN_AREA, 0x10000, ID % (100 + version))),
            pack('adb9c28d', linked(DXE_AREA, 0x10000, ID % (100 + version))),
            raw('a90af0b1', pe32_linked(DXE_AREA, 0x20000)),
            pack('1150e536', volume([], 0x8000)),
            file(DRIVER, intel_bio.FILE_DRIVER, section(0x10, b'updater'))]


def layout_update(parts=None):
    """An update with a ROM layout: a volume of the parts in a GUID-defined section, and a signature"""
    inner = volume(layout_parts() if parts is None else parts)
    body = b'\x98\x07\x40\x24'.ljust(16, b'\0') + struct.pack('<2H', 24, 0) + inner
    outer = volume([file(intel_bio.PARTS, 11, section(2, body)), file('8cb42898', 1, b'\x53' * 0x100)])
    return intel_bio.LAYOUT_CAPSULE.bytes_le + struct.pack('<4I', 0x20, 0, len(outer) + 0x20, 0) + outer


def layout_dump(version=1, areas=AREAS, boot=layout_boot):
    """dump() with an older BIOS in the areas of a ROM layout"""
    image = bytearray(dump(version, MAIN_AREA))
    image[place(BOOT_AREA):] = boot(areas, b'%d' % version)
    return bytes(image)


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

    def test_te_images_at_their_adjusted_base(self):
        image, _ = intel_bio.convert(update(stripped=ADJUSTED), dump())
        self.assertEqual(image[place(MAIN):][:0x10000], linked(MAIN, 0x10000, ID % 102, ADJUSTED))

    def test_one_copy_of_the_main_volume_is_enough(self):
        image, _ = intel_bio.convert(update(leave_out=(intel_bio.MAIN[0],)), dump())
        self.assertEqual(image[place(MAIN):][:0x10000], linked(MAIN, 0x10000, ID % 102))

    def test_an_update_without_a_part_or_a_volume_is_refused(self):
        self.refused('the update has no reset vector', update(leave_out=(intel_bio.RESET,)), dump())
        self.refused('the update has no volume', intel_bio.CAPSULE.bytes_le + b'\0' * 0x100, dump())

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

    def test_an_update_with_a_rom_layout_puts_each_part_in_its_area(self):
        image, lines = intel_bio.convert(layout_update(), layout_dump())
        self.assertEqual(len(image), FLASH)
        self.assertEqual(image[place(BOOT_AREA):], layout_boot(AREAS, b'2'))
        self.assertEqual(image[place(MAIN_AREA):][:0x10000], linked(MAIN_AREA, 0x10000, ID % 102))
        self.assertEqual(image[place(DXE_AREA):][:0x20000], pe32_linked(DXE_AREA, 0x20000))
        self.assertEqual(image[place(PLAIN_AREA):][:0x8000], volume([], 0x8000))
        self.assertIn('%7Xh - %7Xh  volume 5BA2DCF0: replaced' % (place(MAIN_AREA), place(MAIN_AREA) + 0x10000),
                      lines)
        self.assertIn('%7Xh - %7Xh  boot block: replaced' % (place(BOOT_AREA), FLASH), lines)

    def test_areas_without_a_part_keep_the_data_of_the_board(self):
        image, lines = intel_bio.convert(layout_update(), layout_dump())
        self.assertEqual(image[:place(PLAIN_AREA)], layout_dump()[:place(PLAIN_AREA)])
        self.assertIn('%7Xh - %7Xh  kept from the dump' % (place(BOARD_AREA), place(BOARD_AREA) + 0x10000), lines)
        self.assertIn('   1000h -    2000h  ME region: kept', lines)

    def test_a_part_linked_for_an_area_of_another_size_is_left_out(self):
        _, lines = intel_bio.convert(layout_update(), layout_dump())
        self.assertIn('Volume ADB9C28D left out: it is linked for %Xh, and the ROM layout has no area of its size '
                      'there' % DXE_AREA, lines)

    def test_the_same_version_gives_the_dump_back(self):
        same = bytearray(layout_dump(2))
        same[place(DXE_AREA):place(DXE_AREA) + 0x20000] = pe32_linked(DXE_AREA, 0x20000)
        same[place(PLAIN_AREA):place(PLAIN_AREA) + 0x8000] = volume([], 0x8000)
        image, lines = intel_bio.convert(layout_update(), bytes(same))
        self.assertEqual(image, same)
        self.assertFalse(any('replaced' in line for line in lines))

    def test_a_part_without_startup_modules_needs_the_only_free_area_of_its_size(self):
        # Of the four areas of 10000h, the boot block and the main volume take two
        areas = AREAS + [(TOP - 0x68000, 0x10000)]
        parts = layout_parts(areas=areas) + [file('77777777', 1, volume([], 0x10000))]
        self.refused('volume 77777777 has no startup modules, and the ROM layout has 2 free areas of its size',
                     layout_update(parts), layout_dump(areas=areas))

    def test_a_part_without_startup_modules_takes_the_area_of_its_size_no_other_part_takes(self):
        areas = AREAS + [(TOP - 0x60000, 0x8000)]
        parts = layout_parts(areas=areas) + [file('88888888', 1, pe32_linked(PLAIN_AREA, 0x8000))]
        image, _ = intel_bio.convert(layout_update(parts), layout_dump(areas=areas))
        self.assertEqual(image[place(TOP - 0x60000):][:0x8000], volume([], 0x8000))
        self.assertEqual(image[place(PLAIN_AREA):][:0x8000], pe32_linked(PLAIN_AREA, 0x8000))

    def test_parts_packed_with_efi_compression_go_where_plain_ones_go(self):
        plain, lines = intel_bio.convert(layout_update(), layout_dump())
        parts = layout_parts(pack=efi_packed) + [efi_packed('3d93d660', b'\xcc' * 0x100)]
        self.assertEqual(intel_bio.convert(layout_update(parts), layout_dump()), (plain, lines))

    def test_a_damaged_packed_part_is_refused(self):
        damaged = struct.pack('<IB', 0x100, 1) + struct.pack('<II', 4, 0x100) + b'\0' * 4
        parts = layout_parts() + [file('77777777', 2, section(intel_bio.SECTION_COMPRESSED, damaged))]
        self.refused('the file 77777777 is packed, and its data is damaged', layout_update(parts), layout_dump())

    def test_the_boot_block_tells_where_te_images_lie_for_all_parts(self):
        parts = layout_parts()
        parts[0] = raw(intel_bio.BOOT, layout_boot(AREAS, b'2', ADJUSTED[0]))
        parts[1] = raw('5ba2dcf0', linked(MAIN_AREA, 0x10000, ID % 102, ADJUSTED))
        image, _ = intel_bio.convert(layout_update(parts), layout_dump())
        self.assertEqual(image[place(MAIN_AREA):][:0x10000], linked(MAIN_AREA, 0x10000, ID % 102, ADJUSTED))

    def test_te_images_of_other_parts_agree_when_the_boot_block_does_not_tell(self):
        parts = layout_parts()
        parts[0] = raw(intel_bio.BOOT, layout_boot(AREAS, b'2', kind=intel_bio.SECTION_PE32))
        parts[1] = raw('5ba2dcf0', pe32_linked(MAIN_AREA, 0x10000, ID % 102))
        parts[2] = raw('adb9c28d', pe32_linked(DXE_AREA, 0x10000))
        image, _ = intel_bio.convert(layout_update(parts), layout_dump())
        self.assertEqual(image[place(MAIN_AREA):][:0x10000], pe32_linked(MAIN_AREA, 0x10000, ID % 102))
        parts[1] = raw('5ba2dcf0', linked(MAIN_AREA, 0x10000, ID % 102))
        self.refused('the boot block does not tell where the TE images lie', layout_update(parts), layout_dump())

    def test_the_settings_of_the_update_are_left_out(self):
        # The settings and their copy
        areas = AREAS + [(TOP - 0x5C000, 0x4000), (TOP - 0x60000, 0x4000)]
        settings = volume([file(intel_bio.NVRAM, 1, b'NVAR' + b'\x11' * 0x40)], 0x4000)
        parts = layout_parts(areas=areas) + [raw('696c9c74', settings)]
        dump_with_settings = layout_dump(areas=areas)
        image, lines = intel_bio.convert(layout_update(parts), dump_with_settings)
        for address in (TOP - 0x5C000, TOP - 0x60000):
            self.assertEqual(image[place(address):][:0x4000], dump_with_settings[place(address):][:0x4000])
        self.assertIn("Volume 696C9C74 left out: it holds settings, and the dump's stay", lines)

    def test_a_board_name_with_small_letters(self):
        small = [data.replace(b'ABCDE10X', b'ABCDEi0v') for data in (layout_update(), layout_dump())]
        image, _ = intel_bio.convert(*small)
        self.assertEqual(intel_bio.board(image), 'ABCDEi0v.86A')

    def test_a_table_of_the_areas_names_the_volume_of_each(self):
        # Two areas of the size of the volume without startup modules, but one is for a volume with a name
        areas = AREAS + [(TOP - 0x60000, 0x8000, NAMED)]
        parts = layout_parts(areas=areas, boot=roml_boot) + [raw('abcdabcd', named(NAMED, [], 0x8000))]
        image, lines = intel_bio.convert(layout_update(parts), layout_dump(areas=areas, boot=roml_boot))
        self.assertEqual(image[place(TOP - 0x60000):][:0x8000], named(NAMED, [], 0x8000))
        self.assertEqual(image[place(PLAIN_AREA):][:0x8000], volume([], 0x8000))
        self.assertEqual(image[place(BOOT_AREA):], roml_boot(areas, b'2'))

    def test_a_part_of_several_volumes_fills_the_areas_behind_each_other(self):
        halves = [(MAIN_AREA, 0x8000), (MAIN_AREA + 0x8000, 0x8000)]
        areas = [area for area in AREAS if area[0] != MAIN_AREA] + halves
        two = linked(MAIN_AREA, 0x8000, ID % 102) + volume([], 0x8000)
        parts = layout_parts(areas=areas)
        parts[1] = raw('5ba2dcf0', two)
        image, lines = intel_bio.convert(layout_update(parts), layout_dump(areas=areas))
        self.assertEqual(image[place(MAIN_AREA):][:0x10000], two)
        self.assertIn('%7Xh - %7Xh  volume 5BA2DCF0: replaced' % (place(MAIN_AREA), place(MAIN_AREA) + 0x10000),
                      lines)

    def test_two_parts_for_one_area_are_refused(self):
        parts = layout_parts() + [file('77777777', 1, linked(MAIN_AREA, 0x10000))]
        self.refused('two parts for the area at %Xh' % MAIN_AREA, layout_update(parts), layout_dump())

    def test_the_dump_needs_the_same_rom_layout(self):
        self.refused('the dump has another ROM layout', layout_update(), layout_dump(areas=AREAS[:-1]))
        self.refused('the dump has another ROM layout', layout_update(), dump(1, MAIN_AREA))

    def test_a_rom_layout_that_does_not_fit_the_bios_region_is_refused(self):
        shifted = bytearray(layout_dump())
        shifted[0x44:0x46] = struct.pack('<H', 3)
        self.refused('the ROM layout does not fit the BIOS region of the dump', layout_update(), bytes(shifted))

    def test_the_boot_block_of_an_update_with_a_rom_layout(self):
        parts = layout_parts()
        parts[0] = file(intel_bio.BOOT, 1, linked(BOOT_AREA, 0x10000))
        self.refused('the boot block has no ROM layout', layout_update(parts), layout_dump())
        self.refused('the update has no boot block', layout_update(layout_parts()[1:]), layout_dump())

    def test_an_update_with_a_rom_layout_is_checked_like_the_others(self):
        other = layout_dump().replace(b'ABCDE10X', b'FGHIJ10X')
        self.refused('the dump is of FGHIJ10X.86A', layout_update(), other)
        self.refused('does not write the ME region', layout_update(), layout_dump(), True)
        starts = [b'VZ'.ljust(16, b'\0') + struct.pack('<Q', address) for address in (MAIN_AREA, DXE_AREA)]
        twice = volume([file(DRIVER, 6, section(intel_bio.SECTION_TE, start)) for start in starts], 0x10000)
        parts = layout_parts() + [file('77777777', 1, twice)]
        self.refused('linked for 2 addresses', layout_update(parts), layout_dump())


if __name__ == '__main__':
    unittest.main()
