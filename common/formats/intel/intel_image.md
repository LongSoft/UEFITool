# Intel image

An Intel image is the content of the flash of an Intel platform. It starts with a [flash
descriptor](intel_flash_descriptor.md), whose region section places up to 16 regions: the BIOS, the ME firmware,
the network controller's settings and others. The data between the regions, and behind the last one, belongs to
none.

- **Code:** `intel_image.h` has the structures of the GbE region and `parseIntelImage`, `intel_image.cpp` places
  the regions, adds the paddings between them and the region items, and hands each region to its parser,
  `intel_image_tests.cpp` has the tests. `parseImage` in `rawarea.cpp` tries `parseIntelImage` first on every whole
  image, capsule body and payload of an update, and `parseMeRegion` on an ME region in a file of its own.
- **Items:** the image, a region item for each region, and the data outside of every region.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `Image` | `IntelImage` | Image, "Intel image" |
| `Region` | `DescriptorRegion`, `BiosRegion`, `MeRegion`, `GbeRegion`, `PdrRegion`, `DevExp1Region` | Region, "BIOS region" and so on |
| `Region` | `Bios2Region`, `MicrocodeRegion`, `EcRegion`, `DevExp2Region`, `IeRegion`, `Tgbe1Region`, `Tgbe2Region`, `Reserved1Region`, `Reserved2Region`, `PttRegion` | Region, by the name of the region number |
| `Region` | `OsseRegion`, `PaddingRegion`, `EseRegion` | Region, "OSSE region", "Padding region", "ESE region" |
| `Region` | `ImdRegion` | Region, "IMD region" |
| `Padding` | `ZeroPadding`, `OnePadding`, `DataPadding` | Padding, for what isn't found in the data outside of every region |

## Where it is

A whole flash image starts with one, and so does the body of a capsule that holds one. The brute-force mode looks
for images in files and sections too. An image cut short, or the first of two flash chips, holds only a part of the
regions.

## Example

```
Name                 Type     Subtype
Intel image          Image    Intel
  Descriptor region  Region   Descriptor
  ME region          Region   ME
  DevExp2 region     Region   DevExp2
  BIOS region        Region   BIOS
```

The image's info holds the counts of the descriptor's map:

```
Flash chips: 1
Masters: 3
PCH straps: 70
CPU straps: 20 at DB0h
```

A GbE region's info, and that of a region that holds one byte value only:

```
MAC: 88:88:88:88:87:88
Version: 16.1

State: empty (FFh)
```

## Layout

The region section of the descriptor keeps a base and a limit for each region number, in 4 KB units. An entry
whose limit is zero or below its base, or both FFFFh, is unused.

| Number | Region | Parsed as |
|--------|--------|-----------|
| 0 | Descriptor | the [flash descriptor](intel_flash_descriptor.md) |
| 1 | BIOS | raw data, searched for volumes and every other format |
| 2 | ME | an ME region: a [partition table](intel_fpt.md) or an [IFWI layout](intel_ifwi.md) |
| 3 | GbE | the MAC address at 0 and the version at 0Ah |
| 4 | PDR | raw data, unless it is empty |
| 5 | DevExp1 | ME data partitions, when it starts with a partition table, also behind a ROM bypass vector |
| 6 to 15 | BIOS2, Microcode, EC, DevExp2, IE, 10GbE1, 10GbE2, Reserved1, Reserved2, PTT | raw data |

- **Legacy descriptors** place regions 0 to 6 only.
- **Region 2** holds an [$IMD image directory](intel_imd.md) instead of ME firmware on server flash without a PCH.
- **Region 10** holds the OSSE instead of the Innovation Engine on Lunar Lake and later, which its layout tells.
  On servers whose processor has two Ethernet controllers it holds the firmware of the second one, and is the
  10GbE2 region then. The 10GbE1 region has that of the first.
- **The 16 KB layout** of Meteor Lake and later names region 9 a padding and region 10 the ESE, when it isn't the
  OSSE.
- **Gigabyte's descriptor** gives the BIOS region the whole flash, base 0 and the image's size. The BIOS region
  then starts where the ME region ends.
- **Outside of every region:** the data between the regions and behind the last one becomes a padding when it holds
  one byte value only, and is searched as raw data otherwise, where what nothing is found in becomes a padding too.

The firmware of newer Ethernet controllers, such as the E825-C, starts with 16-bit words, which tell it in region 10:

| Offset | Size | Field |
|--------|------|-------|
| 00h | 2 | Control word. The number in its bits 6 and 7 is 1 when the other words are valid |
| 84h | 2 | Where the settings and the code are: in 4 KB units when bit 15 is set, in words otherwise |
| 86h | 2 | The size of one copy of them, in 4 KB units |
| 88h | 4 | The same two words for the option ROM |
| 8Ch | 4 | The same two words for the netlist |

Each of the three areas is there twice, one copy behind the other. Region 10 is taken for such firmware when the
control word is valid and all areas, given in 4 KB units, lie in the region in this order without overlapping.

## What is verified

- The BIOS region is there.
- No region overlaps the descriptor or another region.
- Each region lies in the image: a region that goes on behind its end keeps the part that is there, with the size
  missing at the end in its info, and one wholly behind it is left out.

## Messages

The messages of the image and of its [descriptor](intel_flash_descriptor.md). The image item is added only
once the region map is usable, so the messages about the regions, IFD-005 to IFD-009, are about the image item
when there is one, and about no item when the region map can't be used.

| Number | Level | Message |
|---|---|---|
| IFD-001 | error | Input file is smaller than minimum descriptor size of ... (...) bytes, only when it has the signature of a descriptor |
| IFD-002 | error | Invalid descriptor master base ... |
| IFD-003 | error | Invalid descriptor region base ... |
| IFD-004 | error | Invalid descriptor component base ... |
| IFD-005 | warning | ... region goes on behind the end of the opened image, or ... region is located outside of the opened image |
| IFD-006 | warning | Can't determine BIOS region start from Gigabyte-specific descriptor |
| IFD-007 | error | Descriptor parsing failed, BIOS region not found in descriptor |
| IFD-008 | error | ... region has intersection with flash descriptor |
| IFD-009 | error | ... region has intersection with ... region |
| IFD-010 | warning | BIOS region is empty, as the Gigabyte-specific descriptor puts it after the ME region, which ends at the end of the image |
| IFD-011 | warning | The top swap block size of ... leads to an empty block, the copy of the startup code is ... below the end of the BIOS region |
| IFD-012 | error | Descriptor backup copy at ... differs from the descriptor |
| IFD-013 | error | Descriptor hash at ... doesn't match the descriptor |
| IFD-014 | warning | Unknown flash descriptor version ... |
| IFD-015 | error | VSCC table at ..., ... bytes, runs past the descriptor |
| IFD-016 | warning | SPI flash with unknown JEDEC ID ... found in VSCC table |
| IFD-017 | warning | Region of unknown type found |

An empty ME region gives ME-001, which [messages.md](../../messages.md) lists with the other messages of ME
regions.

## Decisions

- Once the image is in the tree, its data isn't parsed as another kind of image, even when a region fails.
- DevExp1 holds ME data partitions on client platforms and other data, such as option ROMs, on servers, so only a
  region that starts with a partition table is parsed as ME data.
- A region that is only partly in the file is shown with the part that is there, so the regions of one flash chip
  can be looked at without the other.

## For the image builder

- The regions are placed by the descriptor, and a region that grows has to fit before the next one, or the
  descriptor's region section has to change with it.
