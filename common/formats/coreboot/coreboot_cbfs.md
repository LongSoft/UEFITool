# CBFS

The file system of coreboot images. It holds the stages of coreboot, the payload they start, and the firmware and the
settings they need.

- **Code:** `coreboot_cbfs.h` has the structures with all their fields, `coreboot_cbfs.cpp` the parser,
  `coreboot_cbfs_tests.cpp` the tests.
- **Items:** a file system with an item for each file. What is found in the data of a file is below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `CbfsFileSystem` |  | CBFS |
| `CbfsFile` | the type of the file, as its header has it | CBFS file |

The subtype is the lowest byte of the type, except for the three `CBFS_SUBTYPE_` values.

## Where it is

In areas of the [flash map](coreboot_flash_map.md), such as `COREBOOT`, `FW_MAIN_A` and `RW_LEGACY`. One image can have
several. Older images have no flash map, and their file system ends at the end of the flash.

## Example

```
Name              Type       Subtype      Text
CBFS              CBFS
  CBFS file       CBFS file  Stage        fallback/romstage
  CBFS file       CBFS file  Microcode    cpu_microcode_blob.bin
  CBFS file       CBFS file  Empty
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

The next file starts at the next boundary of 64 bytes, counted from the start of the file system. Free space is a file too, of
the type `CBFS_FILE_EMPTY`. Nothing gives the number of files or the size of the file system.

## How it is found

By `CBFS_FILE_SIGNATURE` at any offset of a raw area. The tools that write the file system hold the signature too. So the data and
the attributes have to lie in the area, and the name has to be text that ends with a zero.

## What is verified

The SHA-256 hash of the data of a file, where an attribute holds one. The header, the name and the attributes are in no
hash.

## Messages

| Number | Level | Message | Cause |
|--------|-------|---------|-------|
| CBFS-001 | error | Hash of the CBFS file is invalid | the data doesn't have the hash in the attribute |

## Decisions

- **Bytes between two files** are the tail of the first one, also when they hold what is left of older contents.

## Not done yet

- Packed files and the segments of payloads aren't unpacked.
- The master header and the headers in front of older stages aren't decoded.
- In an AMD image the items of the PSP directories cut the file system into parts, as they lie in one of its files.

## Not known

Nothing.

## For the image builder

A file can move when neither an attribute nor the code in it gives its place. Files in front of it, or an empty one, take
the space. The hash attribute has to match new data.
