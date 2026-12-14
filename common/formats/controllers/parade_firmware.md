# Parade firmware of USB4 retimers

The firmware of Parade's retimers, the chips that refresh the signals of a USB4 port.

- **Code:** `parade_firmware.h` has the structure, `parade_firmware.cpp` the parser, `parade_firmware_tests.cpp` the tests.
  [Firmware of controllers](controller_firmware.md) is about what all makers share.
- **Items:** one item, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `ControllerFirmware` | `UsbcControllerFirmware` | Controller firmware, USB-C controller |

## Where it is

In AMD images, between other data, mostly at a page boundary. Some images have it in a raw file.

## Example

```
Name                           Type                  Subtype            Text
Parade USB4 retimer firmware   Controller firmware   USB-C controller   PS8830
```

Its info:

```
Chip: PS8830
Customer: AMD
Loader: With Bootloader 1.0.1
Project: PS8830 retimer only generic project 20211025
```

## Layout

| Offset | What |
|--------|------|
| 0 | code for an 8051 |
| `PARADE_TEXT_OFFSET` (7000h) | `PARADE_TEXTS`: a signature, the customer, the vendor, the loader and the project |
| 7085h | more code and blank bytes, up to `PARADE_FIRMWARE_SIZE` (E000h) |

## How it is found

By the signature of the texts. The code must start with the bytes of `PARADE_CODE_START`, and the project with `PS`, as the
names of all the chips do.

## What is verified

Nothing. No checksum is known.

## Messages

None.

## Decisions

- **The chip is the first word of the project**, because no field has it alone.

## Not done yet

Nothing.

## Not known

- **Whether the firmware has a checksum.**
- **Where the size stands.** All the firmware known has the same one.

## For the image builder

Nothing to update is known.
