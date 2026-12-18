# CPD partitions

From ME 11 on, the code of the CSE and of the firmware it loads is kept in code partition directories (CPD). A
directory lists its entries by name: a manifest (`.man`), the metadata of each module (`.met`) and the modules,
packed with LZMA or Huffman codes, or as they are.

- **Code:** `intel_cpd.h` has the layouts, `intel_cpd.cpp` the parser, `intel_cpd_tests.cpp` the tests.
  [Intel ME manifests](intel_me_manifest.md) and [CSE manifest extensions](intel_cse_extension.md) are about the
  manifest and metadata entries.
- **Items:** one for the directory, with an item for each of its entries, and one for each partition an entry
  leads to. The partitions are the directory's siblings, below the item the directory is in.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `CpdStore` | | CPD store, "CPD partition table" |
| `CpdEntry` | | CPD entry, named like the entry |
| `CpdPartition` | `ManifestCpdPartition` | CPD partition, Manifest |
| `CpdPartition` | `MetadataCpdPartition` | CPD partition, Metadata |
| `CpdPartition` | `CodeCpdPartition` | CPD partition, Code |

## Where it is

- In a partition of an ME partition table (FPT) or of a BPDT.
- In a file that holds one CSE partition, such as an update of the Integrated Sensor Hub. The file becomes an ME
  partition named as the directory, with the directory's items in it.
- Split over two boot partitions of a BPDT, the first part with the directory, the second one with the rest of the
  code (see "Split partitions").
- In a module that is a directory of its own, such as the `oem.key` of a Bring Up partition.

## Example

```
Name                   Type            Subtype    Text
ROM Boot Extensions    BPDT partition             ROM Boot Extensions
  CPD partition table  CPD store
    RBEP.man           CPD entry
    rbe.met            CPD entry
    rbe                CPD entry
  RBEP.man             CPD partition   Manifest
  rbe.met              CPD partition   Metadata
  Padding              Padding         Empty (FFh)
  rbe                  CPD partition   Code
```

The info of the directory and of an entry:

```
Number of entries: 3
Header version: 1
Entry version: 1
Checksum: 73h, valid
```

```
Entry offset: 58h
Entry length: 344h
Huffman compressed: No
```

## Layout

The directory starts with a header of version 1 (10h bytes) or 2 (14h bytes, with a checksum), then 18h bytes
for each entry:

| Offset | Size | Field | Meaning |
|--------|------|-------|---------|
| 0h | 4 | Signature | `$CPD` |
| 4h | 4 | NumEntries | |
| 8h | 1 | HeaderVersion | 1 or 2 |
| 9h | 1 | EntryVersion | |
| Ah | 1 | HeaderLength | |
| Bh | 1 | HeaderChecksum | Version 1; reserved in version 2 |
| Ch | 4 | ShortName | The name of the partition |
| 10h | 4 | Checksum | Version 2 only |

| Offset | Size | Field | Meaning |
|--------|------|-------|---------|
| 0h | Ch | EntryName | |
| Ch | 4 | Offset | Bits 0-24 the offset from the start of the directory, bit 25 set for a Huffman module |
| 10h | 4 | Length | |
| 14h | 4 | Reserved | |

## Modules

- **Huffman modules** start with a chunk table: one dword per 4 KB of unpacked data, the low 25 bits the chunk's
  offset from the end of the table, the top bits flags (C0h, 40h). The length in the entry means nothing, so a
  module's size comes:
  - with a `.met` metadata entry: from the compressed size its Module Attributes extension gives, exactly;
  - without one (ME 11): up to the next module, which leaves an FFh alignment tail of up to FF4h bytes;
  - for the last module without one: from the table's length.

  A module without metadata gets the message "length adjusted" only when it runs past the data; ending where the
  next module starts is normal.
- All versions but ME 11, SPS 4 and ME 14.5 use the second set of Huffman codes, which the version of the manifest
  tells.
