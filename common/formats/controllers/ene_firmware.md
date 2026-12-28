# ENE firmware of embedded controllers

The firmware of ENE's embedded controllers, with a signature of MSI's in some laptops.

- **Code:** `ene_firmware.h` has the structures, `ene_firmware.cpp` the parser, `ene_firmware_tests.cpp` the tests.
  [Firmware of controllers](controller_firmware.md) is about what all vendors share.
- **Items:** one item, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `EmbeddedControllerFirmware` | `EneControllerFirmware` | Embedded controller firmware, ENE |

## Where it is

In the BIOS region or the EC region, in AMD images and in raw sections.

## Example

```
Name                      Type                           Subtype   Text
ENE controller firmware   Embedded controller firmware   ENE       954x
```

Its info:

```
Chip family: 954x
Boot code version: 09
Boot code date: 06.07.2020
Signature: valid
```

## Layout

| Offset | What |
|--------|------|
| 0 | code for an 8051. The firmware of one controller has `ENE_HARU_HEADER` there, with its date and name |
| `ENE_HEADER_OFFSET` (F80h) | `ENE_HEADER` (Dh bytes): version and date of the boot code, and the chip family |

| Chip family | Size |
|-------------|------|
| `905x`, or none | `ENE_FIRMWARE_SIZE` (20000h) |
| `904x`, `954x`, `9800` | `ENE_FIRMWARE_SIZE_LARGE` (28000h) |

**MSI's signature** is an RSA-2048 one at `MSI_ENE_SIGNATURE_OFFSET` (27F00h) of the larger size. It covers the first
`MSI_ENE_SIGNED_SIZE` (27C00h) bytes. The key is in a file of the same image, 414D94AD-998D-47D2-BFCD-4E882241DE32, at
`MSI_ENE_KEY_OFFSET` (74h) from its start. Both have the highest byte first.

## How it is found

By the first four bytes of the header, FF FF 00 00, which is weak. So the version and the date must be valid BCD numbers, the
chip family must be known, and the code must start with the right jump.

## What is verified

MSI's signature, with each key in the files of that name.

## Messages

CTRL-001, listed in `messages.md`.

## Decisions

- **The size follows from the chip family**, as no field has it. Firmware of an unknown family stays a padding.
- **The signature is verified when the whole image is parsed**, because the file with the key can stand behind the firmware.
- **Without a key the signature isn't verified**, and there is no message.
- **At most 16 signed firmware images of an image are verified,** as damaged data must not take forever. The others
  say "the image has too many signed ENE firmware images".

## Not done yet

Nothing.

## Not known

What the 300h bytes between the signed ones and the signature are for.

## For the image builder

Changed firmware with MSI's signature needs a new one, and a key that MSI's updater accepts.
