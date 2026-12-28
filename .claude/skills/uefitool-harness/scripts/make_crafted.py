#!/usr/bin/env python3
"""Writes the crafted test images into <corpus>/crafted/images.

Each image triggers a parser bug, or reaches parser code, that real images in the corpus don't reach,
and the crafted snapshot set (CTest crafted_<backend>) pins down how it parses.
Builders to start from: volume(files) with ffs_file() and section() for FFS, fit_volume(items) for a volume at
the top of 4 GB whose FIT points to the items, acm_v0_with_info_table() for ACMs. hashlib has sm3 through
OpenSSL 3, for SM2 key hashes.
Usage: python3 -I make_crafted.py [<corpus root>], by default UEFITOOL_CORPUS or ~/UEFITool-corpus
       python3 -I make_crafted.py --only NAME OUT   writes one crafted image to OUT, to look at before recording
       python3 -I make_crafted.py --try NAME [--brute-force]   prints the snapshot of one crafted image, made in
           a temporary folder and parsed with the plain build's snapshot tool, never written to the corpus
       python3 -I make_crafted.py --worst-case NAME OUT   writes an input at a size limit, to time by hand
"""
import base64
import functools
import hashlib
import json
import lzma
import os
import random
import struct
import subprocess
import sys
import tempfile
import uuid
import zlib

# With -I the folder of this script isn't searched
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import elfimages  # noqa: E402
import elfsigned  # noqa: E402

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
    so every level nests one deeper. Overflowed the stack before the nesting limit."""
    total = levels * step + 0x100
    b = bytearray(b'\xff' * total)
    for k in range(levels):
        p = k * step
        b[p:p + 0x48] = volume_header(total - p)
    return bytes(b)


def capsule_with_unparseable_image():
    """A fuzzer input with a valid 1Ch-byte UEFI capsule header and a body that isn't an image.
    The capsule's image error made the whole input get parsed again as a second root."""
    return bytes.fromhex(
        'b9829153b5ab9143b69ae3a943f72fcc1c0000000d0078047e00000000000000000000000a00000000ffffffffffffffffff'
        'ffffffffffffffffff00000051ffffffaa550000ffffffffffffffffffffffffffff00000000000008000000000d00000000'
        '0000000000000002000000000008000000000011000002000000')


# The file of the corpus that gives the SHA-256 of each base image, a corpus image that crafted ones are made from.
# The repository names no image of a corpus, by its hash either.
BASE_IMAGES = os.path.join('crafted', 'base-images.json')
EVSA_BASE = 'evsa'
INSYDE_BASE = 'insyde'
FLASH_MAP_VARIABLE_BASE = 'flash-map-variable'


