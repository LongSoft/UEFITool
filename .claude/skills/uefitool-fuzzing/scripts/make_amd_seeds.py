#!/usr/bin/env python3
"""Fuzzing seeds for the AMD target: the PSP structures of each corpus AMD image, rebuilt into one small input.

Usage: python3 -I make_amd_seeds.py <corpus_root> <out_dir>
The AMD target puts its input at 20000h of a 256 KB image. Every table and file found from an embedded firmware
structure is copied into the input, files cut to their first bytes, and every pointer is rewritten to the
physical address of the copy. A compressed BIOS binary gets a small valid zlib stream of an empty volume.
"""
import hashlib, json, os, struct, sys, zlib

IMAGE_SIZE = 0x40000
INPUT_OFFSET = 0x20000
INPUT_MAX = IMAGE_SIZE - INPUT_OFFSET
INPUT_BASE = 0x100000000 - IMAGE_SIZE + INPUT_OFFSET  # physical address of the input
FILE_KEEP = 0x200
MAX_ENTRIES = 64
FET_SIZE = 0x50
FET_POINTERS = (0x10, 0x14, 0x18, 0x1C, 0x20, 0x28, 0x2C)
COOKIES = {b'$PSP': 'psp', b'$PL2': 'psp', b'$BHD': 'bios', b'$BL2': 'bios', b'2PSP': 'combo', b'2BHD': 'combo'}
PSP_L2, PSP_AB_A, PSP_BIOS_TABLE, PSP_AB_B, PSP_FUSE = 0x40, 0x48, 0x49, 0x4A, 0x0B
BIOS_L2, BIOS_BIN = 0x70, 0x62


def u32(d, o):
    return struct.unpack_from('<I', d, o)[0] if 0 <= o and o + 4 <= len(d) else None


def pow2(n):
    p = 0x10000
    while p < n and p < 0x2000000:
        p <<= 1
    return p


def fletcher32(b):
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


