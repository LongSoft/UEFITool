# HP boot block

HP's signed backup of the boot block, or a block that only holds the signature of the boot block.

- **Code:** `hp_boot_block.h` has the structure with all its fields, `hp_boot_block.cpp` the parser,
  `hp_boot_block_tests.cpp` the tests. [HP signatures](hp_signature.md) describes the key.
- **Items:** one item for the block. The files of the backup, or the volumes unpacked from it, are below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpBootBlock` | `BackupHpBootBlock` | HP boot block, Backup |
| `HpBootBlock` | `SignatureHpBootBlock` | HP boot block, Signature: nothing but the header |

## Where it is

Between the volumes of the BIOS, behind a [signature page](hp_signature_page.md). Some Intel images have it in the
code partition `OEMNCB`.

## Example

```
Name                         Type            Subtype
HP boot block backup         HP boot block   Backup
    <GUID>                   File            Freeform
        Compressed section   Section         Compressed
    <GUID>                   File            Freeform
    Padding                  Padding         Empty (FFh)
```

Its info:

```
Marker: $FVBBSIG
Number: 16h
Signature: valid
Signed data: base 430110h, size CB99Bh (833947)
```

## Layout

| Offset | Field | What |
|--------|-------|------|
| 0 | `Marker` | `$FVBBSIG`, or the first 8 letters of `HP BB BFR OK` |
| 8 | `Number` | a number, or the last letters of the second marker |
| 0Ch | `Size` | of the whole block |
| 10h | `Signature` | 100h bytes, all zeros if there is none |
| 110h | content | one of the three below |

| Content | What |
|---------|------|
| Files | FFS files that follow each other without alignment, then blank bytes |
| LZMA stream | volumes |
| Nothing | a block of 1000h bytes with the signature of the boot block |

The compressed sections of the files don't hold sections, but areas of the flash. One file, with the GUID
6C2625BF-FCEF-4F5E-A3A0-7AB20086C4FB, holds the end of the flash. On AMD platforms it has the directories of the
PSP in it, and is parsed as an AMD image.

## How it is found

By the first four letters of both markers at any offset of a raw area. The markers stand alone in code too, so the
content has to be one of the three kinds.

## What is verified

The signature, over one of these ranges:
- **In a backup:** all its files.
- **In a block without content:** from the end of the volume that the signature page in front of it signs to the
  end of the flash. Without a valid page nothing tells the range.

## Messages

| Number | Meaning |
|--------|---------|
| HP-004 | the LZMA stream is damaged |
| HP-006 | the signature doesn't fit the data |

## Decisions

- **The end of an AMD flash is the one image that is parsed inside of a file**, because the directories in it can't
  be reached in another way.
- **At most 16 boot blocks of an image are verified,** as damaged data must not take forever. The others say "the
  image has too many HP boot blocks".

## Not done yet

Nothing.

## Not known

- What the field `Number` counts. The program that updates the BIOS and the file with the old header of the
  backup have the same number.
- Which data the signature in front of an LZMA stream covers.

## For the image builder

The backup has to fit the boot block it is a copy of, and can't change without the key of HP.