- **LZMA modules** have three zero bytes behind the 13-byte header.
- **The hash of a module** in its metadata covers its packed or its unpacked data, and no field says which. The other
  hashes of a partition are in [Hashes of CSE partitions](intel_cpd_hashes.md).
- A directory can list the same bytes under two names, so an entry inside another one isn't always a fault.

## Split partitions

A partition can be split over two BPDTs. The second part goes on where the first part, listed in the other BPDT,
stops. Bit 16 of the BPDT entry's type marks the first part, the one with the directory, and bit 17 the second
one, which can come first in the image. When the directory in the first part covers both, they are joined: the item
across the cut is shown whole in the first part, and the second part gets an item for the rest of it, followed by
the modules behind the cut. Parts that don't make a whole are parsed on their own, the second one searched like
any raw area.

The joined item has data at two places (`SPLIT_ITEM_RECORD`): its children lie in the whole of its data, and the
rest is an item of its own in the second part (`SPLIT_ITEM_REST_RECORD`).

## What is verified

- **Checksum:** version 2 keeps a CRC32 of the header and the entries, with the checksum field zeroed. Version 1
  keeps a checksum8 of the same bytes, which makes their sum zero; some directories cover the header alone, and
  that checksum is valid too. The result is in the directory's info.
- **Hashes** of the partition, its metadata and its modules, see [Hashes of CSE partitions](intel_cpd_hashes.md), which
  has the messages CPD-023 and CPD-024 too.

## Messages

| Number | Level | Message | Where |
|---|---|---|---|
| CPD-001 | error | CPD too small to fit rev1 partition table header |  |
| CPD-002 | error | CPD too small to fit rev2 partition table header |  |
| CPD-003 | warning | Unknown CPD partition table header version ... |  |
| CPD-004 | error | CPD too small to fit the whole partition table |  |
| CPD-005 | error | Partition size mismatch between partition table (...) and partition metadata (...) |  |
| CPD-006 | warning | CPD metadata without a code partition |  |
| CPD-007 | error | CPD partition has intersection with CPD partition table, skipped |  |
| CPD-008 | error | CPD partition is located outside of the opened image, skipped |  |
| CPD-009 | error | CPD partition is compressed but doesn't have metadata and can't fit into its region, length adjusted |  |
| CPD-010 | error | CPD partition can't fit into its region, truncated |  |
| CPD-011 | warning | CPD partition is located inside another CPD partition, skipped |  |
| CPD-012 | error | CPD partition intersects with previous one, skipped |  |
| CPD-013 | error | CPD manifest partition is compressed or has an invalid header, not parsed |  |
| CPD-014 | warning | CPD manifest is signed with a leaked key (...), anyone can sign a modified one |  |
| CPD-015 | warning | CPD partition of unknown type found |  |
| CPD-016 | info | Partition is split over two boot partitions, ... |  |
| CPD-017 | error | Decompression failed with error ... | module |
| CPD-018 | error | Decompressed data is empty | module |
| CPD-019 | error | Decompressed size stored in metadata ... (...) differs from actual ... (...) |  |
| CPD-020 | error | Module matches its image hash neither compressed nor uncompressed |  |
| CPD-021 | warning | IFWI Partition Manifest hash size is ..., maximum allowed is ..., truncated |  |
| CPD-022 | warning | CPD extension of unknown type ... found |  |

CPD-014 is about a module that is a key file, such as `oem.key`, signed with a leaked key; a leaked key of the
partition's own manifest is ME-002 in [messages.md](../../messages.md). CPD-021 and CPD-022 come from the
[extensions](intel_cse_extension.md) of the manifest and the metadata.

## Decisions

- An entry for the very same bytes as the one before it is a second name for them: it is shown in the table and
  gets no item and no message.
- A module that is a directory of its own is parsed as one, within the nesting limit.

## Not done yet

Nothing.

## For the image builder

- A changed module changes the hash its metadata holds, see [Hashes of CSE partitions](intel_cpd_hashes.md).
- A module with unpacked data shows that data; the packed bytes are its body.
- A split partition is put back as its two parts, from the record of the joined item and that of the rest.
