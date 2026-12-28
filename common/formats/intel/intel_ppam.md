# PPAM

Intel's platform properties assessment module (PPAM) is a monitor in SMM. It reports to the operating system which
resources the code in SMM can reach, such as memory, I/O ports and model-specific registers. Its manifest holds the
hashes of the module and is signed by Intel.

- **Code:** `intel_ppam.h` has the structures, `intel_ppam.cpp` the parser, `intel_ppam_tests.cpp` the tests.
- **Items:** one item for the module and one for the manifest. The module's header is its two headers, and its
  body the code and data behind them. A signed manifest's header is its own small header, and its body the
  signature that holds the manifest. An unsigned manifest's header is its fields, and its body the hashes.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PpamModule` | none | PPAM module |
| `PpamManifest` | `SignedPpamManifest` or `UnsignedPpamManifest` | PPAM manifest |

## Where it is

Each in the raw section of a file of its own, next to each other in a volume of the BIOS that is usually compressed:

| File | What |
|------|------|
| 943D4107-5D78-4233-A382-6260062C554C | the module, sometimes with the name `DgrPpam11` or `DgrReleasePpam11` |
| 6C8FAEE0-6521-477A-83BF-0D6598DD28A2 | the manifest |

## Example

```
Name            Type            Subtype
PPAM module     PPAM module
PPAM manifest   PPAM manifest   Signed
```

The module's info:

```
Spec version: 1.1
Version: 60112DBAh
Vendor: Intel
Identifier: BA8F50EF-2CD6-4DB1-A8CC-AAC6FE4B2D40
Static image size: B000h (45056)
Memory per processor: 4000h (16384)
Additional memory: 20000h (131072)
Entry point offset: 3000h
```

The manifest's info:

```
Manifest version: 1
Vendor: Intel
PPAM ID: 0
PPAM version: 60112DBAh
SVN: 60112DBAh
Flags: 0000h (none)
Signer: PPAM 1.1 Production Signer Key
Issuer: PPAM Root Production Issuer Key
Root certificate: not in the signature
Signature: valid
Module SHA-256: valid
```

The Security tab has the manifest's fields again, with its hashes.

## Layout

| Structure | What |
|-----------|------|
| `INTEL_PPAM_HARDWARE_HEADER` | at the start of the module: what the processor needs to start it, such as its entry point, stack and page tables, as offsets in the module. Zeros fill it up to 800h |
| `INTEL_PPAM_SOFTWARE_HEADER` | at 800h: the spec version, the size of the module, the memory it needs, its identifier, the kinds of resources it can report, and from spec version 1.1 on the vendor and version of the module |
| `INTEL_PPAM_SIGNED_MANIFEST_HEADER` | at the start of a signed manifest: version 1, then the offset and size of the signature behind it |
| `INTEL_PPAM_MANIFEST_HEADER` | the name `PPAM_MANIFEST`, the version of the structure, the vendor, the ID, version and SVN of the module, and flags |
| `INTEL_PPAM_MANIFEST_HASHES` | the SHA-1, SHA-256, SHA-384 and SM3 hashes of the whole module, of which those that are zero aren't set, and 64 reserved bytes |

- The two headers of the module take 1000h bytes and begin like those of an SMI transfer monitor (STM). The module's
  code and data follow them.
- The signature is a PKCS#7 SignedData that holds the manifest: the manifest's fields and hashes are the data inside
  it, and the signature's attributes hold the manifest's hash.
- The flags say whether the module is a preproduction (bit 0) or debug (bit 1) build.

## How it is found

By the GUID of the file. The module's size, in its software header, must fit into the section and hold both headers.
A manifest begins with its name, or with the header of a signed one whose signature lies right behind it, fits into
the section and holds a manifest. Data behind either is padding.

## Checks

After the whole image is parsed, each manifest verifies:
- its signature, which holds the signer's certificate. A signer whose name says it is a debug key, as in "PPAM 1.1 Debug
  Signer Key", gets a warning;
- its SHA-256 and SHA-384 hashes of the module in the same volume, those that are set. When the volume holds no
  module or several, they aren't verified.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| PPAM-001 | warning | PPAM module has an invalid hash in its manifest | The module or the manifest was changed, or they are of different versions |
| PPAM-002 | error | PPAM manifest signature is invalid | The manifest was changed |
| PPAM-003 | warning | PPAM manifest is signed with a debug key | The manifest wasn't signed with a production key |

## Decisions

- **The manifest is of the module in its volume.** Nothing in either file points at the other. They lie next to each
  other in one volume, and a BIOS with two copies of that volume has a pair in each.
- **Only spec version 1.1 has a vendor and version in the header.** Other spec versions show the fields they share.
- **A hash that doesn't match is a warning.** Vendors ship a newer module with the manifest of an older one, so a
  module whose version is later than its manifest's doesn't match it, and the image isn't damaged.
- **A debug key is known by its name.** Intel names its keys after the builds they sign, and the parser has no key
  of its own to compare with.
- **No integrity records yet.** The files lie in compressed volumes, so the bytes the hashes cover aren't the image's.
- **At most 16 manifests of an image are verified,** as damaged data must not take forever. The others say "the
  image has too many PPAM manifests".

## Not known

- The 32-bit values at 850h and 858h of the module, and the data behind them up to 1000h.
- Which resources the bits of the two resource fields of the software header stand for.
