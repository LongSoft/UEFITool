# Deflate

The compression of Zlib and GZip streams. `common/third-party/zlib` unpacks it and packs it the usual way, and
`deflate_tight.cpp` makes shorter codes where changed data has no room otherwise.

- **Code:** `deflate_tight.*` has the codes and blocks, `cheapest_way.*` the search for the shortest ones, which
  the tight packer of [EFI 1.1 and Tiano](tiano.md) uses too, `deflate_tight_tests.cpp` the tests with a reader
  of their own.
- **Used by:** GUID-defined sections with Zlib and GZip data, and [AMD's compressed BIOS
  binary](../formats/amd/amd_psp_file.md). Other packed files of the PSP are only unpacked, to verify their
  signatures.

## Codes

The bits of a byte are read from the lowest one on, and codes with their first bit first. A block begins with a
bit that says whether it is the last one, and two bits for its kind:

| Kind | What follows |
|---|---|
| 0 | From the next whole byte on: 2 bytes for the size, the same 2 bytes inverted, and the bytes as they are |
| 1 | Symbols with the standard codes |
| 2 | Lengths of the block's own codes, then its symbols |

- **Symbols:** the 256 bytes, the end of the block (256), and 29 codes for matches of 3 to 258 bytes, most of
  them with extra bits. Behind the length stands one of 30 codes for the distance, with up to 13 extra bits.
- **Own codes:** up to 15 bits long. Their lengths are packed with codes of up to 7 bits, and runs of a length
  have values of their own.

## What the tight packer writes

Nobody knows how thorough all unpackers of firmware are, such as the one of AMD's security processor. So it
writes only what zlib writes too:

- Stored blocks and blocks with own codes. It has no use for standard codes, as only very short blocks gain from
  them.
- At least two codes in each set, and no sequence of bits without a meaning.
- No run of code lengths that begins with the symbols and goes on with the distances, which the format allows.
- No match that begins less than 262 bytes from the far end of the window.

One thing is left that zlib leaves out: a block can have the length of one more code than it needs, see below.

Its blocks can be longer than zlib's, which end when a buffer is full. An unpacker can't tell the difference.

## Filling up a stream

- **In a section** nothing says where the stream ends, and firmware can read the size of the data from the end of
  a GZip stream. So the trailer has to stay at the end, and spare room goes in front as empty blocks: ones with
  the standard codes for sizes that aren't whole bytes, and stored ones for the rest (`packing.cpp`).
- **Gaps of up to 4 bytes** are too small for a stored block. Empty blocks in the standard codes have 10 bits
  each, and always leave out one of the four sizes. The tight packer can fill that one too: it gives one block a
  length of 0 for a code that it has no use for, which takes 3 bits.
- **Data that is only stored** has no codes to lengthen. A gap of 3 bytes stays open there, and the change is
  refused with that reason.
- **Behind a header that states the size** of the stream nothing is filled up.
