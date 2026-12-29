# Intel flash descriptor

The flash descriptor starts an Intel image. Its map leads to sections that place the regions of the flash, describe
the flash chips, and say which master (BIOS, ME, GbE, EC and others) may read and write which region. The straps
that follow set up the chipset and the processor before they start, and the VSCC table lists the flash chips the
board can have.

- **Code:** `intel_flash_descriptor.h` has the structures, `intel_flash_descriptor.cpp` reads the descriptor,
  builds the info of the descriptor region and the counts in the image's info, and adds the parts of the 16 KB
  layout, and `intel_flash_descriptor_tests.cpp` has the tests. The parser of [Intel images](intel_image.md)
  places the regions by the descriptor and adds their items.
- **Items:** the descriptor region, region 0 of the image. In the 16 KB layout of Meteor Lake and later, it holds
  the descriptor, two backup slots and spare space as items of their own.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `Region` | `DescriptorRegion` | Region, "Descriptor region" |
| `FlashDescriptor` | `MainFlashDescriptor` | Descriptor, "Descriptor" |
| `FlashDescriptor` | `BackupFlashDescriptor` | Descriptor, "Backup 1" and "Backup 2" |
| `FlashDescriptor` | `SpareFlashDescriptor` | Descriptor, "Spare" |

## Where it is

At the start of an Intel image: of a whole flash, or of a capsule body that holds one. The signature 0FF0A55Ah
stands at 10h, behind a reserved vector, or at 0 in ICH8 to ICH10, which have no vector. The brute-force mode
finds descriptors inside files and sections too.

## Example

```
Name                 Type        Subtype     Text
Descriptor region    Region      Descriptor
  Descriptor         Descriptor  Main
  Backup 1           Descriptor  Backup
  Backup 2           Descriptor  Backup
  Spare              Descriptor  Spare
```

The info of a 16 KB descriptor region:

```
EC region pointer:
41 00 00 B8 C0 04 00 8C
00 00 00 55 FF FF FF FF
ME region offset: 4000h
OSSE region offset: 904000h
Padding region offset: AEB000h
BIOS region offset: 1000000h
Top swap block size: 512 KB
  PCH strap 1D0h: C4000030h
Backup copy at 1000h: identical
Descriptor hash: valid
  Stored hash: c507bd47339aa2584ccd731d84f9ad54...
Recovery policy: 20000000h
FDV manifest: none
Region access settings:
BIOS: erased
...
BIOS access table: none, the BIOS master is erased
Flash chips in VSCC table: none
```

In the 16 KB layout, the descriptor and its copies say whether they are the same:

```
Backup copy at 1000h: identical     in the info of "Descriptor"
Descriptor at 0h: identical         in the info of "Backup 1"
```

When one of them differs, each descriptor also shows the info above, from the EC region pointer on, as it would be
with this one in use. The line about the backup copy stays with the region and the first descriptor.

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `FLASH_DESCRIPTOR_HEADER` | the reserved vector, later the EC region pointer, and the signature |
| 14h | `FLASH_DESCRIPTOR_MAP` | the bases of the sections and the counts of chips, regions, masters and straps |
| `ComponentBase` × 10h | `FLASH_DESCRIPTOR_COMPONENT_SECTION` | the flash parameters and the instructions the chipset refuses |
| `RegionBase` × 10h | `FLASH_DESCRIPTOR_REGION_SECTION` | a base and a limit for each region, in 4 KB units |
| `MasterBase` × 10h | `FLASH_DESCRIPTOR_MASTER_SECTION`, `_V2` | the read and write access of each master |
| EFCh | `FLASH_DESCRIPTOR_UPPER_MAP` | the place and size of the VSCC table, and the base of the MIP table |

- **Versions:** legacy descriptors have a read clock of zero in the component section and room for 8 regions
  before the masters. Version 2, from Skylake on, sets the clock, and keeps the access of each master in bits 8
  to 31. Alder Lake and later zero the clock again, but keep room for 16 regions, which tells them apart.
- **Top swap block size:** a strap gives the size of the two blocks a top swap exchanges. Where it is depends on
  the count of the chipset straps, which tells the platform. Descriptors with 179 straps have one for the processor
  and one for the chipset.
- **16 KB layout:** Meteor Lake and later keep the descriptor, its backup copy, a second backup slot and spare
  space in a region of 16 KB. The descriptor keeps a SHA-256 hash of itself at 320h, a recovery policy at 340h and
  a signed manifest at 800h.

## What is verified

- The backup copy of the 16 KB layout has to be the same as the descriptor.
- The hash of the 16 KB layout covers the descriptor with its dwords byte-swapped and the hash field set to FFh,
  and is stored byte-reversed. A zero field means the descriptor isn't hashed.
- Each backup copy is verified by the hash that it stores itself. So a copy can be valid where the descriptor isn't,
  after a change to the descriptor alone.
- The VSCC table has to lie in the descriptor's 4 KB.

## Messages

The messages of the descriptor are listed with those of the image, under IFD in [intel_image.md](intel_image.md).

## Decisions

- An erased master shows as "erased", since its bits would read as access to every region.
- The descriptor of ICH8 to ICH10 has no bytes before its signature, so its info names that layout in their
  place.
- A top swap block size that leads to an erased reset vector, when the startup code's copy is at another distance
  from the end of the BIOS region, is reported.
- The flash chips of the VSCC table are named by a table of JEDEC IDs, or by the vendor the first byte names.
- What a copy that differs has wrong gives no messages of its own, as the platform doesn't use it.

## For the image builder

The hash of the 16 KB layout covers all of the descriptor, so any change to it goes through the hash. That's why the
builder also calculates it in new data that the user has for the descriptor or for the whole region, where it leaves
the other hashes as they come:

- The backup copy gets the hash too if it has the same bytes as the descriptor.
- The builder doesn't copy a change into the backup copy, as it can be there to recover from that very change. With
  a change in one of them alone, the refusal says where to make the same one.
- New data with zeros in the place of the hash keeps them, and the question about broken hashes comes up. Only zeros say
  that there is no hash. Any other value there, erased bytes too, is replaced by the right hash if something else in the
  descriptor changed as well, and refused as a wrong hash if not.
- A descriptor with a signed manifest keeps its hash, since the manifest can cover it.
- A signature over a part of the descriptor with the hash keeps it too. One over all of the descriptor doesn't, as
  every change breaks it anyway.
