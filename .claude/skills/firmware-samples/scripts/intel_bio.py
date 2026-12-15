#!/usr/bin/env python3
"""Makes a flash image from an Intel desktop board's BIOS update: python3 -I intel_bio.py UPDATE DUMP OUT [--me]

The BIOS of UPDATE (.BIO) replaces the one in DUMP, a full flash image of the same board with any version.
references/intel-bio.md describes the format, where each part goes and what stays from the dump. The result was
never tried on a board.
"""
import argparse
import hashlib
import lzma
import os
import re
import struct
import sys
import uuid

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tiano  # noqa: E402

CAPSULE = uuid.UUID('3B6686BD-0D76-4030-B70E-B5519E2FC5A0')
LAYOUT_CAPSULE = uuid.UUID('539182B9-ABB5-4391-B69A-E3A943F72FCC')  # Newer updates, with a ROM layout
ROM_LAYOUT = uuid.UUID('88A15A4F-977D-4682-B17C-DA1F316C1F32')
ROM_LAYOUT_ENTRY = struct.Struct('<QIIII')  # Address, offset in the BIOS region, size, type, attributes
ROML_HEADER = struct.Struct('<4sIII')  # ROML, version, size of an entry, number of entries
ROML_VERSION = 1
ROML_ENTRY_SIZE = 16 + ROM_LAYOUT_ENTRY.size  # The name of the area's volume, then the area
TOP = 0x100000000
PAGE = 0x1000
FLASH_START = TOP - 0x1000000  # The lowest address of a flash of 16 MB

# Files of the updater, by the start of their GUIDs, which are the same for every board
BOOT = 'afccaa0e'
MAIN = ('9a4245cd', '9fc23d82')  # The same volume, linked for two addresses
DXE = ('4c3838a7', '77ad7fdb')  # The first one if the update has it
RESET = '9e25d708'
MICROCODE = '1f50b008'
CEDARVIEW = '8f145101'  # Microcode of Cedarview processors, which their boards keep in the BIOS region
CEDARVIEW_WRITER = '5ab29d9e'
ME_START = '2c581f6e'
ME_CODE = '59c72682'
PARTS = 'd1157a19'  # The volume of the parts in a newer update
NVRAM = 'cef5b9a3'  # The file of the BIOS settings

SECTION_COMPRESSED = 0x01
SECTION_PE32 = 0x10
SECTION_TE = 0x12
SECTION_GUID_FREEFORM = 0x18
PE32_MAGIC = struct.pack('<H', 0x10B)
TE_HEADER_SIZE = 0x28
SECTION_RAW = 0x19
STANDARD_COMPRESSION = 0x01  # EFI 1.1 or Tiano
FILE_RAW = 0x01
FILE_FREEFORM = 0x02
FILE_DRIVER = 0x07
FILE_PAD = 0xF0

MAIN_VOLUME = 'main volume'


class Refused(Exception):
    """The files aren't what the script understands"""


def aligned(offset, alignment):
    return (offset + alignment - 1) // alignment * alignment


def files(data, volume=0):
    """(name, type, contents, offset of the contents) of each file of an FFSv2 volume"""
    if data[volume + 40:volume + 44] != b'_FVH':
        raise Refused('no volume at %Xh' % volume)
    end = volume + struct.unpack_from('<Q', data, volume + 32)[0]
    place = volume + struct.unpack_from('<H', data, volume + 48)[0]
    while place + 24 <= end and data[place:place + 24] != b'\xff' * 24:
        size = int.from_bytes(data[place + 20:place + 23], 'little')
        if size < 24 or place + size > end:
            raise Refused('a file at %Xh is damaged' % place)
        name = uuid.UUID(bytes_le=bytes(data[place:place + 16])).hex[:8]
        yield name, data[place + 18], data[place + 24:place + size], place + 24
        place = volume + aligned(place - volume + size, 8)


def sections(contents):
    """(type, data, offset of the data) of each section"""
    place = 0
    while place + 4 <= len(contents):
        size = int.from_bytes(contents[place:place + 3], 'little')
        if size < 4:
            return
        yield contents[place + 3], contents[place + 4:place + size], place + 4
        place = aligned(place + size, 4)