def read_json(path):
    """The content of a JSON file, or None"""
    try:
        with open(path, encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def corpus_image(corpus, base):
    """The path of the corpus image that BASE_IMAGES gives for this base, or None. corpus.json has its name."""
    sha256 = (read_json(os.path.join(corpus, BASE_IMAGES)) or {}).get(base)
    if not sha256:
        return None
    records = read_json(os.path.join(corpus, 'corpus.json')) or []
    names = [r['name'] for r in records if r.get('sha256') == sha256]
    return os.path.join(corpus, 'images', names[0]) if names else None


def evsa_extended_entry_size_0(corpus):
    """The EVSA base image with its first EVSA data entry turned into an extended one with Size 0.
    The entry checksum read about 4 GB and crashed every build."""
    b = bytearray(open(corpus_image(corpus, EVSA_BASE), 'rb').read())
    entry = 0x320064
    assert b[entry] == 0xEF, 'unexpected base image content'
    attrs = struct.unpack_from('<I', b, entry + 8)[0]
    struct.pack_into('<H', b, entry + 2, 0)                    # Size
    struct.pack_into('<I', b, entry + 8, attrs | 0x10000000)   # extended header attribute
    struct.pack_into('<I', b, entry + 12, 4)                   # extended data length
    return bytes(b)


def evsa_entry_checksum(b, entry):
    """Sets the checksum of a plain EVSA entry: the 8-bit sum of the entry from its size field on is zero."""
    size = struct.unpack_from('<H', b, entry + 2)[0]
    b[entry + 1] = -sum(b[entry + 2:entry + size]) & 0xFF


def phoenix_flash_map_variables(corpus):
    """The flash map variable base image with its FlashMap variable listing one entry fewer than it holds, and its
    PartNumber variable holding a flash map header that claims an entry it has no room for. A flash map in a
    variable was shown as plain data."""
    b = bytearray(open(corpus_image(corpus, FLASH_MAP_VARIABLE_BASE), 'rb').read())
    flash_map, part_number = 0x4AE122, 0x4ADE16
    assert b[flash_map + 0xC:flash_map + 0x16] == b'_FLASH_MAP' and b[part_number] == 0xEF, \
        'unexpected base image content'
    struct.pack_into('<H', b, flash_map + 0xC + 10, 20)
    b[part_number + 0xC:part_number + 0x1C] = b'_FLASH_MAP' + struct.pack('<HI', 1, 0)
    evsa_entry_checksum(b, flash_map)
    evsa_entry_checksum(b, part_number)
    return bytes(b)


def phoenix_file(name, ftype, body, wrong_data=False):
    """A file of older Phoenix firmware: the fields of an FFS file header in another order, with a GUID or a name.
    Header and data add up to zero with their checksums, and a pad file has none of its data."""
    header = bytearray(bytes([0xF8, 0, 0, 0]) + (24 + len(body)).to_bytes(3, 'little') + bytes([ftype]) + name)
    header[2] = -(sum(header) - 0xF8) & 0xFF
    if ftype != 0xF0:
        header[3] = (-sum(body) + (1 if wrong_data else 0)) & 0xFF
    return bytes(header) + body


def older_phoenix_volume():
    """The last 128 KB of a flash of older Phoenix firmware: a range of data, and one of files that follow each
    other without alignment, as their sections do. One has packed sections, and one a wrong checksum of its data.
    Its files are replaced in their places, and none can get another size."""
    def name(text):
        field = text.encode().ljust(15, b'\0')
        return field[:8] + b'\xff' + field[8:]

    def files_range(guid, address, size):
        return bytes.fromhex(guid) + struct.pack('<II', address, size)
    ranges = (files_range('630FAEF68C5F1643A2EA76B9AF762756', 0xFFFE0000, 0x10000)
              + files_range('BA1FD9FE7BD3EA4E87292EF29FB37A78', 0xFFFF0000, 0x10000))
    # A UI section with the name "Packed" and a raw section, in EFI 1.1 compression
    packed = bytes.fromhex('3C0000005200000000345255B645635D7BE12127E627A7A77C66621A686D15A170EB7007'
                           'F620007F069C0C82E5127CDC35EDFAA5E5AB6135D38BD4AF2A336E71B2FFD000')
    files = phoenix_file(name('volumedir.bin2'), 0x01, struct.pack('<BBHI', 1, 0, 8, 8 + len(ranges)) + ranges)
    files += phoenix_file(b'\x21' * 16, 0x06, section(0x15, 'Peim\0'.encode('utf-16-le')) + section(0xD1, b'ab')
                          + section(0x19, b'raw data'))
    files += b'\xff' * 5
    files += phoenix_file(b'\x22' * 16, 0x07, section(0xC6, b'abcd') + section(0x01, packed))
    files += phoenix_file(b'\x23' * 16, 0x02, section(0x19, b'more raw data'), wrong_data=True)
    files += phoenix_file(name('0000000021'), 0xC3, b'\x90' * 0x101)
    files += b'\xff' * 0x100
    files += phoenix_file(b'\xff' * 16, 0xF0, b'\xff' * (0x10000 - 24 - len(files)))
    return b'\xff' * 0x10000 + files


def nvar_data_entry_linked_from_entry_0():
    """A volume with one NVAR store, where entry 0 links to a data-only entry.
    The link search skipped entry 0 and called the data entry an invalid link."""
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
    The Intel image failed with "stores not found", and the input was parsed again as a second root."""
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
    Its CompressedSize was read from the bytes after the extension and made MOD 80h bytes long."""
    cpd = bytearray(b'\xff' * 0x400)
    struct.pack_into('<4sIBBBBI', cpd, 0, b'$CPD', 3, 1, 1, 0x10, 0, 0)
    for k, (name, offset) in enumerate(((b'DATA', 0x100), (b'MOD.met', 0x140), (b'MOD', 0x180))):
        struct.pack_into('<12sIII', cpd, 0x10 + 24 * k, name, offset, 0x40, 0)
    struct.pack_into('<IIIII', cpd, 0x140, 10, 8, 0, 0, 0x80)   # extension type and length, end, CompressedSize
    return fpt_with_cpd(cpd)


def fpt_with_cpd(cpd):
    """A descriptor image whose ME region has an FPT with one FTPR partition, which holds the given CPD."""
    fpt = bytearray(b'\xff' * 0x1000)
    struct.pack_into('<4sIBBBB', fpt, 0, b'$FPT', 1, 0x20, 0x10, 0x20, 0)
    struct.pack_into('<4s4sII12x4x', fpt, 0x20, b'FTPR', b'\xff' * 4, 0x1000, len(cpd))
    fpt[0x20 + 31] = 0                                         # EntryValid
    return me_image(bytes(fpt) + bytes(cpd))


def cpd_unknown_header_version():
    """A CPD of header version 3. Only versions 1 and 2 are known, and for others the entries were read from
    offset 0, over the CPD header itself."""
    cpd = bytearray(b'\xff' * 0x200)
    struct.pack_into('<4sIBBBBI', cpd, 0, b'$CPD', 1, 3, 1, 0x10, 0, 0)
    struct.pack_into('<12sIII', cpd, 0x10, b'DATA', 0x100, 0x40, 0)
    return fpt_with_cpd(cpd)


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


def guid_bytes(text):
    return uuid.UUID(text).bytes_le


FFS3_GUID = guid_bytes('5473C07A-3DCB-4DCA-BD6F-1E9689E7349A')
OTHER_GUID = '22222222-0000-0000-0000-000000000001'
CBFS_ALIGNMENT, CBFS_FIRST_AREA = 64, 0x400
CBFS_BOOTBLOCK, CBFS_PAYLOAD, CBFS_RAW = 0x01, 0x20, 0x50


def ffs_file(name, ftype, body, state=0xF8):
    """An FFS file with a valid header checksum, no data checksum, and its state for erase polarity 1."""
    size = 24 + len(body)
    hdr = bytearray(guid_bytes(name) + b'\0\0' + bytes([ftype, 0]) + size.to_bytes(3, 'little') + b'\0')
    hdr[16] = (-sum(hdr)) & 0xFF
    hdr[17] = 0xAA
    hdr[23] = state
    return bytes(hdr) + body


def large_ffs_file(name, ftype, body, state=0xF8):
    """An FFS file with the large file attribute and the header of FFSv3 volumes: Size 0, and the real size in the
    64-bit ExtendedSize after the state."""
    hdr = bytearray(guid_bytes(name) + b'\0\0' + bytes([ftype, 0x01]) + b'\0\0\0\0'
                    + struct.pack('<Q', 32 + len(body)))
    hdr[16] = (-sum(hdr)) & 0xFF
    hdr[17] = 0xAA
    hdr[23] = state
    return bytes(hdr) + body


def section(stype, body):
    return (4 + len(body)).to_bytes(3, 'little') + bytes([stype]) + body


def ext_section(stype, body, size=None):
    """A section with the extended header of FFSv3 volumes, Size FFFFFFh and the real size after it."""
    return b'\xff\xff\xff' + bytes([stype]) + struct.pack('<I', 8 + len(body) if size is None else size) + body


def sections(*secs):
    """Sections one after another, each aligned to 4 bytes with zeros as the PI spec asks."""
    out = b''
    for s in secs:
        out += b'\0' * (-len(out) % 4) + s
    return out


def raw_section(tag):
    return section(0x19, tag)


def volume(files, size=0x2000, fs_guid=None, empty=0xFF):
    """An FFSv2 volume, or a volume of the given file system GUID, holding files aligned to 8 bytes. The empty
    byte sets the erase polarity and fills the alignment and the free space."""
    h = bytearray(volume_header(size, checksum=True))
    if fs_guid or empty != 0xFF:
        if fs_guid:
            h[0x10:0x20] = fs_guid
        if empty != 0xFF:
            struct.pack_into('<I', h, 0x2C, 0x0004F6FF)
        struct.pack_into('<H', h, 0x32, 0)
        struct.pack_into('<H', h, 0x32, (-sum(struct.unpack('<36H', h))) & 0xFFFF)
    fill = bytes([empty])
    body = b''.join(f + fill * (-len(f) % 8) for f in files)
    v = bytes(h) + body
    assert len(v) <= size
    return v + fill * (size - len(v))


def named_volume(name, files, size=0x1000):
    """An FFSv2 volume with an extended header that holds its GUID, in front of the files."""
    extended = guid_bytes(name) + struct.pack('<I', 0x14)
    v = bytearray(volume([extended] + files, size))
    struct.pack_into('<HH', v, 0x32, 0, 0x48)
    struct.pack_into('<H', v, 0x32, (-sum(struct.unpack('<36H', v[:0x48]))) & 0xFFFF)
    return bytes(v)


def pad_files_erase_polarity_0():
    """Pad files of 00h in a volume of erase polarity 0, one with data after its free space. Pad files took FFh
    as their empty byte whatever their volume's polarity, so their 00h read as data."""
    pad = ffs_file(OTHER_GUID, 0xF0, b'\0' * 0x40, state=0x07)
    pad_with_data = ffs_file('22222222-0000-0000-0000-000000000002', 0xF0, b'\0' * 0x20 + b'DATA' * 4, state=0x07)
    raw = ffs_file('22222222-0000-0000-0000-000000000003', 0x01, b'raw file', state=0x07)
    return volume([pad, pad_with_data, raw], empty=0x00)


def raw_file_probes():
    """Raw files without sections that hold a TE image and an ACPI table. Raw files were searched only for
    volumes and stores, so the images and tables in them showed as plain data."""
    te = struct.pack('<HHBBHIIQ', 0x5A56, 0x8664, 1, 0x0B, 0x200, 0x1000, 0x1000, 0xFFF00000) + bytes(16)
    aml = b'\x10\x0a' * 8
    acpi = bytearray(b'SSDT' + struct.pack('<IBB', 36 + len(aml), 2, 0) + b'OEMID ' + b'RAWPROBE'
                     + struct.pack('<I4sI', 1, b'INTL', 0x20200925) + aml)
    acpi[9] = (-sum(acpi)) & 0xFF
    return volume([ffs_file('11111111-0000-0000-0000-000000000010', 0x01, te + b'code' * 8),
                   ffs_file('11111111-0000-0000-0000-000000000011', 0x01, bytes(acpi))])


def fujitsu_packed(stream):
    """Packed data of Fujitsu in one piece, around a stream with the sizes of its packed and unpacked data."""
    unpacked = stream[4:8]
    return (b'\x01\0\0\0' + unpacked + (20 + len(stream)).to_bytes(4, 'little') + unpacked
            + len(stream).to_bytes(4, 'little') + stream)


def lzma_alone(data):
    """LZMA data with the 13-byte header EDK2 uses, the decompressed size in it and an end marker."""
    b = bytearray(lzma.compress(data, format=lzma.FORMAT_ALONE,
                                filters=[{'id': lzma.FILTER_LZMA1, 'dict_size': 1 << 16}]))
    b[5:13] = struct.pack('<Q', len(data))
    return bytes(b)


def compressed_vtf_after_real_one():
    """A volume ending in a VTF, then a volume whose LZMA section holds a volume with another VTF. The VTF
    parsed last replaced the real one, so the image lost its addresses and FIT to the message that the last VTF
    is inside a compressed item."""
    vtf, lzma_guid = '1BA0062E-C779-4582-8566-336AE8F78F09', 'EE4E5898-3914-4259-9D6E-DC7BD79403CF'
    real = volume([ffs_file(vtf, 0x01, b'\0' * (0x1000 - 0x48 - 24))], size=0x1000)
    inner = volume([ffs_file(vtf, 0x01, b'\0' * 0x20)], size=0x1000)
    packed = guided(lzma_guid, 0x01, b'', lzma_alone(section(0x17, inner)))
    return real + volume([ffs_file('33333333-0000-0000-0000-000000000004', 0x02, packed)])


def short_section_headers():
    """Compressed, version and postcode sections too short for their headers, in an FFSv2 volume and with
    extended headers in an FFSv3 one. Their fields were read before the size check, past the section's end."""
    v2 = sections(section(0x01, b''), section(0x14, b''), section(0x14, b'\x07'), section(0xF0, b''),
                  section(0x20, b'\x01\x02'), raw_section(b'end2'))
    v3 = sections(*[ext_section(t, b'', 8) for t in (0x01, 0x14, 0xF0, 0x20, 0x18, 0x02)], raw_section(b'end3'))
    return (volume([ffs_file('11111111-0000-0000-0000-000000000005', 0x02, v2)], 0x1000)
            + volume([ffs_file('11111111-0000-0000-0000-000000000006', 0x02, v3)], 0x1000, FFS3_GUID))


def depex_expressions():
    """A driver with a DXE dependency section for every opcode and every error, and PEI and MM ones. The
    expressions of BEFORE and AFTER sections were dropped, and one with END before its last opcode showed
    the opcodes after END as the whole expression."""
    BEFORE, AFTER, PUSH, AND, OR, NOT, TRUE, FALSE, END, SOR = range(10)
    g1, g2, g3 = (guid_bytes('33333333-0000-0000-0000-00000000000%d' % k) for k in (1, 2, 3))
    bodies = [
        bytes([END]),                                           # too short
        bytes([BEFORE]) + g1 + bytes([END]),
        bytes([BEFORE]) + g1 + bytes([END, END]),               # too long for BEFORE
        bytes([BEFORE]) + g1 + bytes([TRUE]),                   # BEFORE without END
        bytes([AFTER]) + g2 + bytes([END]),
        bytes([AFTER]) + g2 + bytes([END, END]),                # too long for AFTER
        bytes([AFTER]) + g2 + bytes([TRUE]),                    # AFTER without END
        bytes([SOR, END]),                                      # too short for SOR
        bytes([SOR, PUSH]) + g3 + bytes([END]),
        bytes([PUSH]) + g3,                                     # too short for PUSH
        bytes([TRUE, END, FALSE, END]),                         # END before the last opcode
        bytes([TRUE, BEFORE]) + g1 + bytes([END]),              # misplaced BEFORE
        bytes([TRUE, AFTER]) + g1 + bytes([END]),               # misplaced AFTER
        bytes([TRUE, SOR, END]),                                # misplaced SOR
        bytes([PUSH]) + g1 + bytes([PUSH]) + g2 + bytes([AND, PUSH]) + g3
        + bytes([NOT, OR, TRUE, AND, FALSE, OR, END]),
        bytes([TRUE, 0x42, END]),                               # unknown opcode
    ]
    secs = sections(*[section(0x13, b) for b in bodies], section(0x1B, bytes([TRUE, END])),
                    section(0x1C, bytes([FALSE, END])))
    return volume([ffs_file('11111111-0000-0000-0000-000000000007', 0x07, secs)])


def pe_header_offset_wraps():
    """A PE32 section whose DOS header puts the PE header at FFFFFFF8h. A 32-bit build added that to the body
    pointer, wrapped around to 8 bytes before the body, and passed the size check."""
    dos = bytearray(64)
    dos[0:2] = b'MZ'
    dos[0x3C:0x40] = struct.pack('<I', 0xFFFFFFF8)
    secs = section(0x10, bytes(dos) + b'PE\0\0' + bytes(60))
    return volume([ffs_file('11111111-0000-0000-0000-000000000002', 0x07, secs)])


def guided(guid, attrs, extra, body, data_offset=None, ext=False):
    """A GUIDed section with extra bytes (a CRC or a certificate) between its header and the data."""
    if data_offset is None:
        data_offset = (8 if ext else 4) + 20 + len(extra)
    rest = guid_bytes(guid) + struct.pack('<HH', data_offset, attrs) + extra + body
    return ext_section(0x02, rest) if ext else section(0x02, rest)


def guided_sections():
    """GUIDed sections with valid and invalid CRC32, RSA2048/SHA256 signatures with every certificate type
    and subtype, ProcessingRequired on an unknown GUID, Intel legacy and empty LZMA data, broken Tiano data,
    and an empty and a valid LZMA compressed section. The section GUID was missing from the parsing data, and
    the LZMA info had stray newlines."""
    crc_guid, signed_guid, rsa_guid = ('FC1BCDB0-7D31-49AA-936A-A4600D9DD083',
                                       '0F9D89E8-9259-4F76-A5AF-0C89E34023DF',
                                       'A7717414-C616-4977-9420-844712A735BF')
    lzma_guid, tiano_guid = 'EE4E5898-3914-4259-9D6E-DC7BD79403CF', 'A31280AD-481E-41B6-95E8-127F4C984779'
    inner = raw_section(b'data')
    crc = raw_section(b'crc!')
    rsa_cert = struct.pack('<IHH', 24 + 528, 0x200, 0x0EF1) + guid_bytes(rsa_guid) + b'\x5a' * 528
    secs = sections(
        guided(crc_guid, 0x00, struct.pack('<I', zlib.crc32(crc)), crc),          # no AuthStatusValid
        guided(crc_guid, 0x02, struct.pack('<I', 0x12345678), crc),               # invalid CRC32
        guided(rsa_guid, 0x00, b'\x5a' * 528, inner, 24),                         # no ProcessingRequired
        guided(signed_guid, 0x01, rsa_cert, inner, 24),
        guided(signed_guid, 0x01, struct.pack('<IHH', 24, 0x200, 0x0EF1) + guid_bytes(OTHER_GUID), inner, 24),
        guided(signed_guid, 0x01, struct.pack('<IHH', 8, 0x200, 0x0002), inner, 24),
        guided(OTHER_GUID, 0x01, b'', inner),
        guided(lzma_guid, 0x01, b'', b'\0\0\0\0' + lzma_alone(raw_section(b'lgcy'))),
        guided(lzma_guid, 0x01, b'', lzma_alone(b'')),
        guided(tiano_guid, 0x01, b'', struct.pack('<II', 8, 0x10) + b'\x55' * 8),
        section(0x01, struct.pack('<IB', 0, 2) + lzma_alone(b'')),
        section(0x01, struct.pack('<IB', 8, 2) + lzma_alone(raw_section(b'lzma'))),
    )
    return volume([ffs_file('11111111-0000-0000-0000-000000000003', 0x02, secs)])


def brotli_sections():
    """Brotli compressed sections: an intact one that unpacks to a raw section, one with a damaged byte and one
    cut short, whose decompression fails."""
    data = bytes.fromhex('e20700bfe8e62cd5364bb688a9797c381c0fc787a72a02155528c45446c4191d'
                         '78555287f1e1f7f45e0a66a508')
    damaged = data[:20] + bytes([data[20] ^ 0xFF]) + data[21:]
    sizes = struct.pack('<QQ', 0x40, 0x1000)  # of the unpacked data and of the decoder's scratch buffer
    secs = sections(*[guided('3D532050-5CDA-4FD0-879E-0F7F630D5AFB', 0x01, b'', sizes + stream)
                      for stream in (data, damaged, data[:30])])
    return volume([ffs_file('11111111-0000-0000-0000-000000000004', 0x02, secs)])


def guided_section_certificate_wraps():
    """A signed GUIDed section whose certificate length takes the data offset past 64 KB. The offset was summed
    in 16 bits, wrapped to 8, and the section data started inside its header."""
    cert = struct.pack('<IHH', 0x10000 - 24 + 8, 0x200, 0x0002)
    secs = sections(guided('0F9D89E8-9259-4F76-A5AF-0C89E34023DF', 0x01, cert, raw_section(b'data'), 24))
    return volume([ffs_file('11111111-0000-0000-0000-000000000008', 0x02, secs)])


def guided_section_signed_data_offsets():
    """Signed GUIDed sections whose DataOffset points past the certificate, as EDK2 builds them without
    ProcessingRequired, also with the extended header in FFSv3, and sections whose DataOffset points into the
    certificate. The certificate was added to a DataOffset that already covered it, and the data was lost."""
    rsa_guid, signed_guid = 'A7717414-C616-4977-9420-844712A735BF', '0F9D89E8-9259-4F76-A5AF-0C89E34023DF'
    rsa_block = guid_bytes('51AA59DE-FDF2-4EA3-BC63-875FB7842EE9') + b'\x11' * 256 + b'\x22' * 256
    cert = struct.pack('<IHH', 24 + 528, 0x200, 0x0EF1) + guid_bytes(rsa_guid) + b'\x5a' * 528
    inner = raw_section(b'data')
    ffs2 = sections(
        guided(rsa_guid, 0x02, rsa_block, inner, 0x18 + len(rsa_block)),
        guided(rsa_guid, 0x02, rsa_block, inner, 0x30),
        guided(signed_guid, 0x02, cert, inner, 0x18 + len(cert)),
        guided(signed_guid, 0x02, cert, inner, 0x20),
    )
    ffs3 = sections(guided(rsa_guid, 0x02, rsa_block, inner, 0x1C + len(rsa_block), ext=True))
    return (volume([ffs_file('11111111-0000-0000-0000-000000000009', 0x02, ffs2)])
            + volume([ffs_file('11111111-0000-0000-0000-00000000000A', 0x02, ffs3)], fs_guid=FFS3_GUID))


def ffs3_extended_section_headers():
    """An FFSv3 volume with GUIDed, freeform, version, Phoenix and Insyde postcode, compressed and raw
    sections, each with the extended section header."""
    secs = sections(
        guided(OTHER_GUID, 0x00, b'', raw_section(b'in3!'), ext=True),
        ext_section(0x18, guid_bytes(OTHER_GUID) + b'free'),
        ext_section(0x14, struct.pack('<H', 7) + 'v1\0'.encode('utf-16-le')),
        ext_section(0xF0, struct.pack('<I', 0xAB)),
        ext_section(0x20, struct.pack('<I', 0xCD)),
        ext_section(0x01, struct.pack('<IB', 8, 2) + lzma_alone(raw_section(b'lz3!'))),
        ext_section(0x19, b'raw3'),
    )
    return volume([ffs_file('11111111-0000-0000-0000-000000000004', 0x02, secs)], fs_guid=FFS3_GUID)


def nvar_ext_entry(data, ext_attrs, middle=b'', good=True):
    """A valid NVAR entry with a GUID and an ASCII name, whose extended header ends in a checksum."""
    attrs = 0x96
    size = 10 + 16 + 4 + len(data) + 1 + len(middle) + 1 + 2
    ext_size = 1 + len(middle) + 1 + 2
    partial = sum(data) + ext_attrs + sum(middle) + sum(struct.pack('<HH', ext_size, size)) + attrs
    checksum = (-partial) & 0xFF if good else 0x10
    ext = bytes([ext_attrs]) + middle + bytes([checksum]) + struct.pack('<H', ext_size)
    body = guid_bytes(OTHER_GUID) + b'Ext\0' + data + ext
    return b'NVAR' + struct.pack('<H', 10 + len(body)) + b'\xff\xff\xff' + bytes([attrs]) + body


def nvar_extended_headers():
    """An NVAR store with entries whose extended headers hold a valid checksum, an invalid one, and a time
    based authentication timestamp and hash. The checksum info doubled its comma, and the checksum it asked for
    was right only when the stored one was zero."""
    store = (nvar_ext_entry(b'\x11\x22\x33\x44', 0x01) + nvar_ext_entry(b'\x11\x22\x33\x44', 0x01, good=False)
             + nvar_ext_entry(b'\x55\x66', 0x21, struct.pack('<Q', 0x1122334455667788) + bytes(range(32))))
    store += b'\xff' * (0x100 - len(store))
    return volume([ffs_file('CEF5B9A3-476D-497F-9FDC-E98143E0422C', 0x01, store)], 0x1000)


def vss_variable(name, data, align=1):
    n = (name + '\0').encode('utf-16-le')
    v = b'\xaa\x55\x3f\x00' + struct.pack('<III', 7, len(n), len(data)) + guid_bytes(OTHER_GUID) + n + data
    return v + b'\xff' * (-len(v) % align)


def nvram_nss_and_fdc_vss2():
    """An NVRAM volume with an Apple NSS store, and an Insyde FDC store holding a VSS2 store with the FDC GUID
    and an erased size, which takes the size of the FDC store."""
    nss_vars = vss_variable('Nss', b'\x01\x02')
    nss = struct.pack('<IIBBHI', 0x53534E24, 16 + len(nss_vars) + 0x10, 0x5A, 0xFE, 0, 0)
    nss += nss_vars + b'\xff' * 0x10
    vss2 = guid_bytes('DDCF3616-3275-4164-98B6-FE85707FFE7D') + struct.pack('<IBBHI', 0xFFFFFFFF, 0x5A, 0xFE, 0, 0)
    fdc = struct.pack('<II', 0x4344465F, 0x400) + volume_header(0x3F8, checksum=True)[:0x48]
    fdc += vss2 + vss_variable('Fdc', b'\x03\x04\x05', 4)
    fdc += b'\xff' * (0x400 - len(fdc))
    return volume([], 0x1000, guid_bytes('FFF12B8D-7696-4C8B-A985-2747075B4F50'))[:0x48] + nss + fdc + \
        b'\xff' * (0x1000 - 0x48 - len(nss) - len(fdc))


def nvram_fdc_vss2_copied_size():
    """An Insyde FDC store holding a VSS2 store with the FDC GUID and the size of the main store it was copied
    from, larger than the FDC store. Only an erased size took the FDC store's, so the variables were hidden."""
    vss2 = guid_bytes('DDCF3616-3275-4164-98B6-FE85707FFE7D') + struct.pack('<IBBHI', 0x15FB8, 0x5A, 0xFE, 0, 0)
    fdc = struct.pack('<II', 0x4344465F, 0x400) + volume_header(0x3F8, checksum=True)[:0x48]
    fdc += vss2 + vss_variable('Default', b'\x06\x07', 4)
    fdc += b'\xff' * (0x400 - len(fdc))
    return volume([], 0x1000, guid_bytes('FFF12B8D-7696-4C8B-A985-2747075B4F50'))[:0x48] + fdc + \
        b'\xff' * (0x1000 - 0x48 - len(fdc))


def nvram_store_failures():
    """An NVRAM volume with stores whose signature matches but which can't be parsed: a VSS2 store with an
    unwritten size and a variable after it, a VSS store too small for its header, an unused VSS store, and a
    VSS store with a broken variable. The parsers failed without a word, and the stores became padding."""
    def header(signature, size):
        return signature + struct.pack('<IBBHI', size, 0x5A, 0xFE, 0, 0)
    gap = b'\xff' * 0x10
    broken = b'\xaa\x56' + b'\0' * 0x1E
    body = (header(guid_bytes('DDCF3617-3275-4164-98B6-FE85707FFE7D'), 0xFFFFFFFF) + vss_variable('Lost', b'\x01')
            + gap + header(b'$VSS', 0x10) + gap + header(b'$VSS', 0xFFFFFFFF) + gap
            + header(b'$VSS', 16 + len(broken)) + broken)
    return volume([], 0x1000, guid_bytes('FFF12B8D-7696-4C8B-A985-2747075B4F50'))[:0x48] + body + \
        b'\xff' * (0x1000 - 0x48 - len(body))


LEAKED_KEYS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..', 'common',
                           'leakedkeys.pem')


