# Intel video BIOS table

The table with the settings of the board's displays (VBT, tag `$VBT`). Intel's video BIOS and graphics drivers read it.

- **Code:** `intel_vbt.h` has the structures with all their fields, `intel_vbt.cpp` the parser, `intel_vbt_tests.cpp`
  the tests.
- **Items:** one item for the table, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VideoBiosTable` | none | Video BIOS table |

## Where it is

Mostly in a raw section or a raw file of its own. A video BIOS holds one too, which is a part of the
[option ROM](../uefi/uefi_option_rom.md).

## Example

```
Name                Type                Subtype   Text
Video BIOS table    Video BIOS table              SKYLAKE
```

The text is the name of the platform. Its info:

```
Platform: SKYLAKE
Version: 1.00
Data version: 199
Build: 1000 PC 14.34  1/21/2015  10:16:59
Checksum: C0h, valid
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `VIDEO_BIOS_TABLE_HEADER` | `$VBT`, platform, version, size of the table, checksum, offset of the data |
| `DataOffset` | `VIDEO_BIOS_TABLE_DATA` | `BIOS_DATA_BLOCK `, version and size of the data |

The settings follow as blocks, each with an ID and a size.

Older firmware of Phoenix keeps the table in a block of 1000h bytes, behind `VIDEO_BIOS_TABLE_BLOCK_HEADER` with the
name `VBT`. The item is the whole block then.

## How it is found

By the tag of the table or of the block at any offset of a raw area. The data have to start with their own tag and fit
into the table, and the platform has to be a text.

## What is verified

The checksum makes all bytes of the table, or of the block, sum up to 0. Many tables were changed without updating it, so
a wrong one gives no message.

## Messages

None.

## Decisions

- **The header of the item ends where the data start**, so the body is the part that vendors change.

## Not done yet

The blocks of settings aren't shown.

## Not known

Nothing.

## For the image builder

The checksum follows a patch of the section with the table, or new data for it, if it was right before. Many tables
come with a wrong one from their vendors, which stays as it is.
