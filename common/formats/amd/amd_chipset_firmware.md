# Firmware of AMD's chipsets

The firmware of AMD's chipsets and of the controllers in them:
- **IMC firmware**, for the embedded controller in older chipsets;
- **xHCI firmware**, for the USB controller in older chipsets;
- **Promontory firmware**, for the chipsets of desktop boards.

They share nothing but the place they come from.

- **Code:** `amd_chipset_firmware.h` has the structures, `amd_chipset_firmware.cpp` the parsers,
  `amd_chipset_firmware_tests.cpp` the tests. [Firmware of controllers](../controllers/controller_firmware.md) is about what
  all vendors share.
- **Items:** one item each, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `EmbeddedControllerFirmware` | `AmdControllerFirmware` | Embedded controller firmware, AMD |
| `UsbControllerFirmware` | `AmdControllerFirmware` | USB controller firmware, AMD |
| `ChipsetFirmware` | `AmdControllerFirmware` | Chipset firmware, AMD |

## Where it is

- **IMC:** in AMD images at a multiple of 1000h. The embedded firmware structure has its address.
- **xHCI:** in AMD images, in the ROM hole files of AMI firmware, and in compressed sections.
- **Promontory:** in AMD images, and in the file of a PSP directory for the chipset's firmware.

## Example

```
Name                      Type                           Subtype   Text
AMD IMC firmware          Embedded controller firmware   AMD       KABINI 1.0.3
AMD xHCI firmware         USB controller firmware        AMD
AMD Promontory firmware   Chipset firmware               AMD       3308A
```

The info of the last one:

```
Chip: 3308A
Date: 2023-12-25
Checksum: 00B891DCh, valid
```

## Layout

**IMC** firmware has `AMD_IMC_SIZE` (10000h) bytes:

| Offset | What |
|--------|------|
| `AMD_IMC_MARKER_OFFSET` (2000h) | `_AMD_IMC_C` |
| `AMD_IMC_TEXT_OFFSET` (200Ch) | a text such as `KABINI 2013-02-01 Revision: 1.0.3` |

**xHCI** firmware is `AMD_XHCI_HEADER`, a signature at the offset the header states, and the code
`AMD_XHCI_CODE_OFFSET` (10h) bytes behind the start of the signature. Some chipsets have another part in front, of
`AMD_XHCI_FIRST_PART_SIZE` (8000h) bytes.

**Promontory** firmware starts with `AMD_PROMONTORY_HEADER`. The code begins at 0Ch, behind the checksum, so the
other fields of the header lie in it. The larger form has 40h more bytes behind the code:

| Size | Size of the code |
|------|------------------|
| `AMD_PROMONTORY_SIZE` (1C00Ch) | `AMD_PROMONTORY_CODE_SIZE` (1C000h) |
| `AMD_PROMONTORY_SIZE2` (2004Ch) | `AMD_PROMONTORY_CODE_SIZE2` (20000h) |

## How it is found

- **IMC:** by its marker.
- **xHCI:** by the signature, with a header in front of it that states its offset. The form with two parts is asked first.
- **Promontory:** by its signature, with one of the two sizes and the name of the chip.

## What is verified

- **IMC:** the sum of all bytes is zero.
- **Promontory:** the checksum is the sum of the bytes of the code.

## Messages

CTRL-014 and CTRL-015, listed in `messages.md`.

## Decisions

- **The two parts of xHCI firmware are one item**, because the first one has no size of its own.

## Not done yet

Nothing.

## Not known

Whether the xHCI firmware has a checksum, and what its first part does.

## For the image builder

Changed IMC or Promontory firmware needs a new checksum. The embedded firmware structure has the addresses of the
firmware for older chipsets, so it can't move without it.
