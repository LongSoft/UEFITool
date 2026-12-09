# Intel FIT and Boot Guard structures and the rules the FIT parser follows

`FfsParser::performSecondPass` finds the FIT, `FitParser::parseFit` parses it, and
`FfsParser::checkProtectedRanges` compares the IBB digests of the boot policy with the image.
ACMs, key manifests (KM) and boot policy manifests (BPM) are Kaitai parsers: `common/ksy/intel_acm.ksy`,
`intel_keym_v1/v2.ksy`, `intel_acbp_v1/v2.ksy`. Signature checks are C in `common/crypto`, under
`-fbounds-safety` like the digests.

## Finding the FIT

- The FIT pointer is the UINT32 at 40h below 4 GB. In most images that is the end of the last VTF, the volume
  holding the reset vector.
- Some images keep reset code of their own after the last volume, so the end of the last VTF isn't 4 GB there.
  When the pointer at the end of the last VTF leads to no FIT, the one at the end of the image is tried, and a
  message says which one was used.
- Addresses in the FIT are physical: 4 GB minus the image size maps to offset 0.

## ACMs

- The header size and scratch space size count dwords; the module body starts at
  `4 * (HeaderSize + ScratchSpaceSize)`.
- Header 3.0 holds a 384-byte RSA key at 80h and the signature after it. Header 5.4 is E80h bytes: the same,
  then AA0h more bytes before the scratch space; `HeaderSize` covers them.
- The information table (UUID, chipset, processor and TPM lists) gives the ACM version that Intel advisories
  name. Its list offsets and counts come from the image, so a list running past the module is a parse failure
  with a message (crafted image `crafted-boot-guard-acm-lists-and-ecdsa-km.bin`).
- **Byte order:** an ACM's key and signature are both little-endian; PKCS#1 verifies that way on header
  versions 0 and 3. A modulus shows its byte order: it is odd, and its top bit is set.
- Pre-Coffee Lake BIOS ACMs have no information table and aren't encrypted (about 5 bits of entropy per byte).
  The UUID found elsewhere in such images belongs to SINIT ACMs outside the FIT.

## Manifests and IBB digests

- **IBB sets:** a Boot Guard 2 BPM can hold several IBBS elements, one per `SetNumber`, each with its own digest
  list and protected ranges. Digests are compared per set: the ranges of one set are hashed together. A
  mismatch in every algorithm at once is the sign of mixed-up sets, not of a modified image.
- **Signed ranges:** a v1 KM is signed up to its key signature, a v1 BPM up to its PMSG element, and v2
  manifests up to `KeySignatureOffset`.
- **RSA:** the modulus is stored little-endian and the signature big-endian, unlike an ACM's. Intel's RSA schemes
  use SHA-256 and SHA-384 only. The ACM trusts a manifest once its signature verifies, so an invalid one stops the
  boot. Images have one manifest of each kind, while a crafted FIT can point thousands of entries at one manifest,
  so only the first manifest of a kind is checked.
- **ECC** (Intel's "Key Usage in Integrated Firmware Images"): KeyAlg 0023h. A key is Version, KeySize (the
  bits of one coordinate), Qx and Qy; a signature is Version, KeySize, HashAlg, R and S, all little-endian.
  SigScheme 18h is ECDSA, 1Bh SM2; servers hash SM2 keys with SM3 (KM hash algorithm 12h). ECDSA and SM2
  signatures aren't verified yet: no image signed with one has turned up to test against.

## Cross-checks and test data

- Test vectors made with our own code prove nothing about the layout: check them with an independent
  implementation, such as Go's `crypto/rsa`, which needs no modules.
- `make_crafted.py` builds FIT images with `fit_volume(items)`; Python's `hashlib` has `sm3` through OpenSSL 3.
  A current OpenSSL also makes independent test vectors, SM2 included.
- **Exported keys:** UEFIExtract dumps and the GUI save Boot Guard public keys as PEM files. Prove an export by
  reading the key back with OpenSSL and verifying the image's signatures with that modulus; `harness.py cli`
  checks the files a dump writes.
