# Dell SIST block

A signed block of Dell's whose content isn't known (tag `SIST`).

- **Code:** `dell_sist_block.h` has the header, `dell_sist_block.cpp` the parser, `dell_sist_block_tests.cpp` the tests.
  [Dell signatures](dell_signature.md) describes the signature.
- **Items:** one item for the block, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DellSistBlock` |  | Dell SIST block |

## Where it is

In the volume of the [hash table](dell_hash_table.md), twice. The signature ends at a page boundary.

## Example

```
Name              Type
Dell SIST block   Dell SIST block
```

Its info:

```
Version: 1
Data size: 810h (2064)
Signature: valid
```

## Layout

| Offset | What |
|--------|------|
| 0 | signature (40h bytes) |
| 40h | `DELL_SIST_HEADER`: tag, version, size of the header and the data |
| 4Ch | data, then zeros up to the end of the page |

## How it is found

By the tag at 40h of the block, at any offset of a raw area. Only zeros may follow the data.

## What is verified

The signature of version 1, which is made like the one of the hash table. The one of version 2 isn't verified.

## Messages

DELL-001, described in [Dell signatures](dell_signature.md).

## Decisions

- **At most 16 blocks of an image are verified,** as damaged data must not take forever. The others say "the image
  has too many Dell SIST blocks".

## Not done yet

Nothing.

## Not known

The data, and how version 2 is signed.

## For the image builder

The block can't change without the key of Dell.
