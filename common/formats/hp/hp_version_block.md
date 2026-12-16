# HP version block

The version of a BIOS of HP and the ID of the board it is for, in one small block (tag `$SIG`).

- **Code:** `hp_version_block.h` has the structure with all its fields, `hp_version_block.cpp` the parser,
  `hp_version_block_tests.cpp` the tests.
- **Items:** one item for the block, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpVersionBlock` |  | HP version block |

## Where it is

At the very end of an FFSv2 volume. Some volumes have 100h bytes in front of it that look like an RSA signature.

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
have to be there. The data behind the files of a volume is searched as a raw area when it begins with this block, or
with the 100h bytes of a signature and the block behind them.

## What is verified

The checksum, over the volume from its start, header included, to the end of the block. The firmware sets it when it
runs, so the files of an update keep `HP_VERSION_CHECKSUM_NOT_SET` (FFFFFFFFh) there, which the info shows as
"Checksum: not set". A block outside a volume, or one that doesn't end on a 32-bit word of its volume, isn't
verified.

What the bytes in front of the block sign isn't known.

## Messages

| Number | Meaning |
|--------|---------|
| HP-007 | the volume was changed after the checksum was set |

## Decisions

- **The signature in front is a padding**, because only its size says that it is one.

## Not done yet

Nothing.

## Not known

What the signature in front of the block covers.

## For the image builder

The block has to stay at the end of its volume. A changed volume needs a new checksum, or FFFFFFFFh for the firmware
to set one. A volume with a signature can't be changed without the key of HP.
