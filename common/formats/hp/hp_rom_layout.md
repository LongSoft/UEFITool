# HP ROM layout table

The map of the flash in HP machines: a list of its regions with a type, an address and a size, behind the tag
`$HPROMLAYOUTDXE`.

- **Code:** `hp_rom_layout.h` has the structure, `hp_rom_layout.cpp` the parser, `hp_rom_layout_tests.cpp` the tests.
- **Items:** one item for the table and one for each region.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DirectoryTable` | `HpRomLayout` | Table, HP ROM layout |
| `DirectoryTableEntry` | `HpRomLayout` | Table entry, HP ROM layout entry |

## Where it is

In a raw file of its own with the GUID A2C45DA7-D068-48F7-8916-8D0573E7D850. The file gets "HP ROM layout" as its text.

## Example

```
Name                   Type           Subtype               Text
HP ROM layout table    Table          HP ROM layout
  Type 01h             Table entry    HP ROM layout entry
  Type 02h             Table entry    HP ROM layout entry
```

The info of the second entry:

```
Type: 02h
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
- **The AMD parser asks the table too.** HP keeps a second copy of some PSP directories that no pointer of the AMD
  structures names. Two regions of the same size in this table lead to it.

## Not done yet

The types have no names, because nothing in an image tells them.

## Not known

What each type means.

## For the image builder

A region that moves needs its new address here.
