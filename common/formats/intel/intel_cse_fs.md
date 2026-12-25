# CSE file system

The file system in which the CSE keeps its settings and state, in the data partition `MFS` of an ME region.

- **Code:** `intel_cse_fs.h` has the layouts, `intel_cse_fs.cpp` the parser, `intel_cse_fs_tests.cpp` the tests.
  `verifyCseDefaultFiles` in `intel_cpd_hashes.cpp` verifies the hash of the default files.
- **Items:** one item for the file system, with a child for each file that isn't empty. The default and the vendor files are
  lists of files. The table of a list is its header, and it has a child for each file in it that isn't empty.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `CseFileSystem` |  | CSE file system |
| `CseFile` |  | CSE file, "File" and its number, with what is known of its contents as text |
| `CseFile` |  | CSE file, the name of a default or vendor file with its path as text, or its number |

## Where it is

In the partition `MFS` of the [partition table](intel_fpt.md), and in `FDCR` of some newer firmware. Both are data
partitions.

## Example

```
Name              Type              Text
CSE file system   CSE file system
  File 6          CSE file          Default files
    fuse_ip_base  CSE file          .../bup/bup_sku/fuse_ip_base
    mbp           CSE file          .../bup/ct/mbp
  File 7          CSE file          Vendor files
    mbp           CSE file          .../bup/ct/mbp
  File 8          CSE file
```

All paths begin with the folder `home`, which the dots stand for here.

The info of the file system, of the first file, and of a file in it:

```
Version: 1h
Volume size: 5CD00h (380160)
Page count: 50
System pages: 6
Data pages: 43
File count: 96
```

```
File number: 6
Contents: Default files
File count: 119
Empty files: 25
Default files hash: valid
```

```
Path: .../bup/ct/mbp
Mode: 1A0h
Owner: 3h
Group: CEh
Options: 0001h (set by the vendor)
```

## Layout

The partition is a row of pages of 2000h bytes. One of them is blank, so that a page can be moved before it is erased.

| Offset | Page | What |
|--------|------|------|
| 0 | both | `CSE_FS_PAGE_HEADER`: signature AA557887h, sequence number, erase count, first chunk, checksum |
| 12h | system page | 121 numbers of 2 bytes, for 120 chunks and the end of the list |
| 104h | system page | 120 chunks |
| 12h | data page | 122 bytes, 0 for a chunk in use |
| 8Ch | data page | 122 chunks |

A chunk (`CSE_FS_CHUNK`) has 40h bytes of data and a CRC-16 (polynomial 1021h, start value FFFFh) of the data and the
chunk's number. The chunks of a data page have numbers that follow each other, from the first chunk in its header on.
Those of a system page have the numbers of its list, where each is XORed with a CRC of 14 bits of the one before it, and
7FFFh ends the list.

The system chunks, in the order of their numbers, hold the `CSE_FS_VOLUME_HEADER` and a table of 2-byte entries. The
first ones are for the files, by their number, and those behind them for the data chunks:

| Entry | What |
|-------|------|
| 0, FFFFh | no file |
| FFFEh | an empty file |
| 1 to 40h | this is the last chunk of the file, with so many bytes |
| other | the index of the entry of the next chunk, or of the file's first one |

### Default and vendor files

Files 6 and 7 are lists of files. A list has the number of its records in 4 bytes, the records, and the data of all files
in the order of the records, without gaps. There are two kinds of records:

| Offset | `CSE_FS_NAMED_RECORD` (28 bytes) | Offset | `CSE_FS_NUMBERED_RECORD` (12 bytes), in newer firmware |
|--------|------|--------|------|
| 0 | name, 12 bytes | 0 | number of the file |
| 0Eh | mode | 4 | offset of the data from the start of the list |
| 10h | options | 8 | size |
| 12h | size | 0Ah | options |
| 14h | owner and group, 2 bytes each | | |
| 18h | offset of the data from the start of the list | | |

- **Folders:** a record whose mode has the bit 1000h is a folder. The records behind it are in it, up to a folder with the
  name `..`.
- **Options:** the lowest bit is set in every record of the vendor files, and for those of the default files that the vendor
  can set.

## How it is found

By the signature of its pages at page boundaries of an FPT partition that isn't a code partition, and by the signature of
the volume header in the first system chunk.

The kind of records isn't marked. A list has to fit one of them as a whole: with printable names, with the data of each file
where those of the one before it end, the last ones at the end of the list, and with all folders closed. If it fits none,
the file is shown without children.

## What is verified

- **The checksum of each page header**, a CRC-8 (polynomial 7, start value 1) of the first 16 bytes.
- **The checksum of each chunk** the table leads to. A chunk of zeros with a zero checksum is one that a file reserves
  without writing it.
- **The default files hash** in the [manifest](intel_me_manifest.md) of a code partition without the module `intl.cfg`.
  It covers file 6. A file that no manifest has the hash of is not verified.

The result isn't recorded for the Security tab, because records are about bytes of the image that follow each other, and
the chunks of a file lie apart.

## Messages

| Number | Level | Message | Where |
|---|---|---|---|
| CSEFS-001 | warning | CSE file system chunks with a wrong checksum: ... | file system |
| CSEFS-002 | warning | CSE file system files that can't be read: ..., the first has the number ... | file system |
| CSEFS-003 | warning | CSE file system pages with a wrong header checksum: ... | file system |

## Decisions

- **The offset of a file is the one in the data of all files**, one behind the other in the order of their numbers,
  because its chunks lie apart in the image.
- **The contents of files aren't shown in the info.** They can be secrets or settings of one machine.

## Not done yet

- The backup of the file system in the partition `MFSB` of some servers has another format, with that tag.

## Not known

- Why some images have a file 6 with another hash than the manifest. An update that changes the code partitions and keeps
  the file system would explain it.
- What the default files hash covers in images whose file system has no file 6.
- What the other files hold.
- The names of the files that have only a number, and what the other options and the bits of the mode mean.

## For the image builder

- A changed file needs the checksums of its chunks, and one with another number of chunks the table.
- The CSE writes to the file system while the platform runs, so it can differ from the one of a vendor's image.
