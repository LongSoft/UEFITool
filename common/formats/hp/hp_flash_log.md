# HP flash log

A log that the BIOS of HP writes when it is updated: when, from which version to which, and from which file (tag
`$FLSHLOG`).

- **Code:** `hp_flash_log.h` has the structures with all their fields, `hp_flash_log.cpp` the parser,
  `hp_flash_log_tests.cpp` the tests.
- **Items:** one item for the log, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VendorData` | `HpVendorData` | Vendor data, HP |

## Where it is

Once in an image, between the volumes of the BIOS. It can also lie in the BIOS NV storage of an AMD image, or in a
partition of the ME that holds data of the BIOS.

## Example

```
Name             Type          Subtype
HP flash log     Vendor data   HP
```

Its info:

```
Records: 10
Updates: 3
Update: 07.12.2024 13:03:15, 08A3D.BIN, F.18 -> F.22
Update: invalid date, 08924F06 -> 08924F30
Update: 31.01.2025 00:00:59
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `HP_FLASH_LOG_HEADER` (10h bytes) | marker, 4 unknown bytes, 4 FFh bytes |
| 10h | `HP_FLASH_LOG_RECORD` (4 bytes), data and EEh, for each record | AAh, the size of the record, its type |

| Type | Data |
|------|------|
| 1001h | the end of an update, with the time as `HP_FLASH_LOG_TIME` |
| 1084h | the name of the file with the new BIOS |
| 1085h | the old and the new version |
| 1180h | the same on boards that name no file |

The log has more types, such as 1011h.

## How it is found

By the marker at any offset of a raw area. There has to be at least one record. The log ends in front of the first
bytes that aren't a record, and isn't longer than `HP_FLASH_LOG_MAX_SIZE` (2000h) and one record.

## What is verified

Nothing. The log has no checksum.

## Messages

None.

## Decisions

- **One item, with a line for each finished update in its info.** The records have no other use than to tell what
  happened to this machine.
- **An update without its end isn't listed.** It wasn't finished, and is logged again when it is tried again.
- **Records of an unknown type are only counted.** Some hold numbers that may belong to one machine.

## Not done yet

Nothing.

## Not known

The other types of records, and the number in the header.

## For the image builder

The log can stay as it is.
