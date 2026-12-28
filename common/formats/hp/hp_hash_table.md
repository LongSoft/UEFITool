# HP flash hash table

The hashes of the parts of the flash, in newer HP machines. They cover the volumes that the hashes of Boot Guard
or the signatures of the PSP leave out.

- **Code:** `hp_hash_table.h` has the structures, `hp_hash_table.cpp` the parser, `hp_hash_table_tests.cpp` the tests.
- **Items:** one item for the table and one for each of its ranges.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpHashTable` |  | HP flash hash table |
| `HpHashTableEntry` |  | HP flash hash table entry |

## Where it is

At the start of a page of the flash, 4000h in front of its first range, the part with the volume the machine
starts from.

## Example

```
Name                  Type                        Text
HP flash hash table   HP flash hash table
  Flash range         HP flash hash table entry   B73FE497-B92E-416E-8326-45AD0D270091
  Flash range         HP flash hash table entry   A881D567-6CB0-4EEE-8435-2E72D33E45B5
```

The text is the GUID of the range. The info of an entry:

```
Range address: FFA1E000h
Range size: 5E2000h (6168576)
Range GUID: B73FE497-B92E-416E-8326-45AD0D270091
Hash: valid
```

## Layout

| Offset | What |
|--------|------|
| 0 | `HP_HASH_TABLE_HEADER` (12 bytes) |
| 0Ch | `HP_HASH_TABLE_ENTRY` (100h bytes) for each range: address, size, SHA-512 hash, GUID |
| behind the last one | zeros up to the end of the page |

- **Address:** a value below 80000000h is the offset in the flash. In AMD images those are the parts of the PSP.
- **GUID:** tells what a range is, and is the same for the same part in all machines.
  - Its numbers are big-endian, unlike those of other GUIDs. The first two ranges are the volume the machine starts from
    and the one with the drivers. The volumes themselves don't hold these GUIDs.

## How it is found

By the GUID of the first range, B73FE497-B92E-416E-8326-45AD0D270091, as the table has no signature. The header
has to fit too.

## What is verified

The hash of each range. One given by its offset in the flash is only certain in an AMD image, which starts where
the flash does. Elsewhere a hash that doesn't match isn't called invalid.

The second chip of a machine can hold a copy of the BIOS with a volume at another place, while the table states the one in
the first chip. So when no volume begins at the stated place, and exactly one volume has the size of the range, that one is
the range, and the info says where it is. This goes for the first two GUIDs only, as the other ranges aren't volumes. The
hash has no say in this: a changed volume stays invalid, whatever copies the
image has.

## Messages

| Number | Meaning |
|--------|---------|
| HP-008 | the data of the range changed |

## Decisions

- **The signatures of the table are an item of their own**, the [HP flash hash table signature](hp_hash_table_signature.md),
  as they stand two pages behind it.
- **At most 16 tables of an image are verified,** as damaged data must not take forever. The others say "the image
  has too many HP flash hash tables".

## Not done yet

Nothing.

## Not known

- The flag in front of the GUID, and why the second field of the header is 4.

## For the image builder

A change in a range needs a new hash in the table, and that needs new signatures, which only HP can make.