def empty_volume(size=0x1000):
    """FFSv2 volume full of free space, as tests/fuzz/fuzz_common.h builds it"""
    h = bytearray(0x48)
    h[0x10:0x20] = bytes.fromhex('78e58c8c3d8a1c4f9935896185c32dd3')
    struct.pack_into('<QIIHHBBII', h, 0x20, size, 0x4856465F, 0x0004FEFF, 0x48, 0, 0, 2, size // 8, 8)
    struct.pack_into('<H', h, 0x32, (-sum(struct.unpack('<36H', h))) & 0xFFFF)
    return bytes(h) + b'\xff' * (size - 0x48)


class Rom:
    """One ROM of the image: addresses resolve like pspFileOffset of the AMD parser does"""

    def __init__(self, data, start, size):
        self.data, self.start, self.size = data, start, size
        self.tables, self.files, self.refs = {}, {}, {}

    def physical(self, addr):
        if addr > 0xFF000000 and self.size > 0x1000000:
            return self.start + (addr & 0xFFFFFF)
        return self.start + (addr & (pow2(self.size) - 1))

    def resolve(self, loc, dir_mode, dir_off, slot_base):
        addr, mode = loc & 0xFFFFFFFF, loc >> 62
        if dir_mode in (0, 1) and not (dir_mode == 1 and mode == 0 and addr >= 0xFF000000):
            mode = dir_mode
        off = {0: lambda: self.physical(addr), 1: lambda: self.start + addr,
               2: lambda: dir_off + addr, 3: lambda: slot_base + addr}[mode]()
        return off if 0 <= off < len(self.data) else None

    def table(self, off, slot_base, depth=0):
        """Records the table at off and everything it points to, returns its key or None"""
        if off is None or depth > 8:
            return None
        if off in self.tables:
            return off
        kind = COOKIES.get(self.data[off:off + 4])
        if kind is None:
            return None
        num = min(u32(self.data, off + 8) or 0, MAX_ENTRIES)
        info = u32(self.data, off + 12) or 0
        if kind == 'combo':
            hsize, esize, mode = 0x20, 16, 0
        else:
            version = info >> 31
            block = 4096 << ((info >> 16) & 0xF if version else (info >> 10) & 0xF)
            hsize = (16 << ((info >> 20) & 0xF)) if version and block < IMAGE_SIZE // 2 else 16
            esize = 16 if kind == 'psp' else 24
            mode = (info >> 24) & 3 if version else (info >> 29) & 3
        if off + hsize + num * esize > len(self.data):
            return None
        entries = []
        self.tables[off] = (kind, hsize, esize, entries)
        for i in range(num):
            e = off + hsize + i * esize
            raw = bytearray(self.data[e:e + esize])
            if kind == 'combo':
                child = self.table(self.physical(u32(raw, 8)), 0, depth + 1)
                entries.append((raw, 8, 4, child))
                continue
            etype, size = raw[0], u32(raw, 4)
            loc = struct.unpack_from('<Q', raw, 8)[0]
            if size == 0xFFFFFFFF or (kind == 'psp' and etype == PSP_FUSE):
                entries.append((raw, None, 0, None))
                continue
            target = self.resolve(loc, mode, off, off if kind == 'psp' else slot_base)
            child = None
            if kind == 'psp' and etype in (PSP_L2, PSP_BIOS_TABLE):
                child = self.table(target, off, depth + 1)
            elif kind == 'psp' and etype in (PSP_AB_A, PSP_AB_B):
                child = self.table(target, off, depth + 1) or self.ish(target, depth)
            elif kind == 'bios' and etype == BIOS_L2:
                child = self.table(target, slot_base, depth + 1)
            if child is None and target is not None and size:
                compressed = kind == 'bios' and etype == BIOS_BIN and (raw[2] >> 3) & 1
                child = ('file', target, size, compressed)
                self.files[child[1:]] = None
            entries.append((raw, 8, 8, child))
        return off

    def ish(self, off, depth):
        """An ISH table has no signature, it is taken when its L2 pointer leads to a PSP directory"""
        if off is None or off + 0x20 > len(self.data):
            return None
        child = self.table(self.physical(u32(self.data, off + 0x10)), 0, depth + 1)
        if child is None:
            return None
        self.refs[off] = child
        return ('ish', off)


def file_bytes(rom, off, size, compressed):
    if compressed:
        header = bytearray(rom.data[off:off + 0x100].ljust(0x100, b'\xff'))
        stream = zlib.compress(empty_volume(), 9)
        struct.pack_into('<I', header, 0x14, len(stream))
        return bytes(header) + stream
    return rom.data[off:off + min(size, FILE_KEEP)]


def build(rom, fet):
    """Lays out the FET, the tables, the ISH tables and the files, then patches every pointer"""
    layout, pos = {}, FET_SIZE
    def place(key, size):
        nonlocal pos
        pos = (pos + 0xF) & ~0xF
        layout[key] = pos
        pos += size
    for off, (kind, hsize, esize, entries) in sorted(rom.tables.items()):
        place(('table', off), hsize + len(entries) * esize)
    for off in sorted(rom.refs):
        place(('ish', off), 0x20)
    blobs = {}
    for key in sorted(rom.files):
        blobs[key] = file_bytes(rom, *key)
        place(('file',) + key, len(blobs[key]))
    if pos > INPUT_MAX:
        return None
    out = bytearray(b'\xff' * pos)
    out[:FET_SIZE] = rom.data[fet:fet + FET_SIZE]
    addr = lambda key: INPUT_BASE + layout[key]
    for p in FET_POINTERS:
        key = ('table', rom.table(rom.physical(u32(rom.data, fet + p) or 0xFFFFFFFF), 0))
        if key in layout:
            struct.pack_into('<I', out, p, addr(key))
    for off, (kind, hsize, esize, entries) in rom.tables.items():
        base = layout[('table', off)]
        out[base:base + hsize] = rom.data[off:off + hsize]
        struct.pack_into('<I', out, base + 8, len(entries))
        if kind != 'combo':
            # A real region size would cover the tables after this one, a zero size makes it the table
            info = u32(out, base + 12)
            struct.pack_into('<I', out, base + 12, info & ~(0xFFFF if info >> 31 else 0x3FF))
        for i, (raw, field, width, child) in enumerate(entries):
            raw = bytearray(raw)
            if child is not None:
                key = ('table', child) if isinstance(child, int) else (child[0],) + tuple(child[1:])
                struct.pack_into('<I' if width == 4 else '<Q', raw, field, addr(key))
                if key[0] == 'file':
                    struct.pack_into('<I', raw, 4, len(blobs[key[1:]]))
            out[base + hsize + i * esize:base + hsize + (i + 1) * esize] = raw
        end = base + hsize + len(entries) * esize
        struct.pack_into('<I', out, base + 4, fletcher32(bytes(out[base + 8:end])))
    for off, child in rom.refs.items():
        base = layout[('ish', off)]
        out[base:base + 0x20] = rom.data[off:off + 0x20]
        struct.pack_into('<I', out, base + 0x10, addr(('table', child)))
        struct.pack_into('<I', out, base, fletcher32(bytes(out[base + 4:base + 0x20])))
    for key, blob in blobs.items():
        out[layout[('file',) + key]:layout[('file',) + key] + len(blob)] = blob
    return bytes(out)


def main():
    root, out_dir = sys.argv[1], sys.argv[2]
    os.makedirs(out_dir, exist_ok=True)
    written, seen = 0, set()
    with open(os.path.join(root, 'corpus.json')) as f:
        records = json.load(f)
    for c in records:
        if not any(h.startswith('amd_') for h in c['hints']):
            continue
        with open(os.path.join(root, 'images', c['name']), 'rb') as f:
            data = f.read()
        fet = data.find(b'\xaa\x55\xaa\x55', 4)
        while 0 < fet < len(data) - FET_SIZE:
            this, fet = fet, data.find(b'\xaa\x55\xaa\x55', fet + 4)
            if data[this - 4:this] not in (b'\0' * 4, b'\xff' * 4):
                continue
            # The structure is 4 KB aligned in its ROM, a capsule or vendor header moves the ROM start
            delta = this % 0x1000
            start = delta + ((this - delta) & ~0xFFFFFF if len(data) - delta > 0x1000000 else 0)
            rom = Rom(data, start, min(len(data) - start, 0x1000000))
            for p in FET_POINTERS:
                rom.table(rom.physical(u32(data, this + p) or 0xFFFFFFFF), 0)
            if not rom.tables:
                continue
            seed = build(rom, this)
            if seed is None or hashlib.sha256(seed).digest() in seen:
                continue
            seen.add(hashlib.sha256(seed).digest())
            name = 'amd-%s-%X' % (c['name'][:60], this)
            with open(os.path.join(out_dir, name), 'wb') as f:
                f.write(seed)
            written += 1
            print('%-70s tables %2d files %3d size %5Xh' % (name, len(rom.tables), len(rom.files), len(seed)))
    print(written, 'seeds')


if __name__ == '__main__':
    main()
