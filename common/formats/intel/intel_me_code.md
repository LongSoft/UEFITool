# ME 6 to 10 code partitions

Before CSE, the code partitions of ME 6 to 10 and TXE 1 and 2 start with a manifest that lists their modules,
instead of a [code partition directory](intel_cpd.md). Update images of ME 6 and 7 hold such partitions one after
another, without a partition table.

- **Code:** `intel_me_code.h` has the layouts, `intel_me_code.cpp` the parser, `intel_me_code_tests.cpp` the tests.
- **Items:** the manifest, with an item for each module entry and each extension, then the modules in the order
  of their offsets, with paddings between them. Huffman modules share a chunk table and the data behind it, which
  are items of their own, and are shown unpacked below the data. An update image is an item with its partitions inside.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `MeModule` | `ManifestMeModule` | ME module, "Manifest" |
| `MeManifestEntry` | `ModuleMeManifestEntry` | ME manifest entry, named by the module |
| `MeManifestEntry` | `ExtensionMeManifestEntry` | ME manifest entry, named by its signature, such as `$MCP` |
| `MeModule` | `ChunkTableMeModule` | ME module, "Chunk table" |
| `MeModule` | `HuffmanDataMeModule` | ME module, "Huffman data" |
| `MeModule` | `CodeMeModule` | ME module, named by the module |
| `Image` | `MeUpdateImage` | Image, "ME update image" |
| `MePartition` | `CodeFptPartition`, `GlutFptPartition` | ME partition of an update image, named by the partition |

## Where it is

- In the code partitions of an ME partition table (FPT) of ME 6 to 10 and TXE 1 and 2, including those found
  behind the last entry of the table by their manifests.
- As a whole file: an ME 6 or 7 update image, which starts with a manifest. Later update images have a partition
  table and parse as ME regions.

## Example

```
Name                Type               Subtype        Text
FTPR                FPT partition      Code
  Manifest          ME module          Manifest
    UPDATE          ME manifest entry  Module
    KERNEL          ME manifest entry  Module
    ...
    Padding         Padding            Empty (FFh)
    $MCP            ME manifest entry  Extension
    $SKU            ME manifest entry  Extension
  Padding           Padding            Empty (FFh)
  Chunk table       ME module          Chunk table
  Huffman data      ME module          Huffman data
    KERNEL          ME module          Code
    ...
  UPDATE            ME module          Code
  ...
```

The info of a module entry:

```
Compression algorithm: Huffman
Module offset: A00h
Packed size: 38374h (230260)
Code size: 51000h (331776)
Memory size: 5C2E4h (377572)
Memory address: 200F8000h
Entry point: 200F8000h
Flags: 0001D096h
Unknown: 0h
Image hash: ca82da0994b3390ba27b7dd03232b52f591627abb18e215a0092bda8be707bee
```

The info of an unpacked Huffman module:

```
Compression algorithm: Huffman
Chunks: 324, 4 of them empty
Image hash: valid
  Stored hash: ca82da0994b3390ba27b7dd03232b52f591627abb18e215a0092bda8be707bee
```

## Layout

The manifest has the header of the [ME manifest](intel_me_manifest.md), with the number of module entries in its
Reserved1 field, then the RSA key and signature, the partition name and 8 bytes. The module entries follow, 60h
bytes each (80h in TXE 1 and 2, which end with zeros), with a blank one behind them, then the extensions. Update
partitions of ME 6 have no blank entry. The header length and the size count dwords.

| Offset | Size | Field | Meaning |
|--------|------|-------|---------|
| 0h | 4 | Signature | `$MME` |
| 4h | 16 | Name | |
| 14h | 32 | Hash | SHA-256 of the unpacked module, byte-reversed |
| 34h | 4 | MemoryAddress | |
| 38h | 4 | Offset | From the start of the partition; Huffman modules have the one of their chunk table |
| 3Ch | 4 | CodeSize | |
| 40h | 4 | PackedSize | 0 in some modules that aren't packed, and in the Huffman ones of ME 6 |
| 44h | 4 | MemorySize | |
| 48h | 4 | Unknown | |
| 4Ch | 4 | EntryPoint | |
| 50h | 4 | Flags | Bits 4-6 the compression: 0 none, 1 Huffman, 2 LZMA |
| 54h | 4 | Unknown2[0] | Shown as Unknown, a small number |
| 58h | 8 | Unknown2[1..2] | |

- **Extensions:** each starts with a signature that begins with `$` and a length in dwords. They don't follow each
  other without gaps, so each dword is looked at for the next one.
- **`$MCP`** (ME 7 and later): the code size and the manifest size, the partition's offset in the ME region, and the
  SHA-256 of all that follows the manifest, in the usual byte order. Since ME 8 the partition version follows it.
- **`$UPV`:** the partitions an update can replace on their own, with their versions.
- **Chunk table** (`LLUT`): the places of the chunks of all Huffman modules of the partition, 4 bytes each, behind a
  header with the count, the chunk size, the memory address and the size and offset of the Huffman data. Server
  firmware that comes twice in a region has two tables, one behind the other, for the two places of the partition.
