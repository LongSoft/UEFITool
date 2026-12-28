# Phoenix volumes

Phoenix SecureCore firmware from before its move to FFS volumes. The flash consists of ranges, which a file in one of them
lists. Ranges with files hold them without a volume header.

- **Code:** `phoenix_volume.h` has the structures, `phoenix_volume.cpp` the parser, `phoenix_volume_tests.cpp` the tests.
- **Items:** one item for each range that isn't just data, with its files, variables or ranges below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `Volume` | `PhoenixVolume` | Volume, Phoenix |
| `PhoenixFlashDirectory` |  | Phoenix flash directory |
| `PhoenixFlashDirectoryEntry` |  | Phoenix flash directory entry |
| `PhoenixVariableStore` |  | Phoenix variable store |
| `PhoenixVariableEntry` |  | Phoenix variable entry |
| `PhoenixBlockDirectory` |  | Phoenix block directory |

## Where it is

In whole images and BIOS regions. The directory is the file `volumedir.bin2`, near the end of the flash.

## Example

```
Name                                   Type                      Subtype
FED91FBA-D37B-4EEA-8729-2EF29FB37A78   Volume                    Phoenix
  _R00                                 File                      Freeform
Phoenix block directory                Phoenix block directory
Phoenix variable store                 Phoenix variable store
  LegacyBoot                           Phoenix variable entry
```

The info of the variable:

```
Vendor GUID: 96FC61F6-E3BB-4F82-E096-C9C8A1BCD192
Attributes: 00000003h (NonVolatile, BootService)
Unknown: 01h
Checksum: D0h, valid
```

## Layout

| Structure | What |
|-----------|------|
| `PHOENIX_FILE_HEADER` | the fields of an FFS file header in another order. The name is a GUID or a text |
| `PHOENIX_DIRECTORY_HEADER` | the start of the directory |
| `PHOENIX_DIRECTORY_ENTRY` | GUID, address and size of a range |
| `PHOENIX_VARIABLE_HEADER` | behind the list of vendor GUIDs and the number of variables |
| `PHOENIX_BLOCKS_HEADER` | the tag `NAPI` and the size of the block directory |
| `PHOENIX_BLOCK_ENTRY` | name, offset and size of a block |
| `PHOENIX_CODE_REFERENCE_SECTION` | a section that names the file with the code of a module |

The GUID of a range tells its contents: files, variables, blocks, or other data.

The sections of the files differ from those in FFS files:
- they follow each other without alignment;
- a compressed section has the compressed data right behind its common header;
- the types 1Ah (PE32 image), C4h (code reference), C6h and D1h exist only here.

## How it is found

By the name of the directory's file, whose header and data need valid checksums. Its ranges have to follow each other up to
4 GB. The directory lies in one of its own ranges, which leaves few places for the end of the flash. The right one is where
all ranges with files hold nothing but files.

## What is verified

- **Files:** the checksums of the header and of the data.
- **Variables:** the checksum of each one and of the whole range.
- **Blocks:** the checksum of the directory and of the whole range.

## Messages

The checksums have PHX-007 to PHX-011, which are listed in [messages.md](../../messages.md). Data that doesn't fit stays a
padding, without a message.

## Decisions

- **The blocks are only named in the info.** Most ranges hold a single block of a few bytes.
- **Ranges with other data are searched like any raw area.** They hold option ROMs and microcode.

## Not done yet

Nothing.

## Not known

- The field `Unknown` of variables and of code references.
- The sections of types C6h and D1h, which hold a number of 32 and one of 16 bits.

## For the image builder

Every checksum makes its data add up to 0. The directory has addresses, and files with the code of modules can't move.
