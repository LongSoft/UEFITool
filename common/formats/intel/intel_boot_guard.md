# What the parts of Intel Boot Guard share

Boot Guard makes sure that the processor starts only a BIOS of the board's manufacturer. Its parts form a chain, and each
one vouches for the next:

1. The processor verifies the startup [ACM](intel_acm.md) and runs it.
2. The ACM verifies the [key manifest](intel_key_manifest.md), whose key has its hash in the fuses of the chipset.
3. The key manifest has the hash of the key that signs the boot policy.
4. The [boot policy](intel_boot_policy.md) has the hashes of the parts of the BIOS that run first.

The FIT leads to all three.

- **Code:** `intel_boot_guard.h` and `intel_boot_guard.cpp` hold what the parsers of these parts have in common,
  `intel_boot_guard_tests.cpp` its tests.
- **Items:** none of its own.

## Keys

The first public key of each part is kept as a PEM text, for the export of keys. An image has one key for each part, while
a damaged FIT can lead to a part thousands of times.

Each of these keys is looked up in the list of leaked keys. Anyone can sign with such a key, so Boot Guard lets any BIOS
start then. The item and the Security tab say what the key is.

## Signatures

Both manifests end with a [key signature](intel_key_signature.md), which is verified for the manifests that count. RSA
signatures are verified with the exponent of the key first, then with 17. ECC signatures aren't verified: no image with
one has turned up, and a wrong check would call a good image broken.

The hash of the boot policy's key in the key manifest is compared with that key. Both items show the result.

What the hashes in the boot policy cover counts as signed only if the whole chain holds. If the signature of the key
manifest is invalid, or the hash of the key differs, anyone could have made the boot policy, valid signature or not.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| BG-001 | info | Startup ACM found, but KeyManifest is not | Boot Guard isn't in use |
| BG-002 | warning | Startup ACM and Key Manifest found, Boot Policy is not | the chain ends at the key manifest |
| BG-003 | error | Boot Guard ... signature is invalid, opened image may refuse to boot | the manifest was changed |
| BG-004 | error | Boot Policy key hash stored in Key Manifest differs from the hash of the public key stored in Boot Policy | the two manifests don't belong together |
| BG-005 | warning | Opened image uses a leaked Boot Guard ... key (...), rendering its Boot Guard useless | anyone can sign a changed BIOS |

## Not known

The hash in the fuses of the chipset, which isn't in the image. So the key of the key manifest can't be verified.

## For the image builder

A change in the parts of the BIOS that the boot policy covers needs a new boot policy, which needs its private key.
