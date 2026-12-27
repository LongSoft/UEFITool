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

Type 2Bh is the last extension of key manifests in an OSSE region. It has a count at 8h and as many numbers of 32
bits behind it, which are items. What they mean isn't known, so it goes by its number.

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
extension of length 0 or one that runs past the end ends the list.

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

## For the image builder

The extensions of a manifest are covered by its signature: a changed extension needs a new signature.
