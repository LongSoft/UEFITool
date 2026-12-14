# Sony picture data

What the firmware of Sony's laptops shows on the screen, as one compressed stream with a header (tag `$AI0`).

- **Code:** `sony_picture.h` has the structure with all its fields, `sony_picture.cpp` the parser,
  `sony_picture_tests.cpp` the tests.
- **Items:** one item for the block, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VendorData` | `SonyVendorData` | Vendor data, Sony |

## Where it is

Behind the files of an FFSv2 volume, or in a raw section. An image can hold several.

## Example

```
Name                  Type          Subtype
Sony picture data     Vendor data   Sony
```

Its info:

```
Uncompressed size: 9B5CD8h (10181848)
Checksum: 2Ch, valid
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `SONY_PICTURE_HEADER`, up to `Checksum` (10h bytes) | signature, size of the block, 7 unknown bytes, checksum |
| 10h | `CompressedSize`, `UncompressedSize` | the header of the stream |
| 18h | the stream | EFI 1.1 compression |

## How it is found

By `SONY_PICTURE_SIGNATURE` at any offset of a raw area. The size of the stream has to be the one of the block without
its header.

## What is verified

The checksum: all bytes of the block have to sum up to 0.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| SONY-001 | error | Sony picture data checksum is invalid | the bytes of the block don't sum up to 0 |

## Decisions

- **The stream isn't unpacked.** What comes out is in a format of its own that isn't known.

## Not done yet

Nothing.

## Not known

- The format of the pictures.
- The seven bytes in front of the checksum.

## For the image builder

A change needs a new checksum.
