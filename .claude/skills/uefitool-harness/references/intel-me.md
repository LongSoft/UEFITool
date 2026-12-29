# The ME parsers

The formats are described next to the code, in `common/formats/intel/`: `intel_ifwi.md` (the layouts of an ME
region), `intel_fpt.md`, `intel_bpdt.md` and `intel_cpd.md` (partition tables), `intel_me_code.md` (ME 6 to 10),
`intel_me_manifest.md`, `intel_cse_extension.md` and `intel_cpd_hashes.md`. BIOS regions of IFWI images use BPDT
and CPD too. This page has what the documents leave out.

## Partition tables

- **Where an FPT starts:** a header length of 30h means that a ROM bypass vector of 10h bytes is in front of
  `$FPT`. With 20h, those bytes are zeros when they are a vector, and otherwise there is none. Tables of version
  21h start at `$FPT`. The brute-force detector goes by these rules. To see the bytes in real images:
  `harness.py survey "type == 'FPT store'" --before 16`.
- **Contents of partitions:** code partitions start with a CPD (ME 11 and later), or with a manifest, `$MN2` or
  `$MAN` (ME 2 to 5). Data partitions such as MFS have neither. One without modules never displaces another, so MFS
  stays whole.
- **Type 34h of a BPDT,** the SOC ESE package, holds a BPDT and no CPD.
- **Split partitions:** in Apollo Lake and Gemini Lake images, the second part of the OBB holds the volumes OA3,
  NvStorage and NvStorageBp. The joined partition has data at two places (`SPLIT_ITEM_RECORD`). So code that reads
  the bytes of a leaf takes `TreeModel::wholeBody`, and code that turns a base into an offset takes the item that
  `findByBase` gives.
- **A CPD without a partition around it,** such as a whole file: `parseCpdRegion` adds the table and the partitions
  next to each other below the parent it is given, so give it an item for the whole.

## Checksums and hashes

- **Placeholders:** update images can have placeholder checksums. `isMeRegionFile` takes any checksum when the ROM
  bypass vector is all FFh or zeros. Update images of ME 6 and 7 start with a manifest instead, and go to
  `parseMeUpdateImage`.
- **Byte order:** the hash in `$MCP` is in the usual order, and those of modules and in `$UDC` are reversed.
- **Before you write a checksum check,** survey the bytes of real images. Test the branch that none of them reaches
  by flipping a bit in a scratch copy.

## The flash descriptor

Described in `intel_flash_descriptor.md` and `intel_image.md`. Beyond that:
- **CPU straps** of Tiger Lake and later are at `(MIP base << 4) + (FLMAP2 & FFCh)`. Meteor Lake S and some servers
  keep the older base and count. Nothing in the descriptor marks the form, so the parser goes by an IFWI 1.7 ME
  region and the reserved bits of FLMAP2.
- **The EC access bit** is `1 << 8`. VSCC tables of ICH9 leave unused slots zero.
- **Which item has which field:** the Intel image has the flash chips, regions, masters and straps. The descriptor
  region has the reserved vector, the access settings and the tables of BIOS access and VSCC.
- **Top swap** exchanges the two topmost blocks below 4 GB, of 64 KB to 8 MB, by inverting one address bit
  (`topSwapped`). A block in one of them that is linked for the other is right, not damaged.
- **A layout that the parser doesn't know** doesn't show in the snapshots. Find the images that have it by reading
  the descriptors from their bytes.
