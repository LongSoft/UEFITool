# HP signature page

A page of the flash with the signature of the main volume of the BIOS, and often a second one.

- **Code:** `hp_signature_page.h` has the structures with all their fields, `hp_signature_page.cpp` the parser,
  `hp_signature_page_tests.cpp` the tests. [HP signatures](hp_signature.md) describes the key.
- **Items:** one item for the page, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpSignaturePage` |  | HP signature page |

## Where it is

Between the volumes of the BIOS, in front of a [boot block](hp_boot_block.md) with a signature. An image has one
page.

## Example

```
Name                   Type                Subtype
HP $FVMNSIG page       HP signature page
HP boot block backup   HP boot block       Backup
```

Its info:

```
Signatures: 2
Signature 1: valid
Signed volume: base 4000h, size 1000h (4096)
Signature 2: valid
Signed range: base 10h, size 4h (4)
Signed range: base 4000h, size 1000h (4096)
Signed range: base 5000h, size 131h (305)
Signed range: base 5231h, size DCFh (3535)
Signed range: base 6000h, size CC000h (835584)
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `HP_SIGNATURE_PAGE_HEADER` | the marker `$FVMNSIG`, 8 zeros, the first signature |
| 110h | `HP_SIGNATURE_PAGE_SECOND` | the marker `SECURE_HP_SIGNATURE`, the second signature, `SIG_END`; can be missing |

The rest of the page is blank.

## How it is found

By the first marker at any offset of a raw area. The zeros have to be there, and everything behind the last
signature has to be blank.

## What is verified

- **Signature 1:** the page doesn't tell which volume it covers, so the volume whose SHA-256 hash the signature
  holds is looked for. Volumes inside of other volumes don't count. If none has it, the hash is invalid, and
  listed without a range.
- **Signature 2:** it covers the flash as it was delivered. Its SHA-256 hash is that of a flash full of FFh with
  some regions of the [ROM layout table](hp_rom_layout.md) at their places: types 01h to 05h, 21h, and 09h if the
  table has neither 14h nor 21h. In these bytes,
  - the 100h bytes of this signature are FFh, and the first signature stays;
  - the signature of a flash descriptor at 10h (4 bytes) is there too, if the flash has one;
  - the first 12 bytes of the boot block's backup are those in the raw section of the file
    EDDACC60-5B2E-4812-A15B-C334A0B83E33, if the firmware wrote `HP BB BFR OK` over them.

  It is "not verified" if no ROM layout table has the address of the page at type 02h. The other addresses of such
  a table don't fit the image either.

## Messages

| Number | Meaning |
|--------|---------|
| HP-005 | the first signature holds the hash of no volume in the image |
| HP-015 | a region that the second signature covers was changed |

## Decisions

- **All volumes are hashed once for all pages**, and at most 16 pages are verified.
- **The flash is taken to be as large as the largest power of two that fits into the image**, as a file can have
  more behind it. The addresses count from its end.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

The volume and the ranges named in the info can't change without the key of HP.