def part(kind, contents):
    """The data a file of the updater holds: raw, in a section, or in a section packed with LZMA"""
    if kind == FILE_RAW:
        return contents
    section, data, _ = next(sections(contents))
    if section != SECTION_COMPRESSED:
        return data
    # Unpacked size, kind of compression, and a copy of the packed section's header
    unpacked = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE).decompress(data[9:])
    return unpacked[4:]


def updaters(update):
    """The signed halves of the update. Each holds the SHA-1 of its data in its signature"""
    if update[:16] != CAPSULE.bytes_le:
        raise Refused('not an Intel BIOS update')
    if b'_FVH' not in update:  # The updates of boards from before UEFI
        raise Refused('the update has no volume')
    for _, _, contents, _ in files(update, update.index(b'_FVH') - 40):
        size = int.from_bytes(contents[:3], 'little')
        start = struct.unpack_from('<H', contents, 20)[0]
        data = contents[start:size]
        if hashlib.sha1(data).digest() not in contents[24:start]:
            raise Refused('the update is damaged: the hash in its signature is of other data')
        yield data


def image_base(section, data, adjusted):
    """The address a TE or 32-bit PE32 image is linked for, or None. A TE header keeps the base of the PE32 image
    it was made from. Some build tools put the TE header there, others where the PE32 headers it stripped ended
    (adjusted)"""
    if section == SECTION_TE and data[:2] == b'VZ':
        base = struct.unpack_from('<Q', data, 16)[0]
        return base + struct.unpack_from('<H', data, 6)[0] - TE_HEADER_SIZE if adjusted else base
    if section != SECTION_PE32 or data[:2] != b'MZ' or len(data) < 0x40:
        return None
    pe = struct.unpack_from('<I', data, 0x3C)[0]
    if data[pe + 24:pe + 26] != PE32_MAGIC or pe + 56 > len(data):
        return None
    return struct.unpack_from('<I', data, pe + 52)[0]


def volumes(part):
    """(offset, volume) of each volume of a part. Some parts hold several, one behind the other"""
    found, place = [], 0
    while part[place + 40:place + 44] == b'_FVH':
        size = struct.unpack_from('<Q', part, place + 32)[0]
        if size < 72 or place + size > len(part):
            raise Refused('a volume of a part is damaged')
        found.append((place, part[place:place + size]))
        place += size
    return found


def part_files(part):
    """files() of every volume of a part, with the offsets of their contents in the part"""
    for start, volume in volumes(part):
        for name, kind, contents, offset in files(volume):
            yield name, kind, contents, start + offset


def volume_name(volume):
    """The name in a volume's extended header, or None"""
    extended = struct.unpack_from('<H', volume, 52)[0]
    return uuid.UUID(bytes_le=bytes(volume[extended:extended + 16])) if extended else None


def linked_addresses(volume, kinds, adjusted):
    """Where a volume has to be: startup modules run from the flash, so they are linked for their place in it.
    Only modules in sections of the kinds count. Where the boot block doesn't tell where TE images lie (adjusted
    None), they have to give the same addresses either way"""
    if adjusted is None:
        found = [linked_addresses(volume, kinds, choice) for choice in (False, True)]
        if found[0] != found[1]:
            raise Refused('the boot block does not tell where the TE images lie')
        return found[0]
    found = set()
    for _, _, contents, start in part_files(volume):
        for section, data, offset in sections(contents):
            base = image_base(section, data, adjusted) if section in kinds else None
            if base is not None:
                found.add((base - start - offset) % TOP)
    return found


def boot_adjusted(boot, kinds):
    """Whether the TE images of an update lie at their adjusted base: the one by which the boot block ends at
    4 GB. One build tool made all parts of an update. None if the boot block has no TE images that tell"""
    found = [linked_addresses(boot, kinds, adjusted) for adjusted in (False, True)]
    fits = [adjusted for adjusted in (False, True) if found[adjusted] == {TOP - len(boot)}]
    if len(fits) == 2:
        return None
    if fits:
        return fits[0]
    if all(len(addresses) != 1 for addresses in found):
        raise Refused('the boot block is linked for %d addresses' % len(found[False]))
    raise Refused('the boot block does not end at 4 GB')


def linked_address(volume, adjusted):
    """The older updates whose startup modules are PE32 images keep their parts in another arrangement than the
    flash, so only TE images count"""
    found = linked_addresses(volume, (SECTION_TE,), adjusted)
    if len(found) != 1:
        raise Refused('a volume is linked for %d addresses' % len(found))
    return found.pop()


