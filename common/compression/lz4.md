# LZ4

A fast compression without codes for single bytes, used by coreboot images for files that have to be unpacked early.

- **Code:** `lz4.h` has the header of a frame, `lz4.cpp` the unpacking and `lz4_pack.cpp` the packing, which only the image builder
  needs. The tests are in `lz4_tests.cpp` and `lz4_pack_tests.cpp`. It is code of our own, but for the search for repetitions, which is
  the one of the LZMA SDK (`match_search.cpp`).
- **Used by:** [CBFS](../formats/coreboot/coreboot_cbfs.md).

## Layout

A frame is:

| Offset | What |
|--------|------|
| 0 | `LZ4_FRAME_HEADER` (7 bytes): signature, flags, the largest size of a block and a checksum of these two |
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

The last text of a block has no match behind it. Unpackers copy 8 bytes at a time, so packers keep two more rules: the last 5 bytes of a
block are text, and no match begins in its last 12.

## Packing

- **The cheapest way** through a block is reckoned from its end to its start. For each place it is known how many bytes the rest takes, if
  a match begins there or if a text does, and each place chooses among those behind it.
- **One match for each place** is enough, the longest one, as a distance always takes two bytes. All shorter lengths of it are tried down to
  300 bytes less, and those that fit into the token.
- **A text** ends where the one of the next place would, or right here. Its length can need a byte less in front of another end, but this is
  so rare that the others aren't tried.
- **The frame** has independent blocks of up to 4 MB, and its header states the smallest size that holds them. A block that doesn't get
  shorter is stored.

## Decisions

- **Only the two kinds of flags real images have are read.** The others add checksums, the unpacked size or a dictionary.
- **The frame doesn't tell the unpacked size,** so whoever calls gives the size it may have.
- **A wrong checksum of the header** doesn't keep a frame from being unpacked, as coreboot skips it. It is the second byte of the
  xxHash32 of the flags and the block size, which `lz4HeaderChecksum` calculates. The parser shows whether it is valid.

## In place

coreboot unpacks its stages over themselves, to save memory: it puts the frame at the end of the memory that a stage has and unpacks to its
start. This works as long as writing doesn't catch up with reading:

- It copies 8 bytes at a time, and gives up when there are less than 8 bytes between the end of what it has written and the next token.
- For each match it copies 16 bytes or more, also when the match is shorter. With one of 4 to 7 bytes it can overwrite the next token before
  it looks, and fail or unpack other data.

`lz4MemoryInPlace` tells how much memory a frame needs for that. It is always at least 13 bytes more than the data.
