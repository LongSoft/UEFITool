# Signatures of PSP keys and files

The PSP runs only firmware that is signed. A root key, whose hash is fixed in the processor, certifies other keys,
and those sign the files that the directories list.

- **Code:** `amd_psp_signature.h` has the structures of keys and key stores, `amd_psp_signature.cpp` verifies the
  signatures, `amd_psp_signature_tests.cpp` has the tests.
- **Items:** none of its own. The results are in the info of the `PspFile` items, and recorded there as
  `PspKeySignature`, `PspSignature` and `PspBiosSignature`.

## Layout

- **Key:** a header of 40h bytes, then the exponent and the modulus, both with the lowest byte first and as long as
  the modulus.

  | Offset | Size | Field |
  |--------|------|-------|
  | 00h | 4 | version, 1 |
  | 04h | 16 | ID of the key |
  | 14h | 16 | ID of the key that certifies it, its own or zeros for a root key |
  | 24h | 4 | what the key signs: 0 AMD code, 1 BIOS code, 2 both, 8 platform secure boot |
  | 38h | 4 | size of the exponent in bits |
  | 3Ch | 4 | size of the modulus in bits, 2048 or 4096 |

  The signature of the certifying key follows, with the lowest byte first. It covers everything in front of it. A
  root key has none.
- **Key store:** the signed data of a file can be a list of keys, with `$KDB` at 08h of its header of 50h bytes. Each
  entry has a header of 50h bytes with the ID, the usage and the size of the key, then the modulus. The signature of
  the file vouches for all of them.
- **File:** the header of 100h bytes has the size of the signed data at 14h, whether the file is encrypted at 18h,
  whether it is signed at 30h, and the ID of the key at 38h. The signature covers the header and the signed data.

- **Key for hash-based signatures:** the header is the same up to 38h, and an LMS public key of RFC 8554 with 38h bytes
  is in place of the two sizes and what follows them. A signed key has version 4 and the LMS signature of its certifying
  key behind it. The meaning of the bytes at 28h to 37h, which aren't zeros here, isn't known.
- **Root keys for hash-based signatures** are behind the RSA root key, one after the other, in the file with AMD's public
  key (type 00h). They have version 1 and no signature.

RSA signatures are RSASSA-PSS. The size of the signing key decides the hash: SHA-256 for 2048 bits, SHA-384 for
4096 bits. LMS signatures use SHA-256.

## Where the signature of a file is

- **Usually** right behind the signed data. In some files it is at the end of the size in the flash instead, behind
  bytes that it doesn't cover.
- **Signed before compressing:** the size of the signed data is then neither the size of the zlib stream nor that
  size aligned to 16 bytes. The signature covers the header and the unpacked data, and lies behind the stream, or at
  the end of the size in the flash if the stream is padded further.
- **A signed file in a compressed one:** the header has no size of the zlib stream. The stream holds a whole file
  with a header and a signature of its own.

## The signature of the BIOS

A BIOS directory can list the key (type 05h) and the signature (type 07h) of the BIOS binary it lists as the one to
start (type 62h with the reset flag). The signature has its lowest byte first, which reverses all bytes of an LMS one,
and covers, one behind the other:

- the BIOS binary, unpacked if it is compressed;
- the table of the level 1 directory, if it leads to this one;
- the table of the directory itself.

A signature of only FFh or only zeros is not set. The entries of types 05h to 07h in PSP directories are an older
kind. What the signature covers there isn't known, so nothing is said about it.

## Decisions

- **Both byte orders are tried:** files have the highest byte of the signature first, older ones the lowest. The
  padding of an RSA signature and the types in an LMS one rule out that the wrong order fits.
- **Keys are collected from the whole image first:** from key files, from stores, and from inside of other files,
  such as the PSP's boot loader. Different keys can share an ID, so each of them is tried.
- **A valid signature says where its key comes from,** when every item that holds the key is unsigned or was changed:
  "Source of its key: an item without a signature", or "an item whose signature is invalid". Undamaged images have such
  keys, in an early boot loader that isn't signed, so it is no message.
- **A key in a signed store is as good as a root key,** even when the key that signed the store isn't in the image, as in
  newer ones. That key signs the PSP's first boot loader too, which only the processor itself can verify. The info of the
  store says that its signature isn't verified, and the files signed by its keys say nothing about it.
- **Bytes that unpack behind the signed size** aren't covered by a signature of the unpacked data. The info tells how many
  there are.
- **A missing key isn't an error:** the signature is then not verified, and the info says so. The hash that the
  Verification tab names for it follows from the size of the signature, as the key would have the same.
- **An encrypted file is never invalid:** many have a signature that covers the encrypted bytes, and it is verified
  like any other. What the signature covers in the others isn't known, so there it is not verified.
- **Headers without `$PS1`** have a signature too, in the firmware of some controllers. Other data can look like such
  a header, so the info speaks of a signature only when the image has the key it names.
- **The root key can't be judged:** its hash is in the processor, not in the image, so it is recorded as not
  verified. Newer ones name zeros instead of themselves as the ID of the certifying key.
- **Checking LMS signatures takes long,** as each needs thousands of hashes, so it counts as hashing half a megabyte.
- **At most 2048 files and 64 signed BIOS binaries of an image are verified,** as damaged data must not take forever.
  The others say "the image has too many PSP files" or "the image has too many signed BIOS binaries".

## Messages

Listed with the messages of AMD images (PSP-...) in `common/messages.md`.
