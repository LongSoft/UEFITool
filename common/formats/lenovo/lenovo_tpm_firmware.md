# Lenovo TPM firmware

Firmware for the TPM chip, in the flash of newer ThinkPads.

- **Code:** `lenovo_tpm_firmware.h` has the structure of the header, `lenovo_tpm_firmware.cpp` the parser,
  `lenovo_tpm_firmware_tests.cpp` the tests.
- **Items:** one for each firmware. Its text is the vendor of the chip and the version.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `LenovoTpmFirmware` |  | Lenovo TPM firmware |

## Where it is

At the start of a page of 1000h bytes outside of the volumes, in blank space. The images have two, 100000h bytes
apart: the one for a chip of Nuvoton, and behind it the one for a chip of Infineon. In a machine with two flash
chips they are in the second one.

## Example

```
Name                 Type                 Text
Lenovo TPM firmware  Lenovo TPM firmware  Nuvoton 7.2.3.1
Padding              Padding
Lenovo TPM firmware  Lenovo TPM firmware  Infineon 15.22.16832.0
```

The info of the first one:

```
TPM vendor: Nuvoton
Firmware version: 7.2.3.1
```

## Layout

| Structure | What |
|-----------|------|
| `LENOVO_TPM_FIRMWARE_HEADER` (18h bytes) | `TPMD`, the size of the data, the vendor of the chip and the version |
| blank bytes | up to 1000h, from the start of the header |
| the data | what the vendor's update has |

The vendor is given by its three letters, `NTC` for Nuvoton and `IFX` for Infineon. The version has the minor number
in front of the major one, and 32 bits for the other two numbers. Nuvoton has 16 bits for each of these, Infineon
24 bits for the first one and 8 for the second.

- **Nuvoton's data** are commands for the TPM, one behind the other up to the end. Each has the usual header of a
  command: the tag 8001h, the size and the code, with the high byte first. The codes are 20000200h to 20000203h,
  which are the vendor's own.
- **Infineon's data** begin with a GUID and two lists of versions in UTF-16, with the high byte first and the size
  of each list in front of it. The second list has only the version of the header.

## How it is found

By `TPMD` at any offset of a raw area, with 1 behind it, three capital letters for the vendor, nothing but FFh
between the header and the data, and room for all the data.

## What is verified

Nothing. The header has no checksum, and the vendors' data are for the chip to verify.

## Messages

None.

## Decisions

- **The data aren't split into commands.** Nobody needs one of them alone, and the chip takes all of them or none.
- **An unknown vendor** is shown by its letters. How its version is split isn't known, so the last two numbers are
  given as one, the build.

## Not known

- Whether the 1 behind the signature is a revision of the header. All images have it.
- What the first list of Infineon's versions is for. It has the version of the header and older ones, so it seems
  to say from which versions the chip can be updated.

## For the image builder

New firmware for the chip needs its size and version in the header, which don't follow by themselves.
