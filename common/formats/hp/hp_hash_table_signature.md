# HP flash hash table signature

Two signatures of the [flash hash table](hp_hash_table.md), and a header with the version of the BIOS. Through them the
controller's keys vouch for the hashes, and so for the ranges of the flash the table has.

- **Code:** `hp_hash_table_signature.h` has the structures, `hp_hash_table_signature.cpp` the parser,
  `hp_hash_table_signature_tests.cpp` the tests.
- **Items:** one item with the header, and both signatures and the public key as its body. It has no children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpHashTableSignature` |  | HP flash hash table signature, with platform and BIOS version as text |

## Where it is

2000h bytes behind the start of the table, in the third page from it. The second page is empty.

## Example

```
Name                            Type                            Text
HP flash hash table             HP flash hash table
HP flash hash table signature   HP flash hash table signature   M71 01.09.02
```

Its info:

```
Platform: M71
BIOS version: 01.09.02
Date: 2026-08-21
Revision: 0123456789abcdef0123456789abcdef01234567
Variable store: address FF990000h, size 3E000h
FTW store: address FF9CE000h, size 2000h
Spare area: address FF9D0000h, size 40000h
HSS key mask: 02h
HSS signature: valid
HSS key: number 3, controller firmware at base 240h
RSA signature: valid
RSA key: controller firmware at base 240h
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | DBh | `HP_HASH_TABLE_SIGNATURE_HEADER`: platform, date, version, places of the variable stores |
| DBh | 1350h | HSS signature of RFC 8554, big-endian as the RFC writes it |
| 142Bh | 180h | RSA-3072 signature, the lowest byte first |
| 15ABh | 180h | RSA public key, the lowest byte first |

- **Version:** its first part stands behind the last one and a field that isn't known.
- **Stores:** the same three as in the [signed range table](hp_range_table.md). No hash covers them.
- **Key mask:** the last byte of the header. Bit 0 is for key 2 of the [controller firmware](hp_controller_firmware.md), bit 1 for
  key 3 and bit 2 for key 4, as in the mask of the controller firmware itself.

## How it is found

By the type of the one-time signature in the HSS signature, at any offset of a raw area. The bytes in front of the platform,
the platform, the date and the number of levels have to fit too.

## What is verified

Both signatures start at the second field of the table, at its offset 4.

| Signature | Covers the table's bytes | How |
|-----------|--------------------------|-----|
| HSS | 4h to 20DAh, up to the key mask | LMS_SHA256_M32_H20 with LMOTS_SHA256_N32_W2, of the SHA-512 of the bytes |
| RSA | 4h to 342Bh, with the HSS signature | PSS with SHA-384 |

The keys come from the controller firmware in the same image. Without it, nothing tells whose key the one behind the
signatures is, so they aren't verified.

## Messages

| Number | Meaning |
|--------|---------|
| HP-009 | the table or the header changed |
| HP-010 | the table, the header or the HSS signature changed |

## Decisions

- **Every HSS key is tried**, as for the controller firmware. The mask is shown, and the result doesn't depend on it.
- **The table in front isn't part of the item.** Both stand in pages of their own with empty bytes between them.
- **At most 16 signatures of an image are verified,** as damaged data must not take forever. The others say "the
  image has too many signed HP flash hash tables".

## Not done yet

Nothing.

## Not known

- The ranges and numbers of the header between the revision and the stores, and the field behind the last part of the
  version.
- What the revision is of. It has 40 hexadecimal digits.

## For the image builder

A change in the table needs both signatures, which only HP can make.
