# HP signatures

The RSA signatures of HP's business PCs, which other blocks of the flash hold: the [signature page](hp_signature_page.md)
of the main volume, and the [boot block](hp_boot_block.md). They share the key and the way they are verified.

- **Code:** `hp_signature.h` and `hp_signature.cpp` open a signature with the key of the image and record the range it
  covers. `hp_signature_tests.cpp` tests this over the blocks with the signatures.
- **Items:** none of its own.

## Where it is

The signatures are in the blocks above. The key is the body of a file with the GUID
D1500A61-B121-4468-819C-FA54D7513E51 in one of the volumes.

## Example

The Security tab shows for each block with a signature:

```
HP boot block backup found at base 3000h
Public key: in the file at base 1048h
RSA signature:
...
Signature: valid
Signed data: base 3110h, size 38h (56)
```

## Layout

| What | Size | Order of the bytes |
|------|------|--------------------|
| Signature | `HP_SIGNATURE_SIZE` (100h) | lowest byte first |
| Modulus of the key | 100h | highest byte first |

The exponent is always `HP_SIGNATURE_EXPONENT` (10001h) and isn't stored.

## How it is found

The key's file is found by its GUID anywhere in the image. An image can hold it twice, and the first key that opens the
signature counts.

## What is verified

The signature has PKCS #1 v1.5 padding around a SHA-256 hash. Opening it with the key gives that hash, and each block
compares it with the data it covers.

## Messages

The blocks have messages of their own.

## Decisions

- **The key comes from the image.** A valid result says that the image fits together, not that HP made it.
- **At most 16 files with a key are tried**, because a crafted image can repeat the GUID everywhere.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

Data under a signature can't change without the private key. The records of a valid signature tell the range.
