# CBFS

The file system of coreboot images. It holds the stages of coreboot, the payload they start, and the firmware and the
settings they need.

- **Code:** `coreboot_cbfs.h` has the structures with all their fields, `coreboot_cbfs.cpp` the parser,
  `coreboot_cbfs_tests.cpp` the tests.
- **Items:** a file system with an item for each file. What is found in the data of a file is below it, unpacked first if
  need be. A payload has an item for each of its segments that has data.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `CbfsFileSystem` |  | CBFS |
| `CbfsFile` | the type of the file, as its header has it | CBFS file |
| `CbfsPayloadSegment` | `CodeCbfsPayloadSegment`, `DataCbfsPayloadSegment`, `UnknownCbfsPayloadSegment` | CBFS payload segment |

The subtype is the lowest byte of the type, except for the three `CBFS_SUBTYPE_` values.

## Where it is

In areas of the [flash map](coreboot_flash_map.md), such as `COREBOOT`, `FW_MAIN_A` and `RW_LEGACY`. One image can have
several, and the text of each is the name of its area. A file system ends with its area, also when files of the next one
follow right behind it. Older images have no flash map, and their file system ends at the end of the flash.

## Example

```
Name              Type       Subtype      Text
CBFS              CBFS                    COREBOOT
  CBFS file       CBFS file  Stage        fallback/romstage
  CBFS file       CBFS file  Microcode    cpu_microcode_blob.bin
  CBFS file       CBFS file  Empty
  CBFS file       CBFS file  Payload      fallback/payload
    CBFS payload segment     CBFS payload segment  Code
```

The info of a file:

```
File name: fallback/romstage
File type: 11h
SHA256 data hash: valid
Load address: FEF80000h
Entry point: FEF8000Ch
Memory size: 10D10h (68880)
```

## Layout

All numbers have their highest byte first. A file is:

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `CBFS_FILE_HEADER` (24 bytes) | signature `LARCHIVE`, size of the data, type, offsets of the attributes and the data |
| 24 | text | the name, up to a zero |
| attributes offset | `CBFS_ATTRIBUTE` (8 bytes) and its data, for each attribute | compression, hash, place and alignment, addresses of a stage |
| data offset | data | |

The data of some files start with a header of their own, which the item shows as a part of its header:

| File type | Structure | What |
|-----------|-----------|------|
| Stage (old) | `CBFS_OLD_STAGE_HEADER` (28 bytes) | compression, entry point, address, sizes; the lowest byte first |
| Payload | `CBFS_PAYLOAD_SEGMENT` (28 bytes), for each segment | type, compression, address, place and sizes; the segment with the entry point is the last one |

The file of the type `CBFS_FILE_MASTER_HEADER` holds only the `CBFS_MASTER_HEADER` (32 bytes): version, sizes of the flash and
the boot block, alignment, the place of the first file. Newer tools write 4 as the size of the boot block.

A boot block ends with the instruction the processor starts with, 16 bytes before its end, and the address of the master header in
its last four bytes, with the lowest byte first. The address of the [FIT](../intel/intel_fit.md), where there is one, is 64 bytes
before the end.

The program that starts first can hold a hash over the headers of all files, `CBFS_HEADERS_HASH` (12 bytes) with the hash
behind it: the signature `AD 4D 64 74 48 73 68 15`, the algorithm, and the SHA-256 hash. Right behind that is the hash of the
[flash map](coreboot_flash_map.md), of the same kind and without an algorithm of its own. With both nothing has to be read before
it is verified. On platforms where another processor starts first, it lies in the program of that one.

The next file starts at the next boundary of 64 bytes, counted from the start of the file system. Free space is a file too, of
the type `CBFS_FILE_EMPTY`. Nothing gives the number of files or the size of the file system.

## How it is found

By `CBFS_FILE_SIGNATURE` at any offset of a raw area. The tools that write the file system hold the signature too. So the data and
the attributes have to lie in the area, and the name has to be text that ends with a zero.

## What is verified

- **The SHA-256 hash of the data of a file**, where an attribute holds one. Files that a later step of the build fills in,
  such as the manifests of Boot Guard, can keep the hash of the zeros they held before. Such a hash is "not verified".
- **The hash over the headers**, where the image has one. It covers the header, the name and the attributes of each file that
  isn't empty or deleted, one behind the other in the order of the files. With the hashes in the attributes it covers the data
  too.
