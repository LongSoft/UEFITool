# Nuvoton firmware of embedded controllers

The firmware of Nuvoton's embedded controllers, such as the NPCX series. Some laptops have firmware made with ChromeOS's
sources for them.

- **Code:** `nuvoton_firmware.h` has the structures, `nuvoton_firmware.cpp` the parser, `nuvoton_firmware_tests.cpp` the
  tests. [Firmware of controllers](controller_firmware.md) is about what all makers share.
- **Items:** one item, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `ControllerFirmware` | `EmbeddedControllerFirmware` | Controller firmware, Embedded controller |
| `ControllerFirmware` | `SuperIoControllerFirmware` | Controller firmware, Super I/O |

## Where it is

In the EC region, in the BIOS region and in AMD images.

## Example

```
Name                          Type                  Subtype               Text
Nuvoton controller firmware   Controller firmware   Embedded controller   sakura-3.0.4-34ebc93
```

Its info:

```
Kind: Embedded controller
Load address: 10080000h
Entry point: 1009C089h
Firmware size: 373B0h (226224)
Version: sakura-3.0.4-34ebc93
```

## Layout

The controller loads its firmware by one of these headers, which start with the same signature:

| Header | Told by | Size |
|--------|---------|------|
| `NUVOTON_FIRMWARE_HEADER` | type `AB1Eh` with checksums, `54E1h` without | 40h |
| `NUVOTON_NEW_HEADER` | version `B09h` | `NUVOTON_HEADER_SIZE_SMALL` (C0h) |
| `NUVOTON_NEW_HEADER` | version `B0Ch` | `NUVOTON_HEADER_SIZE_LARGE` (120h) |

The code follows the header. Firmware made with ChromeOS's sources has `CHROME_EC_VERSION` at
`CHROME_EC_VERSION_OFFSET` (140h) of the code.

**The checksums** are CRC-32 values without the last inversion and with their bits in reverse order.

## How it is found

By the signature, with a known type or version and at least `NUVOTON_MIN_CODE_SIZE` (1000h) bytes of code. The type with
checksums also needs a valid one for its header.

## What is verified

The checksum of the header and the one of the code, when the header has them.

## Messages

CTRL-016, listed in `messages.md`.

## Decisions

- **A header with a wrong checksum isn't taken for one.** The code holds the signature too.

## Not done yet

Nothing.

## Not known

What follows the first fields of the newer header, where hashes or signatures may be.

## For the image builder

Changed code needs a new checksum, and the header too, as it holds the one of the code.
