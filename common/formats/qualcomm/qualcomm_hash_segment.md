# Qualcomm hash segment

The segment of a [Qualcomm image](qualcomm_image.md) with the hashes of all others, and the signatures over them.

- **Code:** `qualcomm_hash_segment.h` has the structures, `qualcomm_hash_segment.cpp` reads them, and `qualcomm_image.cpp` compares the
  hashes. The tests are in `qualcomm_hash_segment_tests.cpp` and `qualcomm_image_tests.cpp`.
- **Items:** one, "Segment 1" or whatever its number is.

## Layout

A header, and behind it these parts, each as long as the header says:

| Part | Versions |
|------|----------|
| common metadata, with the software ID | 7, 8 |
| Qualcomm's metadata | 6 to 8 |
| the vendor's metadata | 6 to 8 |
| the table of hashes | all |
| Qualcomm's signature and certificates | 5 to 8 |
| the signature and certificates of a third signer | 8 |
| the vendor's signature and certificates | all |

| Version | Header | Size |
|---------|--------|------|
| 3, 5 | `QUALCOMM_HASH_HEADER_5` | 28h |
| 6 | `QUALCOMM_HASH_HEADER_6` | 30h |
| 7 | `QUALCOMM_HASH_HEADER_7` | 28h |
| 8 | `QUALCOMM_HASH_HEADER_8` | 38h |

The table has a hash for each segment, in the order of the list in the ELF file. Those of the hash segment itself and of segments
without data mean nothing.

The metadata say which boards the image is for: `QUALCOMM_METADATA_6` in version 6, `QUALCOMM_METADATA_7` later. The vendor's count, or
Qualcomm's if there are none. Older versions have none, and the software ID is in the first certificate.

## Where it is

In the segment whose flags have the kind 2.

## How it is found

By the kind of the segment. The version has to be a known one, all parts have to lie in the segment, and the table has to have a hash of
20h or 30h bytes for each segment. If not, the info says that the hashes aren't verified.

## What is verified

- **The hash of each segment with data:** SHA-256 if the hashes have 20h bytes, SHA-384 if they have 30h. The results are in the info of
  the segments.
- **The signatures of the vendor and of Qualcomm,** with the key of the first certificate behind each. They cover everything from the
  header to the end of the table.
- **The certificates:** each one has to be signed by the next one. The last one is the root, which nothing in the file vouches for.

How the hash is signed follows from the first certificate:

| Key | Its own signature | Signature of the hashes |
|-----|-------------------|-------------------------|
| on the curve P-384 | any | ECDSA with SHA-384 |
| RSA | RSASSA-PSS | RSASSA-PSS with SHA-256 |
| RSA | PKCS#1 | PKCS#1 of a bare hash that has the IDs in it |

The bare hash is made like an HMAC: SHA-256 of the software ID, each byte combined with 36h, and the SHA-256 of the data; then SHA-256 of
the hardware ID, each byte combined with 5Ch, and the first result. Both IDs have 8 bytes, the highest one first, and come from the name
in the first certificate, such as `01 0000000000000009 SW_ID` and `02 0011223344556677 HW_ID`.

With two signers, each one covers the header and metadata as if the other one hadn't signed: the sizes of the other one's signature and
certificates count as 0, and its metadata as zeros. Its size of the metadata stays. The vendor in version 5 is an exception and covers the
header as it is.

## Messages

| Number | Level | Message | Cause |
|--------|-------|---------|-------|
| QCOM-002 | error | Vendor's signature of the hashes is invalid | the header, the metadata or a hash changed. The same with Qualcomm's |
| QCOM-003 | error | Certificates of the vendor's signature don't lead to its root | a certificate changed, or one in the middle is missing |

## Example

    Version: 7
    Hash algorithm: SHA-384
    Software ID: 9h (UEFI)
    Vendor ID: 51h
    Anti-rollback version: 0
    Vendor's signature: valid
    Vendor's certificates: valid
    Vendor's signer: Example Signer
    Vendor's scheme: ECDSA P-384 with SHA-384
    Vendor's root certificate hash: 5F2C...

## Decisions

- **No version 4** is known. The hashes of a file with an unknown version aren't verified, but its segments are shown all the same.
- **The size of a hash tells the algorithm.** Neither the version nor a field of the metadata does.
- **Addresses in the place of sizes:** the fields for Qualcomm's signature hold addresses in version 3, and the second one also in files
  of version 5 that Qualcomm didn't sign. So the size of its certificates counts only with a signature.
- **A hash segment that shares data with others** is a segment like any other, and nothing is read from it.
- **No word about trust:** a device compares the hash of the root certificate with the one in its fuses. The file can't tell whether they
  are the same, so the info only shows the hash, made with the algorithm of the table.
- **A last certificate that another one issued** counts as valid, as the device takes the last one for the root. The info says that the
  root certificate isn't in the file, and calls the hash the one of the last certificate.
- **The record of a signature** is invalid too if only the certificates are, also when the signature itself can't be verified.
- **The signatures of at most 64 files** of an image are verified, as each has several.
- **Serial numbers** can bind an image to single devices. The info says how many there are, but doesn't show them.

## Not known

- Most fields of the metadata.
- What the other signers cover if version 8 has a third signature. They aren't verified then.

## For the image builder

- **After a change in a segment** its hash is calculated anew, in an ELF file within another one from the inside to the outside.
- **The signatures break with that,** as nobody but the signer can make new ones. So the builder asks first. Whether a device starts such an
  image depends on its fuses: without a root's hash in them it checks the hashes at most, and with one it refuses the image.
- **Another root certificate** leaves all signatures right, as nothing in the file vouches for it. The builder asks about it too.
- **A segment keeps its size and place.** The files in a volume can move, and a whole segment can be replaced by one of the same size.
- **A hash that was wrong before** stays as it is.
