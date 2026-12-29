# Intel ME manifests

The firmware of Intel's ME, TXE and CSE is signed in manifests. A manifest starts with a header that names its
version and size and ends with an RSA key and signature; the data of its kind follows the header. The same header
starts the code partitions of ME 6 to 10, the manifests and key files of CSE partitions, and the manifest of the
flash descriptor's hash in descriptors of 16 KB.

- **Code:** `intel_me_manifest.h` has the header, `intel_me_manifest.cpp` adds the item, verifies the signature
  and checks the key, `intel_me_manifest_tests.cpp` the tests.
- **Items:** the formats that hold a manifest add it with its header as the item's header. What follows the header
  is the body: the extensions of a CSE manifest, or the module entries and extensions of an ME 6 to 10 manifest.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `CpdPartition` | `ManifestCpdPartition` | CPD partition, Manifest, named like the entry (`FTPR.man`) |
| `MeModule` | `ManifestMeModule` | ME module, Manifest |

## Where it is

- **CSE partitions:** the entry of a CPD whose name ends with `.man`. Key files such as `oem.key` are a manifest
  with a key manifest extension, but in an entry of another name, so they stay code entries. Their signature is
  verified as that of a manifest is.
- **ME 6 to 10:** at the start of each code partition.
- **Descriptors of 16 KB:** at 800h, room for a manifest that signs the hash of the descriptor. The descriptor's
  info only says whether one is there; it isn't added as an item.

## Example

```
Name                     Type            Subtype    Text
ROM Boot Extensions      BPDT partition
  CPD partition table    CPD store
  RBEP.man               CPD partition   Manifest
    Signed Package Info  CPD extension
```

The info of the manifest lists the fields of its header, and the result of verifying its signature:

```
Header type: 4
Header length: 284h (644)
Header version: 10000h
Flags: 00000001h
Vendor: 8086h
Date: 2023-01-13
Size: 344h (836)
Version: 4.4.4.500
Security version number: 1
Modulus size: 100h (256)
Exponent size: 4h (4)
RSA signature: valid
```

## Layout

All sizes count dwords. The header is 80h bytes, then the key and the signature:

| Offset | Size | Field | Meaning |
|--------|------|-------|---------|
| 0h | 4 | HeaderType | 4 |
| 4h | 4 | HeaderLength | The length of the header, key and signature |
| 8h | 4 | HeaderVersion | 10000h with keys of 2048 bits, 21000h or 41002h with keys of 3072 bits |
| Ch | 4 | Flags | |
| 10h | 4 | Vendor | 8086h |
| 14h | 4 | Date | BCD, as yyyymmdd |
| 18h | 4 | Size | The size of the whole manifest |
| 1Ch | 4 | HeaderId | `$MN2` |
| 20h | 4 | Reserved1 | The number of modules in ME 6 to 10 |
| 24h | 8 | Version | Major, minor, bugfix and build, 16 bits each |
| 2Ch | 4 | SecurityVersion | |
| 30h | 48h | | Reserved |
| 78h | 4 | ModulusSize | |
| 7Ch | 4 | ExponentSize | 1 |
| 80h | | | The modulus, least significant byte first, the exponent, then the signature of the modulus's size |

The signature covers the header up to the key (80h bytes) and everything from the end of the header up to `Size`, as
one piece of data. It is stored like the modulus, least significant byte first. The header version tells the scheme:

| Header version | Key | Signature |
|----------------|-----|-----------|
| 10000h | 2048 bits | PKCS#1 v1.5 with SHA-256 |
| 21000h | 3072 bits | PSS with SHA-384 |
| 41002h | 3072 bits | PSS with SHA-384, then an XMSS key and signature up to `HeaderLength` |

The XMSS key and signature are the same as those of [Intel ACMs](intel_acm.md), and sign the SHA-384 of what the RSA
signature covers.

A manifest built without a signature has zeros in place of the modulus, the exponent and the signature.

## What is verified

The RSA signature, with the key in the header, shown as "RSA signature": valid, invalid, not set when the key and the
signature are zeros, or not verified with the reason, such as a header version whose scheme isn't known. Header version
41002h adds "XMSS signature", verified when the RSA signature is. The RSA public key is also looked up among the keys
known to be leaked.

## Messages

The message of a leaked key is ME-002, and those of an invalid signature ME-007 (RSA) and ME-008 (XMSS), all in
[messages.md](../../messages.md) with the other messages of ME regions. The text of ME-002 names the key, and the
item's info says how it got known.

## Decisions

- **The version of the header alone tells the scheme and the hash.** Trying out others would only make a wrong
  signature look like one of another kind.
- **"Valid" says that the manifest is unchanged** since it was signed with the key in it. Whether that key is Intel's,
  only the platform can tell.
- **Only the first 256 manifests of an image are verified.** Real images hold a few dozen, while a damaged one could
  be full of small ones, each of which takes an RSA operation.

## Not done yet

- A manifest at 800h of a 16 KB descriptor isn't added as an item or checked.

## For the image builder

The header, key and signature are the item's header. A changed manifest needs a new signature, from a key the
platform trusts. The two signed parts have an integrity record each, with the result of verifying them, and once more for
the XMSS signature. The keys and signatures between them are a signature block record of each signature, as no signature
can cover itself.
