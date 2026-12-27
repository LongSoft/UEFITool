# Lenovo LENV store

A store of settings that Lenovo's firmware keeps outside of the UEFI variables, with the tag `LENV`.

- **Code:** `lenovo_lenv.h` has the structures with all their fields, `lenovo_lenv.cpp` the parser,
  `lenovo_lenv_names.cpp` the names of the records, `lenovo_lenv_tests.cpp` the tests.
- **Items:** one item for each copy of the store, with its records below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `LenvStore` |  | LENV store |
| `LenvEntry` |  | LENV entry |

## Where it is

In the flash of Lenovo machines, outside of any volume: two copies in two blocks of 4 KB behind each other.

## Example

A store that was never written, as an update package has it:

```
Name           Type         Subtype
LENV store     LENV store
  Free space   Free space
LENV store     LENV store
  Free space   Free space
```

The info of a copy:

```
Sequence: 0h
Record count: 0
Reserved: 00h
XOR key: 00h
Checksum: 0000h, the store is empty
```

In a flash dump, each record is an item with its GUID as its name, and what it holds as its text where that is known.

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `LENV_STORE_HEADER` | tag, sequence number, number of records, key, checksum |
| 10h | `LENV_RECORD_HEADER` | GUID, size and attributes of the first record |
| 28h | | its data |

The number of records is in the lower half of its field, and the upper half is 0. In a newer form it is in the upper
half, and the lower half holds a 2.

The other records follow without gaps, up to a GUID of zeros. Zeros fill the rest of the block. Bit 0 of the attributes
marks a locked record, which the firmware doesn't change anymore.

All bytes behind the header are XORed with `Key`. So the tree shows the records as decoded data of the store, in the same
way as it shows what was decompressed.

The firmware writes the copies in turn and gives each new one the next sequence number. The current copy is the one with the
higher number, or the second one if both numbers are the same. If its checksum is wrong, the firmware reads the other one.

Most GUIDs differ only in their last two bytes, which number the records.

## How it is found

By the tag at the start of a 4 KB block of a raw area. The tag anywhere else is text.

## What is verified

- **Checksum:** the 16-bit sum of the stored bytes behind the header. A store that was never written has none.
- **Number of records:** the header has to count as many as there are.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| LENV-001 | error | LENV store checksum is invalid | The records are shown all the same |
| LENV-002 | error | LENV record at ... doesn't fit in the store | It and the rest of the store become padding |
| LENV-003 | error | LENV store holds ... records, its header counts ... | A record was lost or the header is wrong |

## Decisions

- **Data that is text is shown in the info**, because a record names nothing but its GUID.
- **Software licensing data is shown with its fields.** It has the layout of the MSDM table of ACPI, so the size and the
  fixed fields tell it.

## Not done yet

Nothing.

## Not known

- What the records without a name hold.
- Whether the newer form chooses the current copy by the same rule. It is shown by this rule.
- What the 2 in the header of the newer form means. It might be a version.

## For the image builder

A change needs the XOR with the key, the number of records and the checksum. The size of the store is fixed.
