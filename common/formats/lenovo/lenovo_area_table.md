# Lenovo area table

A list of areas of the flash, each with a block of data, in desktops of Lenovo with AMD processors. Known areas are
`_IBB` and `_DXE`, and `_CMP` in some tables.

- **Code:** `lenovo_area_table.h` has the structure with all its fields, `lenovo_area_table.cpp` the parser,
  `lenovo_area_table_tests.cpp` the tests.
- **Items:** a table with an item for each area, and behind them one for the data of each area, with paddings between.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `LenovoAreaTable` |  | Lenovo area table |
| `LenovoAreaTableEntry` |  | Lenovo area table entry |
| `LenovoArea` |  | Lenovo area |

## Where it is

In AMD images, outside of their volumes. Known images have two copies.

## Example

```
Name                Type                      Subtype
Lenovo area table   Lenovo area table
    _IBB            Lenovo area table entry
    _DXE            Lenovo area table entry
    Padding         Padding                   Empty (FFh)
    _IBB data       Lenovo area
    Padding         Padding                   Empty (FFh)
    _DXE data       Lenovo area
```

The info of an area:

```
Area offset: 3C00000h
Area size: 400000h (4194304)
Data offset: 1000h
Unknown: 1Dh
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `LENOVO_AREA` (10h bytes), for each area | name, size in pages of 1000h bytes, offset in the flash, offset of its data |
| behind the last area | 10h FFh bytes | the end of the table |
| `DataOffset` of each area | `LENOVO_AREA_DATA_SIZE` (200h) bytes | data that look like a signature |

## How it is found

By the names of the first two areas, `_IBB` and `_DXE`, at any offset of a raw area. The offsets have to be multiples
of 1000h, the data of the areas have to stand behind the table in order, and the table needs its end.

## What is verified

Nothing, because what the data sign isn't known.

## Messages

None.

## Decisions

- **The data of an area are an item of their own**, because they lie apart from the table, each in a block of the
  flash of its own.

## Not done yet

Outside an AMD image the areas aren't linked to the items they cover. Their offsets count from the start of the
flash, and only in an AMD image is the opened image known to start there: there each area's offset is a
reference, resolved the way the PSP addresses the flash.

## Not known

- What the data behind the table are. 200h bytes is the size of a signature with an RSA key of 4096 bits.
- The field behind the name.

## For the image builder

A change in an area likely needs new data for it, which can't be made without knowing what they are.
