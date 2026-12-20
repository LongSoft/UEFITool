# AMD PSP structures and the rules the AMD parser follows

The parsers and structures are in `common/formats/amd/`: the embedded firmware structure in `amd_efs`, the
directories in `amd_psp_directory`, the files in `amd_psp_file`, and the ROMs, banks and address helpers in
`amd_image`. Its `README.md` says how they belong together.

The signatures of keys and files, and what encrypted files have of them, are in `amd_psp_signature.md`. The copies
of a directory name the same files: a pass over the directories meets such a file more than once, and has to add
its result once.

## Finding ROMs

- **Signature:** the embedded firmware structure (EFS, or FET) is `AA55AA55`. Most builders leave four `00` or
  `FF` bytes in front of it. One with other data there is taken too, at an offset the PSP looks at, when a
  directory it points to has a valid checksum.
- **Structure offsets in a ROM:** 20000h, FA0000h, F20000h, E20000h, C20000h, 820000h and 120000h. 1000h counts
  only at the start of a 16 MB page; it holds the early AM5 EFS, which is parsed after the main one.
- **Choosing the ROM start:** for every candidate start, the EFS is probed with nothing added to the tree, and
  the start with the fewest out-of-range entries wins. The start at which the EFS lies at its own offset in the
  image goes first, because the pointers alone can't tell an 8 MB bank at 800000h from a 16 MB ROM at 0. A
  second EFS at the same start belongs to the same ROM.
  - A wrong start shows as "overlaps ..., skipped" messages, or as a small "Bank 0" in a 16 MB image whose
    entries have invalid locations. Look at the address rules before adding a rule for ties.
- **Banks:** ROMs become banks when there is more than one, or one doesn't cover the whole image. Bank ends are
  capped at the next ROM's start.
- **ROM size:** the smallest power of two that holds the ROM, from 64 KB to 32 MB (`amdRomSize`). Physical
  addresses are masked by it.
  - There are flashes of 64 MB, with one EFS and flash offsets behind 32 MB. A ROM gets that span only when it
    leaves fewer entries out of range than 32 MB does.
  - An image longer than 16 MB and shorter than 32 MB is a 16 MB flash with bytes behind it (`amdFlashSize`).
  - An image as large as its ROM maps every physical address inside itself: a test of a location outside the
    image takes an image shorter than its ROM.
- **Precheck:** before a candidate's ROM is copied and probed, `amdEfsMayPointToDirectory` reads the
  structure's PSP_Directory, NewPSP_Directory and BackupPSP_Directory pointers in place (physical addresses
  through `amdPhysicalOffset`) and looks for a directory cookie at one of them. The normal scan and the
  brute-force AMD detector both run it; without it, data of `00000000 AA55AA55` repeated made the scan
  quadratic. `make_crafted.py --worst-case amd-structure-fill` is that input.
- **State of a parse:** `parseAMDImage` and `parseAmdBank` set the PSP limits and slot base, the directories
  probed, the file list, the volume ranges and the deferred files, and `parseGap` (`rawarea.cpp`), which
  `parseAmdRawAreas` reaches through `parseGaps`, sets the model's insertion point and clears it after. An
  image parsed inside another one, as the brute-force mode does, saves and restores them with the image base,
  the address diff and the protected regions base (`parseNestedImage`).
- **Wrapped ROMs:** a ROM that starts inside a volume, with its EFS inside that volume too, is a file's
  contents (Lenovo FL1). The image is then parsed as a UEFI image, as Intel images inside files are.

## Address modes

Directory modes:
- V0 headers: bits 29-30 of the additional info.
- V1 headers: bits 24-25 of the additional info, with version bit 31 set.

Entry locations: the mode is bits 62-63, and the address is the low 32 bits. Only a physical address can be
past 4 GB, and it uses the bits above those too.

| Mode | Meaning | Offset |
|---|---|---|
| 0 | Physical (MMIO) | `address & (romSize-1)`; in a ROM over 16 MB, see below for addresses above FF000000h |
| 1 | Flash offset (AMD calls it eMMC/UFS) | the address |
| 2 | Relative to the directory | directory offset + address |
| 3 | Relative to the slot | slot base + address |

- **Which mode applies:** the entry's own mode when the directory mode is 2 or 3, otherwise the directory's. A
  flash offset of FF000000h or more is a physical address whatever the modes say, because no flash is 4 GB.
