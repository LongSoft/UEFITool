# Sections

The parts of a file's data: each has a header with its size and type, and holds an executable, a dependency
expression, a name, a version, raw data, a volume, or more sections, compressed or signed.

- **Code:** `uefi_section.h` has the structures, GUIDs and message numbers, `uefi_section.cpp` the parser,
  `uefi_section_tests.cpp` the tests. The certificates of signed sections are UEFI's, and are in `uefi_section.h`
  too, with the section types. What sections hold are formats of their own:
  [volumes](uefi_volume.md), [PE32 and TE images](uefi_pe.md), [dependency expressions](uefi_depex.md), and the
  formats a raw section can hold.
- **Items:** one for each section. Its subtype is the section's type, and its name the type with "section", or
  the GUID of a GUID defined or freeform subtype GUID section.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `Section` | the type byte | Compressed, GUID defined, Disposable, PE32 image, PIC image, TE image, DXE dependency, Version, UI, 16-bit image, Volume image, Freeform subtype GUID, Raw, PEI dependency, MM dependency, Insyde postcode, Phoenix postcode, Phoenix PE32 image, Phoenix code reference |

## Where it is

In the data of files of most types, one after the other, each aligned to 4 bytes, and in compressed and GUID
defined sections, which hold more sections. Some vendors put sections into raw files too.

## Example

```
Name                                           Type      Subtype
EE4E5898-3914-4259-9D6E-DC7BD79403CF           Section   GUID defined
    Raw section                                Section   Raw
    Volume image section                       Section   Volume image
        C8EC1BED-D6C4-4263-9980-C141A8574D28   Volume    FFSv2
```

The info of a GUID defined section, after its sizes:

```
Section GUID: EE4E5898-3914-4259-9D6E-DC7BD79403CF
Type: 02h
Attributes: 0001h
Compression algorithm: LZMA
```

## Layout

The header, 4 bytes:

| Offset | Size | Field |
|--------|------|-------|
| 0 | 3 | the size, header included |
| 3 | 1 | the type |

A large section in an FFSv3 volume has FFFFFFh as its size and a 4-byte size at 4. Some types add fields to the
header:

- **Compressed (01h):** the size of the data unpacked, 4 bytes, and the kind of compression, 1 byte: none, the
  standard one (EFI 1.1 or Tiano), or LZMA.
- **GUID defined (02h):** the GUID that says how the data is processed, the offset of the data from the start of
  the section, 2 bytes, and attributes, 2 bytes: 01h processing required, 02h authentication status valid. The data
  of a Brotli section begins with the size of the data unpacked and the memory its unpacker gets, 8 bytes each.
- **Freeform subtype GUID (18h):** a GUID.
- **Version (14h):** a build number, 2 bytes, then the version as a UCS-2 string.
- **UI (15h):** the name as a UCS-2 string.

## How it is found

The parser reads the sections of a file from the start of its data, up to its end. A raw file is tried as sections
first, and taken for other data when they don't fit it.

## What is verified

- Every section lies in its file, and the bytes that align the next one are 00h. Some firmware leaves them at FFh,
  which gives no message. The info of the section shows them, and the image builder keeps them.
- GUID defined sections:
  - CRC32 (FC1BCDB0-7D31-49AA-936A-A4600D9DD083): the checksum of the data.
  - Compressed: LZMA (EE4E5898-3914-4259-9D6E-DC7BD79403CF and the GUIDs HP and Microsoft use for it), LZMA with
    the x86 filter (D42AE6BD-1352-4BFB-909A-CA72A6EAE889), Tiano (A31280AD-481E-41B6-95E8-127F4C984779), GZip
    (1D301FE9-BE79-4353-91C2-D23BC959AE0C), AMD's Zlib (CE3233F5-2CD6-4D87-9152-4A238BB6D1C4) and Brotli
    (3D532050-5CDA-4FD0-879E-0F7F630D5AFB): the data unpacks, and the sections in it are parsed.
  - Signed with RSA2048/SHA256 (A7717414-C616-4977-9420-844712A735BF): the PKCS#1 v1.5 signature of the data
    behind the certificate, with the key in it and the exponent 65537, and whether that key is known to have
    leaked. A signature of zeros or FFh bytes is not set.
  - Signed by a certificate (0F9D89E8-9259-4F76-A5AF-0C89E34023DF): the certificate's type and subtype, the
    offset of the data, and the same signature when the certificate is an RSA2048/SHA256 one.
  - The attributes match the kind: processing required for compressed and signed data, authentication status for
    a CRC32, and not processing required for a GUID the parser doesn't know.
- Compressed sections: the data unpacks to the size the header states.
- An apriori file holds a list of whole GUIDs.

## Messages

