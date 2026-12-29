# Option ROMs

PCI expansion ROMs from before UEFI, also called option ROMs: drivers for a device, which the firmware runs in 16-bit
mode. The one for a display controller is called video BIOS.

- **Code:** `uefi_option_rom.h` has the structures, `uefi_option_rom.cpp` the parser, `uefi_option_rom_tests.cpp` the
  tests.
- **Items:** one item for each image of a ROM, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `OptionRom` | none | Option ROM |

## Where it is

Mostly in raw sections and in raw files, for the devices on the board. A graphics card, a network card or a disk
controller keeps its own ROM on the card.

## Example

```
Name          Type         Subtype   Text
Video BIOS    Option ROM             8086:0106
Option ROM    Option ROM             10EC:8168
```

The text is the vendor ID and the device ID. The info of the first one:

```
PCI data structure offset: 40h
Vendor ID: 8086h
Device ID: 0106h
Class code: 030000h
Code type: 00h (PC-AT)
Last image: Yes
Video BIOS table: SANDYBRIDGE-M, at offset AB0h
```

## Layout

| Offset | What |
|--------|------|
| 0 | 55h, AAh |
| 2 | size in blocks of 512 bytes |
| 18h | offset of the PCI data structure |

`PCI_DATA_STRUCTURE` starts with `PCIR` and has the IDs of the vendor and the device, the class code of the device,
the size of the image in blocks, the revision of its code, the code type and an indicator. The code type tells what the
image holds: 0 code for a PC-AT, 1 Open Firmware, 2 PA-RISC code and 3 an EFI driver. A ROM can hold several images
behind each other, and the highest bit of the indicator marks the last one.

## How it is found

By the first two bytes at any offset of a raw area. These are common, so the rest has to fit: the PCI data structure is
there, both sizes are the same, and all bytes of the ROM sum up to 0.

A ROM with a wrong sum isn't an item, and its bytes aren't read again for another ROM in it.

Right behind an image that isn't the last one of its ROM, an EFI image is taken whatever its sum is, as nothing asks for
one. It has the signature `PCI_EFI_IMAGE_SIGNATURE` at 4h, and its size in the two bytes at 2h.

## What is verified

The sum of all bytes, because without it the data aren't taken for a ROM. EFI images behind another one have none.

## Messages

None.

## Decisions

- **Each image of a ROM is an item.** A ROM can hold several images behind each other, and the info says whether one is
  the last.
- **A video BIOS stays one item.** The [video BIOS table](../intel/intel_vbt.md) in it is a part of the ROM, so the info
  only tells where it is.
- **The sum includes every byte of the size the ROM states.** A ROM whose sum is wrong stays a part of the padding around
  it.

## Not known

Nothing.

## For the image builder

A changed ROM needs a new checksum byte, unless it is an EFI image, and both sizes have to fit.
