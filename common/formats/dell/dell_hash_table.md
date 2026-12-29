# Dell hash table

A signed table of ranges of the flash with their hashes (tag `ECCMBIST`). Dell's laptops and desktops use it to find
damage in the flash and undo it.

- **Code:** `dell_hash_table.h` has the structures with all their fields, `dell_hash_table.cpp` the parser,
  `dell_hash_table_tests.cpp` the tests. [Dell signatures](dell_signature.md) describes the signature.
- **Items:** the table, with an item for each range and one for the page ECC table below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DellHashTable` |  | Dell hash table |
| `DellHashTableEntry` |  | Dell hash table entry |
| `DellEccTable` |  | Dell ECC table |

## Where it is

In a volume of its own, with the GUID 41218296-CE80-41FC-BDF3-001CBD0395C7. The volume holds tables in place of files.
The signature ends at a page boundary, so the header starts at one.

## Example

```
Name                      Type                    Subtype
Dell hash table           Dell hash table
    Flash range           Dell hash table entry
    Flash range           Dell hash table entry
    Padding               Padding                 Empty (00h)
    Dell page ECC table   Dell ECC table
```

The info of a range:

```
Range offset: 1000h
Range size: 1000h (4096)
Hashed size: 48h (72)
ME version: 12.0.0.1
SHA-256 hash: ...
Hash: valid
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | signature (40h bytes) | of everything behind it |
| 40h | `DELL_HASH_TABLE_HEADER` (20h bytes) | tag, version, size, offset of the page ECC table |
| 60h | `DELL_HASH_RECORD` (38h bytes) each | the ranges, up to a record of zeros |
| `EccOffset` + 40h | `DELL_PAGE_ECC` (34h bytes) each | one entry for each page of all ranges |

- **A table without records** can be only the header, without a signature. Its size says so.
- **The size of a range** is a number of pages. Only a range of one page can be hashed in part; `LastPage` has how much
  of it.
- **An entry of the page ECC table** holds the XOR of all blocks of 20h bytes, a parity bit for each block, and the sum
  of the 32-bit words. This is enough to find and undo a change of a single block. Bytes that aren't hashed count as
  zeros.

## How it is found

By the tag at 40h of the table, or at its start if it has no signature, at any offset of a raw area. The sizes have to
fit each other.

## What is verified

- **The signature** of the table.
- **The hash of each range.** The offsets count from the start of the flash. An Intel image has it at its start. Any
  other image is the end of a flash or of one of the ranges, and the start with the most valid hashes counts.

A table can name the same ranges twice, at their places in flashes of two sizes. A range whose data stands at the place
of another entry isn't damaged.

The ranges of the ME are the header of its region, its partition table and its boot partition. They are for one version
of the ME, which the record names.

## Messages

| Number | Meaning |
|--------|---------|
| DELL-002 | the image has other data in a range of the ME than the table was made for |
| DELL-003 | the data of a range of the BIOS changed |

DELL-001 is about its [signature](dell_signature.md).

## Decisions

- **A wrong hash of an ME range is only a warning**, because an image can have another version of the ME. These ranges
  don't count for the result of the table.
- **The info of a range tells which pages differ**, from the page ECC table.
- **At most 16 tables are verified**, and all of them share one limit for the bytes to hash.

## Not done yet

Nothing.

## Not known

Why the header ends with eight bytes of zeros.

## For the image builder

A change in a range needs a new hash, and the table can't change without the key of Dell.
