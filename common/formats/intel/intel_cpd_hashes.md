# Hashes of CSE partitions

A [CPD partition](intel_cpd.md) of the CSE holds hashes of its parts, so that the one signature of its
[manifest](intel_me_manifest.md) protects all of them.

- **Code:** `intel_cpd_hashes.h` has what the parser of the directory hands over, `intel_cpd_hashes.cpp` verifies the
  hashes, `intel_cpd_hashes_tests.cpp` has the tests. The structures are those of the
  [extensions](intel_cse_extension.md), in `intel_cse_extension.h`.
- **Items:** none. The results are shown at items of the partition.

## Where it is

| Hash | Held by | Covers |
|------|---------|--------|
| Metadata hash | an entry of the manifest's extension Signed Package Info, Extended Signed Package Info or Partition Info | the `.met` entry of a module |
| Image hash | the extension Module Attributes of the `.met` entry | the module |
| Partition hash | the manifest's extension Partition Info or IFWI Partition Manifest | the partition without its manifest |

## Example

The info of a `.met` entry, of its module and of an IFWI Partition Manifest:

```
Hash in the manifest: valid
```

```
Image hash: valid
```

```
Hash of partition data: valid
```

## Layout

The hashes are SHA-256 or SHA-384, which their size tells, and are stored in reverse order.

The partition hash covers everything in front of the manifest, which is the directory and the data between the two, if
there is any. Everything behind the manifest follows, up to the partition's length in the same extension, with any other
partition that starts inside of this one, such as DLMP in FTPR. Some partitions differ:

- The hashed data can end with the last entry of the directory, before the length does.
- Some of these have the hash of a directory whose checksum was still zero.

No field says which of these a partition has, so they are tried in this order.

## How it is found

By the directory, once its manifest, metadata and modules are in the tree. Entries of the manifest are matched with
the metadata by the names of the modules, or by the full name of the metadata, such as `iunit.met`.

## What is verified

- **Metadata** against the hash in the manifest. When two extensions list a module with different hashes, one of them
  has to match: a Partition Info without a partition hash can hold hashes of other metadata.
- **Modules** against the hash in their metadata. It covers the module as it is stored or, for a packed one, the packed
  or the unpacked data. A module that differs is not verified when it is erased, encrypted or can't be unpacked.
- **The partition hash.** A hash that matches none of the ranges above is invalid when the metadata or a module of the
  partition is, and not verified otherwise. What was parsed of a partition can end before its length does: at another
  partition inside of it, or at the last item of one that brute-force search found. The rest is read from the image
  then, and the hash is not verified when the image has no such bytes.

Each result is recorded at the item that holds the hash, as `MeModuleHash` or `MePartitionHash`, with the bytes the hash
covers. A hash of a split partition can have ranges in both parts. Hashes in decompressed data are verified and not
recorded, because records are about bytes of the image.

## Messages

| Number | Level | Message | Where |
|---|---|---|---|
| CPD-023 | error | Metadata doesn't match its hash in the manifest |  |
| CPD-024 | error | Module doesn't match the hash in its metadata | a module that isn't unpacked |

A packed module that matches its hash neither way is CPD-020 of [CPD partitions](intel_cpd.md).

## Decisions

- **No message for a partition hash that isn't verified.** Whole groups of genuine partitions have one whose range isn't
  known.
- **A module that the manifest lists without metadata** has the hash of no data there, so nothing is compared. The
  partition hash covers it.

## Not done yet

Nothing.

## Not known

- What the partition hash covers in the FTPR partition of the small ME firmware of Macs, and in some Bring Up partitions
  of servers.

## For the image builder

- A changed module changes the hash in its metadata, that changes the metadata hash in the manifest, and both change the
  partition hash. The manifest is signed, so none of them can be brought up to date without its key.
- The checksum of the directory is covered by the partition hash, apart from the partitions hashed with a zeroed one,
  whose records leave it out.
