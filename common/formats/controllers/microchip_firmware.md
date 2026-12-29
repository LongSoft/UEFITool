# Microchip firmware of embedded controllers

The firmware of Microchip's embedded controllers, such as the MEC1521. Microchip bought SMSC, and the header starts with the
same fields as [SMSC's](smsc_firmware.md).

- **Code:** `microchip_firmware.h` has the structure and the offsets, `microchip_firmware.cpp` the parser,
  `microchip_firmware_tests.cpp` the tests. [Firmware of controllers](controller_firmware.md) is about what all vendors share,
  [Microchip manifests](microchip_manifest.md) about what stands next to the firmware in some images.
- **Items:** one item, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `EmbeddedControllerFirmware` | `MicrochipControllerFirmware` | Embedded controller firmware, Microchip |
| `SuperIoFirmware` | `MicrochipControllerFirmware` | Super I/O firmware, Microchip |

## Where it is

In the EC region, in AMD images, in the ROM hole files of AMI firmware, and in blocks signed for Intel PFR.

## Example

```
Name                            Type                           Subtype
Microchip controller firmware   Embedded controller firmware   Microchip
```

Its info:

```
Header version: 3
Flags: 038005h
Encrypted: yes
Load address: 000C8000h
Entry point: 000C8001h
Code size: 4B980h (309632)
Header hash: valid
Code hash: valid
Header signature: valid
Code signature: valid
```

## Layout

The header is `MICROCHIP_FIRMWARE_HEADER`, and the version and the offset of the code tell the rest:

| Version | Code at | Blocks | Hashes | Signatures |
|---------|---------|--------|--------|------------|
| 0 | 40h | 40h bytes | none, a CRC-32 of the code behind it | none |
| 0 | 80h | 40h bytes | SHA-256 | in encrypted firmware in place of the hashes, without the key |
| 1 | C0h | 40h bytes | SHA-256 | none |
| 2 | 140h | 80h bytes | SHA-384 | none |
| 3 | 140h or 180h | 80h bytes | SHA-384 | ECDSA on the curve P-384, with the key at 50h |

The hash of the header covers the bytes in front of it. The hash of the code also covers what stands between the code and
the hash, which is a public key in version 1 and when the code is encrypted.

## How it is found

By the signature. The version must be known and have its code at one of its offsets, and all of it must fit.

## What is verified

The checksum, the hashes and the signatures above. Encrypted code has a checksum of the code as it was before, which can't
be verified.

## Messages

CTRL-004 to CTRL-008, listed in `messages.md`.

## Decisions

- **Zeros in the place of the key mean that the firmware isn't signed.** The place stays there, so the size is the same.
- **Firmware of version 0 with a wrong hash of its header and encrypted code has signatures there instead.** Nothing else
  tells the two apart, so a damaged header of such firmware isn't reported.
- **The two signatures of version 3 count as one for the limit of all signatures** of an image,
  `MAX_VERIFIED_SIGNATURES` (128).

## Not done yet

Nothing.

## Not known

- **How the hashes are made when the flag 40h is set.** They are shown as not verified.
- **The other flags**, and the fields of the header behind the hash.
- **Where the key of the signatures of version 0 is.**

## For the image builder

Changed code needs new hashes, and signed firmware a key the controller accepts.
