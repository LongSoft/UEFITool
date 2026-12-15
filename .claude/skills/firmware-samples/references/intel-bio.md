# Intel desktop boards: BIOS updates (.BIO)

`scripts/intel_bio.py` puts the BIOS of an update into a flash image:

```
python3 -I intel_bio.py UPDATE.BIO DUMP.BIN OUT.BIN [--me]
```

- **UPDATE.BIO:** the update. It isn't an image of the flash: it holds an updater program and the parts to
  write.
- **DUMP.BIN:** a full flash image of the same board, with any BIOS version. The update has no flash descriptor,
  no settings of the network controller (GbE) and no BIOS settings, so all of that comes from here. A board
  without an ME has a flash without a descriptor, which is all BIOS.
- **OUT.BIN:** the dump with the BIOS of the update in it.
- **`--me`** writes the ME region of the update too, which loses the ME's settings. Without it, the ME region of
  the dump stays, even if the update has another version. Updates with a ROM layout (below) are refused with it.

It prints what it wrote and where, and whether the dump had the same there:

```
 223000h -  2A3000h  microcode: the same
 2C3000h -  3C3000h  main volume: replaced
 3C3000h -  47A200h  DXE volume: replaced
 7EFFF0h -  7F0000h  reset vector below the boot block: the same
 7F0000h -  800000h  boot block: the same
   3000h -  183000h  ME region: kept
Everything else is from the dump, the settings too
```

**No image made this way was ever tried on a board.** Keep the dump, and have a programmer at hand.

## When it refuses

It writes nothing, and says why, when:
- the update is damaged: the SHA-1 in its signature is of other data;
- the dump is of another board, by the first half of the BIOS ID (`ABCDE10X.86A`), or has no BIOS ID;
- the dump has something behind its BIOS region;
- the update doesn't prove the address of a part, as described below.

The signature itself isn't verified. These kinds of update aren't known to the script:
- updates whose startup modules have no TE header. The flash holds their parts in another arrangement than the
  update does ("linked for 0 addresses");
- updates with a ROM layout whose boot block is packed ("the update has no boot block");
- updates with a ROM layout that has several areas of the size of a part without startup modules.

## The format

A capsule with the GUID 3B6686BD-0D76-4030-B70E-B5519E2FC5A0, texts with the BIOS ID, and a volume with two
files:

| File | What |
|------|------|
| 7A534591-37CE-4881-B3C9-713814F45D6B | x64 updater, with the ME region |
| F5CF71AB-B04B-4B7E-988A-D8A0D498E692 | another updater with the same BIOS, without the ME region |

Each file is a GUID-defined section. In front of its data is a PKCS#7 signature with the SHA-1 of the data. The
data is a volume: a DXE core, the drivers of the updater, and the parts of the BIOS as files.

| File | Part | Place |
|------|------|-------|
| AFCCAA0E | boot block | the end of the flash |
| 9E25D708 | reset vector, 16 bytes | right below the boot block |
| 9A4245CD, 9FC23D82 | main volume, twice, linked for two addresses | the address it is linked for |
| 4C3838A7, or 77AD7FDB without it | DXE volume | right behind the main volume |
| 1F50B008 | microcode, not in every update | one of the microcode areas |
| 8F145101 | microcode of Cedarview processors, only for their boards | where its writer says |
| 2C581F6E, 59C72682 | ME region: its start, and all from the partition `FTPR` on | the ME region |
| 140BAF0E | microcode for the updater | not written |

## How the addresses are found

No table in the update says where the parts go, and they moved from one version to another. So the script takes
each address from data that proves it:

- **Boot block and main volume:** startup modules run from the flash. The image base in their TE headers, less
  their place in the volume, is the address of the volume.
- **Which main volume:** the one whose address the boot block has in its code, together with the address where it
  ends, at which the DXE volume begins. The other one is for the time of the update only. Some boot blocks name
  its address too, but never the one behind it.
- **DXE volume:** where the main volume ends.
- **Microcode:** the boot block lists the microcode areas with their first and last address. The area has the
  size of the part, and the driver of the updater that knows the part's GUID also knows the address.
- **Cedarview microcode:** the driver 5AB29D9E of the updater, which writes it, names one page of the flash: its
  start.
- **ME region:** the offset of `FTPR` in the partition table joins the two parts. Where they overlap, they are
  equal.

## What differs from an updated board

- **DXE volume:** on the board it is packed as split code, 2 % smaller
  (`common/compression/intel_split_code.md`). The updater makes that form itself. The boot code reads both: the
  header of the packed section has type 0 for split code and type 17h for a volume. The script writes the volume
  as it is in the update.
- **Bitmaps and strings:** a board can lack bitmaps of the update's DXE volume, such as splash screens for several
  screen sizes, and some drivers on the board have other strings than in the update, with a data checksum that
  no longer fits. The script writes the drivers and bitmaps of the update.
- **BIOS settings:** they are those of the dump. After a change of the version, load the defaults.
- **Space between the parts:** it stays as it is in the dump, because the board keeps data there. Only a dump
  with another layout loses it.

## Newer updates, with a ROM layout

A capsule with the GUID 539182B9-ABB5-4391-B69A-E3A943F72FCC, with a volume of three files:

| File | What |
|------|------|
| D1157A19-7DD0-4483-AAD1-3B1F969644EF | a volume in a GUID-defined section: the drivers of the updater and the parts |
| 12D58591-E491-4E89-A081-3A3CE413181C | data of the updater |
| 8CB42898-12A6-44E7-AD58-957AFE5F9947 | 100h bytes of data of the updater |

The parts are raw files that hold whole volumes:

| File | Part | Place |
|------|------|-------|
| AFCCAA0E | boot block, with the ROM layout | the area it is linked for, at the end of the flash |
| 5BA2DCF0, ADB9C28D | main volume, twice, linked for two addresses | the area it is linked for; the other copy has no area of its size there and is left out |
| A90AF0B1 | DXE volume | the area it is linked for |
| 1150E536 | a volume without startup modules | the only area of its size |
| 098D0689, D005D5F0 | two ME images | not written |
| 3D93D660 | a small table of the updater | not written |

### How the places are found

- **ROM layout:** the boot block lists every area of the BIOS region, with its address, its offset in the region
  and its size (`common/formats/ami/ami_rom_layout.md`). The layout of the dump's boot block must be the same, and
  every area must lie where its address says.
- **Parts with startup modules:** the image base of their TE or PE32 images, less the place in the volume, is the
  address of the volume. It goes to the area at that address, which has its size.
- **Parts without:** they go to the area of their size, which must be the only one of that size.
- **Areas without a part,** such as the BIOS settings, keep the data of the dump, and so does the ME region.

These updates have no hash the script can check, so a damaged update is only refused where it breaks a volume.
With a dump of the same version, the result is the dump: these boards keep the parts as the update has them.
