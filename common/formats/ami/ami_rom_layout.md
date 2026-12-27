# AMI ROM layout

The areas of the image that a BIOS of AMI was built with: its volumes and other data, with their offsets in that image
and the addresses they are used at (tag `ROML`).

- **Code:** `ami_rom_layout.h` has the structures with all their fields, `ami_rom_layout.cpp` the parser,
  `ami_rom_layout_tests.cpp` the tests.
- **Items:** a table with an item for each area.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AmiRomLayout` |  | AMI ROM layout |
| `AmiRomLayoutEntry` | `VolumeAmiRomArea` | AMI ROM layout entry, Volume |
| `AmiRomLayoutEntry` | `DataAmiRomArea` | AMI ROM layout entry, Data |
| `AmiRomLayoutEntry` | `UnknownAmiRomArea` | AMI ROM layout entry, Unknown |

## Where it is

In a section of the subtype GUID kind in a freeform file. An image can hold several, one for each module that brings
its own copy.

Older images have a simpler layout, in the section 88A15A4F-977D-4682-B17C-DA1F316C1F32 of the file
0DCA793A-EA96-42D8-BD7B-DC7F684E38C1. The map of the signed areas in the
[Aptio capsule header copy](ami_capsule_header.md) has that layout too.

## Example

```
Name                                       Type                   Subtype
AMI ROM layout                             AMI ROM layout
    B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1   AMI ROM layout entry   Volume
    Unnamed area                           AMI ROM layout entry   Data
```

The info of an area:

```
GUID: B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1
Address: FFE00000h
Area offset: 1000h
Area size: 20000h (131072)
Type: 0h (volume)
Attributes: 0000020Ah (early PEI, DXE IPL, signed)
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `AMI_ROM_LAYOUT_HEADER` (10h bytes) | signature, version, size and number of the entries |
| 10h | `AMI_ROM_LAYOUT_ENTRY` (28h bytes), for each area | GUID, address, offset, size, type, attributes |

The older layout has no header. It is a list of `AMI_ROM_AREA` (18h bytes), which are the entries above without their
GUID, and ends with one of zeros. That one is the tail of the table's item.

The first attributes tell when the firmware makes a volume known: early in PEI, once PEI has memory, in the DXE IPL, early in
DXE or in BDS. A vital volume is needed for a recovery.

## How it is found

By `AMI_ROM_LAYOUT_SIGNATURE` at any offset of a raw area. The version and the size of the entries have to be the
known ones, and all entries have to fit.

The older layout has no signature, so it is found by the GUID of its section, or as the map of a capsule header copy.
The types of all areas have to be known ones, and the entry of zeros has to be there.

## What is verified

Nothing. The table has no checksum.

## Messages

None.

## Decisions

- **The areas aren't linked to the items they describe.** Their offsets count from the start of the image as it was
  built, which can lie anywhere in a flash dump or an update file.

## Not done yet

Nothing.

## Not known

What the bit 100h of the attributes means.

## For the image builder

A volume that moves or changes its size needs its entry changed in every copy of the table. The copies lie in
compressed data, so the files around them change too.
