# BIOS ID

Intel's platform code names a BIOS by a text with its board, version and build time. Vendors that build on this code
keep it, some with fields of their own.

- **Code:** `intel_bios_id.h` has the signatures, `intel_bios_id.cpp` the parser, `intel_bios_id_tests.cpp` the tests.
- **Items:** one for the BIOS ID.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `BiosId` | | BIOS ID, with the ID as text |

## Where it is

In a raw section of the file C3E36D09-8294-4B97-A857-D5288FE33E28. An image can have a copy in each of its boot volumes.

## Example

```
Name      Type      Text
BIOS ID   BIOS ID   BOARDID1.R00.4043.A07.2112020541

BIOS ID: BOARDID1.R00.4043.A07.2112020541
Board: BOARDID1
OEM: R00
Version: 4043
Build: A07
Build time: 02.12.2021 05:41
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | 8 | signature: `$IBIOSI$`, or `DELLBIO$` or `DELLBIOS` |
| 8 | | the ID in UCS-2, with a zero at its end |

The last four fields of the ID have a fixed length, and a dot in front of each:

| Field | Characters | What |
|-------|------------|------|
| board | 8, or 16 in Dell's | name of the board. Spaces in front of it or dots behind it fill the field |
| OEM | 3 | ID of the OEM |
| version | 4 | |
| build | 3 | kind of the build in one letter, and its number |
| build time | 10 | year, month, day, hour and minute in two digits each |

## How it is found

By its signature at any offset of a raw area, with a text of at most `INTEL_BIOS_ID_MAX_LENGTH` printable characters
behind it. An ID with other fields shows only its text.

## What is verified

Nothing. The ID has no checksum.

## Messages

None.

## Not done yet

- A copyright notice or a second ID can follow the zero. It stays data.
- Some old server boards have the text in the same file without a signature in front of it.