- **The checksum in the header of an LZ4 stream**. Data with a wrong one are unpacked nevertheless, as coreboot skips it.
- **The hash of the flash map** behind that one. It covers the header of the map and all its areas. Bytes that are all the same
  stand for no hash.

In images with verified boot, a [block of its own](coreboot_vboot.md) signs all files of an area.

## Messages

| Number | Level | Message | Cause |
|--------|-------|---------|-------|
| CBFS-001 | error | Hash of the CBFS file is invalid | the data doesn't have the hash in the attribute |
| CBFS-002 | error | ... can't be unpacked | damaged data of a file or of a segment of a payload |
| CBFS-003 | error | Hash of the CBFS headers is invalid | a header, a name or an attribute changed, or a file is new or gone |
| CBFS-004 | error | Hash of the flash map is invalid | the map changed |
| CBFS-005 | warning | Checksum of the LZ4 header is invalid | the header of packed data changed, which firmware doesn't notice |

## Decisions

- **The addresses of the image** come from the boot block: its end is at 4 GB when its last four bytes lead to the master header
  that way, and nothing follows it in its region. A volume top file in such an image belongs to an FSP and says nothing about
  the flash. On platforms where another processor loads the boot block, it lies elsewhere in its region, and the image
  has no addresses.
- **Volumes linked for another address** give no warning, as coreboot copies them to memory and relocates them there.
- **Bytes between two files** are the tail of the first one, also when they hold what is left of older contents.
- **What unpacks to too much** stays packed, with the message RAW-008. Real images hold dozens of packed files, so the size
  they unpack to counts, not their number.
- **A payload whose segments aren't in the order of their data** is searched as a whole.
- **Which files the hash over the headers is for** isn't stated. It is the file system whose headers have this hash. If there is
  none, the hash is shown as wrong for the files of the area `COREBOOT`, which no update changes, or else for those around it.
- **Of several flash maps** the hash is that of the one it fits, or else of the first.
- **Only the first hash attribute of a file is verified**, as a file has one. Another one is "not verified, the file has
  another one".
- **At most 16 hashes over the file headers of an image are verified,** as damaged data must not take forever. The
  item with the next one says "the image has too many of them", for all others. The hashes are compared with the headers
  of the first 16 file systems. In an image with more of them, a hash that fits none is "not verified, the image has too
  many file systems".

## Not done yet

- **In an AMD image** the data of the PSP lie in files of the CBFS. When one of these data reaches past the plain data of a
  file, or into its header, their items cut the file system into parts.

## Not known

Nothing.

## For the image builder

Data packed with LZMA, LZ4 or Zstandard are packed again after a change in them, and the sizes in the header, the attributes, the
header of a stage or the segments of a payload follow. The hash attribute is calculated with the file, and the hash over the
headers at the end, over the headers that the new image has. The hash of the flash map follows a change in the map. Coreboot
only has room for LZMA streams with `lc + lp` of 3 at most.

- **A file that gets smaller** leaves an empty file behind it, where 64 bytes or more are free.
- **One that lacks room** takes an empty file behind it, moves into another one of its file system, or fails. That can be one
  behind the items that cut the file system, as the headers lead there.
- **A file stays** when an attribute gives it a place, an alignment or padding, when its data aren't packed, as they can be used
  where they lie, or when another file has the same name, as coreboot takes the first one.
- **An empty file** has a header of `CBFS_EMPTY_FILE_SIZE` bytes, no name, and `FFh` behind that. Putting one in the place of a
  file removes that file.
- **A stage packed with LZ4** is [unpacked over itself](../../compression/lz4.md#in-place) in the memory that its header gives it. A build
  fails when the new stream needs more of it. Files of other types and the segments of a payload are unpacked from where they lie.
- **New packed data,** alone or in a whole new file, have to be data that coreboot unpacks: they fit into the memory that the header states,
  the blocks of an LZ4 stream don't refer to each other, an LZMA stream has `lc + lp` of 3 at most, and a
  [Zstandard](../../compression/zstandard.md) stream needs no dictionary and has nothing behind its end. A build fails otherwise, unless the
  old data are packed like the new ones, as the firmware has another unpacker then.
- **Not possible yet** are new files other than in the place of an old one.

A signature of [verified boot](coreboot_vboot.md) over the files breaks with any change, which is asked about.
