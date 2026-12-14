# ASUS firmware of controllers

The firmware of the controllers in ASUS's handhelds. It comes in parts, each of which is verified in another way.

- **Code:** `asus_controller_firmware.h` has the structures, `asus_controller_firmware.cpp` the parser,
  `asus_controller_firmware_tests.cpp` the tests. [Firmware of controllers](../controllers/controller_firmware.md) is about
  what all makers share.
- **Items:** one item for each part, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `ControllerFirmware` | `UnknownControllerFirmware` | Controller firmware, Unknown |

## Where it is

In the body of an update capsule, in front of the BIOS.

## Example

```
Name                       Type                  Subtype   Text
ASUS controller firmware   Controller firmware   Unknown   KTLR
ASUS controller firmware   Controller firmware   Unknown   6953
ASUS controller firmware   Controller firmware   Unknown   5911
```

The info of the first one:

```
Part: KTLR
Load address: 2004B0E0h
Data size: 2320h (8992)
Flags: 00000020h
Version: 0.0.0.0
Hash: valid
Signature: valid
```

## Layout

| Part | Structure | What |
|------|-----------|------|
| header | `ASUS_CONTROLLER_HEADER` (20h bytes) | signature, load address, size of the data, flags and version |
| data | | the code |
| tail | depends on the signature | |

| Signature | Tail |
|-----------|------|
| `KTLR` | `ASUS_CONTROLLER_TRAILER` (23Eh bytes): a SHA-256 hash, an RSA-2048 key and a signature |
| `6953` | a CRC-32 of the data |
| `5911` | a SHA-256 hash of the header and the data |

## How it is found

By the signature, with a load address in the first megabyte from 20000000h on and 1000h to 100000h bytes of data. The signed
part also needs the fixed fields of its tail.

## What is verified

- **`KTLR`:** the hash, and the RSASSA-PSS signature with the key next to it. Both cover the header and the data.
- **`6953`:** the checksum of the data.
- **`5911`:** the hash.

## Messages

CTRL-017 to CTRL-019, listed in `messages.md`.

## Decisions

- **The kind of controller stays unknown**, as nothing in the firmware tells it.

## Not done yet

Nothing.

## Not known

What the parts are for, and what the flags mean.

## For the image builder

The parts come in update capsules, which the builder doesn't change.
