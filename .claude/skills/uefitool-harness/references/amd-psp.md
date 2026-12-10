# AMD PSP structures and the rules the AMD parser follows

Structures are in `common/descriptor.h`.

## Finding ROMs

- **Signature:** the embedded firmware structure (EFS, or FET) is `AA55AA55`, preceded by four `00` or `FF`
  bytes.
- **Structure offsets in a ROM:** 20000h, FA0000h, F20000h, E20000h, C20000h, 820000h and 120000h. 1000h counts
  only at the start of a 16 MB page; it holds the early AM5 EFS, which is parsed after the main one.
- **Choosing the ROM start:** for every candidate start, the EFS is probed with nothing added to the tree, and
  the start with the fewest out-of-range entries wins. A second EFS at the same start belongs to the same ROM.
- **Banks:** ROMs become banks when there is more than one, or one doesn't cover the whole image. Bank ends are
  capped at the next ROM's start.
- **ROM size:** the smallest power of two that holds the ROM, from 64 KB to 32 MB (`amdRomSize`).
- **Precheck:** before a candidate's ROM is copied and probed, `amdEfsMayPointToDirectory` reads the
  structure's PSP_Directory, NewPSP_Directory and BackupPSP_Directory pointers in place (physical addresses
  through `amdPhysicalOffset`) and looks for a directory cookie at one of them. The normal scan and the
  brute-force AMD detector both run it; without it, data of `00000000 AA55AA55` repeated made the scan
  quadratic. `make_crafted.py --worst-case amd-structure-fill` is that input.
- **State of a parse:** `parseAMDImage` sets the PSP limits and slot base, the directories probed, the file
  list, the volume ranges and the deferred files, and `parseAmdGap` sets the model's insertion point and
  clears it after. An
  image parsed inside another one, as the brute-force mode does, saves and restores them with the image base,
  the address diff and the protected regions base (`parseNestedImage`).
- **Wrapped ROMs:** a ROM that starts inside a volume, with its EFS inside that volume too, is a file's
  contents (Lenovo FL1). The image is then parsed as a UEFI image, as Intel images inside files are.

## Address modes

Directory modes:
- V0 headers: bits 29-30 of the additional info.
- V1 headers: bits 24-25 of the additional info, with version bit 31 set.

Entry locations: the address is the low 32 bits, and the mode is bits 62-63.

| Mode | Meaning | Offset |
|---|---|---|
| 0 | Physical (MMIO) | `address & (romSize-1)`; `address & FFFFFFh` for addresses above FF000000h in a ROM over 16 MB |
| 1 | Flash offset (AMD calls it eMMC/UFS) | the address |
| 2 | Relative to the directory | directory offset + address |
| 3 | Relative to the slot | slot base + address |

- **Which mode applies:** the entry's own mode is used when the directory mode is 2 or 3. When the directory
  mode is 1, an entry with mode 0 and an address of FF000000h or above is still physical. Otherwise the
  directory mode applies.
- **Slot base:** a PSP directory uses its own offset. A BIOS directory reached through PSP entry 49h uses the
  offset of that PSP directory. Everything else uses 0.
- **MMIO address of a flash offset:** 4 GB - min(ROM size, 16 MB) + offset.

## Tables

- **PSP directory** (`$PSP`, L2 `$PL2`):
  - 16-byte entries: type, subprogram, flags, size, location.
  - Entry 40h points to the L2 directory, 48h/4Ah to the A/B recovery slots, 49h to the BIOS directory,
    46h to an EFS backup.
  - The fuse chain (0Bh) is a value entry.
- **BIOS directory** (`$BHD`, L2 `$BL2`):
  - 24-byte entries: type, region type, 16-bit flags (bit 3 compressed), size, source, destination.
  - Entry 70h points to the L2 directory, 62h is the BIOS binary.
- **Combo directories** (`2PSP`, `2BHD`): a 20h-byte header, then 16-byte entries (IdSel, Id, L2 address).
- **ISH table:** 20h bytes with no signature. The PSP L2 address is at 10h, and the Fletcher-32 checksum covers
  04h-1Fh.
  - A physical address always maps into the ROM, so an L2 address inside the image proves nothing. A table
    with a bad checksum is accepted only when a `$PSP` or `$PL2` cookie sits at its L2 address.
  - The entry is named once it is in the tree, and a failed L2 directory leaves the table item in place.
- **Value entries:** an entry with size `FFFFFFFF` holds a value, not a file.
- **Header size:** 16 bytes. In V1 headers it's `16 << DirHeaderSize` when the SPI block size is sane.
- **Region size:** `DirSize << 12`. A region is cut where a volume found in the bank starts after its table.
- **Checksum:** Fletcher-32 over the table from offset 8.

## Entry names and types

- **Two numberings:** PSP and BIOS directories number their entry types separately, so the same number means
  different things: PSP 46h is an EFS backup, BIOS 62h the BIOS binary. Names come from two lookups,
  `pspFileName` and `biosFileName`, and `pspParseFile` checks the directory (`PSP_FILE_ITEM.biosDirectory`) as
  well as the type before it parses a file.
- **Unnamed types:** PSP types 4Bh (reserved), 6Eh (it means different things on different SoCs) and 70h
  (its use is unclear) stay unnamed on purpose.
- **Messages quote names:** skip and overlap messages end with the entry's name, so a change of names changes
  message lines as well as item lines; review it with `harness.py changes --expect` rules that blank out the
  name in both.

## Files

- **`$PS1` header:** a file with this 100h-byte header has `$PS1` at 10h and its size in flash at 6Ch. That size
  wins over a larger entry size.
- **Compressed BIOS binary** (62h, compressed flag): a 100h-byte header, the zlib stream size at 14h, then the
  stream. The entry states the uncompressed size. Its decompressed image is parsed as a UEFI image under the
  file.
- **Files inside volumes:** they are deferred, then added into the item holding their range once the volume is
  parsed. A file over a childless padding becomes that item.

## Limits

These exist against malformed tables.
- **Nesting:** directories are followed at most 16 levels deep, and a detection probe parses each table once.
  An AMD item that would sit more than 16 levels deep is skipped with a message. Real AMD items are at most
  7 levels deep.
- **Overlaps:** an item that would overlap one already in the tree is skipped with a message. Real images do
  have genuine overlaps: NV storage, pad files, a T14 RTM key, A320 RPMC.

## Fuzzing it

The `amd` target puts its input at 20000h of a 256 KB FF image, so physical address FFFE0000h is the input's
start. Seeds come from the fuzzing skill's `scripts/make_amd_seeds.py <corpus> <out>`, which rebuilds each
corpus ROM's tables compactly with physical pointers and zeroed region sizes.
