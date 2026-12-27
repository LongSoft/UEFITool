# Cypress firmware of USB-C controllers

The firmware of Cypress's USB-C controllers in the form of an update: the rows of the controller's flash, one after
another. Infineon bought Cypress, and newer controllers have firmware in [Infineon's form](infineon_firmware.md).

- **Code:** `cypress_firmware.h` has the structures, `cypress_firmware.cpp` the parser, `cypress_firmware_tests.cpp` the
  tests. [Firmware of controllers](controller_firmware.md) is about what all vendors share.
- **Items:** one item, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `UsbcControllerFirmware` | `CypressControllerFirmware` | USB-C controller firmware, Cypress |

## Where it is

In AMD images, at page boundaries between blank areas, often several times.

## Example

```
Name                                Type                        Subtype
Cypress USB-C controller firmware   USB-C controller firmware   Cypress
```

Its info:

```
Silicon ID: 300011C0h
Number of rows: 373
First row: 76h
Last row: 1FEh
Data size: BA80h (47744)
```

## Layout

| Part | Structure | What |
|------|-----------|------|
| header | `CYPRESS_FIRMWARE_HEADER` (6 bytes) | ID of the chip, and two zeros |
| rows | `CYPRESS_ROW_HEADER` (8 bytes), data, checksum (1 byte) | a line break and a colon, then the number of the row and the size of its data |
| end | 2 or 3 bytes | a line break, in some files with the colon of a row that doesn't follow |

The numbers of a row have the highest byte first. The bytes from the number of the flash array up to the checksum sum to
zero.

## How it is found

By the line break and the colon in front of the first row, and the two zeros in front of them. At least
`CYPRESS_MIN_ROW_COUNT` (2) rows must be valid. The firmware ends behind the last valid row.

## What is verified

The checksum of every row. A row with a wrong one ends the firmware.

## Messages

None.

## Decisions

- **The rows are no items**, because hundreds of them would say nothing more than their data.
- **Firmware whose last line break is cut off isn't an item.** Its rows aren't read again for firmware that would start at
  one of them.

## Not done yet

Nothing.

## Not known

Which firmware the rows hold. Two copies with different rows stand for the two firmwares of a controller, but nothing in
them says so.

## For the image builder

The controller gets the rows during an update, so a changed row needs a new checksum only.
