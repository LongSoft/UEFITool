# Infineon firmware of USB-C controllers

The firmware of Infineon's USB-C controllers. Infineon bought Cypress, whose older controllers have firmware in
[a form of its own](cypress_firmware.md).

- **Code:** `infineon_firmware.h` has the structures, `infineon_firmware.cpp` the parser, `infineon_firmware_tests.cpp` the
  tests. [Firmware of controllers](controller_firmware.md) is about what all vendors share.
- **Items:** one item for firmware that stands alone. A flash image of the controller has an item for the boot code and
  for each of its two firmwares.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `UsbcControllerFirmware` | `InfineonControllerFirmware` | USB-C controller firmware, Infineon |

## Where it is

In AMD images, between other data, and in a raw section of a file that updates the controller.

## Example

```
Name                                     Type                        Subtype
Infineon USB-C controller flash          USB-C controller firmware   Infineon
    Boot code                            USB-C controller firmware   Infineon
    Infineon USB-C controller firmware   USB-C controller firmware   Infineon
    Padding                              Padding                     Empty (00h)
    Infineon USB-C controller firmware   USB-C controller firmware   Infineon
    Padding                              Padding                     Empty (00h)
```

The info of a firmware:

```
Vendor: Infineon
Start address: 1800h
Code size: AFE0h (45024)
Firmware size: B4E0h (46304)
Firmware index: 0
```

The flash image shows the vendor of its second firmware, which is the one the vendor of the PC had made.

## Layout

**Firmware alone:**

| Part | What |
|------|------|
| 4 bytes | the address in the controller's flash the firmware starts at |
| firmware | `INFINEON_FIRMWARE_HEADER`, then the code from `INFINEON_CODE_OFFSET` (500h) on |
| zeros or other data | up to the footer |
| footer | `INFINEON_FIRMWARE_FOOTER` (5Ch bytes): the addresses and sizes of the firmware and its code |

**Flash image:**

| Size of the flash | First firmware at |
|-------------------|-------------------|
| `INFINEON_FLASH_SIZE` (40000h) | `INFINEON_FLASH_FIRMWARE` (1800h) |
| `INFINEON_FLASH_SIZE_SMALL` (20000h) | `INFINEON_FLASH_FIRMWARE_SMALL` (200h) |

The boot code stands in front of the first firmware. The footers of both stand at the end of the flash, the first one
`INFINEON_FLASH_FIRST_FOOTER` (80h) and the second one `INFINEON_FLASH_SECOND_FOOTER` (180h) bytes in front of it.

## How it is found

By the first signature of the firmware, which must have the other two behind it. Firmware alone must have a footer with its
address within `INFINEON_FIRMWARE_MAX_SIZE` (40000h), and in front of any other firmware. A flash image needs both footers,
and the second firmware at the address its footer states. It is asked for first.

## What is verified

Nothing. No field of the footer is known to be a checksum.

## Messages

None.

## Decisions

- **The two footers are the tail of the flash image**, because they belong to it and not to the place they stand at.

## Not done yet

Nothing.

## Not known

The other fields of the header and the footer, where a checksum or a signature may be.

## For the image builder

The firmware can't be changed, as nothing is known about how it is verified.
