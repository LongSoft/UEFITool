# Files

The files of a firmware volume: a header with the GUID that names the file, its type and its size, then its data,
which for most types is a run of [sections](uefi_section.md).

- **Code:** `uefi_file.h` has the structures, GUIDs and message numbers, `uefi_file.cpp` the parser,
  `uefi_file_tests.cpp` the tests. The names of the file types are in `uefi_file.cpp`. The [volume](uefi_volume.md)
  parser finds the files.
- **Items:** one for each file. Its subtype is the file's type, its name the GUID, or "Padding file" for a pad
  file, and its text the name a section inside gives it, or what the parser recognized in a raw file.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `File` | the type byte | Raw, Freeform, SEC core, PEI core, DXE core, PEI module, DXE driver, Combined PEI/DXE, Application, SMM module, Volume image, Combined SMM/DXE, SMM core, MM standalone module, MM standalone core, Pad |
| `FreeSpace` | | Free space, the empty start of a pad file |

## Where it is

In FFSv2 and FFSv3 volumes, one after the other, each aligned to 8 bytes. HP's backup of the boot block keeps
files without a volume around them.

## Example

```
Name                                   Type   Subtype      Text
4723931D-F8AD-45BF-AC1F-929F7BA88E7F   File   DXE driver   ValidateExtendedBiosRegionDxe
    PE32 image section                 Section PE32 image
```

The info of the file, after its sizes:

```
File GUID: 4723931D-F8AD-45BF-AC1F-929F7BA88E7F
Type: 07h
Attributes: 00h
State: F8h
Header checksum: 7Ch, valid
Data checksum: AAh, valid
```

## Layout

The header, 18h bytes:

| Offset | Size | Field |
|--------|------|-------|
| 0 | 16 | the GUID of the file |
| 10h | 1 | the header checksum |
| 11h | 1 | the data checksum, or a fixed value when the data has none |
| 12h | 1 | the type |
| 13h | 1 | attributes: 01h large file, 02h data alignment 2 (revision 2), 04h fixed, 38h data alignment, 40h checksum |
| 14h | 3 | the size, header included |
| 17h | 1 | the state, whose bits are set one after the other by writing the inverse of the empty byte to them |

A large file in an FFSv3 volume has 0 or FFFFFFh at 14h and an 8-byte size at 18h. FFSv2 volumes of revision 2 hold
large files too, with a 4-byte size at 18h. In a revision 1 volume, a file with the tail attribute (01h) ends with
2 bytes that are the complement of its checksums.

The highest bit set in the state counts:

| Bit | Shown as | State of the file |
|-----|----------|-------------------|
| 01h | header not written | its header is being written |
| 02h | data not written | the header is complete, the data aren't |
| 04h | | valid |
| 08h | marked for update | valid until a new file with its GUID is |
| 10h | deleted | replaced by a newer one or removed; its size still leads to the next file |
| 20h | header invalid | the write of the header was cut off |

Bits 40h and 80h are never written, so they tell the erase polarity. A state where they don't match that of the
volume is shown as one of the other erase polarity.

## How it is found

The volume parser reads the files of FFSv2 and FFSv3 volumes from the start of their body, up to free space, which
starts with a header's worth of the volume's empty byte.

## What is verified

- The header checksum: the header sums to 0 without the data checksum and the state.
- The data checksum: the data sums to 0 with it when the checksum attribute is set; otherwise it holds AAh
  (revision 1: 5Ah). A file without the attribute that has 5Ah in a volume of revision 2 gets a warning, as the
  tool that built it wrote the older constant, which says nothing about the data. Any other value is an error. The
  same holds for a file without data, whose sum is 00h.
- The tail of a revision 1 file.
- The alignment of the data. Data that is aligned by its place in the image is right, as the firmware reads files
  such as an ACM by their address, whatever the volume states. The same holds in a part of an update package, whose
  place is known. Other data, such as all in unpacked volumes, has to be aligned from the start of its volume, and
  the volume to at least as much as the file.
- The type is one of the PI specification.

## Messages

| Number | Level | Message |
|---|---|---|
| FILE-001 | error | File header parsing failed with invalid size |
| FILE-002 | error | File header parsing failed with error ... |
| FILE-003 | warning | Files follow each other without alignment to 8 bytes |
| FILE-004 | warning | Unexpected bytes found in file alignment area, should all be ... |
| FILE-005 | warning | File with duplicate GUID ... |
| FILE-006 | warning | Too many pad file GUIDs to keep, the rest are left out |
| FILE-007 | warning | Unaligned file |
| FILE-008 | warning | File alignment ... is greater than parent volume alignment ... |
| FILE-009 | error | Invalid file header checksum ..., should be ... |
| FILE-010 | error | Invalid file data checksum ..., should be ... |
| FILE-011 | error | Invalid file tail value ... |
| FILE-012 | warning | Unknown file type ... |
| FILE-013 | error | File with a tail is too small |
| FILE-014 | error | Data checksum attribute set for empty file |
| FILE-015 | warning | Non-UEFI data found in padding file |
| FILE-016 | warning | File has the fixed data checksum ... of revision 1 volumes, should be ... |

FILE-001 to FILE-006 come from the volume parser, which reads the files.

## Decisions

- **Files that aren't valid are parsed like the others,** and the line of their state says what they are. Firmware
  that keeps its NVRAM in two copies gives them different states as it writes to them.
- **Raw files** hold what their GUID says: AMI's ROM holes, NVAR stores and their defaults, Phoenix hash files,
  CMOS maps and key files, Insyde's key files, HP's ROM layout table. Other raw files are parsed as sections when
  they hold sections, and otherwise as an NVAR store, a PE32 or TE image, an ACPI table or a certificate, before
  their data is searched as a raw area. The image is an item in the file ([PE32 and TE images](uefi_pe.md)).
- **Files of other types** should hold sections. One whose data doesn't start with a section, such as a freeform
  file with nothing but an ACM or an NVAR store, is parsed like a raw file. If nothing known is found in it, its
  data is non-UEFI data.
- **AMI's ROM holes** are fixed in the image, as the firmware finds them by their address.
- **A pad file** is empty, or holds data behind its empty bytes: startup code at the top of the flash is shown as
  such, anything else is non-UEFI data. It often keeps the place of items the firmware finds by their address, such
  as microcode, the FIT and what it lists, so these are no reason for a message. FILE-015 comes once for a file
  with other data, on the first piece of them.
- **An encrypted volume** in a file is shown as encrypted data, with its size.
- **Files that aren't aligned** to 8 bytes, as in older Phoenix firmware, are read where they are, with one warning
  for the volume.
- **The bytes between files** aren't covered by the specification, which only places the next header at the next
  8-byte boundary. Volumes are filled with the empty byte before the files are placed, so any other value was
  written on purpose or by mistake, and gets a warning (FILE-004).

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

The file record keeps the empty byte and the GUID; a fixed file has a pin. The checksums and a tail follow from the
new contents. The alignment bytes behind a file are kept with it.

A file too large for the 3 bytes of its size gets the longer header with the large file attribute, which adds 8
bytes. Only FFSv3 has it, so an FFSv2 volume becomes one of FFSv3. A file that gets small enough again takes the
shorter header, and a new one with the longer header keeps it. A volume with a large file in the form of FFSv2
never changes its version, as FFSv3 reads such a header in another way.
