# Surface region list

The list of flash regions at the start of the firmware in an update capsule for Microsoft's Surface devices. The regions
follow behind it.

- **Code:** `microsoft_region_list.h` has the structures, `microsoft_region_list.cpp` the parser,
  `microsoft_region_list_tests.cpp` the tests.
- **Items:** the list with an item for each region.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `SurfaceRegionList` |  | Surface region list |
| `SurfaceRegionListEntry` |  | Surface region list entry |

## Where it is

At the start of the image in an [FMP capsule](../uefi/uefi_fmp_capsule.md).

## Example

```
Name                    Type
UEFI capsule            Capsule
    FMP payload         FMP payload
        UEFI image      Image
            Surface region list     Surface region list
                TSWP    Surface region list entry
                UCOD    Surface region list entry
                _PPM    Surface region list entry
                _DXE    Surface region list entry
```

The info of a region:

```
Region offset: 20005Ch
Region size: 80000h (524288)
Region base: 200A85h
```

The base is the one in the opened file, like the base of every item. Each entry leads to the item that its region starts with.

## Layout

The header, 8 bytes:

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | `UCUH` |
| 4 | 1 | version, 1 or 2 |
| 5 | 1 | size of the list with this header |
| 6 | 1 | 0 |
| 7 | 1 | number of entries in version 2, 0 in version 1 |

An entry of version 1 has 8 bytes: the offset of the region from the end of the list, and its size. An entry of version 2
has 12: a name of 4 characters, the offset from the start of the list, and the size.

## How it is found

By its signature in any raw area. The size has to fit a whole number of entries from 1 to 16, in version 2 the number in
the header, and the first region has to start where the list ends.

## What is verified

Nothing. The capsule's signature covers the list.

## Messages

None.

## Not known

What version 1 calls its regions, and what all names of version 2 stand for.

## For the image builder

The signature of the [capsule](../uefi/uefi_fmp_capsule.md) covers the list and the regions, so a change in them
needs a new one.
