# Intel FSP boot manifest

The hashes of the parts of Intel's FSP, signed with a key of its own. The ranges of a Boot Policy can leave the FSP out,
and then only this manifest covers it.

- **Code:** `intel_fsp.h` has the structures, `intel_fsp.cpp` the parser, `intel_fsp_tests.cpp` the tests.
- **Items:** one item for the manifest.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `FspManifest` |  | FSP manifest |

## Where it is

In the boot block, outside of any volume. An image with several copies of the boot block has one in each copy. Newer
images have an entry for it in the [FIT](intel_fit.md), of type 0Dh. That entry can also lead to blank room for a manifest.

## Example

```
Name                      Type
Intel FSP boot manifest   FSP manifest
```

Its info:

```
Version: 10h
FSP version: 02.11.0026.1431
Signature: valid
FSP-T hash: valid
```

The Security tab lists all hashes and ranges, the key and the signature.

## Layout

| Structure | What |
|-----------|------|
| `INTEL_FSP_MANIFEST_HEADER` | the tag `__FBMS__`, the offset of the key signature, the version of the FSP |
| `INTEL_FSP_HASH_LIST` | hashes of something that isn't known |
| 6 bytes | the last one is the number of components |
| `INTEL_FSP_HASH_LIST` for each component | its hashes, each behind an `INTEL_FSP_HASH_HEADER` |
| `INTEL_FSP_RANGE_LIST` for each component | its ranges, each an `INTEL_FSP_RANGE` |
| key signature | see [intel_key_signature.md](intel_key_signature.md) |

The components are FSP-T (0), FSP-M (1) and FSP-S (2).

## How it is found

By its tag. Its lists have to end right at a key signature, because code that looks for manifests holds the tag too. A
manifest that is the body of a raw file stays with that file.

## What is verified

- **Signature:** RSASSA-PSS over the manifest up to its key.
- **FSP-T hash:** the first SHA-384 or SHA-256 hash, over the ranges that aren't marked as left out.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| FSP-001 | error | FSP-T has an invalid hash in the Intel FSP boot manifest | FSP-T or its hash was changed |
| FSP-002 | error | Intel FSP boot manifest signature is invalid | The manifest was changed |
| FSP-003 | error | Unable to parse FSP Boot Manifest | the FIT leads to something else, or the manifest is damaged |

## Decisions

- **The scheme that the signature states isn't used.** It is the one of PKCS#1 v1.5, but the signatures are PSS.
- **All copies have the addresses of the last one.** The processor starts from the last copy of the boot block. So the
  ranges of each copy are looked up next to it.

## Not done yet

The hashes of FSP-M and FSP-S aren't verified. Both are compressed in the flash, and their ranges count from the start of
the unpacked data.

## Not known

What the first list of hashes is for, and who verifies it.

## For the image builder

FSP-T can't change or move without a new manifest, which needs the key. An integrity record covers the signed part of the
manifest, and a signature block record the key and the signature behind it.