def names_address(data, address):
    return struct.pack('<I', address) in data


def microcode_address(size, boot, drivers):
    """The boot block lists the microcode areas with first and last address. The driver that writes this one
    knows its name and its address"""
    writer = b''.join(driver for driver in drivers if uuid_start(MICROCODE) in driver)
    found = set()
    for place in range(len(boot) - 7):
        first, last = struct.unpack_from('<2I', boot, place)
        if last - first + 1 == size and first % PAGE == 0 and names_address(writer, first):
            found.add(first)
    if len(found) != 1:
        raise Refused('%d places for the microcode' % len(found))
    return found.pop()


def cedarview_address(writer):
    """The driver that writes the Cedarview microcode names one page of the flash, where it begins"""
    values = {struct.unpack_from('<I', writer, place)[0] for place in range(len(writer) - 3)}
    found = [value for value in values if value >= FLASH_START and value % PAGE == 0]
    if len(found) != 1:
        raise Refused('%d places for the Cedarview microcode' % len(found))
    return found[0]


def uuid_start(name):
    return struct.pack('<I', int(name, 16))


def bios_parts(updater):
    """[(what, address, data)] of the parts that make up the BIOS"""
    inner = updater.index(b'_FVH') - 40
    held = {}
    drivers = []
    for name, kind, contents, _ in files(updater, inner):
        held[name] = (kind, contents)
        if kind == FILE_DRIVER:
            drivers.append(contents)

    for name, what in ((BOOT, 'boot block'), (RESET, 'reset vector')):
        if name not in held:
            raise Refused('the update has no %s' % what)
    if not any(name in held for name in DXE):
        raise Refused('the update has no DXE volume')

    boot = part(*held[BOOT])
    adjusted = boot_adjusted(boot, (SECTION_TE,))
    boot_address = TOP - len(boot)

    # The boot block names the address of the main volume it starts, and of the DXE volume behind it. The other
    # copy is only used while updating. Some boot blocks name its address too, but not one behind it
    mains = [part(*held[name]) for name in MAIN if name in held]
    mains = [(linked_address(data, adjusted), data) for data in mains]
    mains = [(address, data) for address, data in mains
             if names_address(boot, address) and names_address(boot, address + len(data))]
    if len(mains) != 1:
        raise Refused('the boot block names %d of the main volumes with a DXE volume behind them' % len(mains))
    main_address, main = mains[0]

    dxe = part(*held[next(name for name in DXE if name in held)])
    dxe_address = main_address + len(main)

    reset = part(*held[RESET])
    result = [(MAIN_VOLUME, main_address, main), ('DXE volume', dxe_address, dxe),
              ('reset vector below the boot block', boot_address - len(reset), reset),
              ('boot block', boot_address, boot)]
    if MICROCODE in held:
        microcode = part(*held[MICROCODE])
        result.append(('microcode', microcode_address(len(microcode), boot, drivers), microcode))
    if CEDARVIEW in held:
        writer = held[CEDARVIEW_WRITER][1] if CEDARVIEW_WRITER in held else b''
        result.append(('Cedarview microcode', cedarview_address(writer), part(*held[CEDARVIEW])))
    return sorted(result, key=lambda entry: entry[1])


def me_region(updater):
    """The ME region as the factory writes it, or None: its start, and its code from the partition FTPR on"""
    held = {name: (kind, contents) for name, kind, contents, _ in files(updater, updater.index(b'_FVH') - 40)}
    if ME_START not in held or ME_CODE not in held:
        return None
    start, code = part(*held[ME_START]), part(*held[ME_CODE])
    if start[16:20] != b'$FPT':
        return None
    for index in range(struct.unpack_from('<I', start, 20)[0]):
        entry = 48 + 32 * index
        if start[entry:entry + 4] == b'FTPR':
            place = struct.unpack_from('<I', start, entry + 8)[0]
            if place < len(start) and code[:len(start) - place] == start[place:][:len(code)]:
                return start[:place] + code
    return None


