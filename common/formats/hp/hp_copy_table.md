# HP copy difference table

HP keeps the boot part of the BIOS twice. The copies run at different addresses, and this table lists the places where
the second one differs from the first because of that.

- **Code:** `hp_copy_table.h` has the numbers of the format, `hp_copy_table.cpp` the parser,
  `hp_copy_table_tests.cpp` the tests.
- **Items:** one item for the table, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VendorData` | `HpVendorData` | Vendor data, HP |

## Where it is

Between the volumes of the BIOS. Most images with one have two, and it can start at any offset.

## Example

```
Name                       Type          Subtype
HP copy difference table   Vendor data   HP
```

Its info:

```
Copy size: 12000h (73728)
Place count: 250
One-byte differences: 35h
Two-byte differences: 0130h
Copies match: yes
```

## Layout

| Field | What |
|-------|------|
| `UINT8` | zero |
| `UINT32` | number of one-byte differences, 1 to 16 |
| `UINT8` each | the one-byte differences |
| `UINT32` | number of two-byte differences, up to 16 |
| `UINT16` each | the two-byte differences |
| codes | the places, up to a code of FFh |

A code is one byte, with the distance from the place before it and the number of the difference:

| Bits | What |
|------|------|
| 5-7 | `HpCopyDistances`: where the distance is |
| 4 | the difference has two bytes |
| 0-3 | the number of the difference, or the distance itself |

| Distance | Where |
|----------|-------|
| 0 | in bits 0-3, and the difference is the first one |
| 1, 2, 3 | in the next 1, 2 or 4 bytes |
| 4 | the same as the one before |

At a place, the bytes of the second copy are those of the first plus the difference.

## How it is found

Nothing marks the table. The search asks at every offset with a zero and a count behind it. The table has to have:
- no difference of zero, and a place for every difference;
- at least `HP_COPY_TABLE_MIN_PLACES` places;
- a copy of at least `HP_COPY_MIN_SIZE` bytes.

What a table that fails was read from isn't read again for another one.

## What is verified

The copies are compared. The table doesn't tell where they are:
- **Distance:** addresses in the second copy differ by its distance from the first, so one of the differences is the
  distance without its low bits.
- **Offset:** the first copy starts at the page from which at least half of 64 places, spread over the table, have their
  difference.

The second copy has to be the first one with all differences added.

## Messages

None. Old firmware reads some codes of its own table wrongly, so copies that differ are no sign of damage. The info
tells how many bytes differ.

## Decisions

- **At most 16 tables are compared**, because each comparison searches the whole image.

## Not done yet

Nothing.

## Not known

Why most images have two tables.

## For the image builder

A change in one copy belongs into the other one too. New code with other addresses needs a new table.
