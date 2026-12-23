"""Reads the firmware interface tables of an image from its bytes alone, for tests of the builder. It shares no
code with the parser, so a wrong entry that both the builder and the parser take for right shows here.

A table counts when a pointer leads to it from 40h below 4 GB. The second boot block of a chipset with a top swap
has its own, read as if both blocks had changed places. A table without a pointer counts for its microcode. Mostly
it lies in a copy of the whole BIOS, where each update is as far from the table as in the original.
"""
import array
import collections
import struct
import sys

SIGNATURE = b'_FIT_   '
POINTER = 0x40  # Below 4 GB
ENTRY_SIZE = 16
PAGE = 0x1000  # What blocks are aligned to, from the end of an image
ALIGNMENT = 8  # Of a table in its block, as the data of a file is a multiple of it away from the end at least
MICROCODE = 1
MAX_ENTRIES = 256
TYPE_MASK = 0x7F
CHECKSUM_VALID = 0x80
MIN_BLOCK, MAX_BLOCK = 0x10000, 0x800000  # Of a top swap
FOUR_GB = 1 << 32
HEADER_SIZE, OLD_DATA_SIZE, OLD_TOTAL_SIZE = 48, 2000, 2048  # Updates that state no sizes have the old ones
TABLE_HEADER_SIZE, TABLE_ENTRY_SIZE = 20, 12  # Of the extended signatures
SIGNATURE_OF_CPU, CHECKSUM, PLATFORMS, DATA_SIZE, TOTAL_SIZE = 12, 16, 24, 28, 32  # Offsets in the header

# offset of the table, top of what it takes for the last block below 4 GB, swap size of the blocks or 0
Fit = collections.namedtuple('Fit', 'offset top swap entries')
# offset of what the address leads to, None outside of the image
Entry = collections.namedtuple('Entry', 'type address offset')


def tables(image):
    """The offsets of everything that begins like a table. Code that looks for one has the signature too"""
    offset = image.find(SIGNATURE)
    while offset >= 0:
        header = image[offset:offset + ENTRY_SIZE]
        if len(header) == ENTRY_SIZE and 1 < int.from_bytes(header[8:12], 'little') <= MAX_ENTRIES \
                and header[14] & TYPE_MASK == 0:
            yield offset
        offset = image.find(SIGNATURE, offset + 1)


