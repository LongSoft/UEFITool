# HP signed range table

A table of flash ranges with their signatures, in HP machines. The key for them is in the firmware of the embedded
controller.

- **Code:** `hp_range_table.h` has the structures, `hp_range_table.cpp` the parser, `hp_range_table_tests.cpp` the
  tests.
- **Items:** one item for the table and one for each of its four ranges.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpRangeTable` |  | HP range table |
| `HpRangeTableEntry` |  | HP range table entry |

## Where it is

In the flash, 1000h in front of the range it signs. Images have two to four tables. One with two signatures comes in two
copies, in front of each of its ranges. Most stand outside of any volume. Some volumes state a size that covers the table
behind their files, which then is an item of the volume.

## Example

```
Name                    Type                   Text
HP signed range table   HP range table         M71 01.31
  Flash range           HP range table entry
  Flash range           HP range table entry
  Signed flash range    HP range table entry
  Signed flash range    HP range table entry
```

The text is the platform and the version of the BIOS. Its info:

```
Version: 1
Platform: M71
BIOS version: 01.31
Date: 2020-02-24
Table signature: valid
Signature 1: valid
Signature 2: valid
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `HP_RANGE_TABLE_START` | version, size of a signature, four ranges |
| 30h | | signatures 1 and 2 |
| behind them | `HP_RANGE_TABLE_HEADER` | platform, date, BIOS version, more ranges |
| behind it | | signature of the start, signature of the header, their public key |

There are three versions. `HpRangeTableLayout` has their sizes and the offsets of the fields that moved:

| Version | Signatures |
|---------|------------|
| 1, 2 | RSA-2048 with SHA-256 (PKCS#1 v1.5) |
| 3 | RSA-3072 with SHA-384 (PSS) |

All numbers in signatures and keys are little-endian.

## How it is found

By the size of a signature at offset 0Ch. The version, the zeros around it, and the size and the offset of the header
have to fit too.

## What is verified

1. **The table:** its own two signatures cover the start and the header.
2. **The flash ranges:** signature 1 covers the third range, signature 2 the fourth. The header has more ranges that are
   covered together with them, such as the directories of the PSP.

The public key comes from one of these places:
- the controller firmware in the same image;
- the end of one of the tables;
- the program itself, which has HP's public key for version 1.

Without a key, or with a wrong signature of the table, the flash ranges aren't verified.

The bytes that each signature covers are recorded at the table. Its own two signatures leave out the reserved field in
front of the version, so the table itself is covered in part only.

## Messages

| Number | Meaning |
|--------|---------|
| HP-002 | the table was changed, or none of the keys belongs to it |
| HP-003 | the flash range was changed |

## Decisions

- **The addresses are tried in two ways.** An image can lack the end of the flash, so the place of the table tells them
  too. Only a valid signature counts as proof then.
- **A missing second copy is no fault.** A table with two signatures comes in two copies, and some boards use the place
  of the second one for other data.
- **Another table inside of a range gives no message.** The signature covers another volume then, which only its size
  tells.
- **At most 16 tables are verified,** and their ranges count for the limit of hashed bytes that all formats share. Behind it
  a signature is "not verified, there is too much to hash".

## Not done yet

Some tables have one more signature in place of the key. What it covers isn't known, so it isn't verified.

## Not known

What the first two ranges are for.

## For the image builder

A change in a signed range makes its signature invalid, and only HP can make a new one.
