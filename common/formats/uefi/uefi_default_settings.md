# Default settings

Default settings for firmware that runs on several boards, as the platform code for EDK2 stores them. The first section
of the file has all settings as variables. Each other section has only the changes to them for some boards.

- **Code:** `uefi_default_settings.h` has the structures with all their fields, `uefi_default_settings.cpp` the parser,
  `uefi_default_settings_tests.cpp` the tests.
- **Items:** one in each section. The variables are below the first one.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DefaultSettings` | | Default settings, named after the first board and default they are for |

## Where it is

In the raw sections of two files with the same layout: 1AE42876-008F-4161-B2B7-1C0D15C5EF43 and
003E7B41-98A2-4BE2-B27A-6C30C7655225. An [NSDB store](uefi_nsdb.md) has the same data in another form.

## Example

```
Name                                  Type               Text
Raw section                           Section
  Board 0h, default 0h                Default settings
    VSS2 store                        VSS2 store
      4570B7F1-ADE8-4943-8DC3-...     VSS entry          PchSetup
Raw section                           Section
  Board 73h, default 0h and 1 more    Default settings
```

The info of the second one:

```
Board ID: 73h, default 0h
Board ID: 74h, default 0h
Changes: 2
D9Dh: 01h (SaSetup, offset BBh)
1287h: 00h (CpuSetup, offset 1D7h)
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | 2 | size of the header |
| 2 | 4 for each ID | default ID and board ID, 2 bytes each |
| | | a [VSS2 store](uefi_vss.md) with all settings, or the changes |

A change has 3 bytes: the offset in the variable store, and the new byte there.

In some firmware the section with the variable store goes on behind it: the section with the changes lies inside of it,
aligned to 4 bytes.

## How it is found

By the GUID of the file. The size of the header has to fit, and the data behind it has to be a variable store or whole
changes.

## What is verified

Nothing. The settings have no checksum.

## Messages

None.

## Decisions

- **The settings have no pin.** The firmware finds the file by its GUID, and the variables in it are only a
  copy to start from.
- **A long list ends with "and N more".** A list shows at most `MAX_ROWS_OF_LIST` rows, and all lists of an image share
  `MAX_LISTED_ROWS`, because crafted data can hold thousands of long lists.

## Not known

What the numbers of the boards and defaults mean. The vendor gives them.

## For the image builder

The same as for the [NSDB store](uefi_nsdb.md): a variable of another size moves the ones behind it, and with them the
offsets of all changes. An offset has 16 bits, so the store can't grow beyond 64 KB.