| Number | Level | Message | Where |
|---|---|---|---|
| SEC-001 | warning | Non-UEFI data found in sections area | not for data that an AMD directory lists |
| SEC-002 | error | Section header parsing failed with error ... |  |
| SEC-003 | warning | Unexpected bytes found in section alignment area, should all be 00h |  |
| SEC-004 | warning | Section with unknown type ... |  |
| SEC-005 | info | GUIDed section signature may become invalid after modification |  |
| SEC-006 | warning | GUIDed section is signed with a leaked key (...), anyone can sign a modified one |  |
| SEC-007 | warning | CRC32 GUIDed section without AuthStatusValid attribute |  |
| SEC-008 | warning | Compressed GUIDed section without ProcessingRequired attribute |  |
| SEC-009 | warning | Signed GUIDed section without ProcessingRequired attribute |  |
| SEC-010 | error | Signed GUIDed section data offset ... points neither to its certificate nor past it |  |
| SEC-011 | error | CRC32 GUIDed section with invalid checksum |  |
| SEC-012 | warning | Signed GUIDed section with unknown certificate type |  |
| SEC-013 | warning | Signed GUIDed section with unknown certificate subtype |  |
| SEC-014 | warning | Processing required bit set for GUIDed section with unknown GUID |  |
| SEC-015 | error | AMD Zlib-compressed section with invalid compressed size |  |
| SEC-016 | error | Decompression failed with error ... | compressed section |
| SEC-017 | error | Decompressed size stored in header ... (...) differs from actual ... (...) | compressed section |
| SEC-018 | error | Compressed data is damaged: ... | compressed section |
| SEC-019 | error | Decompressed data is empty | compressed section |
| SEC-020 | error | Decompression failed with error ... | GUIDed section, Tiano |
| SEC-021 | error | Compressed data is damaged: ... | GUIDed section, Tiano |
| SEC-022 | error | Decompression failed with error ... | GUIDed section, LZMA |
| SEC-023 | error | Decompression failed with error ... | GUIDed section, LZMA with the x86 filter |
| SEC-024 | error | Decompression failed with error ... | GUIDed section, GZip |
| SEC-025 | error | Decompression failed with error ... | GUIDed section, Zlib |
| SEC-026 | error | Decompression failed with error ... | GUIDed section, Brotli |
| SEC-027 | error | Decompressed data is empty | GUIDed section |
| SEC-028 | error | GUID defined section can not be processed |  |
| SEC-029 | error | Apriori file has size that is not a multiple of 16 |  |
| SEC-030 | error | RSA2048/SHA256 signature of the GUIDed section is invalid |  |
| SEC-031 | error | Compressed data is damaged: ... | GUIDed section, LZMA with the x86 filter or without it |
| SEC-032 | warning | Section has ... (...) bytes behind the end of its LZMA stream | not blank ones |

## Decisions

- **EFI 1.1 or Tiano:** the standard compression comes in two forms the stream doesn't name. The stream decides
  when only one form unpacks it, and otherwise the image's other sections of the same kind; a GUID defined Tiano
  section is always Tiano.
- **An LZMA stream can end before the size in its header,** by a mark that the format has for its end. The section then
  has the data up to there, and a message that some are missing.
- **Bytes behind the end of an LZMA stream** are never unpacked, and packing the section again drops them. A fill with
  00h or FFh is common there, anything else is worth a warning.
- **The packed sections of HP's backup of the boot block** hold areas of the flash, not sections, and are parsed as
  such.
- **A section that fails to parse** stays in the tree as non-UEFI data, and the parser goes on behind it.
- **Data that isn't sections** is non-UEFI data too, and is searched for known items like any other raw area. Some
  images have a volume behind sections whose own section header is blank.
- **Sections of older Phoenix files** follow each other without alignment, and are read where they are.
- **What an image unpacks to is limited** to `MIN_UNPACKING_BUDGET` (256 MB), or to 4 times the size of a larger image.
  A section that goes over it stays packed, with the message RAW-008, and so does every packed one behind it.
- **At most `MAX_VERIFIED_SIGNATURES` (128) signatures** of an image are verified, those of sections with a signature,
  PKCS#7 ones and those of Microchip's firmware taken together. The rest are "not verified".

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

A record keeps, for a file or section whose last section is followed by alignment bytes, that alignment. A
compressed section's records keep the size and kind of compression in its header, and the algorithm and dictionary
size its data was packed with, as the data has to be packed the same way again; a GUID defined section's records
keep its GUID and the dictionary size. Sizes and a CRC32 follow from the new contents; a signed section needs a new
signature.

A section of FFFFFFh bytes and more gets the longer header, which adds 4 bytes and needs an FFSv3 volume around it.
A volume in the section has to keep its place for its alignment. So the raw section in front of it, which is there
for that, gives up 4 bytes. Without one that can, the build is refused. A section that gets small enough again
takes the shorter header, but one with a volume only when such a raw section can take the 4 bytes.
