# ME partition tables (FPT)

The flash partition table (`$FPT`) lists the partitions of an ME region: code partitions, data partitions such
as MFS, and others. It also starts the data partition of IFWI layouts, and newer update images.

- **Code:** `intel_fpt.h` has the layouts, `intel_fpt.cpp` the parser, `intel_fpt_tests.cpp` the tests.
- **Items:** the table with an item for each entry, then the partitions in offset order, with paddings between
  them. What a code partition holds is parsed below it: a [CPD](intel_cpd.md), the manifest and modules of
  [ME 6 to 10](intel_me_code.md), or a [BPDT](intel_bpdt.md). A data partition can hold a [CSE file
  system](intel_cse_fs.md).

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `FptStore` | `PrimaryFptStore`, `BackupFptStore` | FPT store, "FPT partition table" |
| `FptEntry` | `ValidFptEntry`, `InvalidFptEntry` | FPT entry, named by the partition |
| `FptPartition` | `CodeFptPartition`, `DataFptPartition`, `NvramFptPartition`, `GenericFptPartition`, `EffsFptPartition`, `UnknownFptPartition` | FPT partition of that type, named by its entry |
| `FptPartition` | `OneFptPartition`, `ZeroFptPartition` | FPT partition whose bytes are all FFh or all 00h |

## Where it is

- At the start of an ME region without an IFWI layout, and of the update images of ME 8 and later.
- At the start of the data partition of an IFWI 1.6 or 1.7 layout, and of some boot partitions of IFWI 1.7. With
  the redundancy flag of IFWI 1.7, a backup of the table follows it.
- In the brute-force mode, wherever a table that checks out is found.

## Example

```
Name                  Type           Subtype      Text
FPT partition table   FPT store      Primary
  PSVN                FPT entry      Valid
  FOVD                FPT entry      Valid
  ...
Padding               Padding        Empty (FFh)
PSVN                  FPT partition  Empty (FFh)
FOVD                  FPT partition  Generic
...
```

The info of the table:

```
ROM bypass vector: present
Number of entries: 20
Header version: 20h
Entry version: 10h
Header length: 30h
Flash cycle life: 0007h
Flash cycle limit: 0064h
UMA size: 10h
Flags: FFFFFC01h
FITC version: 9.1.10.1000
Checksum: D6h, valid
```

The info of an entry:

```
Partition offset: 47000h
Partition length: 88000h
Partition type: 00h (code)
Flags: copy to DRAM cache, built with length 1
```

## Layout

The table starts the region, or follows a ROM bypass vector of 10h bytes. Its header of 20h bytes is followed by
the entries, 20h bytes each.

| Offset | Size | Field | Meaning |
|--------|------|-------|---------|
| 0h | 4 | Signature | `$FPT` |
| 4h | 4 | NumEntries | |
| 8h | 1 | HeaderVersion | 10h, 20h or 21h |
| 9h | 1 | EntryVersion | |
| Ah | 1 | HeaderLength | |
| Bh | 1 | HeaderChecksum | Flags in version 21h |
| Ch | 4 | FlashCycleLife, FlashCycleLimit | Ticks and tokens to add in version 21h |
| 10h | 4 | UmaSize | SPS flags in version 21h |
| 14h | 4 | Flags | The CRC32 of the header and entries in version 21h |
| 18h | 8 | FitcMajor, FitcMinor, FitcHotfix, FitcBuild | The version of the tool that built the image |

| Offset | Size | Field | Meaning |
|--------|------|-------|---------|
| 0h | 4 | Name | |
| 4h | 4 | Owner | Shown unless all 00h or all FFh, as most entries leave it |
| 8h | 4 | Offset | From the start of the region |
| Ch | 4 | Size | FFFFFFFFh when it isn't set |
| 10h | 12 | Reserved | |
| 1Ch | 1 | Type, CopyToDramCache | Bits 0-6 the type: 0 code, 1 data, 2 NVRAM, 3 generic, 4 EFFS; bit 7 a flag |
| 1Dh | 1 | BuiltWithLength1 | Bit 7, a flag |
| 1Eh | 1 | BuiltWithLength2 | Bit 0, a flag |
| 1Fh | 1 | EntryValid | FFh for an entry that isn't valid |

- **ROM bypass vector:** it usually holds ARM code, sometimes zeros. A table at offset 0 has none.
- **Checksum:** the checksum8 of headers before version 21h covers HeaderLength bytes that end at the end of the
  header, so a length of 30h takes in the ROM bypass vector. Version 21h headers have a CRC32 over the header and
  the entries, with the CRC field zeroed. A wrong one is only in the info: update files for the ME hold a value
  that the firmware corrects when it writes the table.
- **FITC version:** tables written without one have FFFFh in all four fields.
- **Backup:** in an IFWI 1.7 layout with the redundancy flag, a copy of the table stands 1000h bytes behind it.
  Server firmware keeps one in a partition of its own, FPTB.

## Messages

| Number | Level | Message |
|---|---|---|
| FPT-001 | error | Region too small to fit the FPT partition table header |
| FPT-002 | error | Too many FPT partition table entries |
| FPT-003 | error | ME region too small to fit the FPT partition table |
| FPT-004 | error | Corrupted ME region, too many header entries |
| FPT-005 | error | ME partition has intersection with ME partition table, skipped |
| FPT-006 | error | FPT partition is located outside of the opened image, skipped |
| FPT-007 | error | FPT partition can't fit into the region, truncated |
| FPT-008 | error | FPT partition crosses the end of the one it starts in, truncated |
| FPT-009 | info | FPT partition is located inside another FPT partition, skipped |
| FPT-010 | error | FPT partition intersects with previous one, skipped |

## Decisions

- An entry with an offset of 0 or FFFFFFFFh, a size of 0 or EntryValid FFh leads to no partition; it stays in
  the table.
- Partitions are placed in offset order. One that overlaps the table is skipped, one that runs past the region is
  cut at its end.
- The last partition of older firmware, such as NFTP, often has a size of FFFFFFFFh. That is no size, so it takes
  the rest of the region without a message, and the info of its entry says that the size isn't set. When another
  partition starts behind it, something is wrong with the table, and FPT-007 comes as for any other size that
  doesn't fit.
- A partition that starts with a CPD and starts inside the partition before it becomes that partition's child,
  cut at the outer partition's end: update partitions (FTUP) hold the partitions they update, and a debug launch
  module (DLMP) can sit in the unused end of FTPR. From its start on, it takes the place of the outer partition's
  own contents. Other partitions that start inside the one before are skipped with a message, as are copies of the
  one before.
- The entry of DLMP can reserve more than is left of FTPR, and with it the first bytes of the next partition. That
  gives a message only when it cuts the contents of DLMP, and its info shows the size in the table.
- The table often reserves more space for a code partition than it uses. The partition ends at the length its
  manifest states, or behind its last item when that is further or the manifest states none. The blank rest is a
  padding behind the partition, together with a gap up to the next one that is blank alike. The hashes and
  signatures of a partition cover its contents and not that rest. The info shows the size in the table as
  "Reserved size" where it differs. A rest that isn't blank stays in the partition.
- Update images hold more code partitions behind the last one the table lists. Each starts at a 1000h boundary
  counted from the first of them, and has its size from its manifest, or in older firmware from the entry of the
  partition with the same name. Their info says the table has no entry for them.
- The version of the ME is that of FTPR, else of RBEP, else of CODE in firmware older than FTPR.

## Not done yet

- The meaning of the flags of the header isn't shown.

## For the image builder

- A changed header or entry needs the checksum8 or CRC32 recomputed, and a backup table its copy.
