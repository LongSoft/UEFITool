# HP ROM layout table

The map of the flash in HP machines: a list of its regions with a type, an address and a size, behind the tag
`$HPROMLAYOUTDXE`.

- **Code:** `hp_rom_layout.h` has the structure, `hp_rom_layout.cpp` the parser, `hp_rom_layout_tests.cpp` the tests.
- **Items:** one item for the table and one for each region.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpRomLayout` |  | HP ROM layout |
| `HpRomLayoutEntry` |  | HP ROM layout entry |

## Where it is

In a raw file of its own with the GUID A2C45DA7-D068-48F7-8916-8D0573E7D850. The file gets "HP ROM layout" as its text.

## Example

```
Name                  Type
HP ROM layout table   HP ROM layout
  Main volume         HP ROM layout entry
  Signature page      HP ROM layout entry
  Type 03h            HP ROM layout entry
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

In an AMD image the addresses are those the PSP reads the flash at, as in its directories. In others they are addresses
of the processor.

Some types lead to the same kind of item in every image, and are named after it:

| Type | Name | Where it leads |
|------|------|----------------|
| 01h | Main volume | the volume that the $FVMNSIG page signs |
| 02h | Signature page | the $FVMNSIG page |
| 06h | NVRAM | the NVRAM volume |
| 09h, 14h | EC firmware | two copies of the embedded controller's firmware, of one size |
| 0Ah | Firmware entry table | the AMD firmware entry table |
| 12h | PSP combo directory | a PSP combo directory |
| 15h | Platform configuration block | the AMD platform configuration block in the BIOS directory |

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
- **Only types that agree are named.** A type that leads to different kinds of items, such as a volume in Intel
  images and a combo directory in AMD ones, or to empty space in some images, has no name.
- **The AMD parser asks the table too.** HP keeps a second copy of some PSP directories that no pointer of the AMD
  structures names. Two regions of the same size in this table lead to it.

## Not done yet

Nothing.

## Not known

What the unnamed types mean, and which of the two EC firmware copies the machine runs.

## For the image builder

A region that moves needs its new address here.
