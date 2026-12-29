# SMSC firmware of embedded controllers

The signed firmware of SMSC's embedded controllers, such as the MEC1322. Microchip bought SMSC, and the firmware of later
controllers is [Microchip's](microchip_firmware.md). Older controllers have [a format without a signature](smsc_keyboard_firmware.md).

- **Code:** `smsc_firmware.h` has the structure, `smsc_firmware.cpp` the parser, `smsc_firmware_tests.cpp` the tests.
  [Firmware of controllers](controller_firmware.md) is about what all vendors share.
- **Items:** one item, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `EmbeddedControllerFirmware` | `SmscControllerFirmware` | Embedded controller firmware, SMSC |
| `SuperIoFirmware` | `SmscControllerFirmware` | Super I/O firmware, SMSC |

## Where it is

In images without a descriptor, in front of the volumes.

## Example

```
Name                       Type                           Subtype   Text
SMSC controller firmware   Embedded controller firmware   SMSC      MEC1322
```

Its info:

```
Header version: 0
Flags: 020300h
Kind: Embedded controller
Chip: Microchip MEC1322
Compile date: Mar 30 2016
Load address: 00100000h
Entry point: 00100164h
Code size: 1E000h (122880)
Signature: valid
```

## Layout

| Part | Structure | What |
|------|-----------|------|
| header | `SMSC_FIRMWARE_HEADER` (240h bytes) | addresses, the number of blocks of code, an RSA-2048 key, the signature of the header |
| code | blocks of `SMSC_CODE_BLOCK_SIZE` (40h) bytes | |
| signature | `SMSC_KEY_SIZE` (100h) bytes | covers the code |

The signature at the start is the name, stored backwards. The key and the signatures have the lowest byte first.

## How it is found

By the signature. The version must be 0, the code must follow the header, the exponent must be 10001h, and all of it must
fit.

## What is verified

The signature of the code, with the key in the header.

## Messages

CTRL-003, listed in `messages.md`.

## Decisions

- **The signature of the header isn't verified**, because genuine firmware can have one made with another key.

## Not done yet

Nothing.

## Not known

The other fields of the header, and which key signs the header.

## For the image builder

Changed code needs a new signature, so a key of one's own in the header, and a controller that accepts it.
