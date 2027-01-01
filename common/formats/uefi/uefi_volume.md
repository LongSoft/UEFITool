# Firmware volumes

The containers of UEFI firmware: a header that names the file system of the volume, then its files. The volume is
the unit the firmware's code finds its drivers in. The same header also marks volumes of NVRAM stores and Apple's
microcode volumes.

- **Code:** `uefi_volume.h` has the structures, GUIDs and message numbers, `uefi_volume.cpp` the parser,
  `uefi_volume_tests.cpp` the tests. The entries of the extended header are a format of their own,
  [volume entries](uefi_volume_entry.md), and so are the [files](uefi_file.md) of the volume.
- **Items:** one for the volume, with its files, the free space behind them and any data that isn't a file below
  it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `Volume` | `Ffs2Volume` | FFSv2 |
| `Volume` | `Ffs3Volume` | FFSv3 |
| `Volume` | `NvramVolume` | NVRAM |
| `Volume` | `AppleMicrocodeVolume` | Apple microcode |
| `Volume` | `UnknownVolume` | Unknown |
| `FreeSpace` | | Volume free space |

Phoenix volumes are parsed by [their own parser](../phoenix/phoenix_volume.md).

## Where it is

In the BIOS region of an Intel image, in the BIOS areas of an AMD image, in a UEFI image, and in volume image
sections of files, which nest volumes in compressed data. A raw area is searched for volume headers.

## Example

```
Name                                   Type      Subtype
8C8CE578-8A3D-4F1C-9935-896185C32DD3   Volume    FFSv2
    ...                                File      DXE driver
    Volume free space                  Free space
```

The info of the volume, after its sizes:

```
Zero vector:
00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 00
File system GUID: 8C8CE578-8A3D-4F1C-9935-896185C32DD3
Revision: 2
Attributes: 0004FEFFh
Erase polarity: 1
Checksum: DD3Fh, valid
Number of blocks: 900h (2304), valid
Block size: 1000h (4096), valid
```

## Layout

The header, 38h bytes, then the block map:

| Offset | Size | Field |
|--------|------|-------|
| 0 | 16 | the zero vector: Apple keeps a CRC32 of the body at 8 and the used size at 0Ch |
| 10h | 16 | the GUID of the file system |
| 20h | 8 | the size of the volume |
| 28h | 4 | the signature `_FVH` |
| 2Ch | 4 | attributes: bit 11 the erase polarity; in revision 2 bits 16 to 20 the alignment as a power of two, and bit 31 weak alignment |
| 30h | 2 | the length of the header, block map included |
| 32h | 2 | the checksum: the header sums to 0 as 16-bit words |
| 34h | 2 | the offset of the extended header, or 0 |
| 36h | 1 | reserved |
| 37h | 1 | the revision, 1 or 2 |
| 38h | 8 each | the block map: the number of blocks and their length, up to an entry of zeros |

The extended header, at its offset, holds the GUID of the volume, its size, and [entries](uefi_volume_entry.md).
The files start at the end of the header, or of the extended header, aligned to 8 bytes.

## How it is found

By the signature `_FVH` at 28h, in raw areas, with a revision of 1 or 2 and a block map that ends in the data. A
header that is longer than 48h bytes with no block in its map is no volume, but a damaged copy of a header. The
16 bytes in front of the GUID can hold anything, also the start of a picture or of another format. With a right
header checksum the bytes are a volume all the same. The file system GUID decides what the volume holds:

- FFSv2: 7A9354D9-0468-444A-81CE-0BF617D890DF and 8C8CE578-8A3D-4F1C-9935-896185C32DD3, and the GUIDs vendors use
  for the same file system (`FFSv2Volumes` in `uefi_volume.cpp`).
- FFSv3: 5473C07A-3DCB-4DCA-BD6F-1E9689E7349A (`FFSv3Volumes`).
- NVRAM: the GUIDs of NVRAM volumes, and HP's file system GUID when a VSS2 store follows the header.
- Apple microcode: its own GUID, or a GUID of zeros on a volume that holds Intel microcode.

## What is verified

- The header, the first entry of its block map and the extended header lie in the data.
- The header checksum, over a header length that is at least 38h and even. HP's firmware writes the marker
  `HP BB BFR OK` and 4 more bytes over the start of one of its volumes and doesn't correct the checksum, so these
  16 bytes count as zeros. The marker is in the info.
- The size against the block map. In a map of one run, the number of blocks or their length is shown as invalid,
  with the value that would match. A volume on blocks of different sizes has a run for each, and their sizes add
  up.
- The alignment of a revision 2 volume against its address in the image, outside compressed data and unless it is
  weakly aligned. In a segment of a [Qualcomm image](../qualcomm/qualcomm_image.md) the address the segment is
  loaded to counts.
