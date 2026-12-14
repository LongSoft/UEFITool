# CMOS map

Phoenix SecureCore firmware keeps some of its settings in the CMOS memory of the chipset. This map says which ones, and
at which bits of that memory they are.

- **Code:** `phoenix_cmos_map.h` has the structures, `phoenix_cmos_map.cpp` the parser, `phoenix_cmos_map_tests.cpp` the
  tests.
- **Items:** one item for the map, with an item for each variable below it. The GUIDs and the banks are in the header of
  the map.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PhoenixCmosMap` | | Phoenix CMOS map |
| `PhoenixCmosVariable` | | Phoenix CMOS variable |

## Where it is

In the file C8F23B39-C95C-4318-9233-53FB3AC44592, which is a raw file with the map as its body, or a file with the map
in a raw section.

## Example

```
Name                                        Type                     Text
Phoenix CMOS map                            Phoenix CMOS map
  5E724C0C-5C03-4543-BCB6-C1E23DE24136      Phoenix CMOS variable    TpmSaveState

Variable name: TpmSaveState
Variable GUID: 5E724C0C-5C03-4543-BCB6-C1E23DE24136
Bit offset: 1E0h
Bit size: 8
Unknown 1: 01h
Unknown 2: 01h
```

## Layout

All offsets count from the start of the map.

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | size of the map. Some maps leave the last byte of the last name out of it |
| 4 | 2 | offset of one byte that is always 0, its meaning isn't known |
| 6 | 2 | offset of the GUIDs |
| 8 | 2 | offset of the banks |
| 0Ah | 2 | offset of the variables |

Each of the three tables has the number of its entries in front of it, in 2 bytes. One byte that is 0 follows the GUIDs
and the banks.

A bank of the CMOS memory takes 9 bytes. A PC has two of them, with the ports 70h and 71h and the ports 72h and 73h.

| Offset | Size | What |
|--------|------|------|
| 0 | 2 | port for the number of the register |
| 2 | 2 | port for its value |
| 4 | 1 | first register |
| 5 | 1 | last register |
| 6 | 3 | 0 |

A variable:

| Offset | Size | What |
|--------|------|------|
| 0 | 1 | number of its GUID, from 0 |
| 1 | 1 | 0 or 1, unknown |
| 2 | 1 | 0 or 1, unknown |
| 3 | 2 | size in bits |
| 5 | 2 | offset in bits |
| 7 | | name in UCS-2, with a zero at its end |

Variables can overlap: the hash data of Intel's fast start covers the state after a connected standby.

## What is checked

A map whose offsets, numbers of entries or size contradict each other isn't taken for one, and its file is shown like
any other.

## Messages

None.
