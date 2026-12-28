# Verified boot block

A key block and a preamble of Google's verified boot, in front of the files of a coreboot image that they sign.

- **Code:** `coreboot_vboot.h` has the structures with all their fields, `coreboot_vboot.cpp` the parser and the check,
  `coreboot_vboot_tests.cpp` the tests.
- **Items:** one item with the key block as its header and the preamble as its body. It has no children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VbootBlock` |  | Verified boot block, with the name of its area as text |

## Where it is

At the start of the areas `VBLOCK_A` and `VBLOCK_B` of the [flash map](coreboot_flash_map.md). Each is for one of the two
copies of the firmware that can be updated, in `FW_MAIN_A` and `FW_MAIN_B`. The copy that never changes has none.

## Example

```
Name                  Type                  Text
Verified boot block   Verified boot block   VBLOCK_A
CBFS                  CBFS                  FW_MAIN_A
```

Its info:

```
Key block version: 2.1
Data key algorithm: 8h (RSA-4096 with SHA-512)
Data key version: 1
Preamble version: 2.1
Firmware version: 1
Signed size: E1140h (921920)
Key block signature: valid
Preamble signature: valid
Firmware signature: valid
```

## Layout

All numbers have their lowest byte first.

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `VBOOT_KEY_BLOCK` (112 bytes) | signature `CHROMEOS`, version, size, signature and hash of the block, the data key |
| 112 | | the data key and the signature |
| size of the key block | `VBOOT_PREAMBLE` (104 bytes) | size, its own signature, versions, the key of the kernel, the signature of the files |
| behind it | | flags since version 2.1, the key and both signatures |

- **Places:** a key and a signature have an offset, which counts from the start of the structure that holds it.
- **Key:** an RSA key begins with `VBOOT_KEY_DATA`, 8 bytes. The modulus follows with its lowest byte first, and then a
  number of the same size that only makes the calculation faster. Signatures have their highest byte first.
- **Algorithm:** three hashes, SHA-1, SHA-256 and SHA-512, for each kind of key: RSA with 1024, 2048, 4096 and 8192 bits,
  and with 2048 and 3072 bits and the exponent 3.

## How it is found

By its signature at any offset of a raw area. Code that looks for the block holds the signature too. So the major version
of both structures has to be 2, and all keys and signatures have to lie in them.

## What is verified

| Signature | Covers | Key |
|-----------|--------|-----|
| of the key block | its header and the data key | the root key in the [Google binary block](coreboot_gbb.md) |
| of the preamble | the preamble up to this signature | the data key |
| of the firmware | the first bytes of `FW_MAIN_A` or `FW_MAIN_B`, as many as the preamble says | the data key |

All are PKCS#1 v1.5. Signatures with SHA-1 aren't verified.

The root key is the one in the area `GBB` of the flash map that names the area of the key block. The signature of the key
block has to cover the header and all of the data key, or it is invalid. Without such an area, or outside of `VBLOCK_A` and
`VBLOCK_B`, it isn't verified: other parts of a board can have key blocks with a root key that isn't in the image.

A preamble can also sign no bytes of the firmware. In the place of that signature, there is a hash over the headers of the
files in the area then, like the one in the boot block of a [CBFS](coreboot_cbfs.md), with the number of its algorithm in
the fourth byte. The headers have the hashes of the data. The info says that it isn't verified, and the whole area counts
as covered.

## Messages

| Number | Level | Message | Cause |
|--------|-------|---------|-------|
| VBOOT-001 | error | Signature of the verified boot block is invalid | the preamble changed |
| VBOOT-002 | error | Signature of the firmware in ... is invalid | the files changed |
| VBOOT-003 | error | The verified boot block isn't signed with the root key | the key block or the root key changed |
| VBOOT-004 | error | Hardware ID hash of the Google binary block is invalid | the ID was changed without its hash, see [coreboot_gbb.md](coreboot_gbb.md) |

## Decisions

- **The signed files** are looked for by the name of their area, in the flash map that names the area of the block. The
  preamble has only their size.
- **Valid signatures** say that the firmware is the one that the owner of the root key signed. They don't say whose key that
  is, as anyone who can write to the area `GBB` can change it.
- **At most 16 key blocks and preambles of an image are verified,** as damaged data must not take forever. The
  others say "the image has too many verified boot blocks".

## Not done yet

- The hash over the headers in the place of the firmware's signature.

## Not known

- Which algorithm the hash over the headers has in real images, as no known one has it.

## For the image builder

A change in the signed files or in the preamble needs a new signature, which only the owner of the data key can make, and one
in the key block needs the owner of the root key. The firmware then starts the other copy, or the recovery.
