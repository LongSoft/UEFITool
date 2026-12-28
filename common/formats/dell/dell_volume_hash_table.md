# Dell volume hash table

The hashes of whole volumes (tag `__MHTS__`). They cover the volumes with the DXE drivers, which the hashes of
Boot Guard leave out.

- **Code:** `dell_volume_hash_table.h` has the structure, `dell_volume_hash_table.cpp` the parser,
  `dell_volume_hash_table_tests.cpp` the tests.
- **Items:** the table with an item for each volume.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DellVolumeHashTable` |  | Dell volume hash table |
| `DellVolumeHashTableEntry` |  | Dell volume hash table entry |

## Where it is

In the raw file 85CB2173-621F-4745-A81E-98B9C5771AFE of the volume the machine starts from. An image with two
such volumes has a table in each. In images for AMD processors the volume is packed.

## Example

```
Name                     Type                           Text
Dell volume hash table   Dell volume hash table
  Volume hashes          Dell volume hash table entry   4DD44308-DB45-49E2-87B9-DF48FB245909
  Volume hashes          Dell volume hash table entry   ...
```

The text is the name of the volume that has the hashes.

The info of an entry:

```
Volume: 4DD44308-DB45-49E2-87B9-DF48FB245909 at 240000h
Hashes: valid
```

## Layout

| Offset | What |
|--------|------|
| 0 | `DELL_VOLUME_HASH_TABLE_SIGNATURE` (8 bytes) |
| 8 | `DELL_VOLUME_HASHES` (164 bytes) for each volume: SHA-1, SHA-256, SHA-384 and SHA-512 of all its bytes |
| behind the last one | bytes FFh up to the end of the file |

## How it is found

By the signature at any offset of a raw area, with at least one entry that isn't blank. An entry with 8 equal bytes in
a row holds no hashes: programs that look for the table have the signature in them too, with other data behind it.

## What is verified

All four hashes of each entry. The table doesn't tell the volume, so the entry belongs to each volume in the
flash whose bytes have the hashes.

## Messages

| Number | Meaning |
|--------|---------|
| DELL-005 | a volume changed, or the table is for another version of the image |

## Decisions

**Hashes that no volume has** are not verified, not invalid. An image with two tables can have one that is for an
older version, and nothing tells which volume the hashes are for. The Verification tab lists them without a range.

**At most 16 tables of an image are verified,** as damaged data must not take forever. The others say "the image
has too many Dell volume hash tables".

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

All four hashes of an entry are calculated anew after a change in its volume, in every table that has them, as long
as nothing signed covers the table or its place in a second boot block. In most images Boot Guard or the PSP protects
the volume with the table, where it can't change without a key.

An entry that stands for several volumes follows a change that all of them get. With a change in one alone it stays,
as it is still right for the others, and the question about the hash says which volume doesn't have the change.