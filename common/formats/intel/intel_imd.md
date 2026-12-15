# $IMD image directories

On server flash without a PCH, region 2 holds an image directory (tag `$IMD`) instead of ME firmware. It names the parts
the image was built from and their versions, with no offsets or sizes.

- **Code:** `intel_imd.h` has the structures, `intel_imd.cpp` the check and the parser, `intel_imd_tests.cpp` the tests.
- **Items:** the region is the IMD region. It holds the directory, whose records are its entries, and a padding behind
  it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DirectoryTable` | `ImdDirectory` | Table, "$IMD directory" |
| `DirectoryTableEntry` | `ImdDirectory` | Table entry, named after the record |

## Where it is

At the start of region 2 of an Intel image. Region 2 is an IMD region instead of an ME region when its directory's
CRC-32 is valid.

## Example

```
Name              Type         Subtype      Text
IMD region        Region       IMD
  $IMD directory  Table        IMD table
    layout        Table entry  IMD record
    descriptor    Table entry  IMD record
    bios          Table entry  IMD record
    ...
  Padding         Padding      Empty (FFh)
```

The info of the directory:

```
Unknown: 0h
CRC32: 51198BD7h, valid
Records: 8
```

The info of a record:

```
Type: 2
Version: 5.9.45.0
Value: 1Eh
Unknown: 0h
CPU_ID: 00
Platform_ID: 95
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `IMD_HEADER` | `$IMD`, the size of the header and every record, an unknown field, the CRC-32 |
| 10h | `IMD_RECORD` | type, length of the record, name, version, an unknown field, a value |

The records follow one after another up to the directory's size. Properties fill a record past its fixed part up to its
length: a key and a value, each a length byte and that many bytes. The keys are kept in lower case and shown with
capitals ("cpu_id" as CPU_ID). Nothing tells the types of the values, so they are shown as bytes.

## What is verified

The CRC-32 covers the directory's size, without the field of the CRC-32 itself. It decides whether region 2 is an IMD
region, so the directory shown always has a valid one.

## Messages

| Number | Level | Message |
|---|---|---|
| IMD-001 | error | Properties of $IMD record at ... run past it |
| IMD-002 | error | $IMD record at ... doesn't fit in the directory |

## Decisions

- A record that doesn't fit ends the table, and the rest of the directory is a padding.
- A record whose properties run past it is still an entry. Its info has the properties before the one that runs
  past it.
- A record without a name is named "$IMD record".
- A property without a value shows "none", so its line doesn't end in a blank.

## For the image builder

- The CRC-32 has to be computed again when a record changes.
