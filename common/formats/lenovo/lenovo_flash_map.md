# Lenovo flash map

A list of ranges of the flash, in ThinkPads with AMD processors (tag `LADDR`).

- **Code:** `lenovo_flash_map.h` has the structures with all their fields, `lenovo_flash_map.cpp` the parser,
  `lenovo_flash_map_tests.cpp` the tests.
- **Items:** a table with an item for each range. A padding holds the blank rest.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DirectoryTable` | `LenovoFlashMap` | Table, Lenovo flash map |
| `DirectoryTableEntry` | `LenovoFlashMap` | Table entry, Lenovo flash range |

## Where it is

Once in an AMD image, outside of its volumes. A file of the PSP directory can hold it too.

## Example

```
Name                  Type          Subtype
Lenovo flash map      Table         Lenovo flash map
    Flash range       Table entry   Lenovo flash range
    Flash range       Table entry   Lenovo flash range
    Padding           Padding       Empty (FFh)
```

The info of a range:

```
Range offset: 1000h
Range size: 2000h (8192)
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `LENOVO_FLASH_MAP_HEADER` (8 bytes) | the signature |
| 8 | `LENOVO_FLASH_RANGE` (8 bytes), for each range | offset from the start of the flash, size |
| behind the last range | FFh bytes | up to `LENOVO_FLASH_MAP_SIZE` (1000h) |

## How it is found

By `LENOVO_FLASH_MAP_SIGNATURE` at any offset of a raw area. There has to be at least one range, and the rest of the
block has to be blank.

## What is verified

Nothing. The map has no checksum.

## Messages

None.

## Decisions

- **All ranges have the same name**, because the map doesn't say what they are for.

## Not done yet

The ranges aren't linked to the items they cover.

## Not known

What each range is for. Some have a size of 0.

## For the image builder

The ranges are offsets in the flash. What lies in them can't move without a change here.
