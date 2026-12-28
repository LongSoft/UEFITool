# Google binary block

The block with the root key of Google's verified boot, which all other keys of the image hang on.

- **Code:** `coreboot_gbb.h` has the structure with all its fields, `coreboot_gbb.cpp` the parser, `coreboot_gbb_tests.cpp`
  the tests. The keys are read with the code for the [verified boot block](coreboot_vboot.md).
- **Items:** one item with the header of the block as its header and all of its parts as the body. It has no children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VbootGbb` |  | Google binary block, with the hardware ID as text |

## Where it is

At the start of the area `GBB` of the [flash map](coreboot_flash_map.md), in the part of the flash that stays read-only. The
area is larger than the block, and padding follows.

## Example

```
Name                  Type                  Text
Google binary block   Google binary block   BOARD TEST 1234
```

Its info:

```
Version: 1.2
Flags: 00000000h (none)
Hardware ID: BOARD TEST 1234
Hardware ID hash: valid
Root key algorithm: Bh (RSA-8192 with SHA-512)
Root key version: 1
Recovery key algorithm: Bh (RSA-8192 with SHA-512)
Recovery key version: 1
```

## Layout

All numbers have their lowest byte first. The header, `VBOOT_GBB_HEADER`, has 128 bytes:

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | signature `$GBB` |
| 4 | 4 | major and minor version, 1.x |
| 8 | 4 | size of the header |
| 12 | 4 | flags |
| 16 | 8 | offset and size of the hardware ID |
| 24 | 8 | offset and size of the root key |
| 32 | 8 | offset and size of the pictures, which newer blocks don't have |
| 40 | 8 | offset and size of the recovery key |
| 48 | 32 | SHA-256 of the hardware ID, since version 1.2 |
| 80 | 48 | reserved |

- **Hardware ID:** the name of the board with letters and digits for its variant, filled up with zeros. The hash is of the
  text without them.
- **Keys:** each part starts with a `VBOOT_KEY`, as in the verified boot block, and is larger than the key in it.
- **Root key:** signs the key blocks of both copies of the firmware.
- **Recovery key:** signs the system that a recovery medium starts.
- **Flags:** change how the board starts, for development and tests. Boards that are sold have none.

## How it is found

By its signature at any offset of a raw area. Code that looks for the block holds the signature too. So the major version has
to be 1, the header has to have its size, all parts have to lie behind it and in the data, and both parts for keys need a key
that ends in them.

## What is verified

The hash of the hardware ID. The root key verifies the [key blocks](coreboot_vboot.md), and nothing in the image vouches for
the root key itself.

## Messages

VBOOT-004 for a wrong hash of the hardware ID, and VBOOT-003 for a key block that the root key didn't sign. Both are listed
in [coreboot_vboot.md](coreboot_vboot.md).

## Not done yet

- Items for the pictures of older blocks.

## For the image builder

The block can be replaced, as nothing signs it. With another root key, the key blocks in the image are no longer valid, which
is asked about.
