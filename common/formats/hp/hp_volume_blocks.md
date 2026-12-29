# HP $HS2, $HCS and $HSS blocks

Two signatures and a checksum in consumer machines of HP, whose firmware is made of Insyde's. Each is about the
volume it stands in, or the volume packed in that one.

- **Code:** `hp_volume_blocks.h` has the structures with all their fields, `hp_volume_blocks.cpp` the parser,
  `hp_volume_blocks_tests.cpp` the tests. [HP signatures](hp_signature.md) has what it shares with other formats.
- **Items:** one item for each block, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpVolumeBlock` |  | HP volume block |

## Where it is

At the very end of an FFSv2 volume that has one file, with another volume packed in it. The blocks follow each
other in the order `$HS2`, `$HCS`, `$HSS`. Most volumes don't have all of them, and FFh bytes can stand in the
place of one.

## Example

```
Name            Type
HP $HS2 block   HP volume block
HP $HCS block   HP volume block
HP $HSS block   HP volume block
```

Their info:

```
GUID: 9EF18CEE-D6F2-4156-B6C6-EE98927683C8
Signature: valid
Hash algorithm: SHA256
Signed data: unpacked volume, size 7E0000h (8257536)

Checksum: 8F20A1C4h, valid

Signature: valid
Hash algorithm: SHA1
Signed data: unpacked volume, size 7E0000h (8257536)
```

## Layout

| Signature | Size | Structure | What |
|-----------|------|-----------|------|
| `$HS2` | 120h | `HP_VOLUME_SIGNATURE_BLOCK` | 12 zeros, a GUID, and 100h bytes of a signature, lowest byte first |
| `$HCS` | 10h | `HP_VOLUME_CHECKSUM_BLOCK` | a checksum and 8 zeros |
| `$HSS` | 120h | `HP_VOLUME_SIGNATURE_BLOCK` | as `$HS2`, with zeros in place of the GUID |

The public keys are in files of the image, which can be in an unpacked volume:

| File | Key of | What |
|------|--------|------|
| 69B6D35F-F052-4E73-9D07-19442EEB3F38 | `$HS2` | a raw section with the 100h bytes of the modulus, lowest byte first |
| 298CAC74-76C2-4705-8DD2-26E44664E93D | `$HSS` | a raw section with a PEM text |
| 9FF956FE-7E07-487B-ACAC-185EE6367EAC | `$HSS` | the same, which the firmware tries first |

## How it is found

By the signatures at any offset of a raw area, with the zeros behind them. The data behind the files of a volume is
searched as a raw area too. When it begins with a block that is known, no padding is around the blocks.

## What is verified

**The signatures** have PKCS #1 v1.5 padding around a hash and the exponent 10001h. `$HS2` has a SHA-256 hash and
`$HSS` a SHA-1 hash. They cover:

- the unpacked volume in the volume with the block, header and body, as it is in memory;
- for a `$HSS` without a `$HCS` right in front of it, the bytes of the flash from the start of its volume up to the
  block.

The result is "not verified" for a block outside a volume, without the key, and if its volume holds no unpacked
volume or more than one.

**The checksum** makes the 32-bit words of the whole volume with the block add up to 0. A checksum of 0 that is
wrong is "not set".

## Messages

| Number | Meaning |
|--------|---------|
| HP-013 | the volume was changed after it was signed |
| HP-014 | the volume was changed without its checksum |

## Decisions

- **All three have one parser**, as they stand together and are about one volume.
- **The record of a signature over an unpacked volume has the range of the section it was unpacked from**, as
  unpacked data has no place in the image.
- **At most 16 blocks of an image are verified,** as damaged data must not take forever. The others say "the image
  has too many HP volume blocks".

## Not done yet

Nothing.

## Not known

What the GUID in `$HS2` means.

## For the image builder

The blocks have to stay at the end of their volume. The builder calculates the checksum in `$HCS` anew, unless it
is 0. A change in the unpacked volume breaks the signatures, and only HP's key can make new ones. On a normal
start, the firmware is content with one valid signature, and otherwise resets the machine. A recovery needs all
signatures that are there to be valid.
