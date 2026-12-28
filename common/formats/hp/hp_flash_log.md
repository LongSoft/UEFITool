# HP flash log

A log that the BIOS of HP writes when it is updated: when, from which version to which, and from which file (tag
`$FLSHLOG`).

- **Code:** `hp_flash_log.h` has the structures with all their fields, `hp_flash_log.cpp` the parser,
  `hp_flash_log_tests.cpp` the tests.
- **Items:** one item for the log, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpFlashLog` |  | HP flash log |

## Where it is

Once in an image, between the volumes of the BIOS. It can also lie in the BIOS NV storage of an AMD image, or in a
partition of the ME that holds data of the BIOS.

## Example

```
Name           Type
HP flash log   HP flash log
```

Its info:

```
Version: 1
Room for the log: F00h (3840)
Records: 10
Updates: 3
Update: 2024-12-07 13:03:15, 08A3D.BIN, F.18 -> F.22
Update: invalid date, 08924F06 -> 08924F30
Update: 2025-01-31 00:00:59
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `HP_FLASH_LOG_HEADER` (10h bytes) | marker, version, room for the log with this header, 4 FFh bytes |
| 10h | `HP_FLASH_LOG_RECORD` (4 bytes), data and EEh, for each record | AAh, the size of the record, its type |

| Type | Data |
|------|------|
| 1000h, 1001h | the start and the end of an update by the firmware, with the time as `HP_FLASH_LOG_TIME` |
| 1084h | the name of the file with the new BIOS |
| 1085h | the old and the new version |
| 1106h | "Upgrade" or "Recovery" |
| 110Bh | the status |
| 1180h | the old and the new version on boards that name no file |
| 2000h, 2001h | the start and the end of an update by the program in Windows |
| 2002h | the version of that program |
| 2003h | the version of Windows |
| A0xxh, B0xxh, C0xxh, EC0xh | the start and the end of a step, with a text |

The log has more types, such as 1011h.

## How it is found

By the marker at any offset of a raw area. There has to be at least one record. The log ends in front of the first
bytes that aren't a record, or of a record that is longer than the room the header states.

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

The other types of records.

## For the image builder

The log can stay as it is.
