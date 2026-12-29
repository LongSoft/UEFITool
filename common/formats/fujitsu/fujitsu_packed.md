# Fujitsu packed data

Data that the firmware of Fujitsu's laptops keeps compressed in the flash, in pieces of 64 KB. Known contents are
volumes, an executable, and settings of Insyde's flash tool.

- **Code:** `fujitsu_packed.h` has the structures with all their fields, `fujitsu_packed.cpp` the parser,
  `fujitsu_packed_tests.cpp` the tests.
- **Items:** one item for the block. What was unpacked is below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `FujitsuPackedData` |  | Fujitsu packed data |

## Where it is

Between the volumes of the BIOS. An image can hold many blocks.

## Example

```
Name                  Type                  Subtype
Fujitsu packed data   Fujitsu packed data
    Padding           Padding               Non-empty
    <volumes>         Volume                FFSv2
```

The info of a block with settings:

```
Contents: Insyde flash tool settings
Number of pieces: 1
Unpacked size: 58h (88)
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `FUJITSU_PACKED_HEADER` (0Ch bytes) | number of pieces, unpacked size, size of the block |
| 0Ch | `FUJITSU_PACKED_PIECE` and a stream, for each piece | both sizes, and a stream of EFI or Tiano compression |

Every piece but the last unpacks to `FUJITSU_PACKED_PIECE_SIZE` (10000h) bytes.

## How it is found

Nothing marks the block. It starts with the number of its pieces, so the search asks at every offset with a small
number. All sizes have to agree: those of the header, of the pieces, and of the header of each stream. That is
enough, and no other data has been taken for such a block.

Intel microcode starts with a small number too, so this format is asked first.

## What is verified

Nothing. There is no checksum.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| FUJ-001 | error | Fujitsu packed data can't be unpacked | a stream is damaged |

An image with more than 16 blocks of packed data gets the message RAW-007, and the rest isn't unpacked.

## Decisions

- **The unpacked data are searched like any other data**, unless the whole of them is an executable, which becomes an
  item of its own.

## Not done yet

The fields of the settings of Insyde's flash tool aren't shown.

## Not known

Nothing.

## For the image builder

A change needs the data packed again, which can change the size of the block.
