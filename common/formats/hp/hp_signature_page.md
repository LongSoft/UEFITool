# HP signature page

A page of the flash with the signature of the main volume of the BIOS, and often a second one.

- **Code:** `hp_signature_page.h` has the structures with all their fields, `hp_signature_page.cpp` the parser,
  `hp_signature_page_tests.cpp` the tests. [HP signatures](hp_signature.md) describes the key.
- **Items:** one item for the page, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpSignaturePage` |  | HP signature page |

## Where it is

Between the volumes of the BIOS, in front of a [boot block](hp_boot_block.md) with a signature. An image has one page.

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
Signature 2: not verified, the signed data isn't known
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `HP_SIGNATURE_PAGE_HEADER` | the marker `$FVMNSIG`, 8 zeros, the first signature |
| 110h | `HP_SIGNATURE_PAGE_SECOND` | the marker `SECURE_HP_SIGNATURE`, the second signature, `SIG_END`; can be missing |

The rest of the page is blank.

## How it is found

By the first marker at any offset of a raw area. The zeros have to be there, and everything behind the last signature
has to be blank.

## What is verified

- **Signature 1:** the page doesn't tell which volume it covers, so the volume whose SHA-256 hash the signature holds is
  looked for. Volumes inside of other volumes don't count.
- **Signature 2:** it isn't verified, because what it covers isn't known.

## Messages

| Number | Meaning |
|--------|---------|
| HP-005 | the first signature holds the hash of no volume in the image |

## Decisions

- **All volumes are hashed once for all pages**, and at most 16 pages are verified.

## Not done yet

Nothing.

## Not known

What the second signature covers.

## For the image builder

The volume named in the info can't change without the key of HP.
