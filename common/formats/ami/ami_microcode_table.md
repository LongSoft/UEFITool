# Microcode patch description table

Describes the [Intel microcode](../intel/intel_microcode.md) in a microcode file of AMI's firmware (tag `MPDT`).

- **Code:** `ami_microcode_table.h` has the structure with all its fields, `ami_microcode_table.cpp` the parser,
  `ami_microcode_table_tests.cpp` the tests.
- **Items:** one item for the table, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AmiMicrocodeTable` |  | Microcode patch description table |

## Where it is

In the last 16 bytes of the microcode file, the raw file 17088572-377F-44EF-8F4E-B09FFF46A070, behind the updates and
the space that is left for more of them. A file without updates can have it too.

## Example

```
Name                                Type
Intel microcode                     Intel microcode
Padding                             Padding
Microcode patch description table   Microcode patch description table
```

Its info:

```
Revision: 0
Flags: 01h (boot block)
CPU vendor: 0h (Intel)
Microcode alignment: 10h
```

## Layout

`AMI_MICROCODE_TABLE`, 10h bytes:

| Offset | Field | What |
|--------|-------|------|
| 0 | `Signature` | `MPDT` |
| 4 | `Revision` | 0 |
| 5 | `Flags` | bit 0 is set in the file of the boot block |
| 6 | `CpuVendor` | 0 for Intel |
| 8 | `Alignment` | updates start at multiples of it |
| 0Eh | `TableSize` | 10h |

The alignment counts from the start of the file's body, not from an address in the flash. It is 10h in most files. Others
give each update a slot of the same size, such as 3A000h, so it needn't be a power of two.

## How it is found

By its signature at any offset of a raw area. The revision and the size have to be the known ones, and the reserved
bytes zeros, because the signature occurs in code too.

## What is verified

Nothing. The table has no checksum.

## Messages

None.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

- An update that moves starts at a multiple of the alignment again, if all updates of the file did before.
- The table stays at the end of the file, also when the file grows.