def rom_layout(boot):
    """[(address, offset in the BIOS region, size, name)] of the areas of the flash, which the boot block lists.
    Newer boot blocks have a table with the signature ROML, which names the volume of each area; older ones a list
    in a section, without names"""
    tables = roml_tables(boot)
    if len(tables) > 1:
        raise Refused('the boot block has %d different ROM layouts' % len(tables))
    if tables:
        return without_region(tables[0])
    for _, _, contents, _ in part_files(boot):
        for section, data, _ in sections(contents):
            if section == SECTION_GUID_FREEFORM and data[:16] == ROM_LAYOUT.bytes_le:
                return without_region(layout_areas(data[16:]))
    raise Refused('the boot block has no ROM layout')


def roml_tables(data):
    """The different ROML tables in the data"""
    tables = []
    place = data.find(b'ROML')
    while 0 <= place <= len(data) - ROML_HEADER.size:
        _, version, entry_size, count = ROML_HEADER.unpack_from(data, place)
        end = place + ROML_HEADER.size + count * entry_size
        if version == ROML_VERSION and entry_size == ROML_ENTRY_SIZE and count and end <= len(data):
            areas = []
            for entry in range(place + ROML_HEADER.size, end, entry_size):
                name = uuid.UUID(bytes_le=bytes(data[entry:entry + 16]))
                address, offset, size, _, _ = ROM_LAYOUT_ENTRY.unpack_from(data, entry + 16)
                areas.append((address, offset, size, name if name.int else None))
            if areas not in tables:
                tables.append(areas)
        place = data.find(b'ROML', place + 1)
    return tables


def layout_areas(entries):
    areas = []
    for place in range(0, len(entries) - ROM_LAYOUT_ENTRY.size + 1, ROM_LAYOUT_ENTRY.size):
        address, offset, size, _, _ = ROM_LAYOUT_ENTRY.unpack_from(entries, place)
        if address == 0:  # The entry that ends the list
            return areas
        areas.append((address, offset, size, None))
    raise Refused('the ROM layout has no end')


def without_region(areas):
    """The areas without the one that holds all others: ROML tables end with the whole BIOS region"""
    def holds(outer, inner):
        return outer[1] <= inner[1] and inner[1] + inner[2] <= outer[1] + outer[2]
    return [area for area in areas
            if len(areas) < 2 or not all(holds(area, other) for other in areas if other is not area)]


def filled_areas(address, size, areas):
    """The areas a part of the size fills at the address, one behind the other, or None if they don't add up to
    it"""
    found, end = [], address
    while end < address + size:
        area = next((area for area in areas if area[0] == end), None)
        if area is None:
            return None
        found.append(area)
        end += area[2]
    return found if end == address + size else None


def put(placed, address, what, data, areas):
    """Places a part at the address, in the areas it fills"""
    filled = filled_areas(address, len(data), areas)
    if filled is None:
        raise Refused('the %s does not fill the areas at %Xh' % (what, address))
    taken = {area[0] for _, _, earlier in placed.values() for area in earlier}
    for area in filled:
        if area[0] in taken:
            raise Refused('two parts for the area at %Xh' % area[0])
    placed[address] = (what, data, filled)


def layout_part(name, kind, contents):
    """The volume a file of the parts holds: as it is, or in a section packed with EFI compression. None for
    the other files, such as the updater's drivers"""
    if kind == FILE_RAW:
        return contents if contents[40:44] == b'_FVH' else None
    section, data, _ = next(sections(contents), (None, b'', 0))
    if kind != FILE_FREEFORM or section != SECTION_COMPRESSED or data[4:5] != bytes((STANDARD_COMPRESSION,)):
        return None
    readings = [unpacked for _, unpacked in tiano.readings(data[5:])]
    if not readings:
        raise Refused('the file %s is packed, and its data is damaged' % name.upper())
    # A raw section of a volume
    volumes = {unpacked[4:] for unpacked in readings if unpacked[3] == SECTION_RAW and unpacked[44:48] == b'_FVH'}
    if len(volumes) > 1:
        raise Refused('the file %s is packed, and reads as another volume in each format' % name.upper())
    return volumes.pop() if volumes else None


