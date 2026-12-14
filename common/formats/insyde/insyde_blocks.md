# Insyde $HS2, $HCS and $HSS blocks

Three kinds of small blocks that Insyde's firmware puts behind the files of a volume. What they are for isn't known.

- **Code:** `insyde_blocks.h` has the structures with all their fields, `insyde_blocks.cpp` the parser,
  `insyde_blocks_tests.cpp` the tests.
- **Items:** one item for each block, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VendorData` | `InsydeVendorData` | Vendor data, Insyde |

## Where it is

In older firmware, at the very end of an FFSv2 volume. Several blocks can stand behind each other.

## Example

```
Name                 Type          Subtype
Insyde $HS2 block    Vendor data   Insyde
Insyde $HCS block    Vendor data   Insyde
Insyde $HSS block    Vendor data   Insyde
```

The first one has a GUID in its info, the second one a number.

## Layout

| Signature | Size | Structure | What |
|-----------|------|-----------|------|
| `$HS2` | 120h | `INSYDE_HS2_HEADER` (20h bytes) | 12 zeros and a GUID, then 100h bytes that look random |
| `$HCS` | 10h | `INSYDE_HCS_BLOCK` | a number and 8 zeros |
| `$HSS` | 120h | `INSYDE_HSS_HEADER` (20h bytes) | 28 zeros, then 100h bytes that look random |

## How it is found

By the signatures at any offset of a raw area, with the zeros behind them. The data behind the files of a volume is
searched as a raw area when it begins with a block that is known.

## What is verified

Nothing.

## Messages

None.

## Decisions

- **All three have one parser**, as they differ only in where their zeros are.

## Not done yet

Nothing.

## Not known

- What the blocks are for. 100h bytes is the size of a signature made with an RSA key of 2048 bits.
- What the GUID and the number mean.

## For the image builder

The blocks have to stay at the end of their volume.
