# Firmware of Thunderbolt controllers

Intel's Thunderbolt controllers, and the retimers that go with them, run firmware from a flash chip of their own. An
update package of a PC vendor holds the same firmware without the rest of the chip.

- **Code:** `intel_thunderbolt_firmware.h` has the structures, `intel_thunderbolt_firmware.cpp` the parser,
  `intel_thunderbolt_firmware_tests.cpp` the tests. [Firmware of controllers](../controllers/controller_firmware.md)
  is about what all vendors share.
- **Items:** one for the firmware, from its header to the end of the signed part. Firmware of a
  [USB-C controller](../controllers/ti_firmware.md) that lies in this part is a child of it, with padding around it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `ThunderboltFirmware` | `IntelControllerFirmware` | Thunderbolt controller firmware, Intel, with the controller and the version as text |

## Where it is

In the flash chip of the controller, mostly at 4000h. The first three bytes of the chip are the offset of the firmware
that runs. If they are 0 or FFFFFFh, those at 1000h count. The rest of the chip is empty or holds a second firmware.

The controllers inside of processors have firmware with the same labels in the ME region. It has no signature of this
kind, so it isn't taken for this format.

## Example

```
Name                                    Type                              Subtype   Text
Intel Thunderbolt controller firmware   Thunderbolt controller firmware   Intel     Alpine Ridge C 33.05
```

Its info:

```
Device ID: 15DAh (Alpine Ridge C)
Version: 33.05
Host controller: Yes
Flash size: 100000h (1048576)
Board vendor: 00D4h (Acme)
Board model: B050h (Board 7)
Signature date: 2018-02-13
Signature: valid
```

## Layout

All numbers have the lowest byte first. `INTEL_THUNDERBOLT_HEADER` has the fields at the start that are known.

**Labels:** most parts have 10h bytes in front with their name, filled up with spaces and FFh. They stand at multiples of
100h, and offsets lead behind them.

| Label | What follows |
|-------|--------------|
| `DROM` | `INTEL_THUNDERBOLT_DROM`, the description of the board |
| `ARC PARM` | parameters of the firmware |
| `CSS` | 20h, then `INTEL_THUNDERBOLT_SIGNED_HEADER` with the first list |
| `RSA+EXP` | the number of words that follow, the modulus and the exponent |
| `skip list`, `SKIPLIST` | the number of places in the second list, then the places |
| `SEC DGST` | the number of words that follow, then the signature |
| `PPS` | firmware of a USB-C controller |

**DROM:** two checksums and the number of the unit, then its data, which begin with the revision and their size. The
entries begin with their own size and their kind:

| Kind | What |
|------|------|
| 1 | name of the vendor |
| 2 | name of the model |
| 9 | in revision 3, the numbers of the vendor and the model behind the version of USB4 |
| 80h and more | the ports |

In other revisions the two numbers stand in front of the first entry.

**Signed part:** its size is the one in the signed header without the size of that header, both in words of four bytes.

## How it is found

By the label of the DROM at 200h. The header must lead to it and to `ARC PARM`, the signed header must have the type 6 and
the vendor 8086h, and the parts of the signature must lie in the signed part.

## What is verified

- **The signature**, with the key next to it. It covers the first 80h bytes of the signed header, and then the signed
  part with zeros in all places of both lists. These are the header, the key and the signature themselves, mostly the
  DROM too, and single bytes that differ between versions.
  - A 2048-bit key: PKCS#1 v1.5 with SHA-256.
  - A 3072-bit key: PSS with SHA-384.
- **The CRC-32C of the data of the DROM.** The other checksum, a CRC-8, is the one of the number of the unit alone. An
  update has no number, so it is wrong there, and it isn't looked at.

## Messages

CTRL-027, listed in `messages.md`. The firmware was changed, or a place of a list isn't in the signed part.

## Decisions

- **A valid signature doesn't tell who made the firmware**, as the key comes from the firmware itself. It tells that
  nothing was changed.
- **The number of the unit isn't shown.** It tells one machine from another.
- **A DROM with a wrong checksum isn't shown, and gives no message.** Retimers have other data behind its label.

## Not done yet

- **The pointer at the start of the chip** isn't shown, so nothing tells which of two firmwares runs.

## Not known

- **What most of the sections do** that the header has a bit for each of.
- **The names of some controllers.** They are shown with their number alone.

## For the image builder

No change to a signed byte can be signed again, as Intel has the key. The places of both lists can change.
