# ASUS GPNV store

A log of blocks in which laptops of ASUS keep data of the single machine, such as its serial numbers (tag `GPNV`).

- **Code:** `asus_gpnv.h` has the header of a block, `asus_gpnv.cpp` the parser, `asus_gpnv_tests.cpp` the tests.
- **Items:** one item for the store and one below it for each block.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `GpnvStore` |  | GPNV store |
| `GpnvBlock` |  | GPNV block |

## Where it is

In the BIOS region between the volumes, or in the free space of a volume without files. Only an image read from a
board has it: the firmware writes it at run time.

## Example

```
Name           Type         Text
GPNV store     GPNV store
  MFG0         GPNV block   Old
  _DMI         GPNV block   Current
  MFG0         GPNV block   Current
```

The info of the store and of its first block:

```
Blocks: 3                          State: Old
Current blocks: _DMI, MFG0
```

## Layout

Each block has a header of 12 bytes, `ASUS_GPNV_BLOCK_HEADER`, and its data behind it:

| Offset | What |
|--------|------|
| 0 | `GPNV` |
| 4 | the size of the block with its header, 2 bytes |
| 6 | 1 for a current block, 0 for an old one |
| 7 | the name, up to 4 letters and a zero |

The next block follows without a gap, and free space (FFh) follows the last one.

- **Changes:** the firmware never overwrites a block. It adds a new one with the same name at the end, and sets the
  state of the old one to 0. So the last block of a name is its current one, and all the older versions of the data
  stay in the flash.
- **Names:** `MFG0` and `_DMI` have texts about the machine, `CNFG` binary data. Some laptops have `CAL1`, `CA14`
  and `CA15` too.

## How it is found

By the signature at any offset of a raw area. The size has to fit, the state has to be 0 or 1, and the name can't
be empty.

The event log of Fujitsu's firmware starts with the same four letters. It has the size of its whole area in the 4
bytes behind them and zeros in place of a name, so it isn't taken for this store.

## What is verified

Nothing. The blocks have no checksum.

## Messages

None. The store ends in front of the first block that isn't sound.

## Decisions

- **The data of the blocks isn't shown**, only their names, sizes and states, as it tells one machine and its owner
  from all others. Texts and reports of images are often published.
- **Old blocks are shown too**, as they hold the same kind of data.
- **A name with two current blocks, or with none, has no message.** The info of the store lists the names of all
  current blocks.

## Not known

The layout of the data in the blocks.

## For the image builder

The store stays in its place, as the firmware writes it at run time. An image for another board must keep the store
of that board.
