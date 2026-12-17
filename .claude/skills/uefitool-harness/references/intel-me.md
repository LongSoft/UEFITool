# Intel ME structures and the rules the ME parsers follow

The ME region is parsed by `common/formats/intel/intel_ifwi.cpp` (IFWI 1.6 and 1.7) and `intel_fpt.cpp` (FPT);
BPDT and CPD are `intel_bpdt.cpp` and `intel_cpd.cpp`, which BIOS-side IFWI images use too. Each format's header
has its structures, and its `.md` file says what it verifies.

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
- **Names:** types 2Fh-33h and 35h-39h are named after the CPD partition they hold in Intel images (EFWP, DCOD,
  PCOD, ADSP, SOCC, EFWS, SSPH, PMCS, ACOD, CNVI). Type 34h, the SOC ESE package, holds a BPDT and no CPD. Known
  types have gaps, so the parser asks the name table whether a type is unknown.
- **Split sub-partitions:** a sub-partition can be split over two BPDTs. The second part goes on where the
  first part, listed in the other BPDT, stops. When the directory in the first part covers both, they are
  joined (`parseSplitPartitions`): the item across the cut is shown whole in the first part, and the second
  part gets an item for the rest of it, followed by the modules behind the cut. Parts that don't make a whole
  are parsed on their own, the second one searched for volumes like any raw area. In Apollo Lake and Gemini
  Lake images the second part of the OBB holds the OA3, NvStorage and NvStorageBp volumes.
  - Bit 16 of the entry's type dword marks the first part, the one with the directory, and bit 17 the second one,
    which comes first in the flash.
  - The joined partition has data at two places (`SPLIT_ITEM_RECORD`). Code that reads a leaf's bytes takes
    `TreeModel::wholeBody`, and code that turns a base into an offset takes the one `findByBase` gives.

## FPT partitions inside other partitions

- An update partition (FTUP) holds the NFTP, WCOD and LOCL partitions it updates.
- In some ME 11 images a debug launch module partition (DLMP) sits in the unused end of FTPR and runs into MFS.
- A partition with modules (one starting with a CPD) that starts inside the partition before it becomes that
  partition's child, cut at the outer partition's end with a message. From its start on, it takes the place of
  the outer partition's own contents, which are parsed only up to there (`addFptPartition` in `intel_fpt.cpp`).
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
  short. A module without metadata gets a "length adjusted" message only when its length runs past the region;
  ending where the next module starts is normal and gets none.

  - A CPD table can list the same bytes under two names, so an entry inside another one isn't always a fault.
  - All versions but ME 11, SPS 4 and ME 14.5 use the second set of Huffman codes.
- **LZMA modules** have three zero bytes behind the 13-byte header.
- **The hash of a module** covers its packed or its unpacked data, and no field says which.
- **A CPD without a partition around it,** such as a whole file that is one: `parseCpdRegion` adds the table and
  the partitions next to each other below the parent it is given, so give it an item for the whole.
- **Instance ID of a partition:** in the extension "Partition Info", or in "IFWI Partition Manifest" in newer
  versions, never in both. A BPDT can hold several PCOD or DCOD partitions with the same module names, which
  differ in their instance and platforms.

## Modules of ME 6 to 10

- **Manifest** (`$MAN`, `$MN2`): the header length and size count dwords. Module entries (`$MME`, 60h or 80h
  bytes) follow, with a blank one behind them, then extensions (`$MCP`, `$UPV`, `$SKU`, `$MMX`, `$DAT`).
  - The extensions aren't a chain without gaps, so search their tags at every dword.
  - `$MCP` has the size of the code without the manifest, and the SHA-256 of the code in the usual byte order.
    The hashes of modules are reversed.
- **Huffman data** is found through the chunk table (`LLUT`).
- **Update images of ME 6 and 7:** the next partition starts at the next multiple of 1000h. In ME 6, `$UDC` names a
  partition and has its reversed SHA-256, and `$GLT` leads to the end of its Huffman data.
- **Update images of later versions** keep code partitions behind the last entry of the `$FPT`, at steps of 1000h
  from the first one. Their manifests give their sizes.

## Checksums

- **FPT header:** the checksum8 covers HeaderLength bytes that end at the end of the 20h-byte header, so a
  HeaderLength of 30h takes in the 10h-byte ROM bypass vector before it. FPT 2.1 headers have a CRC32 over the
  header and its entries, with the CRC field zeroed.
- **ME update images** can carry placeholder checksums. Those of ME 8 and later parse as ME regions, with any
  checksum when their ROM bypass vector is all FFh or zeros (`isMeRegionFile`). Those of ME 6 and 7 start with a
  manifest instead of a partition table and parse as ME update images (`parseMeUpdateImage` in
  `intel_me_code.cpp`).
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
- **Which item has which field:** the Intel image item has the flash chips, regions, masters and straps. The
  descriptor region item has the reserved vector, the access settings and the tables of BIOS access and VSCC.
- **Top swap** exchanges the two topmost blocks below 4 GB, of 64 KB to 8 MB, by inverting one address bit
  (`topSwapped`). A block in one of them that is linked for the other is right, not damaged.
- A layout the parser doesn't know yet doesn't show in the snapshots, so find the images that use it by
  reading their descriptors from the bytes.
