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

CAPSULE = uuid.UUID('3B6686BD-0D76-4030-B70E-B5519E2FC5A0')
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

SECTION_COMPRESSED = 0x01
SECTION_TE = 0x12
FILE_RAW = 0x01
FILE_DRIVER = 0x07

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
    for _, _, contents, _ in files(update, update.index(b'_FVH') - 40):
        size = int.from_bytes(contents[:3], 'little')
        start = struct.unpack_from('<H', contents, 20)[0]
        data = contents[start:size]
        if hashlib.sha1(data).digest() not in contents[24:start]:
            raise Refused('the update is damaged: the hash in its signature is of other data')
        yield data


def linked_address(volume):
    """Where a volume has to be: startup modules run from the flash, so they are linked for their place in it"""
    found = set()
    for _, _, contents, start in files(volume):
        for section, data, offset in sections(contents):
            if section == SECTION_TE and data[:2] == b'VZ':
                found.add((struct.unpack_from('<Q', data, 16)[0] - start - offset) % TOP)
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

    boot = part(*held[BOOT])
    boot_address = linked_address(boot)
    if boot_address + len(boot) != TOP:
        raise Refused('the boot block does not end at 4 GB')

    # The boot block names the address of the main volume it starts, and of the DXE volume behind it. The other
    # copy is only used while updating. Some boot blocks name its address too, but not one behind it
    mains = [part(*held[name]) for name in MAIN]
    mains = [(linked_address(data), data) for data in mains]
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
    """The board's name in a BIOS ID such as ABCDE10X.86A.0123.2000.0101.1200"""
    found = re.search(rb'([A-Z0-9]{8}\.86A)\.\d{4}\.\d{4}\.\d{4}\.\d{4}', data)
    return found.group(1).decode() if found else None


def convert(update, dump, with_me=False):
    """The flash image, and a line for each part"""
    updater = max(updaters(update), key=len)  # Only the larger one has the ME
    bios, me = regions(dump)
    if bios[1] != len(dump):
        raise Refused('the BIOS region does not end with the dump, it may have more data behind it')
    wanted, present = board(update.replace(b'\0', b'')), board(dump)
    if present is None:
        raise Refused('the dump has no BIOS ID')
    if wanted is None or wanted != present:
        raise Refused('the update is for the board %s, the dump is of %s' % (wanted, present))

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
