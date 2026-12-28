# Lenovo OBB digests

Files with the SHA-256 of the main volume of the BIOS (the OEM boot block, OBB), in ThinkPads and ThinkStations.

- **Code:** `lenovo_obb_digest.h` has the structures with all their fields, `lenovo_obb_digest.cpp` the parser and the
  check, `lenovo_obb_digest_tests.cpp` the tests.
- **Items:** none of its own. The digest is shown in the info of the raw section that holds it.

## Where it is

In a freeform file of the volume with the boot block, which has a raw section with the digest and a user interface
section with the name `ObbDigest`.

| File | Machines | Data |
|------|----------|------|
| F57757FC-2603-404F-AAE2-34C6232388E8 | ThinkPads | `LENOVO_OBB_DIGEST` |
| 9073C955-F663-4CFE-9C04-136E0CAF2836 | ThinkStations | `LENOVO_OBB_DIGEST_RANGE` |

## Example

```
SHA-256 hash: 00112233445566778899AABBCCDDEEFF00112233445566778899AABBCCDDEEFF
Volume address: FE800000h
Volume size: 800000h (8388608)
Volume hash: valid
Base of the volume: 0h
```

## Layout

| Structure | What |
|-----------|------|
| `LENOVO_OBB_DIGEST` (20h bytes) | the hash |
| `LENOVO_OBB_DIGEST_RANGE` (50h bytes) | the hash, then the address and the size of the volume, and FFh bytes |

Many images have a file of FFh bytes, which is shown as "not set".

## How it is found

By the GUID of the file and the size of its raw section.

## What is verified

The hash is compared with all bytes of each volume that isn't part of another one, and every volume that has it is covered. An
image with a backup of the BIOS has the main volume twice. If no volume has the hash, it is "not verified", and
listed without a range.

## Messages

None.

## Decisions

- **The address isn't used.** ThinkPads don't state it, and the hash alone tells which volume it is of.
- **At most 16 digests of an image are verified,** as damaged data must not take forever. The others say "the image
  has too many Lenovo volume hashes".

## Not done yet

Nothing is known to be missing.

## Not known

- What the firmware does with a digest that isn't set.

## For the image builder

The digest is calculated anew after a change in the main volume, as long as nothing signed covers it or its place in a
second boot block. The file lies in the boot block, which Boot Guard covers in most images, so that a new digest needs a
new signature as well.

With a backup of the BIOS the digest stands for both volumes, and follows a change that both of them get. With a
change in one alone it stays, and the question about the hash says which volume doesn't have the change.
