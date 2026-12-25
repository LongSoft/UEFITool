# CSE file system

The file system in which the CSE keeps its settings and state, in the data partition `MFS` of an ME region.

- **Code:** `intel_cse_fs.h` has the layouts, `intel_cse_fs.cpp` the parser, `intel_cse_fs_tests.cpp` the tests.
  `verifyCseDefaultFiles` in `intel_cpd_hashes.cpp` verifies the hash of the default files.
- **Items:** one item for the file system, with a child for each file that isn't empty.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `CseFileSystem` |  | CSE file system |
| `CseFile` |  | CSE file, "File" and its number, with what is known of its contents as text |

## Where it is

In the partition `MFS` of the [partition table](intel_fpt.md), and in `FDCR` of some newer firmware. Both are data
partitions.

## Example

```
Name              Type              Text
CSE file system   CSE file system
  File 6          CSE file          Default files
  File 7          CSE file          Vendor files
  File 8          CSE file
```

The info of the file system and of the first file:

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
Default files hash: valid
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

## How it is found

By the signature of its pages at page boundaries of an FPT partition that isn't a code partition, and by the signature of
the volume header in the first system chunk.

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

- The names and places of the single files in the default and the vendor files aren't shown.
- The backup of the file system in the partition `MFSB` of some servers has another format, with that tag.

## Not known

- Why some images have a file 6 with another hash than the manifest. An update that changes the code partitions and keeps
  the file system would explain it.
- What the default files hash covers in images whose file system has no file 6.
- What the other files hold.

## For the image builder

- A changed file needs the checksums of its chunks, and one with another number of chunks the table.
- The CSE writes to the file system while the platform runs, so it can differ from the one of a vendor's image.
