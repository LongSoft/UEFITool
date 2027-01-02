# Insyde's SBB digest

The SHA-256 of the firmware in front of the boot block and its backup. The firmware keeps a copy of this part on
the disk, and compares the copy with the digest before it restores the part after a failed update.

- **Code:** `insyde_sbb_digest.h` has the structure, `insyde_sbb_digest.cpp` the parser and the check,
  `insyde_sbb_digest_tests.cpp` the tests.
- **Items:** none of its own. The digest is shown in the info of the raw section that holds it.

## Where it is

In the freeform file B2DA2CA8-7259-4F79-64A4-F712625ED2C9, which has a raw section with the digest and a user
interface section with the name `SbbDigest`. The file is in the boot block, and so also in the backup of it.

## Example

```
SHA-256 hash: 00112233445566778899AABBCCDDEEFF00112233445566778899AABBCCDDEEFF
Hash: valid
Hashed addresses: FED00000h-FF7FFFFFh
```

## Layout

`INSYDE_SBB_DIGEST` (20h bytes) is the hash. FFh bytes are shown as "not set".

## What is verified

The boot block is at the end of the flash, and its backup in front of it. Both are as large as the two copies of
the file are apart, in whole sectors: in a dump of two versions the file can lie a little further back in one of
them. The hash goes over all bytes from the first area of the [flash device
map](insyde_flash_device_map.md) up to the backup, also over those that no area has. Some areas are taken as FFh
bytes, whatever is in them:

| Areas | Taken as FFh |
|-------|--------------|
| variables, state and backup of the fault tolerant write, factory copy of the variable defaults, supervisor password of Lenovo, MSDM table, and four areas without a name | always |
| changes to the SMBIOS tables (8964FEDC), areas 201D65E5 of 1000h bytes | in most images |
| firmware of the embedded controller (A73EF3BF) | in some images |

Newer Lenovo firmware takes two runs of neighbouring areas as FFh bytes instead, and the MSDM table:

| Run | From | Up to |
|-----|------|-------|
| 1 | the variables | the end of the factory copy of their defaults |
| 2 | the area 3E2DA81C-E401-4B6B-B8A4-5095DA690DDD | the start of the main firmware, the last area B5E8E758 |

Either run can start earlier: at the small area 201D65E5 or the one of the embedded controller right in front of
it, or at the first of all such areas that lie in front of it without a gap. Small ones have less than 10000h
bytes.

Older firmware hashes the main firmware alone, and nothing in it is taken as FFh.

The parser tries all these choices, and covers what the right one hashes. If none has the hash, it is "not
verified", never "invalid", as a vendor can choose other areas, and it is listed without a range. So is a digest in
packed data, whose place doesn't tell where the boot block and its backup are.

At most 16 digests of an image are verified, as damaged data must not take forever. The others say "the image has
too many digests of the boot block".

## Messages

None.

## Not known

- Which areas are left out in the images whose digest fits none of the choices.
- Whether an area of FFh bytes is hashed or left out, as the hash is the same. The covered ranges can be wrong for
  such areas.

## For the image builder

A digest that was valid is calculated anew after a change in what it covers, in both copies of the file, unless
something signed covers them. The file in the boot block is under Boot Guard in most images, so it stays there, and
the question about the hash tells of it. The device starts with a wrong digest too, but it can't restore this part
from the disk any more.

A change in an area that is taken as FFh doesn't change the digest. The record of the hash has the form
`ErasedGaps`, and the region is a record of its own.

Two places of the digest also tell where the boot block and its backup are. Firmware with this file can copy one
over the other after an update, which nothing in the image proves, so the builder's note about a change to only one
of them says "may". A [BIOS Guard script](../intel/intel_bios_guard.md) that does it is certain, and is named
instead.
