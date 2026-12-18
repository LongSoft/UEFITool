# Flash map

The areas of the flash with their names, in coreboot images and in the firmware of embedded controllers (tag `__FMAP__`).

- **Code:** `coreboot_flash_map.h` has the structures with all their fields, `coreboot_flash_map.cpp` the parser,
  `coreboot_flash_map_tests.cpp` the tests.
- **Items:** a map with an item for each area.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `CorebootFlashMap` |  | Flash map |
| `CorebootFlashMapArea` |  | Flash map area |

## Where it is

In an area of its own, `FMAP`. A coreboot image has one map. The controller of some laptops has another one in its
firmware, whose offsets count from the start of that firmware.

## Example

```
Name          Type             Text
Flash map     Flash map        FLASH
  Flash area  Flash map area   WP_RO
  Flash area  Flash map area   COREBOOT
```

The info of an area:

```
Area name: COREBOOT
Area offset: 205000h
Area size: 17B000h (1552384)
Flags: 0000h (none)
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `COREBOOT_FLASH_MAP_HEADER` (56 bytes) | signature, version, address and size of the flash, name, number of areas |
| 56 | `COREBOOT_FLASH_MAP_AREA` (42 bytes), for each area | offset from the start of the flash, size, name, flags |

## How it is found

By `COREBOOT_FLASH_MAP_SIGNATURE` at any offset of a raw area. The code that looks for the map holds the signature too.
So the major version has to be 1, all names have to be printable and to end with a zero, and the areas have to lie in
the flash.

## What is verified

Nothing. The map has no checksum.

## Messages

None.

## Decisions

- **The areas don't split the image.** They lie in each other, and the items found in them have places of their own.

## Not done yet

- Outside an AMD image the areas aren't linked to the items they cover, as for other maps with offsets in the flash.
- A map inside the firmware of a controller that is an item without children isn't shown.

## Not known

Nothing.

## For the image builder

The offsets are those of the flash. What lies in an area can't move out of it without a change here.
