# HP ROM layout table

The map of the flash in HP machines: a list of its regions with a type, an address and a size, behind the tag
`$HPROMLAYOUTDXE`.

- **Code:** `hp_rom_layout.h` has the structure, `hp_rom_layout.cpp` the parser, `hp_rom_layout_tests.cpp` the
  tests.
- **Items:** one item for the table and one for each region.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpRomLayout` |  | HP ROM layout |
| `HpRomLayoutEntry` |  | HP ROM layout entry |

## Where it is

In a raw file of its own with the GUID A2C45DA7-D068-48F7-8916-8D0573E7D850. The file gets "HP ROM layout" as its
text.

## Example

```
Name                  Type
HP ROM layout table   HP ROM layout
  Main volume         HP ROM layout entry
  Signature page      HP ROM layout entry
  Boot block backup   HP ROM layout entry
```

The info of the second entry:

```
Type: 02h (Signature page)
Address: FF864000h
Size: 1000h (4096)
Reserved: 00000000h
```

## Layout

| Offset | What |
|--------|------|
| 0 | `$HPROMLAYOUTDXE` and a zero |
| 10h | an `HP_ROM_LAYOUT_ENTRY` of 16 bytes for each region |
| the end | an entry of zeros, which is the tail of the item |

In an AMD image the addresses are those the PSP reads the flash at, as in its directories. In others they are
addresses of the processor.

The types whose meaning is known have a name:

| Type | Name | Where it leads |
|------|------|----------------|
| 01h | Main volume | the volume that the [$FVMNSIG page](hp_signature_page.md) signs |
| 02h | Signature page | the $FVMNSIG page |
| 03h | Boot block backup | the [backup of the boot block](hp_boot_block.md), or only its signature |
| 04h, 10h | First boot block, Second boot block | the volumes with the boot block. The second place can be blank |
| 05h, 12h | First PSP data, Second PSP data | the PSP combo directories in AMD images. In others, 05h is a volume and has no name |
| 06h, 07h | First NVRAM, Second NVRAM | the NVRAM volumes. The second place can be blank |
| 08h | Machine data | data of this machine, with the [flash log](hp_flash_log.md) |
| 09h, 14h | First EC firmware, Second EC firmware | two copies of the embedded controller's firmware, of one size |
| 0Ah | Firmware entry table | the AMD firmware entry table |
| 15h | Platform configuration block | the AMD platform configuration block in the BIOS directory |
| 18h | Flash log | the page with the flash log, in the region of type 08h |
| 21h, 22h | First PD firmware, Second PD firmware | two copies of a firmware with the marker `$_PDFW_$` and the number of the board, probably for USB Power Delivery |
| 23h, 24h, 26h | PSP directory | directories of the PSP |
| 25h | APOB | the AMD output block of the memory training |

The other types keep their number as their name.

## How it is found

By the GUID of its file. Without the tag the file is parsed like other raw files.

## What is verified

Nothing. The table has no checksum.

## Messages

| Number | Meaning |
|--------|---------|
| HP-001 | the table was cut or changed |

## Decisions

- **The addresses are references**, so an entry leads to the item at its region.
- **Only types that agree are named.** A type that leads to different kinds of items, such as 0Dh to 0Fh, has no
  name.
- **The AMD parser asks the table too.** HP keeps a second copy of some PSP directories that no pointer of the AMD
  structures names. Two regions of the same size in this table lead to it.
- **At most `HP_ROM_LAYOUT_MAX_ENTRIES` (256) entries** make a table. A file with more of them is parsed like other raw
  files.

## Not done yet

Nothing.

## Not known

What the unnamed types mean, and which of the two EC firmware copies the machine runs. 16h leads to a part of the
ME's firmware in Intel images and to an APCB in AMD ones, and 0Bh is mostly blank.

## For the image builder

A region that moves needs its new address here.
