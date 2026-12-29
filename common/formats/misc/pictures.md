# Pictures

JPEG, BMP, PNG, GIF, PCX, TGA and WebP pictures, such as the logo shown at startup and the parts of a setup screen.

- **Code:** `pictures.h` has the structures, `pictures.cpp` the parser, `pictures_tests.cpp` the tests.
- **Window:** `UEFITool/pictureviewer.*` shows a picture. Qt reads PNG and BMP, the latter once `simplifiedBmp`
  took out what Qt doesn't know. For the kinds that not every Qt reads there are `UEFITool/jpegreader.*`,
  `gifreader.*`, `pcxreader.*`, `tgareader.*` and `webpreader.*`, which calls
  [libwebp](../../third-party/README.md#libwebp). Of an animated GIF the window shows the first picture, and it
  shows no animated WebP picture.
- **Items:** one item for each picture, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `Picture` | `JpegPicture` | Picture, JPEG |
| `Picture` | `BmpPicture` | Picture, BMP |
| `Picture` | `PngPicture` | Picture, PNG |
| `Picture` | `GifPicture` | Picture, GIF |
| `Picture` | `PcxPicture` | Picture, PCX |
| `Picture` | `TgaPicture` | Picture, TGA |
| `Picture` | `WebpPicture` | Picture, WebP |

## Where it is

Mostly in raw sections. Some boards keep a picture in a PE32 section, which then gets the name of the picture as
its text. Some setup screens keep theirs in a [list](picture_list.md), whose pictures have a header each.

## Example

```
Name           Type      Subtype   Text
JPEG picture   Picture   JPEG      1024 x 768
BMP picture    Picture   BMP       10 x 13
```

The info of the second one:

```
Dimensions: 10 x 13
Bits per pixel: 24
```

## Layout

**JPEG.** A row of segments:

| Bytes | What |
|-------|------|
| FFh, marker | what the segment holds |
| 2 bytes | size without the marker, highest byte first |
| the rest | its data |

- The first marker (D8h) and the last one (D9h) have no segment.
- A frame (C0h to C2h) has the dimensions, see `JPEG_FRAME`.
- Behind a scan (DAh) come coded data without a size. They end at the next marker that isn't a stuffed byte (00h)
  or a restart (D0h to D7h).

- To show the picture, the window reads the tables too: how much each number was divided by (DBh), the codes (C4h),
  and how often restarts come (DDh). Pictures have 8 bits per color and are baseline (C0h) or, rarely, progressive
  (C2h).

**PNG.** The signature of 8 bytes, then a row of chunks up to the one named `IEND`. The first one, `IHDR`, holds
`PNG_HEADER` with the dimensions, the bits of each channel and the color type, which says how many channels a pixel
has.

| Bytes | What |
|-------|------|
| 4 | size of the data, highest byte first |
| 4 | name |
| the size | data |
| 4 | CRC32 of the name and the data, highest byte first |

**BMP.** `BMP_HEADER` with the size of the file and the dimensions, then the rows of pixels. Each row takes a
multiple of 4 bytes, and they go from the bottom to the top unless the height is negative. From `InfoSize` on the
header has 28h, 38h, 6Ch or 7Ch bytes. A compression of 3 only means that masks tell which bits of a pixel are red,
green and blue. They are in the longer headers, and behind the shortest one.

Some pictures have the letters `IMA` at 1Dh to 1Fh, in the high byte of the bit count and the low two bytes of the
compression. The other bytes of the two fields hold their values: the bit count is its low byte, and the
compression its high two bytes. Such a picture's info says so:

```
Dimensions: 800 x 600
Bits per pixel: 4
Marker: IMA, in the bit count and compression fields
```

**GIF.** `GIF_HEADER`, a palette if its flags tell of one, and then extensions and pictures up to the byte 3Bh:

| Part | Starts with | Behind that |
|------|-------------|-------------|
| Extension | 21h and a label | blocks |
| Picture | 2Ch and `GIF_PICTURE` | its own palette if it has one, a byte, and blocks |

A block is a byte with its size and that many bytes. One of no bytes is the last. A file with several pictures is
an animation, and its info tells how many they are.

**PCX.** `PCX_HEADER`, and then the rows, each with one plane of 8 bits or with one each for red, green and blue. A
byte from C0h on says how often the next one is repeated, in its low six bits. Behind the rows is `PCX_PALETTE`,
which only a picture of one plane needs.

**TGA.** `TGA_HEADER`, the ID, and then the pixels of 16, 24 or 32 bits. In type 10 a byte in front of some of them
says how many they are, and whether they are all the same. Some files end with a footer of 1Ah bytes, of which the
last 12h are the text `TRUEVISION-XFILE.` and a 0.

**WebP.** A RIFF file like a [WAVE sound](sounds.md): `RIFF_HEADER` with `WEBP` behind the size, and then chunks up
to the end that the size tells. A chunk is `RIFF_CHUNK` with a name and a size, and the data, with a byte more if
their size is odd. All numbers have their lowest byte first. The first chunk is one of these, and has the
dimensions:

| Chunk | Structure | What |
|-------|-----------|------|
| `VP8 ` | `WEBP_LOSSY_HEADER` | a lossy picture |
| `VP8L` | `WEBP_LOSSLESS_HEADER` | a lossless one |
| `VP8X` | `WEBP_EXTENDED_HEADER` | a header for more than that, with the other chunks behind it |

Behind `VP8X` come the pixels in a chunk `VP8 ` or `VP8L`, or in one `ANMF` for each picture of an animation. The
opacity of a lossy picture is in a chunk `ALPH` in front of it. The info tells how the pixels are packed, or how
many pictures an animation has:

```
Dimensions: 416 x 259
Compression: lossy
```

## How it is found

- **JPEG:** by its first three bytes at any offset of a raw area. All segments up to the last marker are read, at
  most `JPEG_MAX_SIZE` bytes. There has to be a frame and a scan.
- **PNG:** by its signature at any offset. The first chunk has to be a header, and the chunks have to go on up to
  the last one without leaving the data.
- **BMP:** by the letters `BM` at any offset. They are common, so the size of the file has to be the size of its
  pixels, with up to 3 bytes more. Some pictures state a wrong size: one that fills a whole section or file counts
  all the same, and its info shows the size as wrong. Packed pictures aren't found, as nothing in their header can
  be compared with the data.

- **GIF:** by `GIF87a` or `GIF89a` at any offset. The extensions and pictures have to go on up to the last byte,
  with one picture at least.
- **PCX and TGA:** only when they fill a raw section or a PE32 section. The rows of a PCX picture have to end with
  the section, or with a palette that does. TGA has no signature, so its header may tell of nothing but pixels with
  their own colors, and they or a footer have to end with the section.

- **WebP:** by `RIFF` at any offset, with `WEBP` behind the size. The chunks have to fill the size exactly, the
  first one has to be one of the three with the dimensions, and there have to be pixels.

What was read of a JPEG, PNG, GIF or WebP picture without an end isn't read again for another one in it.

## What is verified

The CRC32 of every chunk of a PNG picture, shown as "Chunk checksums" in its info. The other kinds have no
checksum.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| PIC-001 | error | PNG picture has a chunk with an invalid checksum | a chunk was changed or damaged |

## Decisions

- **A picture with `IMA` in its header is a BMP picture**, read without those letters, because the rest of its
  header and its size fit one. Its info names the marker, so the variation stays visible.

## Not done yet

PCX pictures of fewer than 8 bits and TGA pictures with a palette or in gray aren't found.

## Not known

What the `IMA` marker means.

## For the image builder

A picture of another size can be put in place of one if the item that holds it can grow.
