# Finding out what unknown data is

Read this when a padding holds data nobody explained, or a structure has a field without a name. Every method here
has its own way of being wrong, so each one comes with its test.

## Where to look first

1. **Rank the gaps** from the current baselines: by image, and by the first bytes. What many unrelated images share
   comes first.
2. **Would a flash chip ever hold it like that?** If not, it is packaging of an update, and belongs to the unpack
   scripts, not to the parser.
3. **Who points to it?** Search the image for the block's flash address and for its offset, in both byte orders.
   Then look at what stands right in front of it, and 32 or 64 KB before it.
4. **Group the pieces by what encloses them:** the region, volume or file they are in tells more than their bytes.
5. **Paddings of one size** behind every store or file of a kind, with one first tag, are a trailer nobody parsed.
6. **Encrypted or packed data** has no structure to find. Check its entropy first, and that the blocks don't
   repeat.

## Fields

- Every field that looks like a size, an offset or an address is tried before any search that tries all values.
  Try it also 1 to 4 bytes further on: a header can begin earlier than its tag.
- Compare the same field over all images before it gets a name. A field with one value everywhere is an
  observation, not a rule; don't test for it.
- Compare blocks that verify with blocks that don't: the field in which they differ is the one you misread.
- A size is proven by a signature or checksum that fails when it is one byte off. A checksum of 8 bits, or one over
  blank data, proves nothing.
- The size of a table divided by the number of pages or ranges it is about gives the size of an entry.
- A map or directory in the same image may hold the size that the data itself lacks.
- The same wrong checksum in unrelated images means that your rule is wrong, not the images. A hash that differs
  everywhere was made over other bytes: try each range before and after, and the same data with fields zeroed.
- Take field offsets from the C structure, not from counting by hand.
- A checksum is tried as an 8-, 16- and 32-bit sum and as CRC32, over the item, over its parent from the start,
  and over the parent up to the item's end. One stored value over many different headers is no checksum of them.
- Dates: tally how many are valid BCD, and compare the failures with another date of the same item.
- Offsets: test each candidate origin against the item's own position.
- A value that spells a word proves an encoding.
- A probe of layouts is calibrated on every instance, and decides only where exactly one layout reads the data.

## Two copies

Two copies of a structure in one image prove a table about them: every entry has to fit both. Leave out entries of
FFFFFFFFh, and test the finding with one copy changed on purpose. It has to fail.

## Keys, signatures and hashes

- A value of 64 or 96 bytes is a point on P-256 or P-384 if it satisfies the curve's equation. Random data doesn't.
- An RSA signature opened with the right public key shows its padding. With PSS, the opened data gives the hash
  function and the length of the salt.
- A modulus is odd and has its top bit set. Look for one at every multiple of 4 bytes, in both byte orders.
- An ECDSA signature and its message give two possible public keys. The key that two signatures share is the right
  one.
- The field that names the scheme can be wrong or old. What verifies counts, and the info says both.
- Never choose a layout because its hash verifies: name the layout first, then say whether the hash is valid.

## Compression

- Try the known ones first: EFI 1.1 and Tiano with their header of two sizes, LZMA with its 13 bytes, zlib.
- Data cut into pieces of 64 KB packs each piece on its own. A chain of sizes in front of them is the sign of it.
- A stream that fails after a good beginning is damaged, or cut, or has bytes in between. Encrypted data fails at
  once.

## Who made it

- Texts in the data name the libraries in it as well, and those mislead. Look for a copyright line or a build path.
- Controller firmware shows its processor by its first bytes: jumps of an 8051, or a table of vectors of an ARM
  core. Disassemble it at the address it is loaded to, not at its offset.
- The code that loads the data tells offsets from sizes and gives the order of the checks. Search it for the tag as
  a constant, in both byte orders.
- For an unknown packing, an unpacked release of another version is the plaintext, and the firmware's own decoder
  gives the rules.
- EDK2's build tools explain the records a build adds.

## Before it goes into the parser

- Walk the whole structure before you name it by its first part.
- Count the finding over all images, with one value in it that has to be plausible. Try the survey on an image with
  a known answer first, and print how many images it could read: one that finds nothing at all has a fault.
- Say what isn't known. A field without a proven meaning is shown with its value and no explanation.
- Then go on with `new-formats.md`.
