# Intel authenticated code modules

Modules of code (ACM) that Intel signs. The processor verifies their signature and runs them only if it is valid. The
startup ACM runs before any code of the BIOS and starts Boot Guard.

- **Code:** `intel_acm.h` has the structures with all their fields, `intel_acm.cpp` the parser, `intel_acm_tests.cpp` the
  tests. What the modules share with the manifests is in [intel_boot_guard.md](intel_boot_guard.md).
- **Items:** one item for each module, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `IntelAcm` | `TxtAcm` | TXT ACM, module subtype 0 |
| `IntelAcm` | `StartupAcm` | Startup ACM, module subtype 1 |
| `IntelAcm` | `BootGuardAcm` | Boot Guard ACM, module subtype 3 |

## Where it is

In a raw file or section, mostly in the boot block. The FIT has an entry for the startup ACM.

## Example

```
Name               Type               Subtype   Text
Startup ACM        Intel ACM          Startup
```

Its info:

```
Header version: 00030000h
Chipset ID: B00Ch
Flags: 0000h
Date: 27.04.2021
ACM SVN: 0002h
SE SVN: 0000h
Entry point: 00003BB1h
```

The Security tab shows the rest of the module that the FIT lists: the whole header, the information table, the key and the
signature.

## Layout

All sizes in the header count DWORDs.

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `INTEL_ACM_HEADER` | type, sizes, version, date, security version numbers and entry point |
| 80h | | the RSA key, `KeySize` |
| behind it | | the exponent of the key, a UINT32, in version 0.0 only. It is 10001h in the others |
| behind it | | the RSA signature, `KeySize` |
| behind it | `INTEL_ACM_XMSS` | the key and the signature of XMSS-SHA2_16_256, in versions 4.0 and 5.4 |
| `HeaderSize` | | scratch space, `ScratchSpaceSize` |
| behind it | `INTEL_ACM_INFO_TABLE` | the information table, if its UUID is there |
| behind it | | the code, up to `ModuleSize` |

- **Byte order:** the RSA key and the signature are little-endian.
- **The information table** has the version of the module, and the offsets of three lists: the chipsets, the processors
  (from version 4 of the table) and the TPM algorithms (from version 5) it works with. The offsets count from the start of
  the module.

| Header version | RSA key | XMSS |
|----------------|---------|------|
| 0.0 | 2048 bits | no |
| 3.0 | 3072 bits | no |
| 4.0 | 3072 bits | yes |
| 5.4 | 3072 bits | yes |

## How it is found

By the module type 2 in its first two bytes, at any offset of a raw area. As 2 is a common number, the vendor has to be
8086h, the header version and the subtype known ones, and the sizes have to fit into each other.

For the module the FIT lists, an unknown version or subtype is only a warning.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| ACM-001 | warning | Intel ACM with unknown header version ... found | its fields may be wrong |
| ACM-002 | warning | Intel ACM with unknown subtype ... found | the kind of the module isn't known |
| ACM-003 | error | Unable to parse the lists of the ACM information table | a list runs past the end of the module |
| ACM-004 | error | Intel ACM header of version ... is too small for its XMSS key and signature | the header is damaged |
| ACM-005 | error | Unable to parse ACM | the FIT leads to something else, or the sizes contradict each other |

They are all about the module that the FIT lists.

## Decisions

- **Only the module that the FIT lists is in the Security tab.** Nothing says that the processor runs another one.
- **A list that doesn't fit is left out,** and the others are shown.
- **The bytes of the XMSS signature aren't shown,** only its index. They would take some 80 lines.

## Not done yet

The signatures aren't verified.

## Not known

What the code does. That of the newer modules is encrypted, while the oldest ones have neither encrypted code nor an
information table.

## For the image builder

A module is never changed, only replaced as a whole. The entry of the FIT has to lead to its new place then.
