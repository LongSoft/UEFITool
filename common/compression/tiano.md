# EFI 1.1 and Tiano compression

The compression of the UEFI specification, and the variant of it that EDK2 calls Tiano. Both replace repeated text by
matches, which copy earlier data, and pack everything in Huffman codes. `tiano.cpp` unpacks and packs both, and
`tiano_blocks.cpp` writes the blocks.

## Where it is found

- **Compressed sections** with the standard compression (type 1). The specification means EFI 1.1 by it, but the
  firmware of many vendors has Tiano there. All such sections of an image have the same format.
- **GUID-defined sections** with the GUID A31280AD-481E-41B6-95E8-127F4C984779, which are always Tiano.
- **Packed data of Fujitsu**, in pieces that each hold a stream (`formats/fujitsu/fujitsu_packed.md`).

## Stream

| Offset | Size | Field |
|---|---|---|
| 0h | 4 | Size of the packed data, without this header |
| 4h | 4 | Size of the data |
| 8h | | Packed data, read from the highest bit of each byte on |

Packed data are blocks, one after the other without alignment, until all data is unpacked. A packer fills the last byte
up with zeros and adds one more zero byte, so 8 to 15 bits are left behind the last code.

## Block

| Bits | Field |
|---|---|
| 16 | Number of symbols in the block |
| | Lengths of the codes for code lengths: 5 bits for their number, then the lengths |
| | Lengths of the codes for symbols: 9 bits for their number, then the lengths in the codes above |
| | Lengths of the codes for distances: **4 bits (EFI 1.1) or 5 bits (Tiano)** for their number, then the lengths |
| | The symbols |

- **A number of 0** means that only one symbol is used. Its value follows in as many bits as the number has, and its
  code takes no bits.
- **A code length** takes 3 bits. The value 7 is followed by one set bit for each further one, and a clear bit. The
  longest code has 16 bits. Codes are given out in the order of their lengths, then of their symbols.
- **Codes for code lengths** (19): after the third length stands in 2 bits how many of the next ones are 0.

  | Code | Meaning |
  |---|---|
  | 0 | One symbol without a code |
  | 1 | 3 to 18 of them, the number in 4 bits |
  | 2 | 20 to 531 of them, the number in 9 bits |
  | 3 to 18 | A code of 1 to 16 bits |

- **Symbols** (510): 0 to 255 are bytes, 256 to 509 are matches of 3 to 256 bytes. A match is followed by its distance.
- **Distances:** the code is the number of bits the distance has, and the bits behind the first one follow. 0 is the
  byte right in front. A match can reach into its own copy.

## The two formats

| | EFI 1.1 | Tiano |
|---|---|---|
| Bits for the number of distance lengths | 4 | 5 |
| How far back a match can begin | 8 KB | 512 KB |

Nothing in a stream names its format. The parser unpacks it in both and finds the right one by these steps:

1. Read in the wrong format, nearly every stream breaks a rule in its first block: a code is incomplete, a match begins
   before the data, or the stream ends too early.
2. If it is valid in both, the right one leaves at least 8 bits, all of them zeros. A stream in a place larger than it
   needs has more zeros behind it.
3. A few very short streams pass both tests, and damaged ones fail in both formats. They have the format of the other
   sections of the image, or the one their GUID names. The information of a compressed section says when its stream
   unpacks to different data in both, as the firmware can read other data than the ones shown. This is no reason for a
   message, as a change of a few bytes can make such a stream too.
4. If there are no others yet, packing the data again gives the codes of the stream only in the right format. A
   damaged stream has the format in which more of it can be unpacked.

## Damaged streams

What was unpacked in front of the damage is kept and parsed, and a message says what is wrong (SEC-018, SEC-021).

| Text | Meaning |
|---|---|
| a block is empty | The number of symbols is 0 |
| a code has too many lengths | More lengths than there are symbols |
| a code is too long | A code length over 16 bits |
| a code is incomplete | The code lengths leave sequences of bits without a meaning, or give them two |
| a code has an unknown symbol | The only symbol of a code is out of range |
| a match begins before the data | Its distance is larger than the data unpacked so far |
| a match goes on past the end of the data | It is longer than what is missing of the data |
| a block goes on past the end of the data | The data is complete, and symbols are left |
| the codes go on past the end | The packed data ends before the data is complete |

## Packing

`tianoCompress` gives the same bytes as EDK2's tools, so that unchanged data packs to the stream it came from. That
takes more than the format asks for:

- **The same matches:** of several equally long ones, which is found depends on how the tree of earlier text grew.
- **A match gives way** to a longer one at the next byte. Tiano takes no match of 3 bytes over 2 KB back.
- **The same blocks:** a block ends when the packer's buffer of 16 KB is full, where a byte takes 1 byte, a match 3
  (EFI 1.1) or 5 (Tiano), and every 8 symbols one more.
- **The same codes:** the order in which equally frequent symbols get their codes.

## Packing tighter

Changed data often needs a few bytes more than the data it takes the place of, and the old stream left no room.
When the stream of `tianoCompress` is too long, `tianoCompressTight` (`tiano_tight.cpp`) makes another one, which
is 2 to 3 percent shorter. The search (`cheapest_way.cpp`) is the same as for [Deflate](deflate.md):

- **The cheapest symbols:** it looks at all matches of each byte, and takes the symbols that give the data with the
  fewest bits. What a symbol costs comes from the codes of the round before, so it goes over the data many times.
- **Blocks where the data changes:** the symbols are cut into small pieces, and neighbours are joined as long as one
  block takes fewer bits than two.

A stream that is shorter than the old one is filled up with zeros (`packing.cpp`). Unpackers stop when the data is
complete and don't look at them. A few short streams are valid in both formats, and EDK2's packer gives their codes
for the data of both. With no other stream in front of them, the parser can only take them for Tiano, so a stream of
EFI 1.1 is made with the other packer then, if it fits.