- **Glue table** (`GLUT`): in ME 6, some partitions have no chunk table. Their chunks are in the one of the glue
  partition, which lists those of all partitions. The partition can end before the table does.

### Huffman modules

A module is cut into chunks of 400h bytes, or 1000h in some versions of ME 6. Each is packed on its own, and the chunks of
all modules are mixed in the data. A chunk that comes more than once is stored once.

- **First chunk:** the memory address of the module less that of the table, divided by the chunk size. The top 4 bits of
  both don't count. A module can start in front of the table, and its chunks there add nothing.
- **Table entry:** the place in the low 25 bits, counted as the data offset in the header is, and the kind above them:

| Kind | Meaning |
|------|---------|
| 0h | Stored |
| 20h | Packed with the symbols for code |
| 40h | Empty, adds nothing to the module: it is not a chunk of zeros |
| 60h | Packed with the symbols for data |

- **Codewords:** a chunk is a stream of them, highest bit first, that gives exactly the chunk size. Nothing tells how long
  the packed chunk is. ME 6 has a set of codes of its own, and all other versions share another one. Both sets have two
  symbols for each codeword, one for code and one for data.
- **Last chunk:** it is packed as a whole and cut at the code size of the module.
- **Hash:** the one in the module entry covers the chunks put together this way.

### Update images

- **Update images of ME 6:** the update partition's manifest has a `$UDC` extension for each code partition, with
  its name, offset, size and byte-reversed SHA-256, and a `$GLT` extension that places the glue partition.
- **Update images of ME 7:** the partitions follow each other at 1000h boundaries, each a manifest and the code
  whose size its `$MCP` gives, with FFh bytes up to the next one.

## Messages

| Number | Level | Message | Where |
|---|---|---|---|
| MECODE-001 | error | ... doesn't fit into its partition, skipped |  |
| MECODE-002 | error | ... starts in another module, skipped |  |
| MECODE-003 | error | Code hash of the partition is invalid |  |
| MECODE-004 | error | Module doesn't match its image hash |  |
| MECODE-005 | error | Decompression failed with error ... | module |
| MECODE-006 | error | Decompressed data is empty | module |
| MECODE-007 | error | ... partition hash is invalid | ME update image |
| MECODE-008 | error | ... can't be unpacked: ... | Huffman data |
| MECODE-009 | error | Huffman modules have chunks of an unknown size, ... | Huffman data |
| MECODE-010 | warning | Glue partition ends ... bytes behind the image | ME update image |
| MECODE-011 | info | Module is marked as LZMA, but isn't LZMA data, left packed | the partition's hash is valid |

## Decisions

- Modules are placed in the order of their offsets. One that runs past the partition or starts inside another is
  skipped with a message, and the gaps between them are paddings.
- The contents of a partition end behind its last module or the code that the hash in `$MCP` covers, whichever is
  further. The blank space that a partition table reserves behind them [isn't part of the
  partition](intel_fpt.md).
- A wrong code hash gives no message when a module of the partition is wrong too: programs that clean an ME erase whole
  modules, and then the hash says nothing new.
- Huffman modules without a chunk table use the one of the glue partition, and their data end where the next module
  starts. Without either table they stay a padding: the table is what places their data. Their partition keeps the size
  in the partition table.
- An update image can end a few bytes before its glue partition does. The partition is read as far as it goes then, with a
  warning. One that starts behind the end means that this is no update image.
- In an update image, places in the glue table count from the start of an ME region that isn't there. The chunk table of
  another partition tells where that partition would be, and all keep their distances.
- An LZMA module holds its unpacked data. The hash of a module covers that data, so it is checked for modules of
  every kind: LZMA ones, Huffman ones and those that aren't packed.
- TXE 2.0.5 and later have a module, PAVP, whose entry says LZMA, but whose data has no LZMA header and no pattern
  at all. What it is instead, nothing in the image tells. The valid `$MCP` hash over it shows that it was built
  like this, so it gets an info and stays packed. Without that proof, or with an LZMA header, a module that can't
  be unpacked is damaged.
- A manifest whose partitions can't be found makes no update image.
- Partitions of the names LOCL and WCOD come once for each language or chip. One with a single module has the name
  of that module as its Text and in its info.
- The result of each hash is recorded at the manifest entry that holds it, with the bytes it covers. The hash of a
  module that is erased or can't be unpacked is not verified.
- The record of a Huffman module's hash covers all Huffman data of the partition, as the chunks of its modules are mixed.
  The coverage of an unpacked module has the result of its own hash all the same, and that of the data has the worst one.
- A Huffman module that can't be unpacked or doesn't match its hash counts as erased when one of its chunks begins with
  erased bytes. That alone isn't enough, because a chunk of zeros can be packed as such bytes.
- `VE_FW_NAND` of ME 6 never matches its hash, so it isn't verified.
- The RSA signature of the manifest is verified like that of a newer one, see [Intel ME manifests](intel_me_manifest.md).
- Once the packed data of an image unpack to too much, with the message RAW-008, the modules behind that stay packed and
  their hashes aren't verified.

## For the image builder

- The `$MCP` hash covers all of the partition behind the manifest, and `$UDC` the whole partition, byte-reversed; a
  changed module changes both.
