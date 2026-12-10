# Intel ME structures and the rules the ME parsers follow

The ME region is parsed by `common/meparser.cpp` (FPT, IFWI 1.6 and 1.7); BPDT and CPD are in
`common/ffsparser.cpp` (`parseBpdtRegion`, `parseCpdRegion`), because BIOS-side IFWI images use them too.
Structures are in `common/me.h` and `common/ffs.h`.

## Layouts of the ME region

- **FPT** (`$FPT`): a partition table. Code partitions (FTPR, NFTP, ...) start with a CPD (ME 11 and later)
  or hold a `$MN2` manifest (`$MAN` on ME 2 to 5); data partitions such as MFS don't.
  - **Where it starts:** at a 10h-byte ROM bypass vector before `$FPT`, when there is one. A header length of
    30h takes the vector into the header checksum; it usually holds ARM code, sometimes zeros. With 20h, the
    10h bytes before `$FPT` are zeros (a vector) or there is no vector. FPT 2.1 headers (version 21h) start at
    `$FPT`. The brute-force FPT detector places a table by these rules, which this shows in the corpus:
    `harness.py survey "kind == 'FPT store'" --before 16`.
- **IFWI 1.6** (`IFWI_16_LAYOUT_HEADER`): a ROM bypass vector, the data partition, five boot partitions and a
  checksum. Each partition holds a BPDT.
- **IFWI 1.7** (`IFWI_17_LAYOUT_HEADER`): like 1.6 with a header size, flags and a checksum after the ROM
  bypass vector, and a temp page entry after the boot partitions.
  - The header size counts from the end of the ROM bypass vector. 40h is the usual size; 48h adds one more
    entry, the error log (offset and size).
  - The error log area is also the ELOG partition of the data partition, so it gets no item of its own.
  - The header takes the declared size only when it ends before the data partition and inside the region.
- **BPDT** (`55AAh` green, `AA55AAh` yellow): entries of type, offset and size. An entry of type 5 points to
  an S-BPDT, a second table of the same format.

## BPDT entries

- **Nested BPDTs:** a partition of type 2Eh (EFW) or 34h holds a BPDT of its own, with offsets from the
  partition's start. Any partition that starts with a BPDT signature, other than an S-BPDT, is parsed as one.
  Both stop at the nesting limit, and the signature is read only when the partition has four bytes for it.
- **Names:** types 2Fh-39h are named after the CPD partition they hold in Intel images (EFWP, DCOD, PCOD, SOCC,
  EFWS, SSPH, PMCS, ACOD, CNVI). Type 34h holds a BPDT and no CPD, so it stays unknown. Known types have gaps,
  so the parser asks the name table whether a type is unknown.
- **Split sub-partitions:** a sub-partition can be split over two BPDTs. The second part goes on where the
  first part, listed in the other BPDT, stops, so its modules can't be placed from the second part alone. It
  is searched for volumes like any raw area: in Apollo Lake and Gemini Lake images the second part of the OBB
  holds the OA3, NvStorage and NvStorageBp volumes.

## FPT partitions inside other partitions

- An update partition (FTUP) holds the NFTP, WCOD and LOCL partitions it updates.
- In some ME 11 images a debug launch module partition (DLMP) sits in the unused end of FTPR and runs into MFS.
- A partition with modules (one starting with a CPD) that starts inside the partition before it becomes that
  partition's child, cut at the outer partition's end with a message. From its start on, it takes the place of
  the outer partition's own contents, which are parsed only up to there (`MeParser::addFptPartition`).
- A partition covering the same range as the one before it is skipped as a copy. A partition without modules
  never displaces another, so MFS stays whole.

## CPD and modules

- **Modules that are CPDs:** some modules, such as the oem.key of a Bring Up partition, are a CPD of their own
  with a manifest. They are parsed as a CPD, within the nesting limit.
- **Huffman modules** (ME 11 and later) start with a chunk table: one UINT32 per 4 KB of uncompressed data, the
  low 25 bits the chunk's offset from the end of the table, the top bits flags (C0h, 40h). A module's size:
  - with a `.met` metadata module: the compressed size it gives, exact;
  - without one (ME 11): up to the next module, which leaves an FFh alignment tail of up to FF4h bytes;
  - the last module without one: the table's length.

  Checked over every Huffman module of the corpus: each chunk starts inside its item, so no item cuts data
  short. The "compressed but doesn't have metadata, length adjusted" message shows on every ME 11 module.

## Checksums

- **FPT header:** the checksum8 covers HeaderLength bytes that end at the end of the 20h-byte header, so a
  HeaderLength of 30h takes in the 10h-byte ROM bypass vector before it. FPT 2.1 headers have a CRC32 over the
  header and its entries, with the CRC field zeroed.
- **ME update images** carry placeholder checksums, and aren't parsed as ME regions.
- These rules came from the bytes of real images. Survey the bytes before writing a checksum check, and test
  the branch no real image reaches by flipping a bit in a scratch copy.

## The descriptor of Meteor Lake and later

- **A 16 KB region:** the descriptor, Backup 1, Backup 2 and Spare, 4 KB each.
- **Hash** at 320h: SHA-256 over the descriptor with the hash field set to FFh bytes, its dwords byte-swapped
  and stored in reverse order. The recovery policy is at 340h, and an FDV manifest (`$MN2`) at 800h.
- **Regions:** 9 is Padding and 10 is ESE (OSSE).
- **CPU straps** sit at `(MIP base << 4) + (FLMAP2 & FFCh)` from Tiger Lake on.
- **Older facts the parser relies on:** the EC access bit is `1 << 8`; ICH9 VSCC tables leave unused slots
  zero.
- A layout the parser doesn't know yet doesn't show in the snapshots, so find the images that use it by
  reading their descriptors from the bytes.
