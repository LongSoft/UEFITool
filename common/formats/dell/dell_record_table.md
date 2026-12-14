# Dell record table

A table of Dell's whose records aren't known. It holds the GUID of the volume it lies in.

- **Code:** `dell_record_table.h` has the header, `dell_record_table.cpp` the parser, `dell_record_table_tests.cpp` the
  tests.
- **Items:** one item for the table, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VendorData` | `DellVendorData` | Vendor data, Dell |

## Where it is

Right behind the header of the volume with the [hash table](dell_hash_table.md), where other volumes have their first
file.

## Example

```
Name                Type          Subtype
Dell record table   Vendor data   Dell
```

Its info:

```
Volume GUID: 41218296-CE80-41FC-BDF3-001CBD0395C7
Record offset: A000F6h
Record count: 2
```

## Layout

| Offset | Field | What |
|--------|-------|------|
| 0 | `Unknown` | |
| 3Eh | `VolumeGuid` | GUID of the volume |
| 5Eh | `RecordOffset` | offset of the records in the flash |
| 62h | `RecordsSize` | `RecordCount` times 30h |
| 72h | `RecordCount` | |
| 7Eh | records | `DELL_RECORD_SIZE` (30h) bytes each |

## How it is found

By the first field of the GUID at any offset of a raw area. The whole GUID and the size of the records have to fit.

## What is verified

Nothing. There is no checksum.

## Messages

None.

## Decisions

None.

## Not done yet

Nothing.

## Not known

The records, and most of the header.

## For the image builder

The table holds the offset of its records in the flash, so it has to stay where it is.
