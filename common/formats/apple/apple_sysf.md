# SysF store

Stores with variables of their own, next to the ones of UEFI. There are two kinds with the same layout, which differ in
their signature: SysF and Diag.

- **Code:** `apple_sysf.h` has the structure, `apple_sysf.cpp` the parser, `apple_sysf_tests.cpp` the tests.
- **Items:** one item for the store, with one for each variable and one for the rest below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `SysFStore` | | SysF store |
| `SysFEntry` | `NormalSysFEntry` | SysF entry, Normal |
| `SysFEntry` | `InvalidSysFEntry` | SysF entry, Invalid |

## Where it is

In the NVRAM volumes of Macs, behind the stores with the UEFI variables.

## Example

```
Name                Type          Subtype    Text
Apple SysF store    SysF store
  overrides         SysF entry    Normal
  EOF               SysF entry    Normal
  Free space        Free space
```

The info of the store:

```
Unknown: 01h
Unknown1: 00000005h
CRC32: 71FDEBD0h, valid
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | `Fsys`, or `Gaid` for a Diag store |
| 4 | 1 | unknown |
| 5 | 4 | unknown |
| 9 | 2 | size of the store |
| 0Bh | | variables |
| | | zeros |
| last 4 bytes | 4 | CRC32 of everything in front of it |

A variable:

| Size | What |
|------|------|
| 1 | length of the name in the low 7 bits. The highest bit is set once the variable is invalid |
| | name |
| 2 | size of the data |
| | data |

The last variable is named `EOF` and ends with its name.

## What is checked

The checksum, with the result in the info.

Stores that begin in each other's data are read up to `MAX_SEARCHED_DATA_SIZES` (16) times the size of the area, and then no
more are looked for in it.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| SYSF-001 | error | Apple SysF store candidate at offset ... can't be parsed: ... | its size is too small or larger than the rest of the volume, or a variable doesn't fit in it. Its bytes are part of the padding around it then |
| SYSF-002 | error | Apple SysF store checksum is invalid | the store was damaged, or changed without its checksum. The name is the one of the store |
