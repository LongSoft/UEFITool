# P-unit firmware of Cedarview

The power unit (P-unit) of Intel's Cedarview processors runs 8051 code that the BIOS keeps in its flash. The
title in its trailer calls it microcode. The code runs in pages of 1 KB: the first one stays loaded, and the
others are loaded one at a time into a window behind it.

- **Code:** `intel_punit_firmware.h` has the layout, `intel_punit_firmware.cpp` the parser,
  `intel_punit_firmware_tests.cpp` the tests. [Firmware of controllers](../controllers/controller_firmware.md) is
  about what all vendors share.
- **Items:** one for the firmware, with the trailer as its tail, and one for each page.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PowerUnitFirmware` | `IntelControllerFirmware` | Power unit firmware, Intel, with the chip as text |
| `ControllerFirmware` | `ControllerFirmwarePage` | Controller firmware, Page |

## Where it is

In a raw file, in a ROM hole file of AMI firmware, or next to the volumes of the BIOS region. A PEI module copies
it from its address in the flash into memory, and hands that address to the power unit through the message bus of
the processor. The firmware has no header, so only that module tells where it is.

## Example

```
Name                    Type                  Subtype   Text
Intel P-unit firmware   Power unit firmware   Intel     Cedarview
  Page 0                Controller firmware   Page
  Page 1                Controller firmware   Page
```

The info of the firmware and of its second page:

```
Chip: Cedarview
Version: A0000.017
Build date: Jan 10 2012 19:21:10

Runs at: 00000400h-000007FFh
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | 2C00h | 11 pages of code, 1 KB each |
| 2C00h | | trailer |

The first page runs at 0. It starts with the 8051's vectors, the first of them an AJMP (01h) to the reset code,
and holds the code that all pages call. Each of the other pages runs at 400h to 7FFh. The code of a page starts
at its beginning, and FFh fills the rest of it.

The trailer:

| Offset | Size | What |
|--------|------|------|
| 0 | 2 | size of the trailer, big-endian |
| 2 | 2 | unknown |
| 4 | 1 | `:` |
| 5 | 34 | title: `Intel Cedarview Microcode Version ` |
| 39 | | zeros, then texts: the version, `:`, the date and a zero, `:`, the time and a zero, and `;` at the end |

## How it is found

By the colon and the title of the trailer, 2C04h bytes behind the start of the firmware, at any offset of a raw
area. The first byte of the code must be the AJMP, and the texts of the trailer printable and in their order,
with the `;` as its last byte. Firmware with another number of pages in front of its trailer isn't found.

## What is verified

Nothing. The firmware has no checksum that is known.

## Messages

None.
