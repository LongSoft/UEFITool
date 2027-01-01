# HP version block

The version of a BIOS of HP and the ID of the board it is for, in one small block (tag `$SIG`).

- **Code:** `hp_version_block.h` has the structure with all its fields, `hp_version_block.cpp` the parser,
  `hp_version_block_tests.cpp` the tests.
- **Items:** one item for the block, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpVersionBlock` |  | HP version block |

## Where it is

At the very end of an FFSv2 volume. Some volumes have a [signature](hp_volume_signature.md) in front of it.

## Example

```
Name               Type               Text
HP version block   HP version block   0F.0A
```

Its info:

```
Version: 0F.0A
Board ID: 68PVI
Checksum: 8B9810B1h, valid
```

## Layout

| Offset | Field | What |
|--------|-------|------|
| 0 | `Signature` | `HP_VERSION_SIGNATURE` |
| 4 | `Version` | 5 characters with a dot in the middle |
| 9 | `BoardId` | up to 7 characters |
| 10h | `Zeros` | 12 zeros |
| 1Ch | `Checksum` | makes the 32-bit words of the volume, from its start to here, sum to zero |

## How it is found

By the signature at any offset of a raw area. The version has to have its dot and all its characters, and the zeros
have to be there. The data behind the files of a volume is searched as a raw area too. When it begins with this
block or with the signature in front of it, no padding is around them.

## What is verified

The checksum, over the volume from its start, header included, to the end of the block. Signed volumes don't have
it: they have `HP_VERSION_CHECKSUM_NOT_SET` (FFFFFFFFh) there, which the info shows as "Checksum: not set". A block
outside a volume, or one that doesn't end on a 32-bit word of its volume, isn't verified.

## Messages

| Number | Meaning |
|--------|---------|
| HP-007 | the volume was changed after the checksum was set |

## Decisions

- **The signature in front is an item of its own**, because most volumes with this block have none.
- **A block in packed data** counts only for a volume in the same data, not for the volume around it.
- **The bytes of the sum** count for the limit of hashed bytes that all formats share.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

The block has to stay at the end of its volume. A changed volume needs a new checksum if it had one, and keeps
FFFFFFFFh if it hadn't. A new block gets the right checksum too, whatever it holds in its place. A volume with a
signature can't be changed without the key of HP.