def layout_parts(update):
    """{address: (what, data, areas it fills)} of the parts of an update with a ROM layout, the areas, and a line
    for each part left out. A part goes to the address it is linked for. One without startup modules goes to the
    area named by its first volume, or else to the only area of its size that no other part takes"""
    header = struct.unpack_from('<I', update, 16)[0]
    holder = next((contents for name, _, contents, _ in files(update, header) if name == PARTS), None)
    if holder is None or b'_FVH' not in holder:
        raise Refused('the update has no volume of parts')
    parts = {}
    for name, kind, contents, _ in files(holder, holder.index(b'_FVH') - 40):
        data = layout_part(name, kind, contents)
        if data is not None:
            parts[name] = data
    if BOOT not in parts:
        raise Refused('the update has no boot block')
    areas = rom_layout(parts[BOOT])
    adjusted = boot_adjusted(parts[BOOT], (SECTION_TE, SECTION_PE32))
    placed, left_out, unlinked = {}, [], []
    for name, data in sorted(parts.items()):
        what = 'boot block' if name == BOOT else 'volume %s' % name.upper()
        if [entry[0] for entry in part_files(data) if entry[1] != FILE_PAD] == [NVRAM]:
            left_out.append("Volume %s left out: it holds settings, and the dump's stay" % name.upper())
            continue
        linked = linked_addresses(data, (SECTION_TE, SECTION_PE32), adjusted)
        if len(linked) > 1:
            raise Refused('the %s is linked for %d addresses' % (what, len(linked)))
        if not linked:
            unlinked.append((what, data))
            continue
        address = linked.pop()
        if filled_areas(address, len(data), areas) is None:
            left_out.append('%s left out: it is linked for %Xh, and the ROM layout has no area of its size there'
                            % (what[0].upper() + what[1:], address))
            continue
        put(placed, address, what, data, areas)
    named = {area[3]: area[0] for area in areas if area[3] is not None}
    nameless = []
    for what, data in unlinked:
        name = volume_name(volumes(data)[0][1])
        if name in named:
            put(placed, named[name], what, data, areas)
        else:
            nameless.append((what, data))
    for what, data in nameless:
        taken = {area[0] for _, _, filled in placed.values() for area in filled}
        free = [area[0] for area in areas if area[2] == len(data) and area[0] not in taken]
        if len(free) != 1:
            raise Refused('the %s has no startup modules, and the ROM layout has %d free areas of its size'
                          % (what, len(free)))
        put(placed, free[0], what, data, areas)
    if placed.get(TOP - len(parts[BOOT]), (None,))[0] != 'boot block':
        raise Refused('the boot block does not end at 4 GB')
    return placed, areas, left_out


def regions(image):
    """(BIOS, ME) regions of a flash image, each as (start, end). A flash without a descriptor is all BIOS"""
    if image[16:20] != bytes.fromhex('5aa5f00f'):
        return (0, len(image)), None
    table = (image[0x16] << 4) & 0xFF0
    found = []
    for index in (1, 2):
        base, limit = struct.unpack_from('<2H', image, table + 4 * index)
        found.append(((base & 0x7FFF) * PAGE, ((limit & 0x7FFF) + 1) * PAGE))
    return found


def board(data):
    """The board's name in a BIOS ID such as ABCDE10X.86A.0123.2000.0101.1200. NUCs have small letters in it
    (HNKBLi70)"""
    found = re.search(rb'([A-Za-z0-9]{8}\.86A)\.\d{4}\.\d{4}\.\d{4}\.\d{4}', data)
    return found.group(1).decode() if found else None


def checked_regions(update, dump):
    """The (BIOS, ME) regions of a dump of the board the update is for"""
    bios, me = regions(dump)
    if bios[1] != len(dump):
        raise Refused('the BIOS region does not end with the dump, it may have more data behind it')
    wanted, present = board(update.replace(b'\0', b'')), board(dump)
    if present is None:
        raise Refused('the dump has no BIOS ID')
    if wanted is None or wanted != present:
        raise Refused('the update is for the board %s, the dump is of %s' % (wanted, present))
    return bios, me