- **Physical addresses above FF000000h in a 32 MB ROM** (`amdPhysicalOffset`): one below 4 GB is
  `address & FFFFFFh` in the 16 MB half that holds its directory, and one past 4 GB but inside the flash leads to
  the upper half. Pointers of the embedded firmware structure lead to the lower half. In an image over 32 MB only
  the low 32 bits are used, and they lead to the lower 16 MB.
- **Slot base:** a PSP directory uses its own offset. A BIOS directory reached through PSP entry 49h uses the
  offset of that PSP directory. Everything else uses 0.
- **Two views of the flash:** the address at which the PSP reads a flash offset is 4 GB - min(ROM size, 16 MB)
  + offset. The addresses in the tree are those of the x86 side, which the last VTF gives; they map a 32 MB flash
  to end at 4 GB. A table that names flash regions for the PSP uses the first view, so its pins need the
  `AmdPhysicalAddress` encoding: with `PhysicalAddress` they lead to the wrong item.
- **A copy of the end of a ROM,** as HP keeps one of the boot block: physical addresses and flash offsets count
  from the start of the whole ROM, so the size of the missing part (`imageState.amd.missingStart`) is taken off
  them. Those relative to a table or slot stay as they are.

## Tables

- **PSP directory** (`$PSP`, L2 `$PL2`):
  - 16-byte entries: type, subprogram, flags, size, location.
  - Entry 40h points to the L2 directory, 48h/4Ah to the A/B recovery slots, 49h to the BIOS directory,
    46h to an EFS backup.
  - An entry 48h/4Ah leads to a directory when a directory's cookie is there, otherwise to an ISH table.
  - EFS pointers of 0 and FFFFFFFFh are unused. BackupPSP_Directory can lead to the ISH table of slot A, which is
    taken only with a valid checksum.
  - Backup directories keep entries nobody updates: one can lead into other firmware by now.
  - The fuse chain (0Bh) is a value entry.
- **BIOS directory** (`$BHD`, L2 `$BL2`):
  - 24-byte entries: type, region type, 16-bit flags (bit 3 compressed), size, source, destination.
  - Entry 70h points to the L2 directory, 62h is the BIOS binary.
  - An uncompressed BIOS binary with the reset image flag ends in a jump in its last 16 bytes. If it doesn't, the
    directory's address is wrong.
- **Combo directories** (`2PSP`, `2BHD`): a 20h-byte header, then 16-byte entries (IdSel, Id, L2 address).
- **ISH table:** 20h bytes with no signature. The PSP L2 address is at 10h, and the Fletcher-32 checksum covers
  04h-1Fh.
  - A physical address always maps into the ROM, so an L2 address inside the image proves nothing. A table
    with a bad checksum is accepted only when a `$PSP` or `$PL2` cookie sits at its L2 address.
  - The entry is named once it is in the tree, and a failed L2 directory leaves the table item in place.
- **Value entries:** an entry with size `FFFFFFFF` holds a value, not a file.
- **Header size:** 16 bytes, in V1 headers too. Bits 23:20 of a V1 header's additional info (`DirHeaderSize`)
  don't give it: tables with 2, 3 or 15 there have their entries right after those 16 bytes.
- **Region size:** `DirSize << 12`. A region is cut where a volume found in the bank starts after its table, and
  it can reach into the next directory.
- **Oldest headers:** bit 31 set with address mode 0 (80xxxxxxh). Their other fields aren't those of version 1,
  which has 82xxxxxxh, so they give no region size.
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
- **Files with parts:** those of types 30h, 44h and 76h hold a table of parts in the signed data of the first one,
  and the entry covers all of them. A file of type 1Ah without a `$PS1` header is S3 data.
- **Compressed BIOS binary** (62h, compressed flag): a 100h-byte header, the zlib stream size at 14h, then the
  stream. The entry states the uncompressed size. Its decompressed image is parsed as a UEFI image under the
  file.
  - The PSP unpacks it to the destination of the entry before the x86 side starts. So the last VTF is inside
    compressed data on AMD, and the items of that data have fixed addresses and may hold pins
    (`TreeModel::hasFixedAddress`).
  - The entry can also lead to the data of a zlib GUIDed section in a volume.
- **Files inside volumes:** they are deferred, then added into the item holding their range once the volume is
  parsed. A file over a childless padding becomes that item.
- **Files no directory lists** are searched in what a raw area leaves between AMD items (`addRawAreaPadding`), so
  volumes and other items come first. Adding an item by its range copies the whole bank, so it isn't a way for
  items an image can have thousands of.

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
