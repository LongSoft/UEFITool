# Intel FIT, Boot Guard and protected ranges

The formats are described next to the code: start with `common/formats/intel/intel_fit.md` and
`intel_boot_guard.md`. This page has how the checks work together, and how to test them.

## The order of the checks

- `performSecondPass` (`addresses.cpp`) finds the place of the image in the address space, and then calls
  `followIntelFit`, which follows the entries of the FIT and verifies the ACMs and manifests there.
- `checkProtectedRanges` (`protectedranges.cpp`) comes last, and compares the hashes in the boot policy with the
  image.
- `performSecondPass` returns early for images whose IBB is a loader in a BPDT (Apollo Lake, Gemini Lake), and
  never gets to `checkProtectedRanges`. A check that doesn't need the last VTF goes into `verifyVendorTables`,
  which both ways call.

## Rules for new checks

- **A good result is shown too.** A check that only reports failures can't be told from one that never ran.
- **Several manifests of one kind:** the rule in `intel_fit.md` holds for everything kept per kind: signature, key
  hashes, ranges and their hashes.
- **Several IBBs in one policy:** compare each with its own hashes and ranges. A mismatch in every algorithm at
  once is the sign of mixed-up sets, not of a changed image.
- **Byte order:** a modulus shows its own. It is odd, and its top bit is set, but for the rare key that is a few
  bits shorter than its field.
- **A signature check** refuses a wrong byte anywhere in the padding, or it accepts forgeries. Test each byte. The
  scheme follows from a field, or from a rule of the format where that field is wrong. Never try one scheme after
  the other.
- **RSA costs time,** so the signatures verified for an item have a limit. Time the worst image that the limits
  allow.
- **The second boot block** of a top swap has addresses for after the swap: `swappedAddress` gives the place in the
  image. Run `harness.py verify-check` over all images after each change of what the parser verifies.
- **A second copy of the BIOS:** which bytes a signature in it covers is in `builder.md`.
- **ECC:** KeyAlg 0023h. A key is Version, KeySize (the bits of one coordinate), Qx and Qy. A signature is Version,
  KeySize, HashAlg, R and S, all little-endian. Scheme 18h is ECDSA, 1Bh is SM2, and servers hash SM2 keys with SM3
  (12h). These signatures stay "not verified" until a real image has one (`AGENTS.md`, Real samples first). Open
  until then: whether an SM2 signature hashes Z_A with the default signer ID 1234567812345678, with another one, or
  without any.

## Protected ranges

- **The address mapping** comes from the last VTF, so a test of ranges needs a volume that ends at 4 GB.
- **Order:** ranges of a vendor that hold the whole BIOS are marked before those of Boot Guard, or they hide them.
- **A second attempt** at a check, with another mapping, may only confirm. In an image that was cut, its mismatch
  proves nothing.
- **FSP boot manifest:** a range of FSP-T with the flag 10000h isn't hashed. The hash of FSP-M is that of its
  ranges in the unpacked volume.

## Test data

- Vectors made with our own code prove nothing about the layout. Check them with other software, such as Go's
  `crypto/rsa`, or make them with a current OpenSSL, which has SM2 too. Python's `hashlib` has `sm3` with
  OpenSSL 3.
- `fit_volume(items)` in `make_crafted.py` builds images with a FIT.
- **Exported keys** (PEM files of UEFIExtract and the GUI): read the key back with OpenSSL, and verify the
  signatures of the image with that modulus. `harness.py cli` checks the files that a dump writes.