def tops_of(image):
    """The offset that is at 4 GB for each table, by the pointer that leads to the table from below it. Other data
    can look like a pointer by chance, so the last one counts"""
    tops, wanted = {}, collections.defaultdict(list)
    for table in tables(image):
        for top in range(len(image), table + POINTER, -PAGE):  # Where nearly all are, and this is quick
            if (struct.unpack_from('<I', image, top - POINTER)[0] + top) % FOUR_GB == table:
                tops[table] = top
                break
        else:
            wanted[table % ALIGNMENT].append(table)
    for start, missing in wanted.items():
        words = array.array('I', image[start:start + (len(image) - start) // ALIGNMENT * ALIGNMENT])
        if sys.byteorder == 'big':
            words.byteswap()
        by_sum = {(table - start - POINTER) % FOUR_GB: table for table in missing}
        for n, word in enumerate(words[::2]):
            table = by_sum.get((word + n * ALIGNMENT) % FOUR_GB)
            top = start + n * ALIGNMENT + POINTER
            if table is not None and top > table:
                tops[table] = top
    return tops


def offset_of(address, size, main_top, swap):
    """Where an address leads in the image"""
    below = FOUR_GB - address
    if not 0 < below <= main_top:
        return None
    offset = main_top - below
    if swap and below <= swap:
        offset -= swap
    elif swap and below <= 2 * swap:
        offset += swap
    return offset if 0 <= offset < size else None


def entries_of(image, table, main_top, swap):
    count = int.from_bytes(image[table + 8:table + 11], 'little')
    entries = []
    for n in range(1, count):
        at = table + n * ENTRY_SIZE
        if at + ENTRY_SIZE > len(image):
            break
        address = struct.unpack_from('<Q', image, at)[0]
        entries.append(Entry(image[at + 14] & TYPE_MASK, address, offset_of(address, len(image), main_top, swap)))
    return entries


def fits_of(image):
    """The tables that a pointer leads to, the one the processor starts with first"""
    found = sorted(((top, table) for table, top in tops_of(image).items()), reverse=True)
    fits = []
    for top, table in found:
        distance = found[0][0] - top
        swap = distance if MIN_BLOCK <= distance <= MAX_BLOCK and distance & (distance - 1) == 0 else 0
        main_top = found[0][0] if swap else top
        fits.append(Fit(table, top, swap, entries_of(image, table, main_top, swap)))
    return fits


def copies_of(image, fits):
    """The tables without a pointer whose entries lead to updates: pairs of the offset and a number for each
    entry. That is how far in front of its address the update of the entry lies, 0 if it is the one of the
    original, and None for an entry without an update"""
    known = {fit.offset for fit in fits}
    for table in tables(image) if fits else ():
        distances = []
        for entry in entries_of(image, table, fits[0].top, 0) if table not in known else ():
            nearest = [fit.offset - table for fit in fits] + [0]
            has_place = entry.type == MICROCODE and entry.offset is not None
            distances.append(next((distance for distance in nearest if has_place and entry.offset >= distance
                                   and update_size(image, entry.offset - distance)), None))
        if any(distance is not None for distance in distances):
            yield table, distances


def entries_in_copy(image, table, main_top, distances):
    entries = entries_of(image, table, main_top, 0)
    return [entry._replace(offset=None if entry.offset is None or distance is None else entry.offset - distance)
            for entry, distance in zip(entries, distances)]


def update_size(image, offset):
    """The size that a microcode update states, 0 if there is none"""
    if not 0 <= offset <= len(image) - HEADER_SIZE or struct.unpack_from('<I', image, offset)[0] != 1 \
            or struct.unpack_from('<I', image, offset + 20)[0] != 1:
        return 0
    size = struct.unpack_from('<I', image, offset + TOTAL_SIZE)[0] or OLD_TOTAL_SIZE
    return size if offset + size <= len(image) else 0


def negative_sum(data):
    return -sum(struct.unpack('<%dI' % (len(data) // 4), data)) % FOUR_GB


def with_right_sums(update):
    """An update with the checksum of its header and those of its extended signatures corrected"""
    out = bytearray(update)
    data_size = struct.unpack_from('<I', out, DATA_SIZE)[0] or OLD_DATA_SIZE
    table = HEADER_SIZE + data_size
    count = struct.unpack_from('<I', out, table)[0] if table + TABLE_HEADER_SIZE <= len(out) else 0
    places = [table + TABLE_HEADER_SIZE + n * TABLE_ENTRY_SIZE for n in range(count)]
    for place in places:
        alone = bytearray(out[:table])  # The update for this processor would have its signature and platform
        alone[SIGNATURE_OF_CPU:SIGNATURE_OF_CPU + 4] = out[place:place + 4]
        alone[PLATFORMS:PLATFORMS + 4] = out[place + 4:place + 8]
        alone[CHECKSUM:CHECKSUM + 4] = bytes(4)
        struct.pack_into('<I', out, place + 8, negative_sum(alone))
    if count:
        struct.pack_into('<I', out, table + 4, 0)
        struct.pack_into('<I', out, table + 4, negative_sum(out[table:]))
    struct.pack_into('<I', out, CHECKSUM, 0)
    struct.pack_into('<I', out, CHECKSUM, negative_sum(out))
    return bytes(out)


def resized(update, change):
    """An update with so many bytes of data more or less, None if it has too few"""
    data_size, total = struct.unpack_from('<II', update, DATA_SIZE)
    data_size, total = data_size or OLD_DATA_SIZE, total or OLD_TOTAL_SIZE
    if data_size + change <= 0:
        return None
    data = update[HEADER_SIZE:HEADER_SIZE + min(data_size, data_size + change)] + bytes(max(0, change))
    out = bytearray(update[:HEADER_SIZE] + data + update[HEADER_SIZE + data_size:total])
    struct.pack_into('<II', out, DATA_SIZE, data_size + change, total + change)
    return with_right_sums(out)


def leads_right(old, new, before, after, replaced, update):
    """Whether an entry leads to what it led to, or to the update that took its place"""
    if before.type != after.type:
        return False
    size = update_size(old, before.offset) if before.type == MICROCODE and before.offset is not None else 0
    if not size:
        # Nothing but updates moves. What was empty is so in the new image too
        if before.address != after.address:
            return False
        if before.offset is None or before.type != MICROCODE:
            return True
        place = slice(before.offset, before.offset + HEADER_SIZE)
        return len(set(old[place])) > 1 or new[place] == old[place]
    wanted = update if before.offset == replaced else old[before.offset:before.offset + size]
    return after.offset is not None and new[after.offset:after.offset + len(wanted)] == wanted


def wrong_after(old, new, replaced, update):
    """What is wrong about the tables of an image in which the update at an offset was replaced by this one"""
    wrong, now, fits = [], {fit.offset: fit for fit in fits_of(new)}, fits_of(old)
    pairs = []  # Of each table, the entries before and after
    for fit in fits:
        found = now.get(fit.offset)
        pairs.append((fit.offset, fit.entries, found.entries if found and found.top == fit.top else []))
    for table, distances in copies_of(old, fits):
        # The distances are those of the old image. In the new one an entry could lead to the wrong one of two
        # copies of an update, whose bytes are the same
        pairs.append((table, entries_in_copy(old, table, fits[0].top, distances),
                      entries_in_copy(new, table, fits[0].top, distances)))
    for offset, before, after in pairs:
        name = 'FIT at %Xh' % offset
        if len(before) != len(after):
            wrong.append('the %s is gone' % name)
            continue
        wrong += ['entry %d of the %s leads to other bytes' % (n, name)
                  for n, (old_entry, new_entry) in enumerate(zip(before, after), 1)
                  if not leads_right(old, new, old_entry, new_entry, replaced, update)]
        table = new[offset:offset + (len(before) + 1) * ENTRY_SIZE]
        is_changed = table != old[offset:offset + len(table)]
        if is_changed and table[14] & CHECKSUM_VALID and sum(table) % 256:
            wrong.append('the checksum of the %s is wrong' % name)
    return wrong
