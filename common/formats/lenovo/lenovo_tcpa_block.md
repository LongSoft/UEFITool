# Lenovo TCPA blocks

Blocks with the SHA-1 hashes of the BIOS, the boot block and the microcode updates, in older ThinkPads.

- **Code:** `lenovo_tcpa_block.h` has the structures with all their fields, `lenovo_tcpa_block.cpp` the parser and the
  check, `lenovo_tcpa_block_tests.cpp` the tests.
- **Items:** a block with an item for each record. The text of a block is its kind.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `LenovoTcpaBlock` |  | Lenovo TCPA block |
| `LenovoTcpaRecord` |  | Lenovo TCPA record |

## Where it is

In the space in front of or between the files of the volume behind the main one, or in a padding file there. An image
has a block of the kinds `BIOS` and `BBLK`, and most have one of the kind `CPUH`.

## Example

```
Name                 Type                 Text
Lenovo TCPA block    Lenovo TCPA block    BIOS
    Main range hash  Lenovo TCPA record
    Empty record     Lenovo TCPA record
    Signature        Lenovo TCPA record
Lenovo TCPA block    Lenovo TCPA block    CPUH
    Microcode hash   Lenovo TCPA record
    Empty record     Lenovo TCPA record
```

The info of the first record:

```
Record type: FDh
Record index: 00h
SHA-1 hash: 427E0D0ABAC51F8DF564AD3B97D9AF6124B0AFD1
Range offset: 48h
Range size: 2384D2h (2327762)
Unknown: 30000h
Base of the range: 48h
Hash: valid
```

## Layout

| Structure | What |
|-----------|------|
| `LENOVO_TCPA_BLOCK_HEADER` (1Dh bytes) | `TCPA`, the kind, the version and date of the BIOS, `IBMSECUR` |
| `LENOVO_TCPA_HASH_RECORD` (27h bytes) | a hash, and the range it is of, if it is of one |
| `LENOVO_TCPA_MICROCODE_RECORD` (A3h bytes) | the hash of a microcode update with its date and CPU signature, and a signature |
| `LENOVO_TCPA_SIGNATURE_RECORD` (83h bytes) | the signature of the block, with an RSA key of 1024 bits |
| `LENOVO_TCPA_KEY_RECORD` (85h bytes) | 12h, 4h, 0, the modulus of that key, and its exponent, which is 3 |

Every record begins with its index, its type and its size. An empty record ends the list, and in blocks of the kinds
`BIOS` and `BBLK` a signature follows it.

| Type | Hash of |
|------|---------|
| 42h | the boot block |
| 43h | a microcode update |
| FBh, FDh | a range of the main volume, or of the files in front of the boot block in older images |
| FCh, FEh | a range of the boot block, in older images |
| FFh with the index FDh | the version in the header of the block |
| FFh with the index F9h | not known, the same hash in all images |
| FFh with the index FFh | none, this is the signature |

The record with the key isn't a part of the block. Most images have it in the freeform file
B35EB1FD-8A32-4EDA-887E-08EBC94C5C00, others in another file, or 200h bytes behind the start of the block of the kind
`BBLK`. The key seems to belong to the model, and not to the version of its firmware.

## How it is found

By `TCPA` at any offset of a raw area, and `IBMSECUR` in the header. All records up to the empty one must have a known type and
the size that belongs to it.

## What is verified

- **Ranges:** the offsets count from the start of the main volume or of the image, and nothing in the block says from
  which. So the hash is compared with the range behind the start of the image and behind each volume, and every place that
  fits is covered. A dump with two images has two.
- **Microcode updates:** the hash is compared with all updates in the image.
- **The version:** the hash is compared with the version in the header.
- **The signature** goes over the block from its first byte up to the record of the signature. Opened with the key, it
  gives the SHA-1 of these bytes behind zeros. All numbers are big-endian. The key is looked for in the whole image by
  the bytes around it, and all that are found are tried.

A hash that fits nothing is "not verified" and gets no message. The one of a range is then listed without a range,
and the one of a microcode update isn't listed. Only a wrong hash of the version is "invalid". So is a signature
that opens to the hash of other data. One that no key in the image opens is "not verified", as some images hold a
key that opens none of their signatures.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| TCPA-001 | error | Version hash of the Lenovo TCPA block is invalid | the version in the header was changed |
| TCPA-002 | error | Signature of the Lenovo TCPA block is invalid | the block was changed |

## Decisions

- **A hash that no range has isn't an error.** The boot block of many newer models differs from its hash in undamaged
  images, and blocks list microcode updates that the image doesn't have.
- **At most 16 blocks of an image are verified,** as damaged data must not take forever. The others say "the image
  has too many Lenovo TCPA blocks".

## Not done yet

- The signatures that the key in their image doesn't open. It isn't known what they were made with.
- The signatures in the records of microcode updates.

## Not known

- The numbers behind the size of a range: 30000h, or 70000h for the boot block.
- What the hash with the index F9h is of.
- What changes the boot block after its hash was made.

## For the image builder

A change in a hashed range needs a new hash, and then a signature that can't be made without Lenovo's key. The firmware
checks the signature and the main range, and some of it stops when one of them is wrong.
