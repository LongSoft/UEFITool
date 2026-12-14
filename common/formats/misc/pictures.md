# Pictures

JPEG and BMP pictures, such as the logo shown at startup.

- **Code:** `pictures.h` has the structures, `pictures.cpp` the parser, `pictures_tests.cpp` the tests.
- **Items:** one item for each picture, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `Picture` | `JpegPicture` | Picture, JPEG |
| `Picture` | `BmpPicture` | Picture, BMP |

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

**BMP.** `BMP_HEADER` with the size of the file and the dimensions, then the rows of pixels. Each row takes a multiple of
4 bytes.

## How it is found

- **JPEG:** by its first three bytes at any offset of a raw area. All segments up to the last marker are read, at most
  `JPEG_MAX_SIZE` bytes. There has to be a frame and a scan.
- **BMP:** by the letters `BM` at any offset. They are common, so the size of the file has to be the size of its pixels,
  with up to 3 bytes more. Only pictures without compression are known.

What was read of a JPEG picture without an end isn't read again for another one in it.

## What is verified

Nothing. The formats have no checksum.

## Messages

None.

## Decisions

None.

## Not done yet

Other kinds of pictures, such as GIF and PNG, aren't found.

## Not known

Nothing.

## For the image builder

A picture of another size can be put in place of one if the item that holds it can grow.
