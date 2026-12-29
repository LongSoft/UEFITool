# The AMD parser

The formats are described next to the code, in `common/formats/amd/`: start with its `README.md`, then
`amd_image.md` (ROMs, banks, addresses), `amd_efs.md` (the embedded firmware structure, EFS),
`amd_psp_directory.md`, `amd_psp_file.md` and `amd_psp_signature.md`. This page has what they leave out.

## Finding ROMs

- **A wrong start of a ROM** shows as "overlaps ..., skipped" messages, or as a small "Bank 0" in a 16 MB image
  whose entries have invalid locations. Look at the address rules before you add a rule for ties.
- **Banks:** a bank ends at the start of the next ROM at the latest. A second EFS at the same start belongs to the
  same ROM.
- **Tests of a location outside of the image** need an image shorter than its ROM (`amdRomSize`): one as large as
  its ROM maps every physical address inside itself.
- **The quick check of a candidate** (`amdEfsMayPointToDirectory`) runs in the normal scan and in the brute-force
  detector. `make_crafted.py --worst-case amd-structure-fill` makes the input that is quadratic without it.
- **State of a parse:** the AMD parser keeps limits, a slot base, the directories probed, the list of files, the
  volume ranges and the deferred files, and `parseGap` (`rawarea.cpp`) sets the model's insertion point and clears
  it. An image parsed inside another one must save and restore all of it, with the image base, the address diff and
  the base of the protected regions: use `parseNestedImage`.

## Addresses

The modes are in `amd_psp_directory.md`. Beyond that:
- **Version 1 headers** have bit 31 of the additional info set, and their mode in bits 24-25.
- **Only a physical address** can be past 4 GB, and uses the bits of the location above the low 32 too.
- **Pointers of the EFS** lead to the lower 16 MB half of a 32 MB ROM. In an image over 32 MB, only the low 32 bits
  of a physical address count, and they lead to the lower 16 MB (`amdPhysicalOffset`).
- **Slot base:** 0 for everything but a PSP directory and the BIOS directory of its entry 49h.
- **Pins of a table that names flash regions for the PSP** need the encoding `AmdPhysicalAddress`. With
  `PhysicalAddress` they lead to the wrong item without a message, as the PSP sees the flash at other addresses
  than the x86 side.
- **In a copy of the end of a ROM,** `imageState.amd.missingStart` is taken off physical addresses and flash
  offsets. Those relative to a table or slot stay as they are.

## Directories

- **Copies of a directory** name the same files. A pass over the directories meets such a file more than once, and
  has to add its result once.
- **PSP entries 48h and 4Ah** lead to a directory when the cookie of one is there, and otherwise to an ISH table.
- **An L2 address inside the image proves no ISH table,** as every physical address maps into the ROM. Its checksum
  or a cookie at that address does. When its L2 directory fails, the item of the table stays.
- **A region** is cut where a volume found in the bank starts behind its table. It can reach into the next
  directory.
- **Names** come from two lookups, `pspFileName` and `biosFileName`, as the same number means different files.
  `pspParseFile` checks the directory (`biosDirectory` of the file item) as well as the type before it parses a
  file.
- **Messages about skipped and overlapping items quote the name** of the entry. After a change of names, blank it
  out in both with `harness.py changes --expect`.

## Files and limits

- **Adding an item by its range** copies the whole bank. Never use it for items that an image can have thousands
  of. Files that no directory lists are therefore found in what a raw area leaves (`addRawAreaPadding`).
- **The items of the unpacked BIOS** have fixed addresses and may hold pins (`TreeModel::hasFixedAddress`), unlike
  those of other unpacked data.
- **Nesting:** directories are followed at most 16 levels deep, and a probe parses each table once.

The `uefitool-fuzzing` skill has the `amd` target and its seeds.
