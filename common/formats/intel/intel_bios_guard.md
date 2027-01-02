# BIOS Guard script

A script for Intel's BIOS Guard, the module of the processor that alone may write to the flash when it is on. The
firmware hands it scripts, and it runs only those signed with the key of the platform's vendor.

- **Code:** `intel_bios_guard.h` has the structures, `intel_bios_guard.cpp` the parser,
  `intel_bios_guard_tests.cpp` the tests.
- **Items:** one item for the script, without children. Its tail is the certificate.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `BiosGuardScript` |  | BIOS Guard script, with the platform as text |

## Where it is

In the raw section of three freeform files in the volume with the DXE drivers:

| File | Name | What its script does |
|------|------|----------------------|
| DD1481F4-12F9-4D69-AC11-855FFAC32816 | BiosGuard_PBB | copies the boot block over its backup |
| 9370D781-EC98-4D3C-B88B-F8676A54BDEA | BiosGuard_PBBr | copies the backup over the boot block |
| 36914867-7EBB-4C12-A7BA-BA51191B0424 | BiosGuard_SBB | writes the rest of the BIOS |

The first two scripts are the same but for two numbers that are exchanged. The third file can hold several
packages, each for another part of the flash, with the text `_PFAT_SBBCER_ED_` behind the last one.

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
Copy size: 400000h (4194304)
Copy source: E00000h of the BIOS region
Copy target: A00000h of the BIOS region
Instructions:
  0  begin
  1  set R8, E00000h
  2  set R9, 400000h
```

The list goes on up to the last instruction. `R` is a register, `B` a buffer and `F` a pointer to the flash. A jump
leads to an instruction by its number.

## Layout

| Offset | What |
|--------|------|
| 0 | `BIOS_GUARD_HEADER` (30h bytes): versions, platform, attributes, sizes, security version numbers |
| 30h | the script, instructions of 8 bytes each (`BIOS_GUARD_INSTRUCTION`). The last one is FFh |
| behind the script | data for the flash, which the scripts in files don't have, even if the header states a size. The blocks of update packages have them |
| behind the data | the certificate of a signed script: `BIOS_GUARD_CERTIFICATE_HEADER`, modulus, exponent, signature |

The modulus is little-endian, the signature big-endian. The two types in the certificate header go together:

| Key type | Signature type | Signature |
|----------|----------------|-----------|
| 1 | 1 | RSA-2048 with SHA-256 |
| 2 | 3 | RSA-3072 with SHA-256 |
| 3 | 5 | RSA-3072 with SHA-384 |

## How it is found

By its version at any offset of a raw area. The platform has to be a printable name with zeros behind it, the
script has to fit and to end with the instruction FFh. If the header states a size of data, these have to be
missing, and nothing in the script may be unknown.

## What is verified

The signature, a PKCS#1 v1.5 one over the header, the script and its data, with the key in the certificate. That
this is the key the platform accepts can't be told from the image. Without the data it can't be verified.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| BGS-001 | error | BIOS Guard script signature is invalid | The header or the script was changed after it was signed |

## Decisions

- **A script with data isn't parsed.** It is a part of an update package, which holds the flash image in pieces.
- **A signed script without a certificate is no error.** Some firmware holds its scripts like that, with the
  attribute set and nothing behind them.
- **What a script copies is only told for a known one,** which a hash of all but its three numbers proves. Nothing
  runs or interprets a script.
- **An instruction with an operand that has no meaning is an unknown one.**
- **At most 16 signed scripts of an image are verified,** as damaged data must not take forever. The others say "the
  image has too many signed BIOS Guard scripts".

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

A script can't change without the key of its vendor.

If the script is the known one that copies the boot block over its backup, or back, the parser records both ranges
at it. The firmware runs such a script on the start after a finished update: a machine that started from the boot
block copies it over the backup, and one whose chipset had swapped the two copies the backup over the boot block.
So a change to only one of them can be undone. The builder notes this when the ranges differ in more places than
before. The same change in both gives no note.
