# AMI BIOS Guard package

An update of AMI firmware for machines on which only BIOS Guard may write to the flash. The firmware comes in signed
blocks, each with the [script](../intel/intel_bios_guard.md) that writes its data. A list in front tells which blocks
make up which part of the firmware.

- **Code:** `ami_bios_guard_package.h` has the structures, `ami_bios_guard_package.cpp` the parser,
  `ami_bios_guard_package_tests.cpp` the tests. `common/updatepackage.*` is what the rest of the program asks about
  packages of any format.
- **Items:** one for the package, with the list as its header, and one for each part. The data of a part's blocks,
  joined, are its unpacked data, in which volumes and other items are found.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AmiBiosGuardPackage` |  | AMI BIOS Guard package |
| `AmiBiosGuardPackagePart` |  | Package part, with its name as text |

## Where it is

The package is the whole file. One inside of other data isn't looked for.

## Example

```
Name                     Type                          Text
AMI BIOS Guard package   AMI BIOS Guard package
 Package part            AMI BIOS Guard package part   NVRAM
 Package part            AMI BIOS Guard package part   FV_BB
  FFSv2 volume           Volume
```

The info of a part:

```
Name: FV_BB
Option: /B
Flags: 1h
Index: 8h
Blocks: 2
Written to: 007FE000h-007FFFFFh
Platform: AlderLake
BIOS SVN: 3h
EC SVN: FFFFFFFFh
Signature scheme: RSA-2048 with SHA256
Block signatures: valid
```

## Layout

| Offset | What |
|--------|------|
| 0 | `AMI_BIOS_GUARD_PACKAGE_HEADER` (11h bytes): the size of the header with the list, a checksum, the signature `_AMIPFAT` |
| 11h | the list as text: a title, and a line for each part. Lines end with CR LF |
| behind the list | the blocks of all parts, one behind the other in the order of the list |
| behind the blocks | blank bytes, and in some packages more firmware, such as a volume with an update of the ME |
| at the end | the signature of the file, or blank bytes in its place |

A line is `<flags> <option> <blocks> ;<name>`, with decimal numbers:

- **Flags:** 8 marks a backup: a second copy of parts that come earlier in the list. 0, 1 and 2 are seen beside it.
- **Option:** the one of the flash tool that writes this part alone.
- **Blocks:** how many blocks the part has.

The title is `AMI_BIOS_GUARD_FLASH_CONFIGURATIONS`. In newer packages `II` follows, with four hexadecimal digits for
each part: its index, which is its turn when all of them are written. Backups and boot blocks come first, variables
last, so it isn't the order in the flash.

A block is a BIOS Guard header, the script, the data and the certificate, if the block is signed. **Where it goes**
is in the script, which writes the last page first: the first number it sets a pointer to the flash to, less the
first place it sets in its data. The blocks of a part follow each other, or the place of the part isn't known.

## Checksum and signatures

- **Checksum of the header:** the sum of its bytes from the signature `_AMIPFAT` on, and 1F31h.
- **Blocks:** each is signed with the key in its own certificate, over all in front of the certificate. The info of
  the part counts those whose signature is invalid, missing or not verified. At most 1024 blocks of a file are
  verified.
- **File:** the last bytes are a signature of everything in front of them, as large as the key of the first block. It
  is made with that key and its hash algorithm, as PKCS#1 v1.5, and has its highest byte first, while the key in the
  certificate has its lowest byte first. It is the tail of the package. If that key doesn't open the last bytes, they
  stay in the body, and the signature is "not verified", because something may have been added behind it.

A valid signature says that the package is as its vendor left it. Nothing in the package tells which key a machine
accepts.

## What isn't checked

A package has no place in the flash yet, so addresses, the FIT, Boot Guard and protected ranges aren't looked at, and
nothing is said about what is missing. A dump of the flash shows all of it.

A file with the signature whose list or blocks don't fit, such as a download that was cut off, is read as an image.

## Messages

| Number | Level | Message |
|--------|-------|---------|
| PFAT-001 | warning | File has the mark of an AMI BIOS Guard package, but its header or a part doesn't fit, so it is read as an image |
| PFAT-002 | error | Header checksum of the AMI BIOS Guard package is invalid |
| PFAT-003 | error | Signatures of ... of ... blocks of the package part are invalid |
| PFAT-004 | error | Signature of the AMI BIOS Guard package is invalid |

## Not known

- what the byte at 10h means: 04h, 61h, 62h or 63h;
- what the flags 1 and 2 mean.
