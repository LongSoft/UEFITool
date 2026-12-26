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
Qualcomm's if there are none.

## Where it is

In the segment whose flags have the kind 2.

## How it is found

By the kind of the segment. The version has to be a known one, all parts have to lie in the segment, and the table has to have a hash of
20h or 30h bytes for each segment. If not, the info says that the hashes aren't verified.

## What is verified

The hash of each segment with data: SHA-256 if the hashes have 20h bytes, SHA-384 if they have 30h. The results are in the info of the
segments.

## Example

    Version: 7
    Hash algorithm: SHA-384
    Software ID: 9h (UEFI)
    Vendor ID: 51h
    Anti-rollback version: 0

## Decisions

- **No version 4** is known. The hashes of a file with an unknown version aren't verified, but its segments are shown all the same.
- **The size of a hash tells the algorithm.** Neither the version nor a field of the metadata does.
- **Addresses in the place of sizes:** the fields for Qualcomm's signature hold addresses in version 3, and the second one also in files
  of version 5 that Qualcomm didn't sign. So the size of its certificates counts only with a signature.
- **A hash segment that shares data with others** is a segment like any other, and nothing is read from it.
- **Serial numbers** can bind an image to single devices. The info says how many there are, but doesn't show them.

## Not done yet

- The signatures aren't verified.

## Not known

- Most fields of the metadata.

## For the image builder

A changed segment needs a new hash, and the signatures cover the table.
