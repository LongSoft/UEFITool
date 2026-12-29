# Intel desktop boards: BIOS updates (.BIO)

`scripts/intel_bio.py` puts the BIOS of an update into a flash image:

```
python3 -I intel_bio.py UPDATE.BIO DUMP.BIN OUT.BIN [--me]
```

- **UPDATE.BIO** holds an updater program and the parts to write. It has no flash descriptor, no settings of the
  network controller (GbE) and no BIOS settings.
- **DUMP.BIN** is a full flash image of the same board, with any BIOS version. All that the update lacks comes from
  here. A board without an ME has no descriptor: its flash is all BIOS.
- **`--me`** also writes the ME region of the update, which loses the ME's settings. Without it, the ME region of
  the dump stays, whatever its version. Updates with a ROM layout (below) are refused with it.

It prints each part with its place, and whether the dump had the same there. **No image made this way was ever
tried on a board.** Keep the dump, and have a programmer at hand.

## When it refuses

It writes nothing and says why, such as for a damaged update, a dump of another board (by the first half of the
BIOS ID, `ABCDE10X.86A`), or a part whose address the update doesn't prove. The signature isn't verified. It
doesn't know these updates:
- of boards from before UEFI, which hold no volume;
- old ones whose boot block has no TE images, no part for the reset vector, or startup modules for several
  addresses;
- with a ROM layout, for boards without a boot block in the BIOS region, such as Apollo Lake and Gemini Lake;
- with a ROM layout that has several free areas of the size of a part without startup modules or a name.

## The format

A capsule with the GUID 3B6686BD-0D76-4030-B70E-B5519E2FC5A0, texts with the BIOS ID, and a volume with two files:

| File | What |
|------|------|
| 7A534591-37CE-4881-B3C9-713814F45D6B | x64 updater, with the ME region |
| F5CF71AB-B04B-4B7E-988A-D8A0D498E692 | another updater with the same BIOS, without the ME region |

Each file is a GUID-defined section: a PKCS#7 signature with the SHA-1 of the data, then the data. That is a volume
with a DXE core, the drivers of the updater, and the parts of the BIOS as files:

| File | Part | Place |
|------|------|-------|
| AFCCAA0E | boot block | the end of the flash |
| 9E25D708 | reset vector, 16 bytes | right below the boot block |
| 9A4245CD, 9FC23D82 | main volume, linked for two addresses | the address it is linked for |
| 4C3838A7, or 77AD7FDB without it | DXE volume | right behind the main volume |
| 1F50B008 | microcode, not in every update | one of the microcode areas |
| 8F145101 | microcode of Cedarview processors, only for their boards | where its writer says |
| 2C581F6E, 59C72682 | ME region: its start, and all from the partition `FTPR` on | the ME region |
| 140BAF0E | microcode for the updater | not written |

## How the addresses are found

No table in the update says where the parts go, and they moved between versions. So the script takes each address
from data that proves it:

- **Boot block and main volume:** startup modules run from the flash, so the image base in a TE header, less its
  place in the volume, is the address of the volume. Build tools put the TE header either where the PE32 headers
  began or where they ended (the adjusted base). The boot block tells which, as it must end at 4 GB, and the other
  parts follow it.
- **Which main volume:** the one whose address the boot block has in its code together with the address of its end,
  where the DXE volume begins. The other one is only used during the update. Some updates have only one.
- **Microcode:** the boot block lists the first and last address of the microcode areas. The right one has the size
  of the part, and the driver of the updater that knows the part's GUID knows its address too.
- **Cedarview microcode:** the driver 5AB29D9E, which writes it, names one page of the flash: its start.
- **ME region:** the offset of `FTPR` in the partition table joins the two parts, which are equal where they
  overlap.

## What differs from an updated board

- **DXE volume:** the updater packs it as split code (`common/compression/intel_split_code.md`), the script writes
  it as it is. The boot code reads both: the header of the packed section has type 0 for split code, 17h for a
  volume.
- **Bitmaps and strings:** a board can lack some bitmaps of the update, and have other strings in some drivers,
  with a data checksum that no longer fits. The script writes those of the update.
- **BIOS settings** are those of the dump. After a change of the version, load the defaults.
- **Space between the parts** stays as in the dump, because the board keeps data there, unless its layout differs.

**The version of a dump** is that of the update that gives it back with the fewest differing 4 KB blocks. A BIOS ID
found in the dump can be left from an earlier version. Volume 1150E536 differs even within one version.

**Testing the script:** use an update and a dump of the same version. Compare them block by block, then the files
of the volumes that differ, by GUID and hash.

## Newer updates, with a ROM layout

A capsule with the GUID 539182B9-ABB5-4391-B69A-E3A943F72FCC, with a volume of three files:

| File | What |
|------|------|
| D1157A19-7DD0-4483-AAD1-3B1F969644EF | a volume in a GUID-defined section: the updater's drivers and the parts |
| 12D58591-E491-4E89-A081-3A3CE413181C | data of the updater |
| 8CB42898-12A6-44E7-AD58-957AFE5F9947 | 100h bytes of data of the updater |

The parts are raw files that hold whole volumes. In updates of NUCs they are freeform files, with the volume in a
section packed with EFI compression (`scripts/tiano.py` unpacks it). A part can hold several volumes in a row, for
areas that follow each other:

| File | Part | Place |
|------|------|-------|
| AFCCAA0E | boot block, with the ROM layout | the area it is linked for, at the end of the flash |
| 5BA2DCF0, ADB9C28D | main volume, linked for two addresses | the area it is linked for |
| A90AF0B1 | DXE volume | the area it is linked for |
| 1150E536, E011AEA3 | volumes without startup modules | the area of their name, or of their size |
| 696C9C74 | BIOS settings, only file CEF5B9A3 | not written: the dump's stay |
| 098D0689, D005D5F0 | two ME images | not written |
| 3D93D660, 698CB219 | data of the updater, not volumes | not written |

- **ROM layout** (`common/formats/ami/ami_rom_layout.md`): the boot block lists every area of the BIOS region. The
  table with the signature `ROML` also has the GUID in the extended header of each area's volume, and ends with an
  entry for the whole region, which the script leaves out. The dump's boot block must have the same layout, and
  every area must lie where its address says.
- **Main volume:** the copy that has no area of its size at its address is left out.
- **Parts with startup modules** go to the address of their TE or PE32 images, as in the older updates. They must
  fill the areas from there on exactly.
- **Parts without them** go to the area named after their first volume, or else to the only free area of their
  size.
- **Areas without a part,** such as the BIOS settings, keep the data of the dump, and so does the ME region.

These updates have no hash that the script can check, so it refuses a damaged one only where a volume is broken.
With a dump of the same version, the result is the dump.
