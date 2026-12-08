#!/usr/bin/env python3
"""Writes the crafted test images into <corpus>/crafted/images.

Each image triggers one parser bug that real images in the corpus don't reach,
and the crafted snapshot set (CTest crafted_<backend>) pins down how it parses.
Usage: python3 -I make_crafted.py [<corpus root>], by default UEFITOOL_CORPUS or ~/UEFITool-corpus
"""
import os
import struct
import sys
import uuid

FFS2_GUID = uuid.UUID('8C8CE578-8A3D-4F1C-9935-896185C32DD3').bytes_le
NVAR_STORE_FILE_GUID = uuid.UUID('CEF5B9A3-476D-497F-9FDC-E98143E0422C').bytes_le


def volume_header(fv_length, checksum=False):
    """FFSv2 volume header with a one-entry block map, erase polarity 1."""
    h = bytearray(0x48)
    h[0x10:0x20] = FFS2_GUID
    struct.pack_into('<Q', h, 0x20, fv_length)
    h[0x28:0x2C] = b'_FVH'
    struct.pack_into('<IHHHBB', h, 0x2C, 0x0004FEFF, 0x48, 0, 0, 0, 2)
    if checksum:
        struct.pack_into('<IIII', h, 0x38, fv_length // 0x1000, 0x1000, 0, 0)
        struct.pack_into('<H', h, 0x32, (-sum(struct.unpack('<36H', h))) & 0xFFFF)
    else:
        struct.pack_into('<II', h, 0x38, fv_length // 8, 8)
    return h


def nested_volumes(levels=3000, step=0x60):
    """A chain of volumes, each with a little free space and the next volume as non-UEFI data,
    so every level nests one deeper. Overflowed the stack before the nesting limit (b60ea50)."""
    total = levels * step + 0x100
    b = bytearray(b'\xff' * total)
    for k in range(levels):
        p = k * step
        b[p:p + 0x48] = volume_header(total - p)
    return bytes(b)


def capsule_with_unparseable_image():
    """A fuzzer input with a valid 1Ch-byte UEFI capsule header and a body that isn't an image.
    The capsule's image error made the whole input get parsed again as a second root (e430e9a)."""
    return bytes.fromhex(
        'b9829153b5ab9143b69ae3a943f72fcc1c0000000d0078047e00000000000000000000000a00000000ffffffffffffffffff'
        'ffffffffffffffffff00000051ffffffaa550000ffffffffffffffffffffffffffff00000000000008000000000d00000000'
        '0000000000000002000000000008000000000011000002000000')


# Base images of the crafted images made from corpus images, by SHA-256
EVSA_BASE = '92d36980ae6619b64f2288f3fc0da8a934e1a1977b2c5d9a4e8123c3db13bbf8'
INSYDE_BASE = '9a12db4381ce5ee989716e7dae0fce6fbc25d4f38e9530a1b364b0a07009f0df'


def corpus_image(corpus, sha256):
    """The path of the corpus image with this SHA-256, from corpus.json, or None."""
    try:
        records = json.load(open(os.path.join(corpus, 'corpus.json')))
    except (OSError, ValueError):
        return None
    names = [r['name'] for r in records if r.get('sha256') == sha256]
    return os.path.join(corpus, 'images', names[0]) if names else None


def evsa_extended_entry_size_0(corpus):
    """The EVSA base image with its first EVSA data entry turned into an extended one with Size 0.
    The entry checksum read about 4 GB and crashed every build (02c7e39)."""
    b = bytearray(open(corpus_image(corpus, EVSA_BASE), 'rb').read())
    entry = 0x320064
    assert b[entry] == 0xEF, 'unexpected base image content'
    attrs = struct.unpack_from('<I', b, entry + 8)[0]
    struct.pack_into('<H', b, entry + 2, 0)                    # Size
    struct.pack_into('<I', b, entry + 8, attrs | 0x10000000)   # extended header attribute
    struct.pack_into('<I', b, entry + 12, 4)                   # extended data length
    return bytes(b)


def nvar_data_entry_linked_from_entry_0():
    """A volume with one NVAR store, where entry 0 links to a data-only entry.
    The link search skipped entry 0 and called the data entry an invalid link (7e7ef07)."""
    def entry(attrs, body, nxt):
        return b'NVAR' + struct.pack('<H', 10 + len(body)) + nxt.to_bytes(3, 'little') + bytes([attrs]) + body
    e0_body = uuid.UUID('11111111-2222-3333-4444-555555555555').bytes_le + b'Test\0' + b'\x01\x02\x03\x04'
    store = entry(0x87, e0_body, 10 + len(e0_body)) + entry(0x88, b'\x05\x06\x07\x08', 0xFFFFFF)
    store += b'\xff' * (0x80 - len(store))
    hdr = bytearray(NVAR_STORE_FILE_GUID + b'\0\0' + bytes([0x01, 0x00])
                    + (24 + len(store)).to_bytes(3, 'little') + b'\0')
    hdr[16] = (-sum(hdr)) & 0xFF
    hdr[17] = 0xAA
    hdr[23] = 0xF8
    image = bytes(volume_header(0x1000, checksum=True)) + bytes(hdr) + store
    return image + b'\xff' * (0x1000 - len(image))


def intel_image_without_volumes():
    """A v1 descriptor image with an empty ME region and a BIOS region without any volume.
    The Intel image failed with "stores not found", and the input was parsed again as a second root (7c47430)."""
    b = bytearray(b'\xff' * 0x3000)
    d = bytearray(0x1000 - 0x10)
    struct.pack_into('<III', d, 0, 0x0FF0A55A, 0x02040003, 0x00000006)
    struct.pack_into('<HHHH', d, 0x34, 2, 2, 1, 1)   # BIOS base and limit, ME base and limit
    b[0x10:0x1000] = d
    return bytes(b)


def me_image(me):
    """A v1 descriptor image with the given ME region and a BIOS region holding an empty volume."""
    blocks = max(1, (len(me) + 0xFFF) // 0x1000)
    b = bytearray(b'\xff' * ((blocks + 2) * 0x1000))
    d = bytearray(0x1000 - 0x10)
    struct.pack_into('<III', d, 0, 0x0FF0A55A, 0x02040003, 0x00000006)
    struct.pack_into('<HHHH', d, 0x34, 1 + blocks, 1 + blocks, 1, blocks)   # BIOS, then ME base and limit
    b[0x10:0x1000] = d
    b[0x1000:0x1000 + len(me)] = me
    vol = volume_header(0x1000, checksum=True) + b'\xff' * (0x1000 - 0x48)
    b[(1 + blocks) * 0x1000:(2 + blocks) * 0x1000] = vol
    return bytes(b)


def cpd_short_module_attributes():
    """An FPT partition with a CPD, where MOD.met has a Module Attributes extension of only 8 bytes.
    Its CompressedSize was read from the bytes after the extension and made MOD 80h bytes long (976fd9d)."""
    cpd = bytearray(b'\xff' * 0x400)
    struct.pack_into('<4sIBBBBI', cpd, 0, b'$CPD', 3, 1, 1, 0x10, 0, 0)
    for k, (name, offset) in enumerate(((b'DATA', 0x100), (b'MOD.met', 0x140), (b'MOD', 0x180))):
        struct.pack_into('<12sIII', cpd, 0x10 + 24 * k, name, offset, 0x40, 0)
    struct.pack_into('<IIIII', cpd, 0x140, 10, 8, 0, 0, 0x80)   # extension type and length, end, CompressedSize
    fpt = bytearray(b'\xff' * 0x1000)
    struct.pack_into('<4sIBBBB', fpt, 0, b'$FPT', 1, 0x20, 0x10, 0x20, 0)
    struct.pack_into('<4s4sII12x4x', fpt, 0x20, b'FTPR', b'\xff' * 4, 0x1000, len(cpd))
    fpt[0x20 + 31] = 0                                         # EntryValid
    return me_image(bytes(fpt) + bytes(cpd))


def ifwi16_partition_size_wrap():
    """An IFWI 1.6 ME region whose boot partition at 800h has size FFFFF900h, so offset + size wraps to 100h.
    The partition passed the fit check, and the next partition's padding started at 100h, over the others."""
    me = bytearray(0x3000)
    struct.pack_into('<II', me, 0x10, 0x1000, 0x1000)        # data partition, pointing to $FPT
    struct.pack_into('<II', me, 0x18, 0x800, 0xFFFFF900)     # boot partition 1
    me[0x1000:0x1004] = b'$FPT'
    return me_image(bytes(me))


def fletcher32(b):
    """Fletcher-32 over 16-bit words, the checksum of PSP and BIOS directory tables."""
    c0 = c1 = 0xFFFF
    words = struct.unpack_from('<%dH' % (len(b) // 2), b)
    for i in range(0, len(words), 359):
        for w in words[i:i + 359]:
            c0 += w
            c1 += c0
        c0 = (c0 & 0xFFFF) + (c0 >> 16)
        c1 = (c1 & 0xFFFF) + (c1 >> 16)
    c0 = (c0 & 0xFFFF) + (c0 >> 16)
    c1 = (c1 & 0xFFFF) + (c1 >> 16)
    return (c1 << 16) | c0


def amd_every_entry_type():
    """A 256 KB AMD ROM whose PSP and BIOS directories have an entry of every type, 00h to FFh, each with a
    16-byte file of its own, and a last 48h entry whose valid ISH table points to no directory. PSP entries from
    60h had BIOS names, PSP 62h and BIOS 46h files were parsed by type alone, and an entry was named twice."""
    rom_base, efs, psp, bios, psp_files, bios_files, ish = (
        0xFFFC0000, 0x20000, 0x21000, 0x23000, 0x26000, 0x28000, 0x2A000)
    b = bytearray(b'\xff' * 0x40000)
    struct.pack_into('<4I', b, efs, 0x55AA55AA, 0, 0, 0)    # no IMC, GEC and xHCI firmware
    struct.pack_into('<I', b, efs + 0x10, rom_base + psp)    # PSP directory
    struct.pack_into('<I', b, efs + 0x1C, rom_base + bios)   # BIOS directory, BIOS1 pointer
    ish_table = bytearray(struct.pack('<IIIB3xIIII', 0, 0xFFFFFFFF, 0, 0, rom_base + ish + 0x100, 0, 0x1000, 0))
    struct.pack_into('<I', ish_table, 0, fletcher32(bytes(ish_table[4:])))
    b[ish:ish + 0x20] = ish_table
    for offset, cookie, files, entry, extra in (
            (psp, b'$PSP', psp_files, lambda t, a, n=0x10: struct.pack('<BBHIQ', t, 0, 0, n, a), 1),
            (bios, b'$BHD', bios_files, lambda t, a: struct.pack('<BBHIQQ', t, 0, 0, 0x10, a, 2 ** 64 - 1), 0)):
        table = bytearray(cookie + struct.pack('<III', 0, 0x100 + extra, 0))
        for t in range(0x100):
            table += entry(t, rom_base + files + t * 0x10)
            b[files + t * 0x10:files + (t + 1) * 0x10] = (cookie[1:2] + bytes([t])) * 8
        if extra:
            table += entry(0x48, rom_base + ish, 0x20)
        struct.pack_into('<I', table, 4, fletcher32(bytes(table[8:])))
        b[offset:offset + len(table)] = table
    return bytes(b)


def main():
    default = os.environ.get('UEFITOOL_CORPUS', '~/UEFITool-corpus')
    corpus = os.path.expanduser(sys.argv[1] if len(sys.argv) > 1 else default)
    out = os.path.join(corpus, 'crafted', 'images')
    os.makedirs(out, exist_ok=True)
    images = {
        'crafted-nested-volumes-3000.bin': nested_volumes(),
        'crafted-capsule-with-unparseable-image.bin': capsule_with_unparseable_image(),
        'crafted-evsa-extended-entry-size-0.bin': evsa_extended_entry_size_0(corpus),
        'crafted-nvar-data-entry-linked-from-entry-0.bin': nvar_data_entry_linked_from_entry_0(),
        'crafted-intel-image-without-volumes.bin': intel_image_without_volumes(),
        'crafted-cpd-short-module-attributes.bin': cpd_short_module_attributes(),
        'crafted-ifwi16-partition-size-wrap.bin': ifwi16_partition_size_wrap(),
        'crafted-amd-every-entry-type.bin': amd_every_entry_type(),
    }
    for name, data in images.items():
        with open(os.path.join(out, name), 'wb') as f:
            f.write(data)
        print(f'{name}: {len(data)} bytes')


if __name__ == '__main__':
    main()
