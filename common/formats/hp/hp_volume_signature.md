# HP volume signature

An RSA signature of a volume that ends with the [version block](hp_version_block.md) of HP.

- **Code:** `hp_volume_signature.h` and `hp_volume_signature.cpp` are the parser, `hp_volume_signature_tests.cpp`
  the tests. [HP signatures](hp_signature.md) has what it shares with other formats.
- **Items:** one item for the signature, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpVolumeSignature` |  | HP volume signature |

## Where it is

At the end of an FFSv2 volume, between its free space and the version block. Not all volumes with a version block
have one. The key is in the volume with the boot block.

## Example

```
Name                  Type                  Text
Volume free space     Free space
HP volume signature   HP volume signature
HP version block      HP version block      0F.0A
```

Its info:

```
Signature: valid
Hash algorithm: SHA1
Signed volume: base 10000h, size 130000h (1245184)
```

## Layout

100h bytes, the signature with its lowest byte first (`HP_SIGNATURE_SIZE`). The bytes don't say what they are.

## How it is found

By the version block behind it, which has to end the data. Bytes that all have one value are no signature.

## What is verified

The signature has PKCS #1 v1.5 padding around a hash, SHA-1 or SHA-256, and the opened signature says which one.
The hash is the one of the whole volume, from its header to the end of the version block, with FFh in place of:

- the 100h bytes of the signature itself;
- the 4 bytes of the checksum in the version block. Signed volumes have FFFFFFFFh there already.

The info has one of these results:

- **valid:** the hash is the one of the volume.
- **invalid:** it is another one, and the volume begins at a multiple of `HP_SIGNED_VOLUME_BOUNDARY` (10000h).
- **not verified, the signed data isn't known:** it is another one, and the volume begins elsewhere. On a board
  whose volume follows a table of AMD at such a place, the signature covers something else.
- **not verified, the image doesn't hold the key:** no key opens the signature.

## Messages

| Number | Meaning |
|--------|---------|
| HP-011 | the volume was changed after it was signed |

## Decisions

- **The signature is an item of its own**, because the version block is the same with and without one.
- **A range is recorded for a signature that isn't verified, too**, so that a change of the volume isn't silent.
- **At most 16 signatures of an image are verified,** as damaged data must not take forever. The others say "the
  image has too many HP volume signatures".

## Not done yet

Nothing.

## Not known

- What the signature covers when its volume begins at another place.
- What the firmware does with a signed volume whose version block has another checksum than FFFFFFFFh. The parser
  takes it as FFh too, so the signature is the same with any value.

## For the image builder

A changed volume needs a new signature, which only HP's key can make. The signature stays right in front of the
version block, at the end of its volume.
