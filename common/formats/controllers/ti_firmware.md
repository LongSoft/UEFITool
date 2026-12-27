# Texas Instruments firmware of USB-C controllers

The firmware of Texas Instruments' USB-C controllers, and the configurations that vendors of PCs make for them.

- **Code:** `ti_firmware.h` has the structures, `ti_firmware.cpp` the parser, `ti_firmware_tests.cpp` the tests.
  [Firmware of controllers](controller_firmware.md) is about what all vendors share.
- **Items:** one item for each firmware or configuration, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `UsbcControllerFirmware` | `TiControllerFirmware` | USB-C controller firmware, TI |

## Where it is

- In AMD images, at page boundaries between blank areas, often several times.
- In the parts `TDPT`, `TSPT` and `TDMF` of [HP's controller firmware](../hp/hp_controller_firmware.md).

## Example

```
Name                                Type                        Subtype   Text
TI USB-C controller firmware        USB-C controller firmware   TI        F509.04.DE
TI USB-C controller configuration   USB-C controller firmware   TI
```

The info of firmware in one block:

```
Version: F509.04.DE
Code offset: 480h
Code size: 2480h (9344)
```

The info of a configuration:

```
USB vendor ID: 0451h (Texas Instruments)
USB product ID: 0000h
Configuration hash: valid
Block hash: valid
```

## Layout

**Firmware in one block:** `TI_FIRMWARE_HEADER` with the offset and size of the code and the version.

**Firmware in a chain of blocks:**

| Part | Structure | What |
|------|-----------|------|
| first block | `TI_CHAIN_HEADER`, data | `TI_CHAIN_SIGNATURE` (ACEF0003h), number of data blocks, hash of the data |
| data blocks | `TI_BLOCK_HEADER` (8 bytes), data | numbered from 1 on |
| last block | `TI_BLOCK_HEADER`, `TI_CONFIGURATION`, data | the configuration, with the next number |
| hash | 20h bytes | of all the blocks, missing in some firmware |

**Configuration alone:** `TI_CONFIGURATION_HEADER`, data, and a hash of all that. The data has `TI_CONFIGURATION_SIZE`
(800h) bytes.

All hashes are SHA-256.

## How it is found

By the signature. Firmware in one block needs the second signature and sizes in the limits of the header file. In a chain,
the numbers of all blocks must be right and the last block must be a configuration. A configuration needs its size, the
zero in front of its hash and its signature.

## What is verified

| Hash | Covers |
|------|--------|
| Header hash | the data of the first block behind the hash |
| Configuration hash | the configuration from its signature on |
| Block hash | the whole configuration that stands alone |
| Firmware hash | all blocks of a chain |

## Messages

CTRL-011 to CTRL-013, listed in `messages.md`.

## Decisions

- **The hash behind a chain counts only when it is valid.** Nothing else tells it from the data that follows some firmware.
- **An erased version is said to be not set.** The firmware next to that of a Thunderbolt controller has none.
- **The blocks of a chain are no items**, because they are cut for the transfer to the controller, not by what they hold.

## Not done yet

Nothing.

## Not known

The other fields of the headers, and what the fields of the configuration behind the product ID mean.

## For the image builder

A changed configuration needs a new hash of its own and one of the block. The first block of a chain has more behind its
hash, which may be a signature.
