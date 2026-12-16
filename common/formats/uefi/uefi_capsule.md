# Capsules

An update of the firmware as a file: a header in front of the image to be written. UEFI defines the header, and
vendors made their own on the same pattern: Toshiba with other fields, AMI with a signature of the image.

- **Code:** `uefi_capsule.h` has the structures, GUIDs and message numbers, `uefi_capsule.cpp` the parser,
  `uefi_capsule_tests.cpp` the tests. The header of Aptio capsules is in `../ami/ami_capsule_header.h`. The payload of
  an [FMP capsule](uefi_fmp_capsule.md) and the signature of an [Aptio capsule](../ami/ami_capsule_header.md) are
  formats of their own.
- **Items:** one for the capsule, with the image below it. The image is parsed like any other, as an Intel or AMD
  flash image, an ME region or update, or a UEFI image.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `Capsule` | `UefiCapsule` | UEFI 2.0 |
| `Capsule` | `ToshibaCapsule` | Toshiba |
| `Capsule` | `AptioSignedCapsule` | Aptio signed |
| `Capsule` | `AptioUnsignedCapsule` | Aptio unsigned |

## Where it is

At the start of the file that is opened. A capsule inside an image isn't looked for.

## Example

```
Name           Type       Subtype
UEFI capsule   Capsule    UEFI 2.0
    UEFI image Image      UEFI
```

The info of the capsule, after its sizes:

```
Capsule GUID: 3B6686BD-0D76-4030-B70E-B5519E2FC5A0
Image size: 410220h (4260384)
Flags: 00000000h
```

## Layout

The UEFI header, 1Ch bytes:

| Offset | Size | Field |
|--------|------|-------|
| 0 | 16 | the GUID of the capsule |
| 10h | 4 | the size of the header, where the image starts |
| 14h | 4 | flags: bits 0 to 15 are the capsule's own; 10000h persist across reset, 20000h populate system table, 40000h initiate reset |
| 18h | 4 | the size of the capsule, header included |

Toshiba's header has the same fields with the flags last: the GUID, the size of the header, the size of the capsule
and the flags. AMI's Aptio header is the UEFI one followed by the offset of the image and the offset of the map of
signed areas, 2 bytes each; in a signed capsule the certificate follows.

## How it is found

By the GUID the file starts with:

- UEFI: 3B6686BD-0D76-4030-B70E-B5519E2FC5A0, the FMP capsule's 6DCBD5ED-E82D-4C44-BDA1-7194199AD92A, Intel's
  539182B9-ABB5-4391-B69A-E3A943F72FCC, and Lenovo's E20BAFD3-9914-4F4F-9537-3129E090EB3C and
  25B5FE76-8243-4A5C-A9BD-7EE3246198B5.
- Toshiba: 3BE07062-1D51-45D2-832B-F093257ED461.
- AMI: 4A3CA68B-7723-48FB-803D-578CC1FEC44D for a signed capsule, 14EEBB90-890A-43DB-AED1-5D3C4588A418 for an
  unsigned one.

A capsule of a platform's own firmware carries the GUID of that firmware in the system's resource table (ESRT),
which no list can hold. A file with another GUID is a UEFI capsule when its header has the UEFI layout: a header
size of at least 1Ch and less than the capsule's size, a capsule size equal to the size of the file, and none of
the reserved flags (FFF80000h) set.

## What is verified

- The size of the header lies between the end of the header structure and the end of the file and the capsule.
- The size of the capsule fits in the file.
- AMI: the offset of the image lies behind the header and in the file and the capsule, and a signed capsule's
  signature (see [the Aptio capsule header](../ami/ami_capsule_header.md)).

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| CAP-001 | error | UEFI capsule header size of ... (...) bytes is invalid | The file is parsed without a capsule |
| CAP-002 | error | UEFI capsule image size of ... (...) bytes is invalid | More than the file holds; the file is parsed without a capsule |
| CAP-003 | error | Toshiba capsule header size of ... (...) bytes is invalid | The file is parsed without a capsule |
| CAP-004 | error | Toshiba capsule full size of ... (...) bytes is invalid | More than the file holds; the file is parsed without a capsule |
| CAP-005 | error | AMI capsule image file is smaller than minimum size of 20h (32) bytes | The file is parsed without a capsule |
| CAP-006 | error | AMI capsule image offset of ... (...) bytes is invalid | The file is parsed without a capsule |
| CAP-007 | error | AMI capsule image size of ... (...) bytes is invalid | More than the file holds; the file is parsed without a capsule |
| CAP-008 | info | Aptio capsule signature may become invalid after image modifications | A signed capsule |
| CAP-009 | warning | Aptio capsule is signed with a leaked key (...), anyone can sign a modified one | |
| CAP-010 | warning | Aptio capsule root key is leaked (...), anyone can sign capsules for firmware that trusts it | |
| CAP-011 | warning | FMP capsule of an unsupported kind, its headers are parsed as part of the image | See [FMP capsules](uefi_fmp_capsule.md) |
| CAP-012 | error | Payload of the FMP capsule doesn't fit in it | See [FMP capsules](uefi_fmp_capsule.md) |
| CAP-013 | error | PKCS#7 signature of the FMP payload is invalid | |
| CAP-014 | error | Aptio capsule signature is invalid | |
| CAP-015 | error | Aptio capsule root signature of the signing key is invalid | |
| CAP-016 | warning | Aptio capsule signature isn't verified, ... | With the reason, such as a form of the header the parser doesn't know |

## Decisions

- **Capsules with a GUID of their own** are recognized by the layout of their header, which has to span the whole
  file, so that data that only starts like one isn't taken for a capsule. The GUIDs of Toshiba's and AMI's capsules,
  whose headers have other layouts, are left to their own parsers.
- **An Aptio signature that can't be verified** is a warning, not an error: the reason is something the parser
  doesn't understand, not something wrong with the capsule.

## Not done yet

- A capsule's flags are shown as a number.

## Not known

Nothing.

## For the image builder

The header's sizes follow from the image, and a signed capsule needs a new signature for a changed image: the
signature of an FMP payload and of an Aptio capsule are integrity records with the ranges they cover.
