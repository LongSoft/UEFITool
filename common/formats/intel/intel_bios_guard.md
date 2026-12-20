# BIOS Guard script

A script for Intel's BIOS Guard, the module of the processor that alone may write to the flash when it is on. The
firmware hands it scripts, and it runs only those signed with the key of the platform's vendor.

- **Code:** `intel_bios_guard.h` has the structures, `intel_bios_guard.cpp` the parser, `intel_bios_guard_tests.cpp`
  the tests.
- **Items:** one item for the script, without children. Its tail is the certificate.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `BiosGuardScript` |  | BIOS Guard script, with the platform as text |

## Where it is

In the raw section of two freeform files in the volume with the DXE drivers. Their scripts are the same, apart from
two numbers that are exchanged:

| File | Name |
|------|------|
| DD1481F4-12F9-4D69-AC11-855FFAC32816 | BiosGuard_PBB |
| 9370D781-EC98-4D3C-B88B-F8676A54BDEA | BiosGuard_PBBr |

## Example

```
Name                Type                Text
BIOS Guard script   BIOS Guard script   MeteorLake
```

Its info:

```
Version: 2.0
Platform: MeteorLake
Attributes: 00000001h (signed)
Script version: 2.0
Script size: 240h (576)
BIOS SVN: 00000000h
EC SVN: FFFFFFFFh
Vendor info: 00000000h
Signature scheme: RSA-3072 with SHA256
Signature: valid
```

## Layout

| Offset | What |
|--------|------|
| 0 | `BIOS_GUARD_HEADER` (30h bytes): versions, platform, attributes, sizes, security version numbers |
| 30h | the script, instructions of 8 bytes each. The last one is FFh |
| behind the script | data for the flash, which the scripts in files don't have |
| behind the data | the certificate of a signed script: `BIOS_GUARD_CERTIFICATE_HEADER`, modulus, exponent, signature |

The modulus is little-endian, the signature big-endian. The two types in the certificate header go together:

| Key type | Signature type | Signature |
|----------|----------------|-----------|
| 1 | 1 | RSA-2048 with SHA-256 |
| 2 | 3 | RSA-3072 with SHA-256 |
| 3 | 5 | RSA-3072 with SHA-384 |

## How it is found

By its version at any offset of a raw area. The platform has to be a printable name with zeros behind it, the script
has to fit and to end with the instruction FFh, and there can't be data.

## What is verified

The signature, a PKCS#1 v1.5 one over the header and the script, with the key in the certificate. That this is the key
the platform accepts can't be told from the image.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| BGS-001 | error | BIOS Guard script signature is invalid | The header or the script was changed after it was signed |

## Decisions

- **A script with data isn't parsed.** It is a part of an update package, which holds the flash image in pieces.
- **A signed script without a certificate is no error.** Some firmware holds its scripts like that, with the attribute
  set and nothing behind them.

## Not done yet

Nothing.

## Not known

What most instructions do, and which exchanged numbers stand for which part of the flash.

## For the image builder

A script can't change without the key of its vendor.