def der_element(data, pos):
    """The contents of the DER element at pos, and the position after it."""
    length, pos = data[pos + 1], pos + 2
    if length & 0x80:
        count = length & 0x7F
        length, pos = int.from_bytes(data[pos:pos + count], 'big'), pos + count
    return data[pos:pos + length], pos + length


def leaked_rsa_moduli(description):
    """The big-endian moduli of the RSA keys in common/leakedkeys.pem whose description starts with this text.
    Each key is a SubjectPublicKeyInfo: the algorithm, then a bit string holding the modulus and exponent."""
    moduli, name, text = [], None, None
    with open(LEAKED_KEYS) as f:
        for line in (raw.strip() for raw in f):
            if line == '-----BEGIN PUBLIC KEY-----':
                text = ''
            elif line == '-----END PUBLIC KEY-----':
                if name.startswith(description):
                    info, _ = der_element(base64.b64decode(text), 0)
                    _, after_algorithm = der_element(info, 0)
                    bits, _ = der_element(info, after_algorithm)
                    key, _ = der_element(bits[1:], 0)
                    modulus, _ = der_element(key, 0)
                    moduli.append(modulus.lstrip(b'\0'))
                text = None
            elif text is not None:
                text += line
            elif line and not line.startswith('#'):
                name = line
    return moduli


def leaked_keys():
    """An Aptio capsule signed with leaked MSI firmware keys, holding an AMI firmware key file with another one
    and an RSA2048/SHA256 GUIDed section signed with the EDK2 test key. The keys come from the leaked keys file;
    no corpus image holds them in these places."""
    msi = leaked_rsa_moduli('MSI firmware image signing key')
    edk2 = leaked_rsa_moduli('EDK2 RSA2048/SHA256 test signing key')[0]
    assert all(len(modulus) == 256 for modulus in msi[:3] + [edk2])
    sha256 = guid_bytes('51AA59DE-FDF2-4EA3-BC63-875FB7842EE9')
    rsa_guid = 'A7717414-C616-4977-9420-844712A735BF'
    rsa_block = sha256 + edk2 + b'\x5a' * 256
    rom = volume([
        ffs_file('3FEEC852-F14C-4E7F-97FD-4C3A8C5BBECC', 0x02, raw_section(msi[2])),
        ffs_file('11111111-0000-0000-0000-00000000000B', 0x02,
                 sections(guided(rsa_guid, 0x01, rsa_block, raw_section(b'data'), 0x18))),
    ])
    # The certificate holds the signing key, then the root key, each with a hash type and a signature
    certificate = (struct.pack('<IHH', 0x438, 0x200, 0x0EF1) + guid_bytes(rsa_guid)
                   + sha256 + msi[0] + b'\x5a' * 256 + sha256 + msi[1] + b'\x5a' * 256)
    header = (guid_bytes('4A3CA68B-7723-48FB-803D-578CC1FEC44D')
              + struct.pack('<IIIHH', 0x800, 0x10000, 0x800 + len(rom), 0x800, 0x20 + len(certificate))
              + certificate)
    return header + b'\0' * (0x800 - len(header)) + rom


def capsules():
    """A Toshiba capsule, and Toshiba, UEFI and Aptio capsules whose headers fail, which are parsed as
    plain images."""
    toshiba = guid_bytes('3BE07062-1D51-45D2-832B-F093257ED461')
    uefi = guid_bytes('3B6686BD-0D76-4030-B70E-B5519E2FC5A0')
    aptio_signed = guid_bytes('4A3CA68B-7723-48FB-803D-578CC1FEC44D')
    aptio_unsigned = guid_bytes('14EEBB90-890A-43DB-AED1-5D3C4588A418')
    body = volume([ffs_file('11111111-0000-0000-0000-000000000008', 0x01, b'toshiba!')], 0x1000)
    empty = volume([], 0x1000)
    return {
        'crafted-toshiba-capsule.bin': toshiba + struct.pack('<III', 0x1C, 0x1C + len(body), 4) + body,
        'crafted-toshiba-capsule-bad-header-size.bin': toshiba + struct.pack('<III', 0x10, 0x1C + len(body), 4)
        + body,
        'crafted-uefi-capsule-image-size-too-big.bin': uefi + struct.pack('<III', 0x1C, 0, 0x102C) + empty,
        'crafted-aptio-capsule-too-small.bin': aptio_signed + struct.pack('<IIIHH', 0x1C, 0, 0x20, 0x20, 0),
        'crafted-aptio-capsule-bad-offset.bin': aptio_unsigned + struct.pack('<IIIHH', 0x1C, 0, 0x1020, 0x10, 0)
        + empty,
    }


def descriptor(regions, v2=False, vscc=(), version=0xFFFFFFFF):
    """A descriptor with the given {region number: (base, limit)} in 4 KB blocks, and other regions unused."""
    d = bytearray(b'\xff' * 0x1000)
    d[0x10:0x14] = struct.pack('<I', 0x0FF0A55A)
    # Component section at 30h, region section at 40h, master section at 80h, or at 60h in v1 as in real legacy
    # descriptors, whose region table has room for 8 entries
    masters = 0x80 if v2 else 0x60
    struct.pack_into('<IIII', d, 0x14, 0x00040003, masters >> 4, 0, version)
    struct.pack_into('<I', d, 0x30, 0x00020000 if v2 else 0)      # ReadClockFrequency is 0 only in v1
    for k in range(16):
        struct.pack_into('<HH', d, 0x40 + 4 * k, *regions.get(k, (0x7FFF, 0)))
    struct.pack_into('<IIII', d, masters, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF)
    struct.pack_into('<BBH', d, 0xEFC, 0xE0 if vscc else 0, 2 * len(vscc), 0)
    for k, (vendor, dev0, dev1) in enumerate(vscc):
        struct.pack_into('<BBBBI', d, 0xE00 + 8 * k, vendor, dev0, dev1, 0, 0x20052005)
    return bytes(d)


def intel_region_limit_below_base():
    """A descriptor whose GbE region has base 3 and limit 1, the mark of an unused region. Its size wrapped
    around, and the padding after it covered the region itself and the BIOS region before it."""
    b = bytearray(b'\xff' * 0x5000)
    b[0:0x1000] = descriptor({2: (1, 1), 1: (2, 2), 3: (3, 1), 4: (4, 4)})
    b[0x2000:0x3000] = volume([], 0x1000)
    return bytes(b)


def intel_descriptor_backup_differs():
    """A 16 KB descriptor region, as from Meteor Lake on, whose backup copy at 1000h differs from the descriptor
    in one OEM byte, as after an edit made to one of them only."""
    b = bytearray(b'\xff' * 0x6000)
    d = descriptor({0: (0, 3), 2: (4, 4), 1: (5, 5)}, v2=True)
    b[0:0x1000] = d
    backup = bytearray(d)
    backup[0xF00] = 0
    b[0x1000:0x2000] = backup
    b[0x5000:0x6000] = volume([], 0x1000)
    return bytes(b)


def intel_descriptor_16k_ese_and_fdv():
    """A 16 KB descriptor region with an unset hash, an FDV manifest at 800h, a padding region 9 and an ESE
    region 10 that holds no OSSE, as Meteor Lake images may have."""
    b = bytearray(b'\xff' * 0x9000)
    d = bytearray(descriptor({0: (0, 3), 2: (4, 4), 9: (5, 5), 10: (6, 6), 1: (7, 8)}, v2=True))
    d[0x320:0x340] = bytes(32)
    d[0x800:0x81C] = struct.pack('<7I', 4, 0xA1, 0x10000, 0, 0x8086, 0x20260101, 0x100)
    d[0x81C:0x820] = b'$MN2'
    b[0:0x1000] = d
    b[0x1000:0x2000] = d
    b[0x6000:0x7000] = b'\x5a' * 0x1000
    b[0x7000:0x9000] = volume([], 0x2000)
    return bytes(b)


def intel_descriptor_v2_every_region():
    """A v2 descriptor with every region in blocks 1 to 14 and the PTT region after a zero-filled block, and
    a VSCC table with a known and an unknown flash chip."""
    regions = {k: (k, k) for k in range(1, 15)}
    regions[15] = (16, 16)
    b = bytearray(b'\xff' * 0x11000)
    b[0:0x1000] = descriptor(regions, v2=True, vscc=((0xEF, 0x40, 0x18), (0xAB, 0xCD, 0xEF)), version=0x00200000)
    for k in range(3, 16):
        start = regions[k][0] * 0x1000
        b[start:start + 0x1000] = bytes([k]) * 0x10 + b'\x5a' * 0xFF0
    b[0x1000:0x2000] = volume([], 0x1000)
    b[0xF000:0x10000] = b'\0' * 0x1000
    return bytes(b)


