# Firmware of controllers

The chips on the board that run firmware of their own: the embedded controller of a laptop, the Super I/O of a desktop,
and controllers of keyboards, USB and USB-C ports. Their vendors have formats of their own, each described in a document of
its own. This one is about what those formats share.

| Vendor | Formats |
|-------|---------|
| AMD | [firmware of the chipset](../amd/amd_chipset_firmware.md) and the controllers in it |
| ASUS | [controllers of handhelds](../asus/asus_controller_firmware.md) |
| Cypress | [USB-C](cypress_firmware.md) |
| ENE | [embedded controllers](ene_firmware.md) |
| HP | [embedded controllers and Super I/O](../hp/hp_controller_firmware.md) |
| Huawei, Lenovo | [embedded controllers](../huawei/huawei_controller_firmware.md) |
| Infineon | [USB-C](infineon_firmware.md) |
| Intel | [power unit of Cedarview processors](../intel/intel_punit_firmware.md), [Thunderbolt](../intel/intel_thunderbolt_firmware.md) |
| Insyde | [keyboard controllers](../insyde/insyde_keyboard_firmware.md) |
| ITE | [embedded controllers and Super I/O](ite_firmware.md) |
| Microchip | [embedded controllers](microchip_firmware.md) |
| Nuvoton | [embedded controllers](nuvoton_firmware.md) |
| Parade | [USB4 retimers](parade_firmware.md) |
| SMSC | [embedded controllers](smsc_firmware.md), [keyboard controllers](smsc_keyboard_firmware.md) |
| Texas Instruments | [USB-C](ti_firmware.md) |

- **Code:** `controller_firmware.h` and `controller_firmware.cpp` add the items, read the texts in the code, and verify
  signatures. `controller_firmware_tests.cpp` has the tests.
- **Items:** the parsers of the vendors add them with `addControllerFirmware`.

The kind of controller is the item type, and its vendor the subtype, such as `SmscControllerFirmware`:

| Item type | Shown as |
|-----------|----------|
| `EmbeddedControllerFirmware` | Embedded controller firmware |
| `SuperIoFirmware` | Super I/O firmware |
| `KeyboardControllerFirmware` | Keyboard controller firmware |
| `UsbControllerFirmware` | USB controller firmware |
| `UsbcControllerFirmware` | USB-C controller firmware |
| `ThunderboltFirmware` | Thunderbolt controller firmware |
| `ChipsetFirmware` | Chipset firmware |
| `PowerUnitFirmware` | Power unit firmware |
| `ControllerFirmware` | Controller firmware, when nothing tells the kind |

Some subtypes aren't vendors:

| Subtype | Shown as | What it is |
|---------|----------|------------|
| `UnknownControllerFirmware` | Unknown | nothing tells the vendor |
| `ControllerFirmwareLoader` | Loader | code that starts the firmware |
| `ControllerFirmwareParts` | Parts | a list of parts next to the firmware |
| `ControllerFirmwarePart` | Part | one of them |
| `ControllerFirmwarePage` | Page | a page of code that is loaded on its own |

## Where it is

Next to the volumes, in the BIOS region or the EC region of an Intel image, or at a fixed address of an AMD image. The
controller reads the flash itself, so nothing in the volumes leads to its firmware. Some vendors have a copy in a file
that updates the controller.

## Example

```
Name                       Type                           Subtype   Text
SMSC controller firmware   Embedded controller firmware   SMSC      MEC1322
```

## Layout

Every vendor has a layout of its own.

**Texts in the code** tell what no field does:

| Text | What it tells |
|------|---------------|
| `FW version:`, and nothing about batteries | the firmware of a Super I/O |
| `EC ` | the firmware of an embedded controller |
| the name of a chip, such as `MEC1322` | the chip and its vendor |
| a date in front of `Compile ` | when the code was compiled |

They are only there when the code isn't encrypted.

## How it is found

By a value of each format, in every raw area.

## What is verified

The RSA signatures come in these forms:

| Lowest byte | Key | Padding | Hash | Verified by |
|-------------|-----|---------|------|-------------|
| first | 2048 bits | PKCS #1 v1.5 | SHA-256 | `controllerSignatureValid` |
| first | 3072 bits | PSS | SHA-384 | `controllerSignatureValid` |
| last | 2048 or 3072 bits | PSS | SHA-256 | `controllerPssSignatureValid` |
| last | 2048 bits | PKCS #1 v1.5 | SHA-256 | `controllerSignatureValid`, with key and signature turned around |

## Messages

The formats share the letters CTRL. `messages.md` lists the numbers.

## Decisions

- **Keys and signatures are only in the Security tab.** The info says whether a signature is valid.
- **A valid signature says that the firmware fits its key.** Whether the controller accepts the key isn't in the image.
- **The item records what its hashes and signatures cover,** with their own place, through `addHash` and `addSignature`.
  Bytes that none of them covers, such as a type in front of the key, leave the item covered in part. ITE firmware has
  no such record, because what its signature covers isn't known.
- **The public keys are kept for HP's range and hash tables**, which are signed with the key of the controller.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

The controller finds its firmware at a fixed place of the flash, so it can't move.
