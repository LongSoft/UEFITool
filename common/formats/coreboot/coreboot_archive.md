# Coreboot archive

Files with names, one behind the other (tag `CBAR`). Coreboot images keep the pictures of their start screens in them.

- **Code:** `coreboot_archive.h` has the structures with all their fields, `coreboot_archive.cpp` the parser,
  `coreboot_archive_tests.cpp` the tests.
- **Items:** an archive with an item for each file that has data. What is found in a file, such as a picture, is
  below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `CorebootArchive` |  | Coreboot archive |
| `CorebootArchiveFile` |  | Coreboot archive file |

## Where it is

In [CBFS](coreboot_cbfs.md) files, most of them packed: one for each language, and others for the font and the pictures without
text.

## Example

```
Name              Type                   Text
CBFS file         CBFS file              locale_de.bin
  Coreboot archive  Coreboot archive
    Archive file      Coreboot archive file  language.bmp
      BMP picture       Picture                164 x 23
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `COREBOOT_ARCHIVE_HEADER` (16 bytes) | signature, version, size of the archive, number of files |
| 16 | `COREBOOT_ARCHIVE_ENTRY` (40 bytes), for each file | name, offset from the start of the archive, size |
| behind the last entry | the files | in the order of the entries |

## How it is found

By `COREBOOT_ARCHIVE_SIGNATURE` at any offset of a raw area. The version has to be 0, the names have to be printable and
to end with a zero, and the files have to fill the archive without gaps.

## What is verified

Nothing. The archive has no checksum. The [hash of its CBFS file](coreboot_cbfs.md), where there is one, covers it.

## Messages

None.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

A file of another size moves all files behind it, and its entry, theirs and the size in the header change with it.
