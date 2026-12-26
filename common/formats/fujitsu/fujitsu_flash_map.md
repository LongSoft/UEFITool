# Fujitsu flash map

The ranges that Fujitsu's firmware divides the flash into: its volumes, the room between them, and the regions in front of
the BIOS.

- **Code:** `fujitsu_flash_map.h` has the GUID and the structure of a range, `fujitsu_flash_map.cpp` the parser,
  `fujitsu_flash_map_tests.cpp` the tests.
- **Items:** one item for the map, with an item for each range below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `FujitsuFlashMap` |  | Fujitsu flash map |
| `FujitsuFlashMapEntry` |  | Fujitsu flash map entry |

## Where it is

In the raw section of the file C4B3721B-0EC4-4BF4-8912-3CF4BE59C27A, which some images have twice. The map fills the
section.

## Example

```
Name                Type
Fujitsu flash map   Fujitsu flash map
  Flash range       Fujitsu flash map entry
  Flash range       Fujitsu flash map entry
```

The info of a range:

```
Range offset: 26A000h
Range size: 3B2000h (3874816)
Flags: 3Fh
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | | version, 3 or 4 |
| 4 | `FUJITSU_FLASH_RANGE` (12 bytes), for each range | offset from the start of the flash, size, flags |

## How it is found

By the GUID of the file. The version has to be a known one, and the ranges have to be whole pages of 1000h bytes that don't
overlap. Otherwise the section is shown as it was.

## What is verified

Nothing. The map has no checksum.

## Messages

None.

## Decisions

- **The ranges lead to items only in an image of the whole flash,** which begins with Intel's flash descriptor or is that of
  an AMD board. An image of the BIOS region alone doesn't tell where the flash would start.

## Not known

What the flags mean, and what is different in version 4. Volumes have 3Fh mostly, and the regions in front of the BIOS 24h or
25h.

## For the image builder

What lies at a range can't move without a change here. The builder moves none of these items.