- An Apple CRC32 in the zero vector, which becomes the text AppleCRC32 when it matches.
- Files follow each other aligned to 8 bytes, and free space holds only the empty byte.
- No two valid files share a GUID, apart from pad files. One that is deleted or marked for update can stand next to
  the file that replaced it.
- The signature among the entries of the extended header (see [volume entries](uefi_volume_entry.md)).

## Messages

| Number | Level | Message |
|---|---|---|
| VOL-001 | warning | Volume size stored in header ... is cut short by ... bytes of free space |
| VOL-002 | error | Volume size stored in header ... runs into the next volume, taken as ... |
| VOL-003 | error | Volume size stored in header ... differs from calculated using block map ... |
| VOL-004 | error | Input volume size ... (...) is smaller than volume header size 40h (64) |
| VOL-005 | error | Volume header overlaps the end of data |
| VOL-006 | error | Extended volume header overlaps the end of data |
| VOL-007 | error | Input volume header length ... is smaller than volume header size |
| VOL-008 | error | Input volume header length ... is not a multiple of 2 |
| VOL-009 | warning | Unknown file system ... |
| VOL-010 | error | Volume header checksum is invalid |
| VOL-011 | warning | Alignment bits set on volume without alignment capability |
| VOL-012 | warning | Unaligned volume |
| VOL-013 | warning | Unknown volume revision ... |
| VOL-014 | warning | Non-UEFI data found in volume free space |
| VOL-016 | error | Entry of the extended volume header at ... has an invalid size |
| VOL-017 | error | RSA signature of the volume is invalid |
| VOL-018 | warning | Volume free space is filled with FFh instead of 00h, which the erase polarity asks for |
| VOL-019 | warning | Volume size stored in header ... cuts through a range of the Phoenix flash map, taken as ... |

VOL-001 to VOL-003 and VOL-019 come from the search of raw areas, which decides the size of a volume it finds. VOL-001 is
no error, as all files of the volume are there.

## Decisions

- **A volume that a flash map shows to go on** behind the end in its header has the size of the map. This takes a range in
  the [flash map](../phoenix/phoenix_flash_map.md) of Phoenix firmware, such as a variable store, that begins in the
  volume and ends behind the stated end, but inside the volume of the map. Where the sizes only differ, nothing tells
  which one is right, and the header counts. A wrong header checksum says nothing about it either. The builder copies
  the header of such a volume.
- **The alignment of revision 1 volumes** isn't verified: their alignment bits are seldom set to match.
- **Volumes in compressed data** aren't checked for alignment, because they are copied into memory before use.
- **A weakly aligned volume** can lie at any address. Its files keep their alignment only where it was linked, so
  it can't be moved.
- **Free space of FFh in a volume of erase polarity 0** breaks the rule that free space holds the byte of the erase
  polarity, but there is no data in it. It is shown as free space, with VOL-018. The builder keeps to the byte that
  is there, so that the space doesn't become a mix of both. Zeros in a volume of erase polarity 1 are data.
- **A volume of an unknown file system** keeps its body in one piece. Its GUID is what isn't known about it, so
  VOL-009 is the only message for that.
- **A volume with only a header** names an area that holds no files yet, and is kept as a volume.
- **A file that fails to parse** stays in the tree as non-UEFI data, and the volume goes on behind it.
- **A size that fits isn't enough for a file.** Data in free space can look like a header too: a record with a date and
  a number in letters has the unknown type 33h and the attribute of a large file, and its size is read from the
  letters. If the type is unknown, the header checksum is wrong and no file with a right one follows, it is non-UEFI
  data. A known type or a file behind it says that the file is only damaged, and it stays one.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

The volume record keeps the empty byte, FFS version, revision, alignment, extended header and Apple fields, and a
record keeps the used space when it matched. The GUIDs pad files use are kept per volume, as a new pad file takes
its volume's. The checksum, the block map and an Apple CRC32 follow from the new contents; a signed volume needs a
new signature (an integrity record with the range it covers).

An FFSv2 volume becomes one of FFSv3 when a file or section in it gets too large for the 3 bytes of its size:
another GUID, and the checksum that follows from it. Everything else in it stays as it is, as FFSv3 differs only in
the longer headers. The builder does that only for a volume of revision 2 with the standard GUID, and not for one
with something that FFSv3 reads in another way: a large file of FFSv2, be it an old or a new one, or a section of
FFFFFFh bytes. A volume with a SEC or PEI core keeps its version too, as the code before them finds it in ways of
its own. All PEI and DXE cores of the new image have to know the GUID of FFSv3, and the user is asked, as other
code may read the volume as well.
