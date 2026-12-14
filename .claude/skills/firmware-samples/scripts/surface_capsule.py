#!/usr/bin/env python3
"""Unpacks Microsoft's firmware capsules for Surface devices: python3 -I surface_capsule.py CAPSULE OUT_DIR

FMP capsule (GUID 6DCBD5ED-E82D-4C44-BDA1-7194199AD92A), one payload behind its image header and signature:
  "MSS1", u32 header size (10h), two u32 (a version and an unnamed one), then one of
  - "UCUH", u8 version, u8 header size: the parts of the BIOS, assembled by assemble()
      version 1: four pairs u32 offset (from the end of this header), u32 size
      version 2: u8 number of parts at 7, then per part 4 letters, u32 offset (from the start of this header), u32
      size
  - an ME update image ($FPT at 10h), written as it is
  - anything else: device firmware, nothing is written

The first part holds the startup code and ends at 4 GB. The flash holds every part twice, with the same bytes,
and the capsule delivers it once. A part goes to every place the image itself names for it:
  - the signed hash table (PMDA) lists base, size and SHA-256, in version 1 both places with the same hash;
  - the FIT lists both places of some parts under one entry type;
  - the startup code of version 2 has a table of parts: u32 copy number (0 or 1), u32 base, u32 size, 4 letters;
  - the microcode has no hash, its places come from the FIT's microcode entries.
In version 1 the second copy of the startup part stands right below the first, which no table names. In version 2
nothing names one, so it stays out. What no part covers is FFh.
"""
import hashlib
import os
import re
import struct
import sys

FMP = bytes.fromhex('edd5cb6d2de8444cbda17194199ad92a')
PKCS7 = bytes.fromhex('9dd2af4adf68ee498aa9347d375665a7')
TOP = 0x100000000


def payload(data):
    """The capsule's payload without header and signature, or None"""
    if data[:16] != FMP:
        return None
    base = struct.unpack_from('<I', data, 16)[0]
    _, drivers, count = struct.unpack_from('<IHH', data, base)
    if count != 1:
        return None
    image = base + struct.unpack_from('<Q', data, base + 8 + 8 * drivers)[0]
    version = struct.unpack_from('<I', data, image)[0]
    size = struct.unpack_from('<I', data, image + 24)[0]
    start = image + {1: 0x20, 2: 0x28}.get(version, 0x30)
    end = start + size
    if end > len(data):
        return None
    if struct.unpack_from('<H', data, start + 14)[0] == 0x0EF1 and data[start + 16:start + 32] == PKCS7:
        start += 8 + struct.unpack_from('<I', data, start + 8)[0]
    return data[start:end]


