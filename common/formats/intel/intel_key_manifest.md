# Intel Boot Guard key manifests

The second part of the chain of [Boot Guard](intel_boot_guard.md). The startup ACM verifies the key manifest, whose key
has its hash in the fuses of the chipset. The manifest holds hashes of other keys, first of all the one that signs the
boot policy. So a manufacturer can change these keys without touching the fuses.

- **Code:** `intel_key_manifest.h` has the structures with all their fields, `intel_key_manifest.cpp` the parser,
  `intel_key_manifest_tests.cpp` the tests.
- **Items:** one item for each manifest, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `BootGuardKeyManifest` | | Boot Guard key manifest |

## Where it is

In a raw area: a raw file or section, or between the volumes. The FIT has an entry for it.

## Example

```
Name                      Type
Boot Guard key manifest   Boot Guard key manifest
```

Its info, when the FIT lists the manifest:

```
Version: 21h
KM version: 10h
KM SVN: 00h
KM ID: 01h
Key manifest signature: valid
Boot policy key hash: valid
```

The Security tab shows the rest of the manifest that the FIT lists: the hashes, the key, the hashes of the key that the
fuses can hold, and the signature.

## Layout

There are two versions. Both start with the signature `__KEYM__` and end with a [key signature](intel_key_signature.md),
which signs everything in front of it.

Version 1, with a version number below 20h:

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `INTEL_KEY_MANIFEST_V1_HEADER` | version, security version number and ID, algorithm and size of the hash |
| 10h | | the hash of the key of the boot policy |
| behind it | | the key signature |

Version 2, with a version number of 20h and more:

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `INTEL_KEY_MANIFEST_V2_HEADER` | version, offset of the key signature, security version number and ID, number of hashes |
| 18h | `INTEL_KEY_MANIFEST_HASH_HEADER` | usage, algorithm and size of the first hash |
| 24h | | the first hash, and behind it the others in the same way |
| `KeySignatureOffset` | | the key signature |

The usage of a hash says what its key signs:

| Usage | What |
|-------|------|
| 1 | the boot policy |
| 2 | the FIT patch manifest |
| 4 | the ACM manifest |
| 8 | SDEV |
| 10h | [PFR blocks](intel_pfr.md), as their root key |

- **The hash of a key** covers its modulus alone in both versions, without the exponent.
- **Exponent:** some manifests of version 1 are signed with the exponent 17, while their key states 10001h. The older
  modules use that exponent whatever the key states.

## How it is found

By `__KEYM__`, at any offset of a raw area. Code that looks for manifests holds these bytes too, so the hashes and the key
signature have to fit as well.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| KM-001 | error | Key Manifest without KM hashes | nothing vouches for the boot policy |
| KM-002 | error | Unable to parse Key Manifest | the FIT leads to something else, or the manifest is damaged |

Those about its signature and its key are in [intel_boot_guard.md](intel_boot_guard.md).

## Decisions

- **Only the manifest that the FIT lists is in the Security tab,** as nothing else vouches for one.
- **Several manifests:** a FIT should list one. If it lists more and they differ, none is checked, because nothing in the
  image says which one the processor takes.
- **All four hashes of the key are shown,** because the image doesn't say which one the fuses hold.
- **A manifest has at most `INTEL_KEY_MANIFEST_MAX_HASHES` (64) hashes,** one for each usage that the 64 bits of the
  field can name. Data with more of them isn't a key manifest.

## Not done yet

ECC signatures aren't verified.

## Not known

What the numbers `KmVersion` and `KmId` are used for beyond telling manifests apart.

## For the image builder

A change needs a new signature. The boot policy has to be signed with the key whose hash is in the manifest. An integrity
record covers the signed part, and a signature block record the key and the signature behind it.
