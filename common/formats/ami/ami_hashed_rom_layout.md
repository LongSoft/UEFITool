# AMI hashed ROM layout

The areas of the image with a hash of each. Newer Aptio firmware signs this table and not the image: the signature in
the [capsule header copy](ami_capsule_header.md) in front of the table covers the table alone, and the hashes in it
cover the image.

- **Code:** `ami_hashed_rom_layout.h` has the header, `ami_hashed_rom_layout.cpp` the parser,
  `ami_hashed_rom_layout_tests.cpp` the tests. The areas are those of the [AMI ROM layout](ami_rom_layout.md).
- **Items:** an item for the table, with one for each area below it. The hashes are the tail of the table. A padding
  holds the space behind it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AmiHashedRomLayout` | | AMI hashed ROM layout |
| `AmiHashedRomLayoutEntry` | `VolumeAmiRomArea`, `DataAmiRomArea`, `UnknownAmiRomArea` | AMI hashed ROM layout entry, "Hashed area", or "Empty area" for one of the size 0 |

## Where it is

In a Freeform section of the subtype 72A45C4B-F348-408F-B913-F7839F247CE2 in the file
68D1FED0-143E-479C-BF39-456E98B4FAC5, behind a capsule header copy whose flags have the bit 20h. The header gives its
offset where others have the offset of the map.

## Example

```
Name                          Type                         Subtype                  Text
72A45C4B-F348-408F-B913-...   Section                      Freeform subtype GUID
    AMI Aptio capsule header  Aptio capsule header
        AMI hashed ROM layout AMI hashed ROM layout
            Hashed area       AMI hashed ROM layout entry  Volume                   Offset E20000h
            ...
            Empty area        AMI hashed ROM layout entry  Volume
        Padding               Padding                      Empty (00h)
```

The text of an area is its offset in the image. The info of the table and of an area:

```
Version: 2
Build time: 2025-04-07 16:35:03
Entry count: 24
Hash algorithm: SHA256
```

```
Address: FFE20000h
Area offset: E20000h
Area size: D49FBh (870907)
Type: 0h (volume)
Attributes: 00006602h
  early PEI
  signed
  vital
  updated at boot time
  updated at run time
Hash: valid
```

## Layout

| Offset | Size | Field | What |
|--------|------|-------|------|
| 0 | 4 | Signature | `HMFT` |
| 4 | 4 | Version | 2 |
| 8 | 4 | HeaderSize | 34h |
| Ch | 4 | TotalSize | of the header, the areas and the hashes |
| 10h | 7 | Year (2 bytes), Month, Day, Hour, Minute, Second | when the table was made |
| 17h | 9 | Reserved | zeros |
| 20h | 4 | EntrySize | 18h |
| 24h | 4 | EntryCount | |
| 28h | 4 | HashAlgorithm | 1 is SHA-256, 2 is SHA-384 |
| 2Ch | 4 | HashSize | 20h or 30h |
| 30h | 4 | HashOffset | where the hashes start |
| 34h | 18h each | | the areas, each an `AMI_ROM_AREA` |
| HashOffset | HashSize each | | a hash for each area, zeros for an empty one |

The last two areas have the size 0.

## How it is found

By the subtype GUID of the section and the flag 20h of the capsule header copy in it. The table has to have the version,
the sizes and one of the algorithms above, and the hashes have to follow the areas.

## What is verified

- **The hash of each area,** over its bytes in the image that the capsule header copy belongs to: the nearest item
  around it of the size in the header, or the start of the opened image.
- **An area with the attribute 200h** is marked as signed, so other data in it makes its hash invalid.
- **An area without it** changes after the build: variables do, and the table can't hold the hash of its own area. Its
  hash is valid while the area still has the data of the build, and not verified after that.
- **The firmware itself compares only some of the signed areas.** An area with the attribute 8000h is one of them, and
  so is one with any of 2h, 4h, 8h, 10h, 20h or 800h, unless it has both 2h and 400h. Some firmware also leaves out
  areas with both 4h and 400h, with 8000h as well. Other data in an area that is left out is no more than an info.

## Messages

| Number | Meaning |
|--------|---------|
| AMI-005 | a signed area of the image doesn't match its hash |
| AMI-006 | the same for an area that the firmware leaves out by its attributes |

## Decisions

- **The hashes are the tail of the table** and not items, as each belongs to an area in front of them. The info of the
  area has its result, and the Security tab its value.
- **Other data in a signed area is a warning,** and the hash is invalid. Vendors change the boot block after the table
  is made, so it is found in genuine images too. The areas they change are those that the firmware leaves out, so there
  the message is an info, while the hash stays invalid.
- **At most 16 layouts of an image are verified,** as damaged data must not take forever. The others say "the image
  has too many AMI hashed ROM layouts".

## Not done yet

Nothing.

## Not known

- Why the firmware leaves out some of the signed areas.
- What the areas at the end with the size 0 are for.

## For the image builder

A change to a signed area needs a new hash in the table. That makes the signature in front of the table invalid.