def parts(body):
    """[(offset, size)] of a "UCUH" body"""
    version, header = body[4], body[5]
    if version == 1:
        found = [struct.unpack_from('<2I', body, 8 + 8 * i) for i in range((header - 8) // 8)]
        found = [(header + offset, size) for offset, size in found]
    elif version == 2:
        found = [struct.unpack_from('<2I', body, 12 + 12 * i) for i in range(body[7])]
    else:
        raise ValueError('UCUH version %d' % version)
    if any(offset + size > len(body) or not size or size % 0x1000 for offset, size in found):
        raise ValueError('a part runs past the payload')
    return found


def fit_entries(body, offset, size):
    """[(address, size, type)] of the FIT in the startup part"""
    start = TOP - size
    pointer = struct.unpack_from('<I', body, offset + size - 0x40)[0]
    table = offset + pointer - start
    if pointer < start or body[table:table + 8] != b'_FIT_   ':
        raise ValueError('no FIT in the startup part')
    count = struct.unpack_from('<I', body, table + 8)[0] & 0xFFFFFF
    found = []
    for entry in range(table + 16, table + 16 * count, 16):
        address, length = struct.unpack_from('<QI', body, entry)
        found.append((address, length & 0xFFFFFF, body[entry + 14] & 0x7F))
    return found


def hashed_places(body, offset, size):
    """Bases the image's hash table names together with this part's size and hash"""
    digest = hashlib.sha256(body[offset:offset + size]).digest()
    found = set()
    for match in re.finditer(re.escape(digest), body):
        for back in range(8, 0x15):
            if match.start() >= back:
                base, length = struct.unpack_from('<2I', body, match.start() - back)
                if length == size and base >= 0xFF000000 and base % 0x1000 == 0 and base + size <= TOP:
                    found.add(base)
    return found


def other_copies(body, startup, size, bases, entries):
    """Further bases of a part: those the FIT lists under the type of a known one, and those the startup code's
    table of parts lists with the letters of a known one"""
    kinds = {kind for address, length, kind in entries if address in bases and length == size}
    found = {address for address, length, kind in entries if kind in kinds and length == size}
    table = []
    for match in re.finditer(re.escape(struct.pack('<I', size)) + b'[A-Z_]{4}', body[startup[0]:sum(startup)]):
        if match.start() >= 8:
            copy, base = struct.unpack_from('<2I', body, startup[0] + match.start() - 8)
            if copy <= 1 and base >= 0xFF000000 and base % 0x1000 == 0 and base + size <= TOP:
                table.append((base, match.group()[4:]))
    letters = {tag for base, tag in table if base in bases}
    return found | {base for base, tag in table if tag in letters}


def microcode_places(body, offset, size, addresses):
    """Bases at which every FIT address inside the part leads to a microcode header"""
    def header_at(place):
        return 0 <= place <= size - 48 and struct.unpack_from('<I', body, offset + place)[0] == 1 \
            and struct.unpack_from('<I', body, offset + place + 20)[0] == 1
    headers = [place for place in range(0, size - 48, 16) if header_at(place)]
    bases = {address - place for address in addresses for place in headers}
    return {base for base in bases
            if base % 0x10000 == 0 and header_at(min(a for a in addresses if a >= base) - base)
            and all(header_at(a - base) for a in addresses if base <= a < base + size)}


def assemble(body):
    found = parts(body)
    startup = found[0]
    entries = fit_entries(body, *startup)
    microcode = [address for address, _, kind in entries if kind == 1]
    places = [(TOP - startup[1], startup)]
    if body[4] == 1:
        places.append((TOP - 2 * startup[1], startup))
    for part in found[1:]:
        bases = hashed_places(body, *part)
        if bases:
            bases |= other_copies(body, startup, part[1], bases, entries)
        else:
            bases = microcode_places(body, *part, microcode)
        if not bases:
            raise ValueError('no place known for the part at %Xh' % part[0])
        places += [(base, part) for base in bases]
    places.sort()
    for (base, part), (following, _) in zip(places, places[1:]):
        if base + part[1] > following:
            raise ValueError('parts overlap at %Xh' % following)
    start = places[0][0]
    image = bytearray(b'\xff' * (TOP - start))
    for base, (offset, size) in places:
        image[base - start:base - start + size] = body[offset:offset + size]
    return bytes(image)


def unpack(data):
    """(name, bytes) of what the capsule holds, or None"""
    body = payload(data)
    if not body or body[:4] != b'MSS1':
        return None
    body = body[struct.unpack_from('<I', body, 4)[0]:]
    if body[:4] == b'UCUH':
        return 'flash.bin', assemble(body)
    if body[0x10:0x14] == b'$FPT':
        return 'me.bin', body
    return None


def main():
    source, out = sys.argv[1:3]
    with open(source, 'rb') as f:
        found = unpack(f.read())
    if not found:
        sys.exit('nothing to unpack in ' + source)
    name = os.path.splitext(os.path.basename(source))[0] + '-' + found[0]
    with open(os.path.join(out, name), 'wb') as f:
        f.write(found[1])
    print(name, '%Xh bytes' % len(found[1]))


if __name__ == '__main__':
    main()
