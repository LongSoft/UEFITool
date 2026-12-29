# BPDT

The boot partitions of an ME region with an [IFWI layout](intel_ifwi.md), and the BIOS region of some images, list
their partitions in a boot partition descriptor table (BPDT). Each entry gives a partition's type, offset and size,
and most partitions hold a [code partition directory](intel_cpd.md).

- **Code:** `intel_bpdt.h` has the layouts, `intel_bpdt.cpp` the parser, `intel_bpdt_tests.cpp` the tests.
- **Items:** one for the table, with an item for each of its entries, and one for each partition an entry leads
  to, with paddings between them. The partitions are the table's siblings, below the item the table is in.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `BpdtStore` | | BPDT store, "BPDT partition table", or "BPDT region" for one found in a raw area |
| `BpdtEntry` | | BPDT entry, named by its type |
| `BpdtPartition` | | BPDT partition, named by its type; the Text is the instance ID of a PCOD or DCOD partition |

## Where it is

- At the start of each boot partition of an IFWI 1.6 or 1.7 layout of an ME region.
- In a code partition of an ME partition table (FPT) that starts with a BPDT.
- In a raw area, such as the BIOS region of an IFWI image. The search there takes only tables of version 1 with
  at most 100h entries and a redundancy flag of 0 or 1. The size is up to the end of the partition that ends
  last, and the table and its partitions go into an item named "BPDT region".
- Behind an entry of type 5, the secondary BPDT (S-BPDT): a second table of the same layout, whose offsets count
  from the start of the table that lists it.
- In a partition that starts with a BPDT signature, such as the EFW and SOC ESE package partitions: a table of its
  own, with offsets from the start of that partition.

## Example

```
Name                      Type            Subtype    Text
BPDT partition table      BPDT store
  Debug Launch Module     BPDT entry
  Secondary BPDT          BPDT entry
  ROM Boot Extensions     BPDT entry
  PMC                     BPDT entry
Padding                   Padding         Empty (FFh)
ROM Boot Extensions       BPDT partition
  CPD partition table     CPD store
  ...
PMC                       BPDT partition
```

The info of the table and of an entry:

```
Number of entries: 10
Version: 01h
Redundancy flag: 0h
Checksum: EE0D0000h
IFWI version: 0h
FITC version: 13.50.15.1521
```

```
Type: 9h
Partition offset: 0h
Partition length: 0h
Split sub-partition first part: No
Split sub-partition second part: No
Code sub-partition: No
UMA cacheable: No
```

## Layout

The table starts with a header of 18h bytes, then Ch bytes for each entry:

| Offset | Size | Field | Meaning |
|--------|------|-------|---------|
| 0h | 4 | Signature | 55AAh (green) or AA55AAh (yellow) |
| 4h | 2 | NumEntries | |
| 6h | 1 | HeaderVersion | 1 or 2 |
| 7h | 1 | RedundancyFlag | Reserved zero in version 1 |
| 8h | 4 | Checksum | |
| Ch | 4 | IfwiVersion | |
| 10h | 8 | FitcMajor, FitcMinor, FitcHotfix, FitcBuild | The version of the tool that built the image |

| Offset | Size | Field | Meaning |
|--------|------|-------|---------|
| 0h | 4 | Type | Bits 0-15 the type, bits 16-19 flags |
| 4h | 4 | Offset | From the start of the table, or of the table that lists an S-BPDT |
| 8h | 4 | Size | |

- **Flags:** bit 16 marks the first part of a split sub-partition, bit 17 the second part, bit 18 a code
  sub-partition, and bit 19 a partition that is UMA cacheable.
- **Checksum:** a version 2 header keeps a CRC32 of the header after the signature and of the entries, with the
  checksum field zeroed. What version 1 headers keep there is not known, so only its value is shown.
- **Types:** the known types have gaps, so the table of names decides which ones are known. Types 2Fh-33h and
  35h-39h are named after the CPD partition they hold, and 800h-802h, the OSSE partitions, likewise.
- **Split sub-partitions:** a partition can be split over two BPDTs; see "Split partitions" in
  [intel_cpd.md](intel_cpd.md).

## Messages

| Number | Level | Message |
|---|---|---|
| BPDT-001 | error | BPDT has an invalid size: its partitions end at ..., and ... bytes are left |
| BPDT-002 | error | BPDT region too small to fit BPDT partition table header |
| BPDT-003 | error | Too many BPDT partition table entries |
| BPDT-004 | error | BPDT region too small to fit BPDT partition table |
| BPDT-005 | error | BPDT partition has intersection with BPDT partition table, skipped |
| BPDT-006 | error | BPDT partition is located outside of the opened image, skipped |
| BPDT-007 | error | BPDT partition can't fit into its region, truncated |
| BPDT-008 | warning | BPDT partition is located inside another BPDT partition, skipped |
| BPDT-009 | error | BPDT partition intersects with previous one, skipped |
| BPDT-010 | warning | BPDT entry of unknown type found |
| BPDT-011 | error | BPDT partition table checksum is invalid |

BPDT-001 comes from the search in raw areas. A table found there that can't be parsed is RAW-005 in
[messages.md](../../messages.md).

## Decisions

- An entry with an offset of 0 or FFFFFFFFh, or a size of 0, is unused: it is shown in the table and leads to no
  partition.
- Partitions are placed in offset order. One that overlaps the table or the partition before it is skipped with a
  message, one that runs past the region's end is cut there, and the gaps between them are paddings.
- A partition ends with its contents, as [FPT partitions](intel_fpt.md) do. The parts of a split partition keep
  the sizes in the table, because their contents go on in the other part.
- The version of the ME is taken from the manifest of the Bring Up partition (FTPR), or of the ROM Boot
  Extensions (RBEP) when there is none.
- Nested tables stop at the nesting limit.

## Not done yet

- The checksum of version 1 headers isn't verified, because its algorithm is not known.

## For the image builder

- The offsets of an S-BPDT count from the start of the table that lists it, not from its own start.
- A changed table or entry needs the CRC32 of a version 2 header recomputed.
