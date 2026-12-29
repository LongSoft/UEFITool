# CSE manifest extensions

Behind the header of a CSE manifest, and in the metadata of a module, are extensions: each a type and a length,
then data of its type. They name the partition and its version, list the modules with their hashes, the keys a
key manifest holds, the processes and threads of a module, and more.

- **Code:** `intel_cse_extension.h` has the layouts, `intel_cse_extension.cpp` the parser,
  `intel_cse_extension_tests.cpp` the tests. [Intel ME manifests](intel_me_manifest.md) is about the header in
  front of them.
- **Items:** one for each extension, named after its type. An extension with entries keeps its fixed part as its
  header, and each entry is an item of its own.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `CpdExtension` | | CPD extension, named after its type |
| `CpdExtensionEntry` | | CPD extension entry, named after what it describes |

## Where it is

- In the body of a manifest entry of a CPD (`FTPR.man`), behind the header with its key and signature.
- In a metadata entry of a CPD (`rbe.met`), which holds the extensions of one module.

Types 1Bh and 1Ch mean one thing in a metadata entry (IV Metadata, IPL Metadata) and another in a manifest (Key
Revocation, Sub-binary Info).

Type 2Bh, the Port ID List, is the last extension of the OSSE's key manifest, in the OSSE region and in updates that hold
only the firmware of this engine. The list belongs to the generation of the chip, whoever made the image. It has a count
at 8h and as many entries of 32 bits behind it, which are items:

| Bits | Meaning |
|------|---------|
| 0-15 | Port ID, the number of a unit on the internal bus of the chip |
| 16-30 | 0 |
| 31 | A flag of unknown meaning |

This was worked out from the form of the numbers and the place of the list, and the name is ours. The numbers look
like the port IDs of the platforms that have the list, and F240h is that of the CSME. The other units aren't known.
The list is likely the ports that the OSSE may use, which isn't proven.

## Example

```
Name                       Type                   Subtype    Text
RBEP.man                   CPD partition          Manifest
  Signed Package Info      CPD extension
    rbe                    CPD extension entry
  IFWI Partition Manifest  CPD extension
```

The info of an extension starts with its type, then its own fields:

```
Type: 16h
Partition name: RBEP
Partition length: 23000h
...
Instance ID: 1h
Hash algorithm: 2h
Hash size: 20h
...
Partition hash: 4445165922aba96d5f9d7557769787dc7a3656d88de1c2984ab71394601f7d0d
```

## Layout

| Offset | Size | Field | Meaning |
|--------|------|-------|---------|
| 0h | 4 | Type | The kind of extension |
| 4h | 4 | Length | In bytes, with this header |
| 8h | | | Data of the type: a fixed part, then entries for some types |

The extensions follow each other without gaps. What follows the last one that fits is padding.

## How it is found

The formats that hold a manifest or metadata entry parse its body as extensions, from its start to its end. An
extension that is shorter than its header or runs past the end ends the list.

## Instance IDs

A table can have several partitions of the same name, such as a LOCL for each language or a PCOD for each
platform, and from ME 11 on only the instance ID in the manifest tells them apart. It is in the extension "Partition
Info", or in "IFWI Partition Manifest" in newer versions, never in both. For LOCL, WCOD, PCOD and DCOD
partitions it becomes the partition's Text and a line of its info.

## Messages

Two messages of CPD partitions in [intel_cpd.md](intel_cpd.md) are about extensions: CPD-021 about the hash of
an IFWI Partition Manifest that is longer than the field it is in, and CPD-022 about an extension of an unknown
type.

## Decisions

- Extensions of unknown types are items with the type in their name, so their bytes are still shown.
- At most 4096 entries of an extension are items. The rest is padding.

## For the image builder

The extensions of a manifest are covered by its signature: a changed extension needs a new signature.
