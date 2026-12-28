# ACPI tables

The tables a firmware installs for the operating system to describe the platform: system description tables
with a common header, AML code in DSDT, SSDT and PSDT, and the FACS, which only shares the signature and the
length of that header.

- **Code:** `uefi_acpi.h` has the common header and the check of a signature, `uefi_acpi.cpp` the parser,
  `uefi_acpi_tests.cpp` the tests.
- **Items:** one item per table, without children. A table with the common header has it as the item's
  header; the FACS is all body.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AcpiTable` | `AmlAcpiTable` | ACPI table, AML |
| `AcpiTable` | `DataAcpiTable` | ACPI table, Data |
| `AcpiTable` | `FacsAcpiTable` | ACPI table, FACS |

## Where it is

A table fills a raw section, or a raw file that holds no sections. Brute-force mode also finds tables inside
other data.

## Example

```
Name          Type          Subtype    Text
ACPI table    ACPI table    AML        SSDT PttSsdt
```

Its info:

```
Signature: SSDT
Revision: 01h
Checksum: B0h, valid
OEM ID: Ssdt
OEM table ID: PttSsdt
OEM revision: 00001000h
Creator ID: INTL
Creator revision: 20120913h
```

The text is the signature, and the OEM table ID when there is one, which tells the many SSDTs of an image
apart.

## Layout

The common header is 36 bytes: the signature, the length of the whole table, the revision, the checksum, the
OEM ID, the OEM table ID, the OEM revision, the creator ID and the creator revision. The fields are in
`uefi_acpi.h`.

## How it is found

The section or file is a table when:
- its first four bytes are a signature: any four capital letters, digits or `!`;
- the length in the header is the size of the section's or file's data.

Data whose length is repeated right after it, as in an NSDB store, is no table, because a table has its
revision, checksum and OEM ID there. An [FSP info header](../intel/intel_fsp_info.md), which starts with `FSPH` and its
length, is no table either.

## What is verified

The checksum: all bytes of the table add up to zero. Many tables built from C leave the checksum zero for the
installer to fill in, so a zero checksum that doesn't add up is "not set", and only a checksum other than zero
that doesn't add up is "invalid". The info names the checksum that would be valid.

## Messages

None. Firmware calculates the checksum again when it installs a table, so a wrong one in the image does no harm, and
is only in the info.

## Decisions

- **Any signature of the right characters is taken,** not a list of known ones: many tables in use are OEM
  tables whose names the specification only reserves.
- **The FACS has no header item part,** as it only shares the signature and the length with the common header.
- **Tables are movable:** nothing in the image points at the place of a table.

## Not done yet

- The fields after the common header, and the AML code, aren't decoded.

## Not known

Nothing.

## For the image builder

A table can move with its section or file. Its checksum covers the whole table, and follows a patch of the section or
new data for it if it was right before. A checksum of 0 in new data stays, as the firmware fills it in, unless the
table was right with it. A section or file that is replaced as a whole keeps the checksum it comes with, and a wrong
one is asked about.
