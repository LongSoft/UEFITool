# Firmware of keyboard controllers in laptops with Insyde's BIOS

The firmware of the keyboard controller, in one or two blocks. Most of it has Insyde's copyright, and the rest has
the same format.

- **Code:** `insyde_keyboard_firmware.h` has the structures, `insyde_keyboard_firmware.cpp` the parsers,
  `insyde_keyboard_firmware_tests.cpp` the tests. [Firmware of controllers](../controllers/controller_firmware.md)
  is about what all vendors share.
- **Items:** one item for each block, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `KeyboardControllerFirmware` | `InsydeControllerFirmware` | Keyboard controller firmware, Insyde |
| `KeyboardControllerFirmware` | `UnknownControllerFirmware` | Keyboard controller firmware, Unknown: without the copyright of Insyde |

## Where it is

In the BIOS region or in front of the volumes of other images. The second block follows the first one.

## Example

```
Name                           Type                           Subtype   Text
Keyboard controller firmware   Keyboard controller firmware   Insyde    0W.02ML.01.05
Keyboard controller firmware   Keyboard controller firmware   Insyde
```

The info of the first block:

```
Vendor: Insyde
Project: ML0W.02.ML
Version: 0W.02ML.01.05
Header ID: 1678h
Flags: 4Eh
Code size: 7F00h (32512)
Code checksum: 2279D0h, valid
```

And of the second one:

```
Vendor: Insyde
Checked size: 13B47h (80711)
Checksum: D7h, valid
```

## Layout

**The first block** is `KEYBOARD_FIRMWARE_HEADER` (100h bytes) and the code. The header has two checksums, each the
sum of the bytes: one of the header in front of it and one of the code. The size of the code counts 16-bit words.

**The second block** is `INSYDE_KEYBOARD_HEADER` (16h bytes), the code, and tables. `Checksum`, the byte at 12h,
makes the bytes from `Zero` up to the stated size sum to zero. The tables behind that have no size and no checksum.

## How it is found

- **First block:** by one of two IDs, the second one with any value in its top byte. The checksum of the header
  must be valid.
- **Second block:** by `IN` and two zeros, with three more fields that have the same value everywhere.

The tables of the second block end in front of `INSYDE_KEYBOARD_BLANK_SIZE` (200h) blank bytes, at most
`INSYDE_KEYBOARD_MAX_TABLES_SIZE` (1000h) bytes behind the code. Otherwise the block ends with its code.

## What is verified

The checksum of the code, in both blocks.

## Messages

CTRL-009 and CTRL-010, listed in `messages.md`.

## Decisions

- **The vendor is shown only when the copyright is there**, as other firmware has the same format.
- **The tables belong to the second block**, because it is the only thing that uses them.

## Not done yet

Nothing.

## Not known

The flags, and the other fields of both headers.

## For the image builder

Changed code needs a new checksum, and a changed header of the first block one of its own. In the second block,
that is the byte at 12h: 0 minus the sum of all other bytes from 8h up to the stated size. The tables can change
without one. New firmware from a file keeps the checksums it comes with, and the info of the item says whether they
are right.