def convert_with_layout(update, dump, with_me):
    """convert() for the newer updates, whose boot block lists the areas of the flash. The dump must have the same
    areas, and the ones without a part keep its data"""
    placed, areas, left_out = layout_parts(update)
    # The updates of NUCs pack their parts, and have the BIOS ID nowhere else
    bios, me = checked_regions(update + b''.join(part[1] for part in placed.values()), dump)
    if with_me:
        raise Refused('the script does not write the ME region of updates with a ROM layout')
    fits = all(bios[0] + offset == address - TOP + len(dump) and address + size <= TOP
               for address, offset, size, _ in areas)
    if not fits:
        raise Refused('the ROM layout does not fit the BIOS region of the dump')
    boot = next(len(data) for what, data, _ in placed.values() if what == 'boot block')
    try:
        same_layout = rom_layout(dump[len(dump) - boot:]) == areas
    except Refused:
        same_layout = False
    if not same_layout:
        raise Refused('the dump has another ROM layout')

    image = bytearray(dump)
    lines, end = [], bios[0]
    # Areas behind the first one of a part that fills several
    behind = {area[0] for _, _, filled in placed.values() for area in filled[1:]}
    for address, offset, size, _ in sorted(areas, key=lambda area: area[1]):
        start = bios[0] + offset
        if start < end:
            raise Refused('the areas of the ROM layout overlap')
        end = start + size
        if address in behind:
            continue
        if address not in placed:
            lines.append('%7Xh - %7Xh  kept from the dump' % (start, end))
            continue
        what, data, _ = placed[address]
        image[start:start + len(data)] = data
        same = dump[start:start + len(data)] == data
        lines.append('%7Xh - %7Xh  %s: %s' % (start, start + len(data), what, 'the same' if same else 'replaced'))
    lines += left_out
    lines.append('%7Xh - %7Xh  ME region: kept' % me if me else 'ME region: the dump has none')
    lines.append('The update was not checked for damage: it has no hash the script knows')
    lines.append('Everything else is from the dump, the settings too')
    return bytes(image), lines


def convert(update, dump, with_me=False):
    """The flash image, and a line for each part"""
    if update[:16] == LAYOUT_CAPSULE.bytes_le:
        return convert_with_layout(update, dump, with_me)
    updater = max(updaters(update), key=len)  # Only the larger one has the ME
    bios, me = checked_regions(update, dump)

    parts = [(what, address - TOP + len(dump), data) for what, address, data in bios_parts(updater)]
    first = parts[0][1]
    if first < bios[0]:
        raise Refused('the parts need more than the BIOS region')
    # The board keeps data of its own between the parts. It stays, unless the dump has another layout, where the
    # old BIOS would be left there. Behind the main volume there is only the old DXE volume
    main = next(offset for what, offset, _ in parts if what == MAIN_VOLUME)
    same_layout = dump[main:main + 48] == next(data for what, _, data in parts if what == MAIN_VOLUME)[:48]
    erased = main if same_layout else first
    image = bytearray(dump)
    image[erased:] = b'\xff' * (len(dump) - erased)
    lines, end = [], first
    for what, offset, data in parts:
        if offset < end:
            raise Refused('the %s overlaps the part before it' % what)
        end = offset + len(data)
        image[offset:end] = data
        same = dump[offset:end] == data
        lines.append('%7Xh - %7Xh  %s: %s' % (offset, end, what, 'the same' if same else 'replaced'))

    region = me_region(updater)
    if me is None:
        lines.append('ME region: the dump has none')
    elif region is None:
        lines.append('ME region: none in the update')
    elif len(region) > me[1] - me[0]:
        raise Refused('the ME region of the update is larger than the one of the dump')
    elif with_me:
        image[me[0]:me[1]] = region.ljust(me[1] - me[0], b'\xff')
        lines.append('%7Xh - %7Xh  ME region: replaced, its settings are lost' % me)
    else:
        lines.append('%7Xh - %7Xh  ME region: kept' % me)
    if not same_layout:
        lines.append('The dump has another layout: all from %Xh on is new' % first)
    lines.append('Everything else is from the dump, the settings too')
    return bytes(image), lines


def main():
    parser = argparse.ArgumentParser(description=__doc__.split(':')[0])
    parser.add_argument('update')
    parser.add_argument('dump', help='a full flash image of the same board, for all the update does not have')
    parser.add_argument('out')
    parser.add_argument('--me', action='store_true', help='write the ME region of the update too')
    args = parser.parse_args()
    if os.path.exists(args.out):
        return '%s exists already' % args.out
    with open(args.update, 'rb') as update, open(args.dump, 'rb') as dump:
        try:
            image, lines = convert(update.read(), dump.read(), args.me)
        except Refused as reason:
            return 'Nothing written: %s' % reason
    with open(args.out, 'xb') as out:
        out.write(image)
    print('\n'.join(lines))
    print('%s written. It was never tried on a board.' % args.out)
    return 0


if __name__ == '__main__':
    sys.exit(main())