ALL_HASHES, VALID_HASHES, UNKNOWN_HASHES = 'all', 'valid', 'unknown'


def bpm_v1_with_pmda(data_addr, data, kinds=ALL_HASHES):
    """A Boot Guard v1 boot policy without IBB segments, with PMDA elements of versions 1 and 2. The two hold
    right, wrong and unknown hashes of the data, or only right ones, or only one of an unknown algorithm."""
    sha256, sha1 = hashlib.sha256(data).digest(), hashlib.sha1(data).digest()
    acbp = b'__ACBP__' + struct.pack('<BBBBBBH', 0x10, 0, 1, 0, 0, 0, 0x10)
    ibbs = (b'__IBBS__\x01' + bytes(3) + struct.pack('<IQQIIQQ', 0, 0, 0, 0, 0, 0, 0)
            + struct.pack('<HH', 0x0B, 0) + bytes(32) + struct.pack('<I', 0xFFFFFFF0)
            + struct.pack('<HH', 0x0B, 32) + sha256 + b'\0')
    v1 = [(sha256, ), (b'\x5a' * 32, )] if kinds == ALL_HASHES else [(sha256, )]
    ranges1 = b''.join(struct.pack('<II', data_addr, len(data)) + h for h, in v1)
    # The size of the element counts what stands behind it: its version, the number of ranges and the ranges
    pmda1 = b'__PMDA__\x01' + struct.pack('<HII', 8 + len(ranges1), 1, len(v1)) + ranges1
    known, unknown = [(0x0004, 20, sha1), (0x000B, 32, sha256)], [(0x1234, 32, sha256)]
    v2 = {ALL_HASHES: known + unknown, VALID_HASHES: known, UNKNOWN_HASHES: unknown}[kinds]
    ranges2 = b''.join(struct.pack('<IIHH', data_addr, len(data), alg, n) + h for alg, n, h in v2)
    pmda2 = b'__PMDA__\x01' + struct.pack('<HII', 8 + len(ranges2), 2, len(v2)) + ranges2
    pmsg = (b'__PMSG__\x01' + struct.pack('<BHBHI', 0x10, 1, 0x10, 2048, 0x10001) + b'\x11' * 256
            + struct.pack('<HBHH', 0x14, 0x10, 2048, 0x0B) + b'\x22' * 256)
    return acbp + ibbs + (b'' if kinds == UNKNOWN_HASHES else pmda1) + pmda2 + pmsg


PMDA_VOLUME_SIZE = 0x10000


def volume_with_pmda(first_files, data_offset, data, kinds=ALL_HASHES):
    """A 64 KB volume at the top of 4 GB that starts with the given files, with a FIT pointing to a Boot Guard v1
    policy whose PMDA entries hash the data at an offset of the volume."""
    size = PMDA_VOLUME_SIZE
    base = 0x100000000 - size
    first = b''.join(f + b'\xff' * (-len(f) % 8) for f in first_files)
    bpm = bpm_v1_with_pmda(base + data_offset, data, kinds)
    bpm_file = ffs_file('44444444-0000-0000-0000-000000000002', 0x01, bpm)
    bpm_offset = 0x48 + len(first) + 24
    fit_offset = bpm_offset - 24 + len(bpm_file) + (-len(bpm_file) % 8) + 24
    fit = (b'_FIT_   ' + struct.pack('<IHBB', 2, 0x0100, 0, 0)
           + struct.pack('<QIHBB', base + bpm_offset, len(bpm), 0x0100, 0x0C, 0))
    fit_file = ffs_file('44444444-0000-0000-0000-000000000003', 0x01, fit)
    vtf_body = bytearray(0xE8)
    struct.pack_into('<I', vtf_body, len(vtf_body) - 0x40, base + fit_offset)
    vtf = ffs_file('1BA0062E-C779-4582-8566-336AE8F78F09', 0x03, bytes(vtf_body))
    files = first + b''.join(f + b'\xff' * (-len(f) % 8) for f in (bpm_file, fit_file))
    pad_size = size - 0x48 - len(files) - len(vtf) - 24
    pad = ffs_file('FFFFFFFF-FFFF-FFFF-FFFF-FFFFFFFFFFFF', 0xF0, b'\xff' * pad_size)
    image = volume([], size)[:0x48] + files + pad + vtf
    assert image[data_offset:data_offset + len(data)] == data
    return image


def boot_guard_v1_pmda():
    """A volume with a Boot Guard v1 policy whose PMDA entries hash the data of the first file: right and wrong
    SHA256 in version 1, and SHA1, SHA256 and an unknown algorithm in version 2. A SHA1 digest was compared with
    the whole 32-byte hash field, and an unknown algorithm was also reported as a hash mismatch."""
    data = bytes(range(0x40))
    data_file = ffs_file('44444444-0000-0000-0000-000000000001', 0x01, data)
    return volume_with_pmda([data_file], 0x48 + 24, data)


def revision_1_file(tag, attributes, body, wrong_header=False, wrong_data=False, wrong_tail=False, summed=None):
    """A freeform file of a revision 1 volume, with the checksums and the tail its attributes ask for, or with
    wrong ones, such as a sum over other data than its body. The tail is the inverse of the two checksums."""
    has_tail = attributes & 0x01
    size = 24 + len(body) + (2 if has_tail else 0)
    name = guid_bytes('55555555-0000-0000-0000-0000000000%02X' % tag)
    hdr = bytearray(name + b'\0\0' + bytes([0x02, attributes]) + size.to_bytes(3, 'little') + b'\0')
    hdr[16] = (-sum(hdr) + (0x21 if wrong_header else 0)) & 0xFF
    hdr[17] = ((-sum(summed or body) if attributes & 0x40 else 0x5A) + (0x43 if wrong_data else 0)) & 0xFF
    hdr[23] = 0xF8
    tail = bytes([~hdr[16] & 0xFF, ~hdr[17] & 0xFF ^ (0x65 if wrong_tail else 0)]) if has_tail else b''
    return bytes(hdr) + body + tail


def volume_with_wrong_fields(tag):
    """A revision 1 volume whose header checksum is wrong, with a file for each field that can be: the CRC32 of a
    section, the two checksums of a file and its tail. Behind them come one whose tail fits its two wrong
    checksums, and two that are summed over a section with a wrong CRC32, one of them as if it were right."""
    crc_guid, inner = 'FC1BCDB0-7D31-49AA-936A-A4600D9DD083', raw_section(b'crc!')
    crc_section = guided(crc_guid, 0x02, struct.pack('<I', 0x12345678 + tag), inner)
    right_section = guided(crc_guid, 0x02, struct.pack('<I', zlib.crc32(inner)), inner)
    files = [revision_1_file(tag, 0x00, crc_section),
             revision_1_file(tag + 1, 0x00, raw_section(b'header'), wrong_header=True),
             revision_1_file(tag + 2, 0x40, raw_section(b'data'), wrong_data=True),
             revision_1_file(tag + 3, 0x01, raw_section(b'tail'), wrong_tail=True),
             revision_1_file(tag + 4, 0x41, raw_section(b'both'), wrong_header=True, wrong_data=True),
             revision_1_file(tag + 5, 0x40, crc_section),
             revision_1_file(tag + 6, 0x40, crc_section, summed=right_section)]
    image = bytearray(volume(files, 0x400))
    image[0x37] = 1
    struct.pack_into('<II', image, 0x38, 1, 0x400)
    struct.pack_into('<H', image, 0x32, 0x1200 + tag)
    return bytes(image)


def wrong_fields_under_a_hash():
    """Two volumes with every wrong checksum, each in a section with a valid CRC32, and the first of them
    under the valid hashes of a Boot Guard v1 policy. A rebuild has to keep the fields of the first one, and to
    calculate those of the second, with the CRC32 over them."""
    volumes = volume_with_wrong_fields(0x10), volume_with_wrong_fields(0x20)
    files = []
    for i, v in enumerate(volumes):
        image = section(0x17, v)
        files.append(ffs_file('44444444-0000-0000-0000-00000000003%u' % i, 0x0B, guided(
            'FC1BCDB0-7D31-49AA-936A-A4600D9DD083', 0x02, struct.pack('<I', zlib.crc32(image)), image)))
    # The headers of the outer volume, the file and the CRC32 section with its checksum, and of the image section
    return volume_with_pmda(files, 0x48 + 24 + 28 + 4, volumes[0], VALID_HASHES)


def file_headers_under_a_hash():
    """Two files with right data checksums over sections with a wrong CRC32, the header of the first one under
    the valid hashes of a Boot Guard v1 policy. A rebuild corrects the second file. It has to copy the first
    one, as its data checksum can't follow the CRC32."""
    crc_guid, files = 'FC1BCDB0-7D31-49AA-936A-A4600D9DD083', []
    for i in range(2):
        body = guided(crc_guid, 0x02, struct.pack('<I', 0x12345678), raw_section(b'crc!'))
        size = 24 + len(body)
        name = guid_bytes('55555555-0000-0000-0000-00000000004%u' % i)
        hdr = bytearray(name + b'\0\0' + bytes([0x02, 0x40]) + size.to_bytes(3, 'little') + b'\0')
        hdr[16] = -sum(hdr) & 0xFF
        hdr[17] = -sum(body) & 0xFF
        hdr[23] = 0xF8
        files.append(bytes(hdr) + body)
    return volume_with_pmda(files, 0x48, files[0][:24], VALID_HASHES)


AMI_HASH_FILES = 'CBC91F44-A4BC-4A5B-8696-703451D0B053', '98DB68E0-5AB6-4A48-80C8-EAC6C51180FC'
LENOVO_DIGEST_FILES = 'F57757FC-2603-404F-AAE2-34C6232388E8', '9073C955-F663-4CFE-9C04-136E0CAF2836'
DELL_HASH_FILE = '85CB2173-621F-4745-A81E-98B9C5771AFE'
PHOENIX_HASH_FILE = '389CC6F2-1EA8-467B-AB8A-78E769AE2A15'


def filled(file):
    """A file with the empty bytes up to the next one"""
    return file + b'\xff' * (-len(file) % 8)


def hashed_volume(tag=0x50):
    """A volume with two files that a hash is to cover"""
    name = '55555555-0000-0000-0000-0000000000%02X'
    return volume([ffs_file(name % (tag + i), 0x02, raw_section(b'hashed!!' * 8)) for i in range(2)])


def driver_volume():
    """A volume with two drivers that can be taken out, for changes under a hash that people make"""
    files = []
    for i in range(2):
        name = ('Driver%u' % i).encode('utf-16-le') + bytes(2)
        body = sections(section(0x10, minimal_pe32_plus()), section(0x15, name))
        files.append(filled(ffs_file('55555555-0000-0000-0000-00000000006%u' % i, 0x07, body)))
    return volume(files)


def ami_hash_section(image, ranges, top):
    """AMI's hash file of version 2 with the hashes of (start, end) in an image, whose end will lie at the offset
    top, which is the 4 GB border"""
    entries = (hashlib.sha256(image[a:b]).digest() + struct.pack('<II', 0x100000000 - top + a, b - a)
               for a, b in ranges)
    return raw_section(b''.join(entries))


