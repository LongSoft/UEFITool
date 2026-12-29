# Phoenix hash files

A file with the hashes of parts of the flash, which Phoenix SecureCore firmware verifies before it runs the code in them.

- **Code:** `phoenix_hash_file.h` has the structures, `phoenix_hash_file.cpp` the parser and the check,
  `phoenix_hash_file_tests.cpp` the tests. What such checks share is in `../../protectedranges.h`.
- **Items:** none of its own. The file in the volume gets the text "Phoenix protected ranges hash file", and the hashes are
  in the Security tab.

## Where it is

In a volume, as the body of the raw file 389CC6F2-1EA8-467B-AB8A-78E769AE2A15.

## Example

```
Phoenix hash file found at base 00F80378h
Hash algorithm: SHA-256
Protected ranges:
Relative offset: 00340000h Size: 430000h
Hash: 53011F3CF307247D4431A8E6A47548F0381BD600E650207321DC86885BE761A3
Relative offset: 00770000h Size: 1F0000h
Hash: 61CA607E12A700B521EBF1103FAF945B24A64E9565F924492D5D782594035013
```

## Layout

| Structure | What |
|-----------|------|
| `PHOENIX_HASH_FILE_HEADER` | the tag `$HASHTBL` and the number of entries |
| `PHOENIX_HASH_FILE_ENTRY_SHA256` | hash, offset and size of a range |
| `PHOENIX_HASH_FILE_ENTRY_SHA384` | the same with a longer hash |

Offsets count from the start of the flash image, which isn't always the start of the opened image:
- the size of the flash image is the end of the last area in its flash map (see [phoenix_flash_map.md](phoenix_flash_map.md));
- it ends with the last volume top file of the image, the BIOS region or the raw file that holds it, or with that
  item if there is no such file.

An image can hold two flash images, or the boot block twice, each with a table of its own. A range is the one in the copy
with the table if it begins closer to the end of that copy than the next copy ends behind it. A copy has nothing farther
away from its end, so any other range is the one in the main BIOS.

A chip can hold the areas of the flash in another order than the flash map. The map also has an entry for the volume with the
file, and the distance between the two places of this volume is that of the ranges too. The map doesn't tell which of its
entries of the right size it is. So when none of the ranges is a whole volume where it should be, all these entries are
tried. If only one of them makes every range a whole volume, the ranges are there. The hashes have no say in this: a changed
range stays invalid, whatever copies the image has.

## How it is found

By the GUID of the file. Nothing in it tells the algorithm: the entries are read with both hash sizes, and the right one is
where the ranges of all used entries lie in the image.

## What is verified

The hash of each range of the first `MAX_VERIFIED_HASH_FILES` (64) hash files of an image, those of AMI included. The
ranges share the limit of hashed bytes with all other protected ranges, and the message RANGE-021 tells when it is
reached.

## Messages

| Number | Meaning |
|--------|---------|
| PHX-001 | the header of the file states only the size of the table, and the file is longer |
| PHX-002 | the entries don't fit into the file |
| PHX-003 | the hash size isn't clear, and no range is verified |
| RANGE-001 | a range lies outside of the image, such as in a part that was cut off |
| RANGE-013 | the range was changed after the hash was made, or the hash is the one of blank bytes |

The numbers are listed in `../../messages.md`, as Phoenix's smaller formats share their letters.

## Decisions

- **A file whose header states only the size of its table gets the bytes behind it.** They are the end of the table, and
  zeros up to the free space of the volume, as files can have more room than their table needs.
- **A range listed twice, the second time with the hash of blank bytes, is valid.** The first entry proves it. The second
  hash was made before the data was there, so it gets no message and no record. The Security tab still lists it.
- **Flash maps that disagree on the size aren't used.** The offsets then count from the first volume of the item that holds
  the flash image: the image, the BIOS region or the raw file.
- **Without any flash map,** the parser counts from the first volume of the innermost such item too. Whether there are such
  images isn't known.

## Not done yet

The hashes are only shown in the Security tab.

## Not known

Why some files list a range twice.

## For the image builder

The hash of a range is calculated anew after a change in it, as long as nothing signed covers the file or its place in the
other copy of the boot block. The checksum of the file follows, and a header that states only the size of the table goes on
doing so. New data for the file itself keep the hashes they come with.
