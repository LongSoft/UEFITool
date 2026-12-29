# ME region layouts (IFWI)

An ME region starts with a [partition table](intel_fpt.md), or with an IFWI layout: a header that places a data
partition and up to five boot partitions. The data partition starts with a partition table, the boot partitions
with a [BPDT](intel_bpdt.md). The OSSE region of newer platforms is an IFWI 1.7 layout too, whose data partition is
empty or holds program code.

- **Code:** `intel_ifwi.h` has the layouts, `intel_ifwi.cpp` the parser, `intel_ifwi_tests.cpp` the tests.
- **Items:** the header, then the partitions in offset order, with paddings between them. The version of the ME
  goes into the info of the region.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `IfwiHeader` | none | IFWI header, "IFWI 1.6 header" |
| `IfwiHeader` | `PrimaryIfwiHeader`, `BackupIfwiHeader` | IFWI header, "IFWI 1.7 header" |
| `IfwiPartition` | `DataIfwiPartition` | IFWI partition, "Data partition" |
| `IfwiPartition` | `BootIfwiPartition` | IFWI partition, "Boot partition" |
| `IfwiPartition` | `DataPadding` | IFWI partition, "Temp page" |

## Where it is

- In region 2 of an Intel image, the ME region. Its layout is looked for in this order: a partition table at the
  start or behind the ROM bypass vector, IFWI 1.6, then IFWI 1.7. Both IFWI layouts must have a partition table at
  the start of their data partition.
- In region 10, when it is an IFWI 1.7 layout whose boot partitions start with a BPDT: the OSSE, or the Innovation
  Engine of servers.
- As a whole file: an ME region extract, or an update image of ME 8 and later, with the partition table behind a
  ROM bypass vector of FFh or 00h bytes, or of code before a header whose checksum holds.

## Example

```
Name                     Type            Subtype
IFWI 1.7 header          IFWI header     Primary
Padding                  Padding         Empty (FFh)
IFWI 1.7 header          IFWI header     Backup
Padding                  Padding         Empty (FFh)
Boot partition           IFWI partition  Boot
  BPDT partition table   BPDT store
Data partition           IFWI partition  Data
  FPT partition table    FPT store       Primary
Boot partition           IFWI partition  Boot
  BPDT partition table   BPDT store
Padding                  Padding         Empty (FFh)
```

The info of the header:

```
Backup header at 1000h: identical
Header size: 48h
Flags: 00h
Reserved: 00h
Checksum: 46326651h, valid
Data partition offset: 216000h
Data partition size: 8B000h
Boot1 partition offset: 2000h
Boot1 partition size: 214000h
...
Temp page offset: 0h
Temp page size: 0h
Error log offset: 283000h
Error log size: 1000h
```

## Layout

Both layouts start with a ROM bypass vector of 10h bytes. Each partition has an entry of 8 bytes: an offset from
the start of the region and a size, 4 bytes each.

IFWI 1.6:

| Offset | Size | Field |
|--------|------|-------|
| 0h | 16 | RomBypassVector |
| 10h | 8 | DataPartition |
| 18h | 40 | BootPartition, five entries |
| 40h | 8 | Checksum |

IFWI 1.7:

| Offset | Size | Field | Meaning |
|--------|------|-------|---------|
| 0h | 16 | RomBypassVector | |
| 10h | 2 | HeaderSize | From the end of the ROM bypass vector |
| 12h | 1 | Flags | |
| 13h | 1 | Reserved | |
| 14h | 4 | Checksum | |
| 18h | 8 | DataPartition | |
| 20h | 40 | BootPartition | Five entries |
| 48h | 8 | TempPage | |
| 50h | 8 | ErrorLog | Only with a header size of 48h |

- **Checksum:** a CRC32 of HeaderSize bytes from the end of the ROM bypass vector, with the checksum field
  zeroed. The field that IFWI 1.6 calls Checksum holds the same value in headers of different contents, so it is
  no checksum of the header, and only its value is shown.
- **Header size:** 40h is the usual size; 48h adds the error log, which is also the ELOG partition of the data
  partition and gets no item of its own.
- **Flags:** bit 0 of IFWI 1.7 says the partition tables stand twice, the copy 1000h bytes behind the first.
- **Backup header:** many IFWI 1.7 layouts whose first partition begins at 2000h have a copy of the header at
  1000h, with bit 0 of the flags or without it. Some with a header size of 48h have it at FFAh, 6 bytes early.
- **Unused entries:** a boot partition or temp page with an offset of 0 or FFFFFFFFh, or a size of 0, is unused.

## Messages

| Number | Level | Message | Where |
|---|---|---|---|
| IFWI-001 | error | ME region too small to fit IFWI 1.6 layout header | when parsing it |
| IFWI-002 | error | IFWI partition has intersection with IFWI layout header, skipped | IFWI 1.6 |
| IFWI-003 | error | IFWI partition is located outside of the opened image, skipped | IFWI 1.6 |
| IFWI-004 | error | IFWI partition can't fit into the region, truncated | IFWI 1.6 |
| IFWI-005 | info | IFWI partition is located inside another IFWI partition, skipped | IFWI 1.6 |
| IFWI-006 | error | IFWI partition intersects with previous one, skipped | IFWI 1.6 |
| IFWI-007 | error | ME region too small to fit IFWI 1.7 layout header | when parsing it |
| IFWI-008 | error | IFWI partition has intersection with IFWI layout header, skipped | IFWI 1.7 |
| IFWI-009 | error | IFWI partition is located outside of the opened image, skipped | IFWI 1.7 |
| IFWI-010 | error | IFWI partition can't fit into the region, truncated | IFWI 1.7 |
| IFWI-011 | info | IFWI partition is located inside another IFWI partition, skipped | IFWI 1.7 |
| IFWI-012 | error | IFWI partition intersects with previous one, skipped | IFWI 1.7 |
| IFWI-013 | error | IFWI 1.7 header checksum is invalid | IFWI 1.7 |

Looking for the layout of an ME region adds ME-003 to ME-006, which are listed with the ME region in
[messages.md](../../messages.md).

## Decisions

- Any region has bytes where an IFWI layout keeps the data partition's offset, so an offset that points outside
  the region only means the region doesn't have that layout.
- The header of IFWI 1.7 takes the declared size only when it ends before the data partition and inside the
  region, so a broken field can't push every partition out.
- A backup header is looked for only where no partition lies. It has to be the same as the first one, or have its
  size and a checksum that holds, so that a copy still shows when one of the two was changed. Each says in its info
  whether the other one is the same.
- Partitions are placed in offset order. One that overlaps the header is skipped, one that runs past the region is
  cut at its end, and the gaps between them are paddings.
- A boot partition of IFWI 1.7 that starts with a partition table is parsed as one. A data partition of IFWI 1.7
  whose bytes are all the same, as the OSSE leaves it, says so in its info, and has no partition table to parse.
- In the OSSE region, a data partition is only read as a partition table when the signature of one is at its start
  or behind a ROM bypass vector of 10h bytes. Without it, the partition has no items below it and no message, as
  the OSSE can keep program code there. In an ME region a data partition always has a table, so a damaged one is
  an error.
- The OSSE has no FTPR partition to give a version.

## Not done yet

Nothing.

## Not known

What the field called Checksum of IFWI 1.6 holds.

## For the image builder

- The offsets of the partitions count from the start of the region.
