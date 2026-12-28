# HP boot block copy

A signed copy of the boot block in older firmware of HP. The firmware repairs or updates the boot block with it.

- **Code:** `hp_boot_copy.h` has the GUIDs of the files and the structure of the mark, `hp_boot_copy.cpp` the
  parser, `hp_boot_copy_tests.cpp` the tests. [HP signatures](hp_signature.md) describes the key. Newer firmware
  has a [backup of the boot block](hp_boot_block.md) in another format.
- **Items:** the two files with the copy and its signature keep their items and get a text. The mark over a used
  copy is an item of its own.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `HpBootCopyMark` |  | HP boot block copy, already used |

## Where it is

In a small FFSv2 volume in front of the boot block, which has these two files and nothing else. The place of the
volume is the same in all images of a board. After the copy was used, the mark stands in its place.

## Example

```
Name                               Type       Subtype      Text
7A9354D9-...                       Volume     FFSv2
    05B3AFFD-...                   File       Raw          Boot block copy
        Compressed section         Section    Compressed
            Raw section            Section    Raw
                (the boot block)
    0CFC0607-...                   File       Raw          Signature of the boot block copy
        Raw section                Section    Raw
```

The info of the last file:

```
Signature: valid
Hash algorithm: SHA1
Signed data: base 160060h, size 2D328h (185128)
Boot block: base 190000h, size 70000h (458752)
Already used: No
```

## Layout

| File | What |
|------|------|
| 05B3AFFD-F7CC-4C0A-A19A-A9774E2675D7 | the boot block, which is the end of the flash, as a raw section in a compressed one |
| 0CFC0607-AD48-479A-8DAA-FFCBD38583CE | a raw section with the 100h bytes of the signature, lowest byte first |

The mark is `HP_BOOT_COPY_MARK` (10h bytes): the letters `HP BB BFR OK` and the number AA55AA55h. The firmware
writes it over the start of the volume:

- mostly it erases the page (1000h bytes) or the volume before that, and the mark is an item;
- some firmware only writes the mark over the first bytes of the volume, the zero vector. The volume stays as it is
  then.

## How it is found

- **The signature:** by the GUID of its file. A section of another size than 100h bytes is parsed as any other one.
- **The copy:** by its GUID, in the volume of the signature.
- **The mark:** by its letters, the number behind them, and the blank rest of the page.

## What is verified

The signature, with the key, padding and hashes of the [volume signature](hp_volume_signature.md). It covers the
body of the file with the copy.

## Messages

| Number | Meaning |
|--------|---------|
| HP-012 | the copy was changed after it was signed |

## Decisions

- **The result is at the file with the signature**, as the one with the copy has no field for it.
- **The boot block's place follows from its size.** It ends where the volume with the key ends, and nothing in the
  copy says more. Its last 14h bytes hold four bytes that are blank in some copies, so both aren't compared.
- **At most 16 signatures of an image are verified,** as damaged data must not take forever. The others say "the
  image has too many signed copies of the boot block".

## Not done yet

The firmware has another mark, `HP BB FAIL`, for a copy that it couldn't use. It isn't an item, as no image with
one is known.

## Not known

Whether the firmware repairs the boot block with the copy at other times than the next start.

## For the image builder

- The copy can't change without the key of HP. The firmware ignores one whose signature is wrong.
- A changed boot block is written over by a copy that is signed and has no mark, at the next start. The builder
  notes that: the parser adds a `BOOT_BLOCK_COPY_RECORD` with the place of the boot block to the file with the
  signature. Without the copy, or with the mark, the changes stay.
- `COPIED_RANGES_RECORD` doesn't fit here, as it is for two ranges that are stored alike, and this copy is packed.
