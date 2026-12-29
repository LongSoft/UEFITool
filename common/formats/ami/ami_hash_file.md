# AMI hash files

Files with SHA-256 hashes of parts of the image, which AMI's firmware verifies before it runs the code in them.

- **Code:** `ami_hash_file.h` has the structures, `ami_hash_file.cpp` the parser and the check, `ami_hash_file_tests.cpp` the
  tests. What such checks share is in `../../protectedranges.h`.
- **Items:** none of its own. The file in the volume gets a text, and the hashes are in the Security tab.

| Text of the file | When |
|------------------|------|
| AMI v1 protected ranges hash file | 36 bytes |
| AMI v2 protected ranges hash file | 80 bytes |
| AMI v3 protected ranges hash file | 112 bytes, or 80 in the short form |
| AMI protected ranges hash file, not filled in | FFh bytes only |

## Where it is

In the raw section of a file with one of three GUIDs:

| GUID | For |
|------|-----|
| CBC91F44-A4BC-4A5B-8696-703451D0B053 | the main volume, in all versions |
| 98DB68E0-5AB6-4A48-80C8-EAC6C51180FC | another volume, version 2 |
| E869E15D-9A95-433E-88AA-ECF0962D21D2 | another volume, version 2 |

## Example

Version 3 in the Security tab:

```
AMI v3 protected ranges hash file found at base 01F9D738h
Protected ranges:
FV base segment 0 address: FF091000h, Size: A4h
FV base segment 1 address: FF0920A4h, Size: 4D535Ch
FV base segment 2 address: 00000000h, Size: 0h
Nested FV base address: 00000000h, Size: 0h
Hash (SHA256): 4D50435FE6B1CC77D1CDA55F6AE82E5EBB712D6B02930128A947DCEEEA1EC38E
```

## Layout

| Structure | What |
|-----------|------|
| `AMI_HASH_FILE_V1` | a hash and the size of the range |
| `AMI_HASH_FILE_V2` | two ranges, each with a hash, an address and a size |
| `AMI_HASH_FILE_V3` | one hash for up to four ranges, with their addresses and sizes |

- **Version 1** has no address. The range starts with the outermost volume that holds the DXE core, and covers its files
  up to the next multiple of 400h.
- **Version 2** mostly has a volume as its first range, from its start or a place in it to one behind its last file: the
  end of the file, counted from the start of the volume, is rounded up to the next multiple of 200h, and 200h more follow. So a file that ends at 70FF09h gives a range of 710200h
  bytes. The free space behind it isn't covered. Volumes with the reset vector have ranges that end elsewhere.
- **The short form of version 3** ends after the first 16 reserved bytes, which are FFh.

An image can hold the BIOS or its boot block twice, each with a file of its own, and the addresses in both are the same. A
range is the one in the copy with the file if it begins closer to the end of that copy than the next copy ends behind it.
Any other range is the one in the main BIOS.

## How it is found

By the GUID of the file, and the version by the size. A file of 80 bytes has version 3 if it ends in FFh bytes, and the
second address is 0 or above the first.

## What is verified

The hash of each range of the first `MAX_VERIFIED_HASH_FILES` (64) hash files of an image, those of Phoenix included,
once the addresses of the image are known. The ranges of version 3 are hashed together. A range
with the size 0 or FFFFFFFFh, or with the address FFFFFFFFh, isn't used.

A range of version 1 or 2 that lies only partly in the image is not verified, and the part that is there is marked as
such. If no part of it is there, the hash is listed without a range.

## Messages

| Number | Meaning |
|--------|---------|
| AMI-002 | the size is the one of no version |
| RANGE-001 | a range lies outside of the image, such as in a chip that isn't in it |
| RANGE-008, RANGE-009 | the volume of the DXE core isn't in the image, and version 1 can't be verified |
| RANGE-010, RANGE-011, RANGE-012 | the range was changed after the hash was made |
| RANGE-017 | the addresses of the image aren't known |

The numbers are listed in `../../messages.md`, as all formats with protected ranges share their letters.

## Decisions

- **A range outside of the image makes version 3 unverified, not invalid.** The hash covers bytes that aren't there.
- **The range of the boot block's backup is no error in version 2.** It has the size of the boot block's range and another
  address, mostly a lower one. In one hash file the boot block's range comes first, and the firmware checks only that one. The
  firmware seems to keep the backup only during an update, so other data can stand there. When the hash of the
  boot block is valid, the info of the hash file says that the backup isn't in the image, or that its hash is invalid if a
  volume starts there.
- **The same holds for the hash file in that backup, in version 3.** A wrong hash there is no error if the file of the
  boot block has a valid one over the same ranges, or over these and more behind them. Its info says so.
- **A wrong hash of version 3 isn't verified if one of its ranges ends amid another volume.** Some boards state a range
  that is longer than its volume, and it isn't known what was hashed. A valid hash over such a range counts.
- **A hash of version 2 that only a signed [hashed ROM layout](ami_hashed_rom_layout.md) in its range makes wrong is no
  error.** The layout went into the range after the hash was made, and its own hashes prove all the rest of the range. The
  info of the hash file says so, and the hash counts as not verified.
- **A wrong hash of version 1 says where the files of the volume end**, if that isn't the end of the range. Such a volume was
  changed after the hash was made.

## Not done yet

The hashes are only shown in the Security tab.

## Not known

The reserved bytes of version 3.

## For the image builder

In versions 2 and 3 the hash of a range is calculated anew after a change in it, as long as nothing signed covers the
file or its place in the other copy of the boot block. Version 3 has one hash over all ranges. The hash of version 1
stays, as something signed covers it in the images that have one. New data for the file itself keep the hashes they come
with.

**A range of version 2 grows with the files of its volume** (`endOfAmiHashedVolume`). A file behind it would be one that the
firmware runs without a hash over it, which is refused. So where the range ended as AMI's tool puts it, it ends there again
behind the new last file, and its size in the hash file follows. It never shrinks, so that what it covered stays covered. A
range that ended elsewhere keeps its size, because nothing tells how its end was chosen.
