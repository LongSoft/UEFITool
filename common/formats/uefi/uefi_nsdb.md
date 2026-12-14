# NSDB store

EDK2's default settings for boards that come in several variants. The build writes the store, with the tag `NSDB`, and
the firmware fills its NVRAM from it.

- **Code:** `uefi_nsdb.h` has the structures with all their fields, `uefi_nsdb.cpp` the parser, `uefi_nsdb_tests.cpp`
  the tests.
- **Items:** one item for the store and one for each record. The variables are below the first record.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DirectoryTable` | `NsdbStore` | Table, NSDB store |
| `DirectoryTableEntry` | `NsdbStore` | Table entry, NSDB record |

## Where it is

Mostly alone in a raw file or a raw section. Others are in the BIOS region outside of any volume.

## Example

```
Name                                  Type           Subtype        Text
NSDB store                            Table          NSDB store
  SKU 0h, default 0h                  Table entry    NSDB record
    VSS2 store                        VSS2 store
      4570B7F1-ADE8-4943-8DC3-...     VSS entry      Auth           PchSetup
  SKU 1h, default 0h                  Table entry    NSDB record
```

The info of the second record:

```
Data size: 20h (32)
SKU ID: 1h
Default ID: 0h
Changes: 2
2195h: 01h (PchSetup, offset 103Bh)
219Ah: 00h (PchSetup, offset 1040h)
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `NSDB_STORE_HEADER` | tag, size, size of the buffer it was built for |
| 10h | `NSDB_RECORD_HEADER` | size, SKU ID and default ID of the first record |
| 28h | | a VSS2 store with all variables |

The other records follow at the next multiple of 8 bytes. They hold only the changes to the variable store of the first
one, 4 bytes each:

| Bits | What |
|------|------|
| 23:0 | offset in the variable store |
| 31:24 | the new byte there |

## How it is found

By the tag at any offset of a raw area. Both sizes have to be the same and fit, and the first record has to hold a
variable store of its size.

## What is verified

That the records follow each other up to the end of the store. It has no checksum.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| NSDB-001 | error | NSDB record at ... is invalid | The rest of the store becomes padding |

## Decisions

- **The store isn't fixed in a file.** The firmware finds the file by its GUID, and the variables in it are only a copy
  to start from. So neither the store nor the items above it are fixed, although other variable stores are.
- **A change shows at most 64 characters of the variable's name**, because a crafted store could repeat a very long one
  thousands of times.

## Not done yet

A record can name several SKUs in a longer header. No known image has one.

## Not known

Nothing.

## For the image builder

A new value of a variable changes the store in the first record. If another record changes the same byte, that variant
of the board keeps its own value. A variable of another size moves the ones behind it, and with them the offsets of all
changes.