def hash_over_a_hash_file():
    """A volume, one with the AMI hashes of its two halves, and a volume at the top of 4 GB with the hashes of
    both. After a change in the first one, the hashes in the second are to be calculated before those over them."""
    drivers = hashed_volume()
    size, top = len(drivers), 2 * len(drivers) + TOP_VOLUME_SIZE
    inner = ami_hash_section(drivers, [(0, size // 2), (size // 2, size)], top)
    image = drivers + volume([ffs_file(AMI_HASH_FILES[1], 0x02, inner)])
    outer = ami_hash_section(image, [(size, 2 * size), (0, size)], top)
    return image + top_volume([filled(ffs_file(AMI_HASH_FILES[0], 0x02, outer))], 0xFFFFFFFF)


def hash_under_an_unknown_one():
    """A volume, and one at the top of 4 GB with its AMI hashes. A Boot Guard v1 policy has a hash of an unknown
    algorithm over these, so nothing tells whether they may change."""
    drivers = hashed_volume()
    size = len(drivers)
    hashes = ami_hash_section(drivers, [(0, size // 2), (size // 2, size)], size + PMDA_VOLUME_SIZE)
    file = ffs_file(AMI_HASH_FILES[0], 0x02, hashes)
    return drivers + volume_with_pmda([file], 0x48 + 24, hashes, UNKNOWN_HASHES)


def hashes_of_two_equal_volumes(drivers=None):
    """The same volume twice, and Dell's table with one entry, which stands for both. The hashes can only follow a
    change that both volumes get."""
    drivers = drivers or hashed_volume()
    entry = b''.join(hashlib.new(name, drivers).digest() for name in ('sha1', 'sha256', 'sha384', 'sha512'))
    table = ffs_file(DELL_HASH_FILE, 0x01, b'__MHTS__' + entry + b'\xff' * len(entry))
    return drivers * 2 + top_volume([filled(table)], 0xFFFFFFFF)


def hashes_of_one_of_two_equal_volumes():
    """The same volume twice, and one at the top of 4 GB with the AMI hashes of the first. The second needs none
    while it is a copy of the first, and is no longer covered after a change of it alone."""
    drivers = driver_volume()
    size = len(drivers)
    hashes = ami_hash_section(drivers, [(0, size // 2), (size // 2, size)], 2 * size + TOP_VOLUME_SIZE)
    return drivers * 2 + top_volume([filled(ffs_file(AMI_HASH_FILES[0], 0x02, hashes))], 0xFFFFFFFF)


def phoenix_range_listed_twice():
    """A volume, and one at the top of 4 GB with Phoenix's flash map and two hashes of the first one: the right
    one, and the one of blank bytes. Only the right one may follow a change."""
    drivers = hashed_volume()
    size = len(drivers) + TOP_VOLUME_SIZE
    flash_map = b'_FLASH_MAP' + struct.pack('<HI', 1, 0) + bytes(28) + struct.pack('<II', size, 0)
    hashes = (hashlib.sha256(data).digest() + struct.pack('<II', 0, len(drivers))
              for data in (drivers, b'\xff' * len(drivers)))
    table = b'$HASHTBL' + struct.pack('<I', 2) + b''.join(hashes)
    files = [ffs_file(PHOENIX_HASH_FILE, 0x01, table), ffs_file(OTHER_GUID, 0x01, flash_map)]
    return drivers + top_volume([filled(f) for f in files], 0xFFFFFFFF)


def cbfs_file(name, kind, data, attributes=b''):
    """A file of coreboot with the empty bytes up to the next one. Its name ends with a zero at least."""
    name = name.encode() + bytes(16 - len(name) % 16)
    first = 24 + len(name)
    header = struct.pack('>8sIIII', b'LARCHIVE', len(data), kind, first if attributes else 0,
                         first + len(attributes)) + name + attributes
    return header + data + b'\xff' * (-len(header + data) % CBFS_ALIGNMENT)


def cbfs_empty(size):
    """An empty file that takes so many bytes with its header"""
    header = struct.pack('>8sIIII', b'LARCHIVE', size - 28, 0xFFFFFFFF, 0, 28) + bytes(4)
    return header + b'\xff' * (size - len(header))


def cbfs_headers(files):
    """What the hash over the headers of coreboot files covers"""
    return b''.join(f[:struct.unpack_from('>I', f, 20)[0]] for f in files if f[12:16] != b'\xff' * 4)


def flash_map(size, areas):
    """coreboot's flash map with the (start, end, name) of each area"""
    header = struct.pack('<8sBBQI32sH', b'__FMAP__', 1, 1, 0, size, b'FLASH', len(areas))
    return header + b''.join(struct.pack('<II32sH', start, end - start, name, 0) for start, end, name in areas)


def coreboot_adjoining_areas():
    """Two areas of coreboot's flash map with files, directly behind each other. The file in the first one fills
    it, so it can't get larger: the empty file behind it is in the other area, where coreboot doesn't look."""
    drivers = volume([ffs_file('66666666-0000-0000-0000-00000000000%u' % i, 0x07, sections(
        raw_section(junk(0x40, i) * 0x18), section(0x15, ('Driver%u' % i).encode('utf-16-le') + bytes(2))))
        for i in range(2)])
    stream = lzma_alone(drivers)
    attribute = struct.pack('>4sIII', b'BCZL', 16, 1, len(drivers))
    first = cbfs_file('img/drivers', CBFS_RAW, stream, attribute)
    segments = struct.pack('>4sIIQII', b'CODE', 1, 56, 0x800000, len(stream), len(drivers))
    segments += struct.pack('>4sIIQII', b'ENTR', 0, 0, 0x800000, 0, 0)
    second = [cbfs_file('config', CBFS_RAW, b'CONFIG_VENDOR_EMULATION=y\n'),
              cbfs_file('fallback/payload', CBFS_PAYLOAD, segments + stream), cbfs_empty(0x2000)]
    anchor = b'\xadMdtHsh\x15' + struct.pack('>I', 2)
    covered = cbfs_headers(second + [cbfs_file('bootblock', CBFS_BOOTBLOCK, anchor + bytes(32))])
    second.append(cbfs_file('bootblock', CBFS_BOOTBLOCK, anchor + hashlib.sha256(covered).digest()))
    start, end = CBFS_FIRST_AREA + len(first), CBFS_FIRST_AREA + len(first) + sum(len(f) for f in second)
    areas = [(0, CBFS_FIRST_AREA, b'FMAP'), (CBFS_FIRST_AREA, start, b'FW_MAIN_A'), (start, end, b'COREBOOT')]
    return flash_map(end, areas).ljust(CBFS_FIRST_AREA, b'\xff') + first + b''.join(second)


def acm_v0_with_info_table(chipset_count):
    """A startup ACM of header version 0 with a 2048-bit key, whose information table points to a chipset ID
    list of chipset_count entries right after it, and to no other list."""
    body = bytearray(0x100)
    body[:48] = (bytes.fromhex('aa3ac07fa746db182eac698f8d417f5a')
                 + struct.pack('<BBHIIIIB3sII', 0, 5, 48, 0x4C0 + 48, 0, 0x20000, 0, 1, b'\x01\x02\x03', 0, 0))
    struct.pack_into('<I', body, 48, chipset_count)
    header = (struct.pack('<HHIIHHIBBHIHHIIIIII', 2, 1, 0xA1, 0, 0xB001, 0, 0x8086, 0x08, 0x12, 0x2026,
                          (0x4C0 + len(body)) // 4, 0, 0, 0, 0, 0, 0, 0, 0)
              + bytes(64) + struct.pack('<II', 0x40, 0x8F) + b'\x11' * 256 + struct.pack('<I', 0x10001)
              + b'\x22' * 256 + bytes(0x23C))
    return header + bytes(body)


def km_v1(sig_scheme):
    """A Boot Guard v1 key manifest with a 2048-bit key and the given signature scheme."""
    return (b'__KEYM__' + struct.pack('<BBBBHH', 0x10, 0x10, 0, 1, 0x0B, 32) + bytes(32)
            + struct.pack('<BHBHI', 0x10, 1, 0x10, 2048, 0x10001) + b'\x11' * 256
            + struct.pack('<HBHH', sig_scheme, 0x10, 2048, 0x0B) + b'\x22' * 256)


TOP_VOLUME_SIZE = 0x10000


def top_volume(files, fit_address):
    """A 64 KB volume at the top of 4 GB with these files, each filled up to 8 bytes, and a pointer to a FIT"""
    size = TOP_VOLUME_SIZE
    vtf_body = bytearray(0xE8)
    struct.pack_into('<I', vtf_body, len(vtf_body) - 0x40, fit_address)
    vtf = ffs_file('1BA0062E-C779-4582-8566-336AE8F78F09', 0x03, bytes(vtf_body))
    files = b''.join(files)
    pad_size = size - 0x48 - len(files) - len(vtf) - 24
    pad = ffs_file('FFFFFFFF-FFFF-FFFF-FFFF-FFFFFFFFFFFF', 0xF0, b'\xff' * pad_size)
    return volume([], size)[:0x48] + files + pad + vtf


def fit_table(entries):
    """A FIT with entries of (type, address, size in units of 16 bytes), without a checksum"""
    return (b'_FIT_   ' + struct.pack('<IHBB', len(entries) + 1, 0x0100, 0, 0)
            + b''.join(struct.pack('<QIHBB', address, size, 0x0100, kind, 0) for kind, address, size in entries))


def fit_volume(items):
    """A 64 KB volume at the top of 4 GB with a file for each (FIT type, data) item, and a FIT pointing to them."""
    base = 0x100000000 - TOP_VOLUME_SIZE
    files, entries, offset = [], [], 0x48
    for i, (fit_type, data) in enumerate(items):
        f = ffs_file('44444444-0000-0000-0000-00000000001%u' % i, 0x01, data)
        entries.append((fit_type, base + offset + 24, len(data) // 16))
        files.append(f + b'\xff' * (-len(f) % 8))
        offset += len(files[-1])
    fit_file = ffs_file('44444444-0000-0000-0000-000000000020', 0x01, fit_table(entries))
    files.append(fit_file + b'\xff' * (-len(fit_file) % 8))
    return top_volume(files, base + offset + 24)


def boot_guard_acm_lists_and_ecdsa_km():
    """A FIT pointing to an ACM whose information table names a chipset ID list running past the module, and
    to a key manifest signed with ECDSA, which the RSA signature check doesn't handle. The lists are read from
    untrusted counts, and a failed read must only be reported."""
    return fit_volume([(0x02, acm_v0_with_info_table(0x10000)), (0x0B, km_v1(0x18))])


def key_signature_ecc(bits, scheme, hash_alg, qx, qy, r, s):
    """The key and signature of a Boot Guard 2 manifest with an ECC key, as Intel's tables lay them out: the
    coordinates Qx and Qy where an RSA key has its exponent and modulus, and the signature as R and S."""
    assert len(qx) == len(qy) == len(r) == len(s) == bits // 8
    return (struct.pack('<BHBH', 0x10, 0x23, 0x10, bits) + qx + qy
            + struct.pack('<HBHH', scheme, 0x10, bits, hash_alg) + r + s)


def boot_guard_ecc_manifests():
    """A FIT pointing to an ACM, to a key manifest with an ECDSA P-256 key, and to a boot policy with an SM2 key
    whose SM3 hash the key manifest holds. The manifest parsers read every key as RSA, so the fields after an
    ECC key came from the wrong bytes. Nothing checks ECDSA and SM2 signatures yet, so R and S are filler."""
    bpm_qx, bpm_qy = bytes(range(1, 33)), bytes(range(33, 65))
    bpm = (b'__ACBP__' + struct.pack('<BBHHBBBBH', 0x21, 0x20, 0x14, 0x20, 1, 0, 0, 0, 0)
           + b'__PMSG__' + struct.pack('<BBH', 0x20, 0, 0)
           + key_signature_ecc(256, 0x1B, 0x12, bpm_qx, bpm_qy, b'\x33' * 32, b'\x44' * 32))
    km = (b'__KEYM__' + struct.pack('<BBHH3sBBBHH', 0x21, 0, 0, 0x44, bytes(3), 0x10, 0, 1, 0x0B, 1)
          + struct.pack('<QHH', 1, 0x12, 32) + hashlib.new('sm3', bpm_qx + bpm_qy).digest()
          + key_signature_ecc(256, 0x18, 0x0B, b'\x55' * 32, b'\x66' * 32, b'\x77' * 32, b'\x88' * 32))
    return fit_volume([(0x02, acm_v0_with_info_table(1)), (0x0B, km), (0x0C, bpm)])


def insyde_range_hash_mismatch(corpus):
    """The Insyde base image with one byte of DxeIpl's TE image changed, inside a range that both of
    its Insyde Flash Device Maps mark as HashVerified."""
    b = bytearray(open(corpus_image(corpus, INSYDE_BASE), 'rb').read())
    assert b[0x1E346A8:0x1E346AA] == b'VZ', 'unexpected base image content'
    b[0x1E356A4] ^= 0xFF
    return bytes(b)


LZMA_GUID = 'EE4E5898-3914-4259-9D6E-DC7BD79403CF'


def bf_volume_in_unknown_section():
    """Brute-force mode: volumes in sections of unknown type 30h, one of them inside an LZMA section, and a
    candidate volume whose FvLength FFFFFFF0h runs far past its section. The normal parse leaves the unknown
    sections as data; the brute-force search finds the two volumes, the one in decompressed data marked
    compressed."""
    def holder(tag):
        inner = volume([ffs_file('44444444-0000-0000-0000-0000000000%02X' % tag, 0x02,
                                 raw_section(b'inner volume %d' % tag))], size=0x1000)
        return section(0x30, b'junk' * 4 + inner)
    wrapping = section(0x30, b'junk' * 4 + bytes(volume_header(0xFFFFFFF0)) + b'\xa5' * 0x40)
    return volume([ffs_file('44444444-0000-0000-0000-000000000010', 0x02, holder(1)),
                   ffs_file('44444444-0000-0000-0000-000000000011', 0x02,
                            guided(LZMA_GUID, 0x01, b'', lzma_alone(holder(2)))),
                   ffs_file('44444444-0000-0000-0000-000000000012', 0x02, wrapping)], size=0x3000)


def microcode_update(data_size, extended):
    """An Intel microcode update with data_size bytes of data and `extended` extended signature entries"""
    total = 48 + data_size + 20 + 12 * extended
    header = struct.pack('<IIHBBIIIIII12x', 1, 1, 0x2020, 0x01, 0x01, 0x906EA, 0, 1, 1, data_size, total)
    data = bytes((i * 7) & 0xFF for i in range(data_size))
    table = struct.pack('<II12x', extended, 0)
    table += b''.join(struct.pack('<III', 0x906E0 + i, 1, 0) for i in range(extended))
    return header + data + table


def plain_update(signature, size):
    """An Intel microcode update of this size for one processor, with a right checksum"""
    data_size = size - 48
    header = bytearray(struct.pack('<IIHBBIIIIII12x', 1, 1, 0x2020, 0x01, 0x01, signature, 0, 1, 1, data_size,
                                   size))
    data = bytes((i * 7) & 0xFF for i in range(data_size))
    struct.pack_into('<I', header, 16, -sum(struct.unpack('<%dI' % (size // 4), header + data)) % 2 ** 32)
    return bytes(header) + data


UPDATES_PLACE = 0x1000  # Of the body of the file with the updates in its volume


def volume_with_updates(body, offsets):
    """A 64 KB volume at the top of 4 GB with a raw file of this body at 1000h, a pad file with room behind it, and
    a FIT with an entry for microcode at each of these offsets in the body"""
    base = 0x100000000 - TOP_VOLUME_SIZE
    pad = 'FFFFFFFF-FFFF-FFFF-FFFF-FFFFFFFFFFFF'
    files = [ffs_file(pad, 0xF0, b'\xff' * (UPDATES_PLACE - 0x48 - 2 * 24)),
             ffs_file('44444444-0000-0000-0000-000000000030', 0x01, body),
             ffs_file(pad, 0xF0, b'\xff' * (0x1000 - 24))]
    files = [f + b'\xff' * (-len(f) % 8) for f in files]
    fit_address = base + 0x48 + sum(map(len, files)) + 24
    fit = fit_table([(0x01, base + UPDATES_PLACE + offset, 0) for offset in offsets])
    return top_volume([*files, ffs_file('44444444-0000-0000-0000-000000000020', 0x01, fit)], fit_address)


MICROCODE_CPUS = 0x906EA, 0x906EB, 0x906EC


def updates(size=0x400):
    return b''.join(plain_update(cpu, size) for cpu in MICROCODE_CPUS)


def microcode_with_ami_table():
    """Three microcode updates in a file with room behind them, and AMI's table at its end. The table states the
    alignment of the updates and has to stay at the end when they move."""
    table = b'MPDT' + struct.pack('<BBBBIHH', 0, 0, 0, 0, 0x400, 0, 16)
    return volume_with_updates(updates(0x800) + b'\xff' * 0x7F0 + table, [0, 0x800, 0x1000])


def microcode_top_swap():
    """Two boot blocks of 64 KB, each with its own updates and a FIT for them. The processor reads the FIT of the
    lower one after a top swap, so its entries have the addresses of the upper block."""
    block = volume_with_updates(updates(0x800) + b'\xff' * 0x800, [0, 0x800, 0x1000])
    return block + block


def microcode_empty_slot():
    """A FIT with an entry for an empty place behind the updates, where firmware can put another one."""
    return volume_with_updates(updates() + b'\xff' * 0xC00, [0, 0x400, 0x800, 0x1000])


def microcode_without_entry():
    """Three updates of which the FIT only names the first two, so nothing tells how firmware finds the third."""
    return volume_with_updates(updates() + b'\xff' * 0x800, [0, 0x400])


def microcode_in_the_image():
    """Updates that lie in the image itself and not in a file, with the FIT behind them."""
    base = 0x100000000 - 2 * TOP_VOLUME_SIZE
    fit = fit_table([(0x01, base + offset, 0) for offset in (0, 0x400, 0x800)])
    image = updates() + b'\xff' * 0x400 + fit
    return image + b'\xff' * (TOP_VOLUME_SIZE - len(image)) + top_volume([], base + 0x1000)


class JunkSigner:
    """Signs with random bytes. The key of its certificates is the base point of the curve, which is no secret"""
    size = 104

    def __init__(self, count=2):
        point = b'\0\4' + b''.join(n.to_bytes(48, 'big') for n in elfsigned.BASE)
        der = elfimages.der
        kind = der(0x30, der(6, bytes.fromhex('2A8648CE3D0201')), der(6, elfsigned.OID_P384))
        key = der(0x30, kind, der(3, point))
        scheme = der(0x30, der(6, bytes.fromhex('2A8648CE3D040303')))
        self.certificates = b''.join(elfimages.certificate('Crafted %d' % n, key, scheme, self.sign)
                                     for n in range(count))

    def sign(self, data):
        half = (len(data) % 251 + 1).to_bytes(1, 'big') * 47
        return elfimages.der(0x30, elfimages.der(2, b'\1' + half), elfimages.der(2, b'\2' + half))


def small_volume():
    return bytes(volume_header(0x1000, checksum=True)).ljust(0x1000, b'\xff')


def qualcomm_versions():
    """A loader without hashes right in front of a file of version 3, both with 32 bits, then a file of each later
    version, with the metadata it can have. Each has a volume, and a segment without data"""
    loader = elfimages.elf([(0, b'loader', None)], is_64=False)
    others = ((0, small_volume(), 0x1000), (1, b'', None))
    out = loader + elfimages.signed_image(3, others=others, is_64=False)
    common = struct.pack('<6I', 0, 0, 9, 0, 3, 0)
    later = struct.pack('<8I', 0, 0, 0, 0, 0, 0, 0, 1).ljust(0xE0, b'\0')
    older = struct.pack('<6I', 0, 0, 9, 0, 1, 2).ljust(0x78, b'\0')
    for version, metadata in ((5, (b'', b'', b'')), (6, (b'', b'', older)), (7, (common, b'', later)),
                              (8, (common, later, later))):
        out = out.ljust(-(-len(out) // 0x1000) * 0x1000, b'\xff')
        out += elfimages.signed_image(version, metadata=metadata, others=others)
    return out


def qualcomm_segments():
    """Files whose segments overlap, lie at the same place, or hold another file or only its start, one with a
    segment in its headers, and one that is cut"""
    inner = elfimages.signed_image(others=((0, small_volume(), 0x1000), ))
    files = [
        elfimages.signed_image(others=((0, small_volume(), 0x1000), (0, bytes(0x100), 0x1F80),
                                       (0, b'tail', None))),
        elfimages.signed_image(others=((0, b'same' * 8, 0x1000), (0, b'same' * 8, 0x1000), (0, b'', 0x1008))),
        elfimages.signed_image(others=((5, inner, 0x1000), )),
        elfimages.signed_image(others=((0, inner[:0x1800], 0x1000), )) + inner[0x1800:],
        elfimages.signed_image(others=((0, bytes(4), 0x30), )),
    ]
    cut = elfimages.signed_image(others=((0, small_volume(), 0x1000), ))[:-0x100]
    return b''.join(f.ljust(-(-len(f) // 0x1000) * 0x1000, b'\xff') for f in files) + cut


def qualcomm_wrong_hashes():
    """Files with a wrong hash of one segment, with an unknown version, with a table of the wrong size, with the
    room for a signature but none in it, and with a wrong signature whose certificates don't lead to each other"""
    others = ((0, small_volume(), 0x1000), (0, b'data' * 8, None))
    right = elfimages.signed_image(others=others)
    signed = elfimages.signed_image(others=others, signers={'vendor': JunkSigner()})
    first = JunkSigner().sign(b'')[:8]
    header = right.index(struct.pack('<2I', 0, 7), 0x100)
    unknown = bytearray(right)
    unknown[header + 4] = 9
    short = bytearray(right)
    short[header + 20] -= 1
    empty = bytearray(signed)
    start = signed.index(first[:1], header + 40 + 4 * 48)
    empty[start:start + JunkSigner.size] = bytes(JunkSigner.size)
    files = [right[:-1] + b'!', bytes(unknown), bytes(short), bytes(empty), signed]
    return b''.join(f.ljust(-(-len(f) // 0x1000) * 0x1000, b'\xff') for f in files)


def qualcomm_nested_files(size):
    """Files in files, each with the hash of all that is in it"""
    out = small_volume()
    while len(out) < size:
        out = elfimages.signed_image(others=((0, out + bytes(size // 100), None), ))
    return out


def qualcomm_many_signatures(size):
    """Small files side by side, each with a signature and a long chain of certificates"""
    file = elfimages.signed_image(others=((0, small_volume(), None), ), signers={'vendor': JunkSigner(16)})
    return fill(file.ljust(-(-len(file) // 0x1000) * 0x1000, b'\xff'), size)


def junk(size, seed=0x5EED):
    """Pseudo-random bytes with no structure, the same for a seed: the brute-force search goes through all of
    them"""
    return random.Random(seed).randbytes(size)


def fill(pattern, size):
    """size bytes of pattern over and over"""
    return (pattern * (size // len(pattern) + 1))[:size]


def nvar_run(size):
    """NVAR entries of 10h bytes up to the end, each a brute-force candidate whose walk reaches the end"""
    entry = b'NVAR' + struct.pack('<H', 0x10) + b'\xff\xff\xff\x00' + b'\x11' * 6
    return fill(entry, size)


def guided_chain(size):
    """CRC32 GUID-defined sections every 24 bytes, each claiming the rest of the data, at most 16 MB of it"""
    crc32 = uuid.UUID('FC1BCDB0-7D31-49AA-936A-A4600D9DD083').bytes_le
    out = bytearray()
    while len(out) + 24 <= size:
        out += struct.pack('<I', min(size - len(out), 0xFFFFFF) | 0x02000000) + crc32 + struct.pack('<HH', 24, 0)
    return bytes(out) + b'\x5c' * (size - len(out))


def damaged_sections(size):
    """A run of CRC32 GUID-defined sections of 24 bytes whose data would start behind them, and a real PE32 section
    at its end, so that the run looks real up to the first section that is parsed"""
    crc32 = uuid.UUID('FC1BCDB0-7D31-49AA-936A-A4600D9DD083').bytes_le
    one = struct.pack('<I', 24 | 0x02000000) + crc32 + struct.pack('<HH', 0x100, 0)
    last = section(0x10, pe32_plus_image(0x200, 0x40, b'\xc3' * 0x40))
    run = one * ((size - len(last)) // len(one)) + last
    return run + b'\x5c' * (size - len(run))


def pe_run(size):
    """PE headers every 200h bytes, each with a section claiming 16 MB of raw data"""
    header = bytearray(0x40)
    header[0:2] = b'MZ'
    struct.pack_into('<I', header, 0x3C, 0x40)
    header += b'PE\x00\x00' + struct.pack('<HHIIIHH', 0x8664, 1, 0, 0, 0, 0xF0, 0x22)
    optional = bytearray(0xF0)
    struct.pack_into('<H', optional, 0, 0x20B)
    struct.pack_into('<I', optional, 60, 0x200)
    struct.pack_into('<I', optional, 108, 16)
    header += optional + b'.text\x00\x00\x00' + struct.pack('<IIII', 0x1000000, 0x1000, 0x1000000, 0x200)
    return fill(bytes(header) + b'\x5c' * (0x200 - len(header)), size)


# Data that holds a format's signature over and over, where each brute-force candidate could cost the rest of the
# data. Search time must grow linearly with the data, so the 16 MB one takes at most 5 times as long as the 4 MB
BRUTE_FORCE_FILLS = {
    'intel-fill': lambda size: fill(b'\x5a\xa5\xf0\x0f', size),
    'amd-fill': lambda size: fill(b'\xaa\x55\xaa\x55', size),
    'fpt-fill': lambda size: fill(b'$FPT', size),
    'cpd-fill': lambda size: fill(b'$CPD', size),
    'mz-fill': lambda size: fill(b'MZ', size),
    'nvar-run': nvar_run,
    'guided-chain': guided_chain,
    'damaged-sections': damaged_sections,
    'pe-run': pe_run,
}

# Inputs at the parsers' size limits, for timing a loop's worst case by hand (harness.py time, or the snapshot
# tool on the file). They aren't crafted images: they are slow by design and not recorded.
WORST_CASES = {
    'microcode-extended-signatures': lambda: microcode_update(0x1000, 699000),
    # An AMD embedded firmware structure after four empty bytes every 8 bytes, each of which the AMD image parser
    # probes as the start of a ROM
    'amd-structure-fill': lambda: fill(b'\x00\x00\x00\x00\xaa\x55\xaa\x55', 16 << 20),
    'qualcomm-nested-files': lambda: qualcomm_nested_files(16 << 20),
    'qualcomm-many-signatures': lambda: qualcomm_many_signatures(16 << 20),
    # Brute-force search time must grow linearly with the data, so the 64 MB one takes at most 5 times as long
    'bf-junk-16m': lambda: junk(16 << 20),
    'bf-junk-64m': lambda: junk(64 << 20),
}
for _kind, _build in BRUTE_FORCE_FILLS.items():
    for _megabytes in (4, 16):
        WORST_CASES['bf-%s-%dm' % (_kind, _megabytes)] = functools.partial(_build, _megabytes << 20)


def builders(corpus):
    """Image name -> function that builds it. Images made by changing a corpus image are there only when that
    image is."""
    images = {
        'crafted-nested-volumes-3000.bin': nested_volumes,
        'crafted-capsule-with-unparseable-image.bin': capsule_with_unparseable_image,
        'crafted-nvar-data-entry-linked-from-entry-0.bin': nvar_data_entry_linked_from_entry_0,
        'crafted-intel-image-without-volumes.bin': intel_image_without_volumes,
        'crafted-cpd-short-module-attributes.bin': cpd_short_module_attributes,
        'crafted-cpd-unknown-header-version.bin': cpd_unknown_header_version,
        'crafted-ifwi16-partition-size-wrap.bin': ifwi16_partition_size_wrap,
        'crafted-amd-every-entry-type.bin': amd_every_entry_type,
        'crafted-short-section-headers.bin': short_section_headers,
        'crafted-compressed-vtf-after-real-one.bin': compressed_vtf_after_real_one,
        'crafted-depex-expressions.bin': depex_expressions,
        'crafted-pe-header-offset-wraps.bin': pe_header_offset_wraps,
        'crafted-guided-sections.bin': guided_sections,
        'crafted-brotli-sections.bin': brotli_sections,
        'crafted-guided-section-certificate-wraps.bin': guided_section_certificate_wraps,
        'crafted-guided-section-signed-data-offsets.bin': guided_section_signed_data_offsets,
        'crafted-ffs3-extended-section-headers.bin': ffs3_extended_section_headers,
        'crafted-nvar-extended-headers.bin': nvar_extended_headers,
        'crafted-nvram-nss-and-fdc-vss2.bin': nvram_nss_and_fdc_vss2,
        'crafted-nvram-store-failures.bin': nvram_store_failures,
        'crafted-nvram-fdc-vss2-copied-size.bin': nvram_fdc_vss2_copied_size,
        'crafted-intel-region-limit-below-base.bin': intel_region_limit_below_base,
        'crafted-intel-descriptor-v2-every-region.bin': intel_descriptor_v2_every_region,
        'crafted-intel-descriptor-backup-differs.bin': intel_descriptor_backup_differs,
        'crafted-intel-descriptor-16k-ese-and-fdv.bin': intel_descriptor_16k_ese_and_fdv,
        'crafted-boot-guard-v1-pmda.bin': boot_guard_v1_pmda,
        'crafted-wrong-fields-under-a-hash.bin': wrong_fields_under_a_hash,
        'crafted-file-headers-under-a-hash.bin': file_headers_under_a_hash,
        'crafted-hash-over-a-hash-file.bin': hash_over_a_hash_file,
        'crafted-hash-under-an-unknown-one.bin': hash_under_an_unknown_one,
        'crafted-hashes-of-two-equal-volumes.bin': hashes_of_two_equal_volumes,
        'crafted-hashes-of-two-equal-driver-volumes.bin': lambda: hashes_of_two_equal_volumes(driver_volume()),
        'crafted-hashes-of-one-of-two-equal-volumes.bin': hashes_of_one_of_two_equal_volumes,
        'crafted-phoenix-range-listed-twice.bin': phoenix_range_listed_twice,
        'crafted-coreboot-adjoining-areas.bin': coreboot_adjoining_areas,
        'crafted-boot-guard-acm-lists-and-ecdsa-km.bin': boot_guard_acm_lists_and_ecdsa_km,
        'crafted-boot-guard-ecc-manifests.bin': boot_guard_ecc_manifests,
        'crafted-microcode-with-ami-table.bin': microcode_with_ami_table,
        'crafted-microcode-top-swap.bin': microcode_top_swap,
        'crafted-microcode-empty-slot.bin': microcode_empty_slot,
        'crafted-microcode-without-entry.bin': microcode_without_entry,
        'crafted-microcode-in-the-image.bin': microcode_in_the_image,
        'crafted-pad-files-erase-polarity-0.bin': pad_files_erase_polarity_0,
        'crafted-leaked-keys.bin': leaked_keys,
        'crafted-older-phoenix-volume.bin': older_phoenix_volume,
        'crafted-raw-file-probes.bin': raw_file_probes,
        'crafted-qualcomm-versions.bin': qualcomm_versions,
        'crafted-qualcomm-segments.bin': qualcomm_segments,
        'crafted-qualcomm-wrong-hashes.bin': qualcomm_wrong_hashes,
        'crafted-bf-volume-in-unknown-section.bin': bf_volume_in_unknown_section,
        'crafted-bf-cut-volume.bin': bf_cut_volume,
        'crafted-bf-images-in-raw-files.bin': bf_images_in_raw_files,
        'crafted-bf-images-in-unknown-section.bin': bf_images_in_unknown_section,
        'crafted-bf-me-stores.bin': bf_me_stores,
        'crafted-bf-ffs-files.bin': bf_ffs_files,
        'crafted-bf-nvar-store.bin': bf_nvar_store,
        'crafted-bf-acpi-tables.bin': bf_acpi_tables,
        'crafted-bf-executables.bin': bf_executables,
        'crafted-bf-images-at-section-start.bin': bf_images_at_section_start,
        'crafted-bf-section-streams.bin': bf_section_streams,
        'crafted-bf-work-budget.bin': bf_work_budget,
        'crafted-bf-nested-ffs-runs.bin': bf_nested_ffs_runs,
    }
    images.update((name, lambda data=data: data) for name, data in capsules().items())
    for name, source, build in (
            ('crafted-evsa-extended-entry-size-0.bin', EVSA_BASE, evsa_extended_entry_size_0),
            ('crafted-insyde-range-hash-mismatch.bin', INSYDE_BASE,
             insyde_range_hash_mismatch),
            ('crafted-phoenix-flash-map-variables.bin', FLASH_MAP_VARIABLE_BASE, phoenix_flash_map_variables)):
        if corpus_image(corpus, source):
            images[name] = lambda build=build: build(corpus)
        else:
            print(f'{name}: skipped, {BASE_IMAGES} names no image of the corpus for "{source}"')
    return images


def bf_cut_volume():
    """Brute-force mode: volumes in sections of unknown type 30h whose FvLength runs past the section, one cut
    in its free space and one inside its second file, one whose block map disagrees with its FvLength, and a
    copy of a header without its volume. The first two are found cut short at the end of their section; the
    other two stay data."""
    def two_files(tag, size):
        return volume([ffs_file('55555555-0000-0000-0000-0000000000%02X' % tag, 0x02,
                                raw_section(b'first file %d' % tag)),
                       ffs_file('55555555-0000-0000-0000-0000000000%02X' % (tag + 1), 0x02,
                                raw_section(b'second file %d ' % tag + b'\xa5' * size))], size=0x1000)
    in_free_space = two_files(1, 0x100)[:0x1000 - 0x40]
    in_second_file = two_files(3, 0x800)[:0x600]
    bad_map = bytearray(two_files(5, 0x100))
    struct.pack_into('<I', bad_map, 0x38, 2)
    struct.pack_into('<H', bad_map, 0x32, 0)
    struct.pack_into('<H', bad_map, 0x32, (-sum(struct.unpack('<36H', bad_map[:0x48]))) & 0xFFFF)
    header_copy = volume([], size=0x1000)[:0x48] + b'\xa5' * 0x38
    holders = [section(0x30, b'junk' * 4 + v)
               for v in (in_free_space, in_second_file, bytes(bad_map[:0x800]), header_copy)]
    return volume([ffs_file('55555555-0000-0000-0000-0000000000%02X' % (0x10 + k), 0x02, h)
                   for k, h in enumerate(holders)], size=0x3000)


def small_amd_rom():
    """An AMD ROM of 30000h bytes whose embedded firmware structure at 20000h follows 00 00 80 FE instead of empty
    bytes, with a PSP directory of one key entry."""
    rom_base, efs, psp, psp_file = 0xFFFC0000, 0x20000, 0x21000, 0x22000
    amd = bytearray(b'\xff' * 0x30000)
    amd[efs - 4:efs] = b'\x00\x00\x80\xfe'
    struct.pack_into('<4I', amd, efs, 0x55AA55AA, 0, 0, 0)
    struct.pack_into('<I', amd, efs + 0x10, rom_base + psp)
    table = bytearray(b'$PSP' + struct.pack('<III', 0, 1, 0) + struct.pack('<BBHIQ', 0x00, 0, 0, 0x40,
                                                                         rom_base + psp_file))
    struct.pack_into('<I', table, 4, fletcher32(bytes(table[8:])))
    amd[psp:psp + len(table)] = table
    amd[psp_file:psp_file + 0x40] = b'PSPKEY' * 10 + b'\0' * 4
    return bytes(amd)


def bf_images_in_raw_files():
    """Brute-force mode: raw files holding an Intel image (a descriptor and a BIOS region with a volume), an AMD
    ROM of 30000h bytes whose embedded firmware structure at 20000h follows 00 00 80 FE instead of empty bytes,
    and a descriptor whose region base equals its component base. Image parsers never ran inside files, so the
    first two stayed raw data; the third must stay so."""
    bios = volume([ffs_file('66666666-0000-0000-0000-000000000001', 0x02, raw_section(b'in the BIOS region'))],
                  size=0x1000)
    intel = descriptor({1: (1, 1)}) + bios
    broken = bytearray(intel)
    struct.pack_into('<I', broken, 0x14, 0x00030003)
    amd = small_amd_rom()
    files = [ffs_file('66666666-0000-0000-0000-0000000000%02X' % (0x10 + k), 0x01, bytes(body))
             for k, body in enumerate((intel, amd, broken))]
    return volume(files, size=0x40000)


def bf_images_in_unknown_section():
    """Brute-force mode: a section of unknown type 30h holding an Intel image (a descriptor and a BIOS region
    with a volume), a descriptor whose BIOS region runs to 128 MB, and an AMD ROM, then a volume ending in a VTF,
    so the image has addresses. The images are found, without CPU addresses of their own; the descriptor with its
    region past the data is not. Data the normal parse reads as a raw area, such as non-UEFI data in free space,
    splits an Intel image at its BIOS region's volume before the search runs."""
    vtf = '1BA0062E-C779-4582-8566-336AE8F78F09'
    bios = volume([ffs_file('77777777-0000-0000-0000-000000000001', 0x02, raw_section(b'in the BIOS region'))],
                  size=0x1000)
    data = (b'junk' * 4 + descriptor({1: (1, 1)}) + bios + b'junk' * 4 + descriptor({1: (1, 0x7FFF)})
            + b'junk' * 4 + small_amd_rom())
    first = volume([ffs_file('77777777-0000-0000-0000-000000000010', 0x02, section(0x30, data))], size=0x40000)
    last = volume([ffs_file(vtf, 0x01, b'\0' * (0x1000 - 0x48 - 24))], size=0x1000)
    return first + last


def bf_me_stores():
    """Brute-force mode: a section of unknown type 30h holding a CPD of header version 2 with a manifest and a
    module, a CPD whose entry count would take its entries past 4 GB, an FPT after a zero ROM bypass vector
    with an FTPR partition holding a CPD and an MFS partition, and a copy of the FPT with a wrong header
    checksum. The first CPD and the FPT are found with their partitions; the other two stay data."""
    def manifest():
        m = bytearray(0x80)
        struct.pack_into('<IIII', m, 0, 4, 0x20, 0x10000, 0)
        struct.pack_into('<I', m, 0x1C, 0x324E4D24)                   # $MN2
        struct.pack_into('<HHHH', m, 0x24, 1, 2, 3, 4)
        return bytes(m)

    cpd = bytearray(b'\xff' * 0x1C0)
    struct.pack_into('<4sIBBBBII', cpd, 0, b'$CPD', 2, 2, 1, 0x14, 0, 0, 0)
    struct.pack_into('<12sIII', cpd, 0x14, b'TEST.man', 0x100, 0x80, 0)
    struct.pack_into('<12sIII', cpd, 0x2C, b'MOD', 0x180, 0x40, 0)
    cpd[0x100:0x180] = manifest()
    cpd[0x180:0x1C0] = b'MODULE' * 10 + b'\0' * 4

    wrapping = bytearray(b'\xff' * 0x40)
    struct.pack_into('<4sIBBBB4s', wrapping, 0, b'$CPD', 0x0AAAAAAB, 1, 1, 0x10, 0, b'WRAP')

    ftpr = bytearray(b'\xff' * 0x200)
    struct.pack_into('<4sIBBBB4s', ftpr, 0, b'$CPD', 1, 1, 1, 0x10, 0, b'FTPR')
    struct.pack_into('<12sIII', ftpr, 0x10, b'FTPR.man', 0x40, 0x80, 0)
    ftpr[0x40:0xC0] = manifest()

    def fpt(valid):
        f = bytearray(b'\xff' * 0x400)
        f[0:0x10] = b'\0' * 0x10                                       # ROM bypass vector
        struct.pack_into('<4sIBBBBHHIIHHHH', f, 0x10, b'$FPT', 2, 0x20, 0x10, 0x20, 0, 0, 0, 0, 0, 11, 0, 0, 1)
        for k, (name, offset, size) in enumerate(((b'FTPR', 0x100, 0x200), (b'MFS ', 0x300, 0x100))):
            struct.pack_into('<4s4sII12x4x', f, 0x30 + 0x20 * k, name, b'\xff' * 4, offset, size)
            f[0x30 + 0x20 * k + 31] = 0                                 # EntryValid
        f[0x10 + 11] = (-sum(f[0x10:0x30])) & 0xFF if valid else 0x5A
        f[0x100:0x300] = ftpr
        f[0x300:0x400] = b'MFSDATA!' * 0x20
        return bytes(f)

    data = (b'junk' * 4 + bytes(cpd) + b'junk' * 4 + bytes(wrapping) + b'junk' * 4 + fpt(True)
            + b'junk' * 4 + fpt(False)[0x10:])
    return volume([ffs_file('77777777-0000-0000-0000-000000000020', 0x02, section(0x30, data))], size=0x2000)

def minimal_pe32_plus():
    """A PE32+ image of headers only: a DOS header, the PE signature, an x64 file header and an optional header
    of an EFI boot service driver."""
    dos = bytearray(0x40)
    dos[0:2] = b'MZ'
    struct.pack_into('<I', dos, 0x3C, 0x40)
    coff = struct.pack('<HHIIIHH', 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    opt = bytearray(0xF0)
    struct.pack_into('<HBB', opt, 0, 0x20B, 14, 0)
    struct.pack_into('<II', opt, 16, 0x1000, 0x1000)                 # entry point and base of code
    struct.pack_into('<QII', opt, 24, 0x10000000, 0x1000, 0x200)      # image base, alignments
    struct.pack_into('<II', opt, 56, 0x2000, 0x200)                   # image and headers size
    struct.pack_into('<H', opt, 68, 0x0B)                             # EFI boot service driver
    struct.pack_into('<I', opt, 108, 16)
    return bytes(dos) + b'PE\0\0' + coff + bytes(opt)


def bf_ffs_files():
    """Brute-force mode: non-UEFI data in the free space of a volume holding three FFS files, the second 4 bytes
    after the end of the first: a DXE driver with a PE32 section, a freeform file with a raw section and a raw
    file. A file whose size field claims FFFFFFh follows. The three files are found with their sections; the
    last one doesn't fit and stays data."""
    driver = ffs_file('77777777-0000-0000-0000-000000000030', 0x07, section(0x10, minimal_pe32_plus()))
    freeform = ffs_file('77777777-0000-0000-0000-000000000031', 0x02, raw_section(b'freeform file 16'))
    raw = ffs_file('77777777-0000-0000-0000-000000000032', 0x01, b'raw file body, 28 bytes long')
    claims = bytearray(ffs_file('77777777-0000-0000-0000-000000000033', 0x01, b'claims 16 MB'))
    claims[20:23] = b'\xff\xff\xff'
    claims[16] = 0
    claims[16] = (-(sum(claims[:24]) - claims[17] - claims[23])) & 0xFF
    assert len(driver) % 8 == 4 and len(freeform) % 8 == 4
    data = b'junk' * 2 + driver + freeform + raw + b'junk' * 2 + bytes(claims)
    first = volume([ffs_file('77777777-0000-0000-0000-000000000010', 0x02, raw_section(b'before the data'))],
                   size=0x2000)
    return first[:0x100] + data + first[0x100 + len(data):]

def bf_nvar_store():
    """Brute-force mode: a section of unknown type 30h holding junk, then four NVAR entries (two full ones, a
    link to a data-only entry and the data-only entry), then junk and an entry whose size runs past the end of
    the section. The four entries are found as items of the section; the last one stays data."""
    def entry(attrs, body, nxt=0xFFFFFF):
        return b'NVAR' + struct.pack('<H', 10 + len(body)) + nxt.to_bytes(3, 'little') + bytes([attrs]) + body
    guid = guid_bytes('11111111-2222-3333-4444-555555555555')
    first = entry(0x87, guid + b'Setup\0' + b'\x01\x02\x03\x04')
    third = entry(0x87, guid + b'Lang\0' + b'eng\0')
    link_body = guid + b'Timeout\0' + b'\x05\x00'
    link = entry(0x87, link_body, 10 + len(link_body) + len(third))
    data_only = entry(0x88, b'\x0a\x00')
    past_end = b'NVAR' + struct.pack('<H', 0x400) + b'\xff\xff\xff' + bytes([0x87]) + guid + b'Big\0'
    data = b'junk' * 3 + first + link + third + data_only + b'junk' * 3 + past_end
    return volume([ffs_file('77777777-0000-0000-0000-000000000040', 0x02, section(0x30, data))], size=0x1000)

def acpi_table(signature, table_id, aml, valid=True, length=None, revision=2):
    """An ACPI table with an AML body, whose checksum is valid or one off, and a Length that may differ from
    its size."""
    table = bytearray(signature + struct.pack('<IBB', length or 36 + len(aml), revision, 0) + b'OEMID ' + table_id
                      + struct.pack('<I4sI', 1, b'INTL', 0x20200925) + aml)
    table[9] = (-sum(table) + (0 if valid else 1)) & 0xFF
    return bytes(table)


def bf_acpi_tables():
    """Brute-force mode: a section of unknown type 30h holding junk, an SSDT, junk and a DSDT with valid
    checksums, then an SSDT with an invalid checksum, one with Length FFFFFFFFh and one of revision 0, as string
    lists in code make them. The first two are found as ACPI tables; the others stay data."""
    aml = b'\x10\x0a' * 8
    data = (b'junk' * 3 + acpi_table(b'SSDT', b'BFSSDT01', aml) + b'junk' * 2
            + acpi_table(b'DSDT', b'BFDSDT01', aml) + acpi_table(b'SSDT', b'BADCKSUM', aml, valid=False)
            + acpi_table(b'SSDT', b'BIGTABLE', aml, length=0xFFFFFFFF)
            + acpi_table(b'UPTE', b'LUME_FUL', aml, revision=0) + b'junk' * 3)
    return volume([ffs_file('77777777-0000-0000-0000-000000000050', 0x02, section(0x30, data))], size=0x1000)

def pe32_plus_image(pointer, raw_size, payload):
    """A PE32+ image with one section, whose raw data the section table puts at pointer with raw_size bytes;
    payload follows the headers, which end at 200h."""
    image = bytearray(minimal_pe32_plus())
    struct.pack_into('<H', image, 0x46, 1)                                 # one section
    image += b'.text\0\0\0' + struct.pack('<IIIIIIHHI', raw_size, 0x1000, raw_size, pointer, 0, 0, 0, 0,
                                          0x60000020)
    return bytes(image) + bytes(0x200 - len(image)) + payload


def te_image():
    """A TE image of an x86 PEI module with one section, whose data follows the section table."""
    stripped = 0x1B8
    header = struct.pack('<HHBBHIIQ', 0x5A56, 0x014C, 1, 0x0B, stripped, 0x50, 0x50, 0xFFF00000) + bytes(16)
    pointer = 0x50 + stripped - 0x28
    table = b'.text\0\0\0' + struct.pack('<IIIIIIHHI', 0x20, 0x50, 0x20, pointer, 0, 0, 0, 0, 0x60000020)
    return header + table + b'\xc3' * 0x20


def bf_executables():
    """Brute-force mode: a section of unknown type 30h holding junk, a PE32+ image with one section, junk, a TE
    image, the headers of a PE32+ image followed by a whole one, as files cut to their headers hold them, a
    PE32+ image whose section data ends past 4 GB, and a PE32+ image whose section data runs past the end of
    the section. All but the wrapping one are found as executable images, the headers cut short where the
    next image starts and the last at the end of the section."""
    data = (b'junk' * 3 + pe32_plus_image(0x200, 0x40, b'\xc3' * 0x40) + b'junk' * 2 + te_image() + b'junk'
            + pe32_plus_image(0x200, 0x100, b'') + pe32_plus_image(0x200, 0x40, b'\xc3' * 0x40) + b'junk'
            + pe32_plus_image(0xFFFFFF00, 0x200, b'') + b'junk' + pe32_plus_image(0x200, 0x100, b'\xc3' * 0x40))
    return volume([ffs_file('77777777-0000-0000-0000-000000000060', 0x02, section(0x30, data))], size=0x2000)

def bf_images_at_section_start():
    """Brute-force mode: a PE32+ image at the start of a section of unknown type 30h, of a freeform subtype GUID
    section, and of a GUID-defined section of an unknown GUID, which the normal parse leaves as data, then the
    same image as a PE32 section, a raw section and a raw file, which the normal parse shows as images. The
    brute-force search finds the first three and none of the others."""
    image = pe32_plus_image(0x200, 0x40, b'\xc3' * 0x40)
    bodies = [section(0x30, image), section(0x18, guid_bytes(OTHER_GUID) + image),
              guided('33333333-0000-0000-0000-000000000001', 0x01, b'', image), section(0x10, image),
              section(0x19, image)]
    files = [ffs_file('77777777-0000-0000-0000-0000000000%02X' % (0x70 + i), 0x02, body)
             for i, body in enumerate(bodies)]
    files.append(ffs_file('77777777-0000-0000-0000-000000000075', 0x01, image))
    return volume(files, size=0x2000)


def bf_section_streams():
    """Brute-force mode: two raw files whose bodies start with junk, so they aren't taken for sections. The first
    holds a PE32 section and a UI section, junk, a run of two raw sections, junk, and a PE32 section whose size
    runs past the file. The second holds an LZMA GUID-defined section with a PE32 and a UI section in it, junk,
    and a section of compression type 0 that holds a raw section only. The PE32 section and the GUID-defined one
    are found with the sections after them; the runs that hold raw sections only stay data, and the image in the
    section that runs past the file is found on its own."""
    lzma_guid = 'EE4E5898-3914-4259-9D6E-DC7BD79403CF'
    image = pe32_plus_image(0x200, 0x40, b'\xc3' * 0x40)
    ui = section(0x15, 'Sections'.encode('utf-16-le') + b'\0\0')
    past = bytearray(section(0x10, image))
    past[0:3] = (0x1000).to_bytes(3, 'little')
    first = (b'junkjunk' + sections(section(0x10, image), ui) + b'junk'
             + sections(raw_section(b'raw section one'), raw_section(b'raw section two')) + b'junk' + bytes(past))
    inner = sections(section(0x10, image), ui)
    second = (b'junkjunk' + guided(lzma_guid, 0x01, b'', lzma_alone(inner)) + b'junk'
              + section(0x01, struct.pack('<IB', 12, 0) + raw_section(b'rawonly!')))
    return volume([ffs_file('77777777-0000-0000-0000-000000000070', 0x01, first),
                   ffs_file('77777777-0000-0000-0000-000000000071', 0x01, second)], size=0x2000)


def bf_work_budget():
    """Brute-force mode: three sections of unknown type 30h, of 4 KB each: one holding a flash descriptor
    signature every 4 bytes, one NVAR entries with the valid bit clear, and one CRC32 GUID-defined sections that
    each claim the rest. Each fill runs one detector out of its budget, which the search says once per section,
    with the offset it stopped at; nothing is found."""
    fills = [BRUTE_FORCE_FILLS[kind](0x1000) for kind in ('intel-fill', 'nvar-run', 'guided-chain')]
    driver = ffs_file('77777777-0000-0000-0000-000000000080', 0x02, sections(*[section(0x30, f) for f in fills]))
    return volume([driver], size=0x4000)


def bf_nested_ffs_runs():
    """Brute-force mode: non-UEFI data in a volume's free space holding a raw file with the large file attribute,
    whose body holds another raw file between junk, then a raw file at the next 8-byte step. The large file is
    found with the FFS version 3 its header needs, the file in its body by the search below it, and the file after
    it as part of the same run."""
    inner = ffs_file('77777777-0000-0000-0000-000000000091', 0x01, b'inner raw file body')
    outer = large_ffs_file('77777777-0000-0000-0000-000000000090', 0x01, b'junk' * 2 + inner + b'junk' * 2)
    after = ffs_file('77777777-0000-0000-0000-000000000092', 0x01, b'raw file after it')
    data = b'junk' * 2 + outer + b'\xff' * (-len(outer) % 8) + after
    first = volume([ffs_file('77777777-0000-0000-0000-000000000010', 0x02, raw_section(b'before the data'))],
                   size=0x2000)
    return first[:0x100] + data + first[0x100 + len(data):]


def try_image(name, build, brute_force):
    """The snapshot of one builder's image, made in a temporary folder"""
    builds = os.path.expanduser(os.environ.get('UEFITOOL_BUILDS', '~/UEFITool-builds'))
    tool = os.path.join(builds, 'plain', 'uefitool_snapshot')
    if not os.path.exists(tool):
        sys.exit('no %s, run harness.py build --only plain first' % tool)
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, name)
        with open(path, 'wb') as f:
            f.write(build())
        r = subprocess.run([tool] + (['--brute-force'] if brute_force else []) + [path], capture_output=True,
                           text=True, errors='replace')
    sys.stdout.write(r.stdout)
    if r.returncode:
        sys.exit('the snapshot tool failed: ' + r.stderr.strip())


def main():
    usage = __doc__[__doc__.index('Usage:'):].rstrip()
    if sys.argv[1:2] in (['-h'], ['--help']):
        print(usage)
        return
    if sys.argv[1:2] == ['--try']:
        images = builders(os.path.expanduser(os.environ.get('UEFITOOL_CORPUS', '~/UEFITool-corpus')))
        if len(sys.argv) not in (3, 4) or sys.argv[2] not in images or sys.argv[3:] not in ([], ['--brute-force']):
            sys.exit('usage: make_crafted.py --try NAME [--brute-force], names: ' + ', '.join(sorted(images)))
        return try_image(sys.argv[2], images[sys.argv[2]], sys.argv[3:] == ['--brute-force'])
    # Any other option is a mistake: taken for the corpus root, it would fill a folder named after it
    if sys.argv[1:2] and sys.argv[1].startswith('-') and sys.argv[1] not in ('--only', '--worst-case'):
        sys.exit('unknown option %s\n%s' % (sys.argv[1], usage))
    if sys.argv[1:2] == ['--worst-case']:
        if len(sys.argv) != 4 or sys.argv[2] not in WORST_CASES:
            sys.exit('usage: make_crafted.py --worst-case NAME OUT, names: ' + ', '.join(WORST_CASES))
        with open(sys.argv[3], 'wb') as f:
            f.write(WORST_CASES[sys.argv[2]]())
        return
    corpus = os.path.expanduser(os.environ.get('UEFITOOL_CORPUS', '~/UEFITool-corpus'))
    if sys.argv[1:2] == ['--only']:
        images = builders(corpus)
        if len(sys.argv) != 4 or sys.argv[2] not in images:
            sys.exit('usage: make_crafted.py --only NAME OUT, names: ' + ', '.join(sorted(images)))
        with open(sys.argv[3], 'wb') as f:
            f.write(images[sys.argv[2]]())
        return
    corpus = os.path.expanduser(sys.argv[1]) if len(sys.argv) > 1 else corpus
    out = os.path.join(corpus, 'crafted', 'images')
    os.makedirs(out, exist_ok=True)
    for name, build in builders(corpus).items():
        data = build()
        with open(os.path.join(out, name), 'wb') as f:
            f.write(data)
        print(f'{name}: {len(data)} bytes')


if __name__ == '__main__':
    main()
