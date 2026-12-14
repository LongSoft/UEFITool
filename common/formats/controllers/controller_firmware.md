# Firmware of controllers

The chips on the board that run firmware of their own: the embedded controller of a laptop, the Super I/O of a desktop,
and controllers of keyboards, USB and USB-C ports. Their makers have formats of their own, each described in a document of
its own. This one is about what those formats share.

- **Code:** `controller_firmware.h` and `controller_firmware.cpp` add the items, read the texts in the code, and verify
  signatures. `controller_firmware_tests.cpp` has the tests.
- **Items:** the parsers of the makers add them with `addControllerFirmware`.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `ControllerFirmware` | `EmbeddedControllerFirmware` | Controller firmware, Embedded controller |
| `ControllerFirmware` | `SuperIoControllerFirmware` | Controller firmware, Super I/O |
| `ControllerFirmware` | `KeyboardControllerFirmware` | Controller firmware, Keyboard controller |
| `ControllerFirmware` | `UsbControllerFirmware` | Controller firmware, USB controller |
| `ControllerFirmware` | `UsbcControllerFirmware` | Controller firmware, USB-C controller |
| `ControllerFirmware` | `ChipsetControllerFirmware` | Controller firmware, Chipset |
| `ControllerFirmware` | `ControllerFirmwareLoader` | Controller firmware, Loader |
| `ControllerFirmware` | `ControllerFirmwareParts` | Controller firmware, Parts |
| `ControllerFirmware` | `ControllerFirmwarePart` | Controller firmware, Part |
| `ControllerFirmware` | `UnknownControllerFirmware` | Controller firmware, Unknown |

## Where it is

Next to the volumes, in the BIOS region or the EC region of an Intel image, or at a fixed address of an AMD image. The
controller reads the flash itself, so nothing in the volumes leads to its firmware. Some vendors have a copy in a file
that updates the controller.

## Example

```
Name                       Type                  Subtype               Text
SMSC controller firmware   Controller firmware   Embedded controller   MEC1322
```

## Layout

Every maker has one of its own.

**Texts in the code** tell what no field does:

| Text | What it tells |
|------|---------------|
| `FW version:`, and nothing about batteries | the firmware of a Super I/O |
| `EC ` | the firmware of an embedded controller |
| the name of a chip, such as `MEC1322` | the chip and its maker |
| a date in front of `Compile ` | when the code was compiled |

They are only there when the code isn't encrypted.

## How it is found

By a value of each format, in every raw area.

## What is verified

`controllerSignatureValid` verifies the RSA signatures that have the lowest byte first:

| Key | Padding | Hash |
|-----|---------|------|
| 2048 bits | PKCS #1 v1.5 | SHA-256 |
| 3072 bits | PSS | SHA-384 |

## Messages

The formats share the letters CTRL. `messages.md` lists the numbers.

## Decisions

- **Keys and signatures are only in the Security tab.** The info says whether a signature is valid.
- **A valid signature says that the firmware fits its key.** Whether the controller accepts the key isn't in the image.
- **The public keys are kept for HP's range tables**, which are signed with the key of the controller.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

The controller finds its firmware at a fixed place of the flash, so it can't move.
