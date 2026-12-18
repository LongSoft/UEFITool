# LZ4

A fast compression without codes for single bytes, used by coreboot images for files that have to be unpacked early.

- **Code:** `lz4.h` has the header of a frame, `lz4.cpp` the unpacking, `lz4_tests.cpp` the tests. It is code of our own.
- **Used by:** [CBFS](../formats/coreboot/coreboot_cbfs.md).

## Layout

A frame is:

| Offset | What |
|--------|------|
| 0 | `LZ4_FRAME_HEADER` (7 bytes): signature, flags, the largest size of a block and a checksum of both |
| 7 | the blocks, each with its size (4 bytes) in front |
| behind them | a size of 0 |

A block whose size has the highest bit set is stored as it is. A packed one is a row of:

| What | Size |
|------|------|
| token: the length of the text in the upper 4 bits, that of the match without 4 in the lower ones | 1 |
| more of the text's length, if it is 15: bytes that are added up, where FFh means that another one follows | 0 or more |
| the text | its length |
| how far back the match starts | 2 |
| more of the match's length, if it is 15 | 0 or more |

The last text of a block has no match behind it.

## Decisions

- **Only the two kinds of flags real images have are read.** The others add checksums, the unpacked size or a dictionary.
- **The frame doesn't tell the unpacked size,** so whoever calls gives the size it may have.
- **The checksum of the header isn't verified.**
