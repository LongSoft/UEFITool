# Intel FIT, Boot Guard and protected ranges

The documents next to the code describe the formats: start with `common/formats/intel/intel_fit.md` and
`intel_boot_guard.md`. This page has what isn't about one format: how the checks work together, and how to test
them.

## The order of the checks

- `performSecondPass` (`addresses.cpp`) finds the place of the image in the address space, and then calls
  `followIntelFit`. That finds the FIT the processor reads, follows its entries and verifies the ACMs and
  manifests there.
- `checkProtectedRanges` (`protectedranges.cpp`) comes last, and compares the hashes of the initial boot block
  (IBB) in the boot policy with the image.
- Signature checks are C in `common/crypto`, under `-fbounds-safety` like the hashes.

## Rules for new checks

- **A good result is shown too.** A check that only reports failures can't be told from one that never ran.
- **Several manifests of one kind:** the rule in `intel_fit.md` holds for everything kept per kind: signature, key
  hashes, ranges and their hashes.
- **IBB sets:** a boot policy of version 2 can have several IBBS elements, each with its own hashes and ranges.
  Compare per set. A mismatch in every algorithm at once is the sign of mixed-up sets, not of a modified image.
- **Byte order:** a modulus shows its own: it is odd, and its top bit is set, but for the rare key that is a few
  bits shorter than its field.
- **A signature check** refuses a wrong byte anywhere in the padding: one that skips some accepts forgeries. Test
  each byte. The scheme follows from a version or an algorithm field, or from a rule of the format where that field
  is wrong. The parser never tries one scheme after the other.
- **RSA costs time,** so an item has a limit of signatures that are verified. Time the worst image that the
  limits allow.
- **The second boot block** of a top swap has a FIT of its own, whose pointer lies 40h below the end of that block,
  and mostly a key manifest and a boot policy too. The addresses in that policy are those after the swap:
  `swappedAddress` gives the place in the image. Many images have the policy without the backup of the volumes that
  it covers. Where no volume begins at that place, nothing is wrong. `verify-check` reads such a block with the
  size of the swap, which `swaps_below` finds. Run it over all images after each change of what the parser
  verifies.
- **A FIT that no pointer leads to** is mostly part of a whole second copy of the BIOS, such as a vendor's backup
  of the boot block. Its entries lead to updates and manifests of that copy, as far from it as in the original.
  Which bytes a signature in such a copy covers: `builder.md`.
- **What real images have:** a backup of the boot block with manifests of its own, FIT entries that lead to blank
  bytes, and policies whose SHA-256 is right beside old hashes of other algorithms.
- **FIT entries of type 0Dh** lead to the boot manifest of the FSP, or to blank room for one.
- **ECC** (Intel's "Key Usage in Integrated Firmware Images"): KeyAlg 0023h. A key is Version, KeySize (the
  bits of one coordinate), Qx and Qy; a signature is Version, KeySize, HashAlg, R and S, all little-endian.
  Signature scheme 18h is ECDSA, 1Bh SM2; servers hash SM2 keys with SM3 (KM hash algorithm 12h). ECDSA and SM2
  signatures stay "not supported" until a real image signed with one turns up (AGENTS.md, real samples
  first), although the check is small: rsa.c's Montgomery arithmetic serves the curves too. Open until then:
  whether Intel's SM2 signatures hash Z_A with the default signer ID 1234567812345678, another ID, or none.

## Protected ranges

- **Two paths:** `performSecondPass` returns early for images whose IBB is a loader in a BPDT (Apollo Lake, Gemini
  Lake) and never gets to `checkProtectedRanges`. Checks that don't need the last VTF go into `verifyVendorTables`
  (`protectedranges.cpp`), which both ways call.
- **The address mapping** comes from the last VTF, so a test of ranges needs a volume that ends at 4 GB.
- **Order:** ranges of a vendor that hold the whole BIOS are marked before the Boot Guard ones, or they hide them.
- **A second attempt** at a check, with another mapping, may only confirm. In an image that was cut, its mismatch
  proves nothing.
- **FSP boot manifest** (`__FBMS__`): signed with RSASSA-PSS whatever its scheme field says. The ranges of FSP-T
  are addresses, and one with the flag 10000h isn't hashed. The hash of FSP-M is that of its ranges in the
  unpacked volume.

## Cross-checks and test data

- Test vectors made with our own code prove nothing about the layout: check them with an independent
  implementation, such as Go's `crypto/rsa`, which needs no modules.
- `make_crafted.py` builds FIT images with `fit_volume(items)`; Python's `hashlib` has `sm3` through OpenSSL 3.
  A current OpenSSL also makes independent test vectors, SM2 included.
- **Exported keys:** UEFIExtract dumps and the GUI save Boot Guard public keys as PEM files. Prove an export by
  reading the key back with OpenSSL and verifying the image's signatures with that modulus; `harness.py cli`
  checks the files a dump writes.
