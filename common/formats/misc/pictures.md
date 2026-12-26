# Pictures

JPEG, BMP and PNG pictures, such as the logo shown at startup.

- **Code:** `pictures.h` has the structures, `pictures.cpp` the parser, `pictures_tests.cpp` the tests.
- **Window:** `UEFITool/pictureviewer.*` shows a picture. Qt reads PNG and BMP, the latter once `simplifiedBmp` took
  out what Qt doesn't know. Not every Qt reads JPEG, so `UEFITool/jpegreader.*` does it in all builds.
- **Items:** one item for each picture, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `Picture` | `JpegPicture` | Picture, JPEG |
| `Picture` | `BmpPicture` | Picture, BMP |
| `Picture` | `PngPicture` | Picture, PNG |

## Where it is

Mostly in raw sections. Some boards keep a picture in a PE32 section, which then gets the name of the picture as its
text.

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
- Behind a scan (DAh) come coded data without a size. They end at the next marker that isn't a stuffed byte (00h) or a
  restart (D0h to D7h).

- To show the picture, the window reads the tables too: how much each number was divided by (DBh), the codes (C4h), and
  how often restarts come (DDh). Pictures have 8 bits per color and are baseline (C0h) or, rarely, progressive (C2h).

**PNG.** The signature of 8 bytes, then a row of chunks up to the one named `IEND`. The first one, `IHDR`, holds
`PNG_HEADER` with the dimensions, the bits of each channel and the color type, which says how many channels a pixel
has.

| Bytes | What |
|-------|------|
| 4 | size of the data, highest byte first |
| 4 | name |
| the size | data |
| 4 | CRC32 of the name and the data, highest byte first |

**BMP.** `BMP_HEADER` with the size of the file and the dimensions, then the rows of pixels. Each row takes a multiple of
4 bytes, and they go from the bottom to the top unless the height is negative. From `InfoSize` on the header has 28h, 38h,
6Ch or 7Ch bytes. A compression of 3 only means that masks tell which bits of a pixel are red, green and blue. They are in
the longer headers, and behind the shortest one.

Some pictures have the letters `IMA` at 1Dh to 1Fh, in the high byte of the bit count and the low two bytes of the
compression. The other bytes of the two fields hold their values: the bit count is its low byte, and the compression
its high two bytes. Such a picture's info says so:

```
Dimensions: 800 x 600
Bits per pixel: 4
Marker: IMA, in the bit count and compression fields
```

## How it is found

- **JPEG:** by its first three bytes at any offset of a raw area. All segments up to the last marker are read, at most
  `JPEG_MAX_SIZE` bytes. There has to be a frame and a scan.
- **PNG:** by its signature at any offset. The first chunk has to be a header, and the chunks have to go on up to
  the last one without leaving the data.
- **BMP:** by the letters `BM` at any offset. They are common, so the size of the file has to be the size of its pixels,
  with up to 3 bytes more. Some pictures state a wrong size: one that fills a whole section or file counts all the same,
  and its info shows the size as wrong. Packed pictures aren't found, as nothing in their header can be compared with the
  data.

What was read of a JPEG picture without an end isn't read again for another one in it.

## What is verified

The CRC32 of every chunk of a PNG picture, shown as "Chunk checksums" in its info. JPEG and BMP have no checksum.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| PIC-001 | error | PNG picture has a chunk with an invalid checksum | a chunk was changed or damaged |

## Decisions

- **A picture with `IMA` in its header is a BMP picture**, read without those letters, because the rest of its header
  and its size fit one. Its info names the marker, so the variation stays visible.

## Not done yet

Other kinds of pictures, such as GIF, aren't found.

## Not known

What the `IMA` marker means.

## For the image builder

A picture of another size can be put in place of one if the item that holds it can grow.
