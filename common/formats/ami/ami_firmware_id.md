# AMI firmware ID

AMI's firmware says in this structure which firmware it is, which version of AMI's code it was built from, and when. The
setup shows some of it, and the headers of the ACPI tables repeat the IDs of the OEM.

- **Code:** `ami_firmware_id.h` has the structures, `ami_firmware_id.cpp` the parser, `ami_firmware_id_tests.cpp` the
  tests.
- **Items:** one for the firmware ID.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AmiFirmwareId` | | AMI firmware ID, with the tag of the BIOS as text |

## Where it is

In a raw section of the file 3FD1D3A2-99F7-420B-BC69-8BB1D492A332. Some vendors put a version of their own in front of
it, and in old images debug data of the build can be there.

Older firmware has it only inside of its modules, as version 1. Program code isn't searched for it.

## Example

```
Name              Type              Text
AMI firmware ID   AMI firmware ID   BOARD012

Version: 4
BIOS tag: BOARD012
GUID: B5C59087-FEAC-4B41-9D80-790BA5AA070F
Core version: 05.14
Project version: 00.07
Build time: 2016-05-18 21:09:46
ACPI OEM ID: ALASKA
ACPI OEM table ID: A M I
Windows product key: not set
```

## Layout

The header is the same in all versions:

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | signature `$FID` |
| 4 | 1 | version of the structure |
| 5 | 2 | size of the structure |
| 7 | 9 | tag of the BIOS, which names the board or the platform |
| 10h | 10h | GUID of the firmware project |
| 20h | 3 and 3 | major and minor version of AMI's core |
| 26h | 3 and 3 | major and minor version of the project |

The versions are digits that end with a zero, unless they fill their field. What follows depends on the version and the
size:

| Version | Size | Vendor's version, 19 | Build time, 7 | ACPI IDs, 16 | License, 53 | Zeros |
|---------|------|------|------|------|------|------|
| 2 | 51 | | yes | | | |
| 3 | 67 | | yes | yes | | |
| 3 | 70 | yes | yes | | | |
| 4 | 120 | | yes | yes | yes | |
| 4 | 136 | | yes | yes | yes | 16 |
| 5 | 121 | | yes | yes | yes | 1 |

- **Build time:** year in 2 bytes, then month, day, hour, minute and second in one byte each.
- **GUID:** a vendor sets one for each project. B5C59087-FEAC-4B41-9D80-790BA5AA070F is the default, which many different
  boards kept.
- **ACPI IDs:** the number of a sign-on string, which is always FFFFh, the ID of the OEM in 6 characters, and the OEM's ID of
  the tables in 8.
- **License:** the size of the data in 4 bytes, always 49, and the data of Microsoft's MSDM table, which end with a
  Windows product key of 29 characters. Without a key, all bytes behind the size are FFh.

## How it is found

By its signature at any offset of a raw area, with a version and a size that belong together.

## What is verified

Nothing. The structure has no checksum.

## Messages

None.

## Not known

- What the zeros at the end of two of the kinds are for.
