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
4. **What follows it?** Behind one unexplained item there are often more of its kind.
5. **Group the pieces by what encloses them:** the region, volume or file they are in tells more than their bytes.
6. **Paddings of one size** behind every store or file of a kind, with one first tag, are a trailer nobody parsed.
7. **Encrypted or packed data** has no structure to find. Check its entropy first, and that the blocks don't
   repeat.

## Fields

- Every field that looks like a size, an offset or an address is tried before any search that tries all values.
  Try it also 1 to 4 bytes further on: a header can begin earlier than its tag.
- A size of 64 bits whose upper half is always 0 can be one of 32 bits with attributes behind it.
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
- Bytes that look like the commands of a chip are proven by going from command to command by their sizes: the last
  one has to end with the data.
- What the number of a setting means is told in three places of the image itself: the modules that ask for it, the
  questions of the setup that are tied to it, and tables that name such numbers.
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
- The field that names the scheme can be wrong or old. Find out on real images what verifies, and give the
  parser that as its rule. The info says both.
- The parser never chooses a layout because its hash verifies: it names the layout first, then says whether the
  hash is valid. A search by hashing, as below, only finds a candidate for the rule. The rule is proven by a
  field that states the range, or by every image that has the structure.

## What protects a range

- Hash every range that nothing covers (volumes, regions, the room between them) with SHA-1, SHA-256, SHA-384,
  SHA-512 and SM3, and search the image and all unpacked data for the digests. The place of a hit is the table.
  The search has to find a hash you know already, or it proves nothing.
- Before a search over many choices, look where the ranges that you know begin: often it is one place.
- For the range of a stored hash, hash from every item boundary to every other one, with the table in front and
  with single fields blanked. Then tally the rule over all images.
- Compare an unexplained hash with the hash of no data first (SHA-256: `e3b0c442...`).
- A hash can be that of an earlier state. Try the same range of other versions of the image before you call it
  wrong.
- A budget of hashed bytes that a search shares with its checks turns into false "not found" results.
- Key or signature? Look at the block over all images: a modulus is always odd and has its top bit set.
- Before the parser says "not verified" for a reason, such as encrypted data, try the check without the
  exception and tally: the reason is often wrong.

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
- A comparison with another parser over all images finds the files that nobody looked into.
- EDK2's build tools explain the records a build adds.

## Before it goes into the parser

- Walk the whole structure before you name it by its first part.
- Check in the bytes what a note says, whoever wrote it, before you code it. Good notes had wrong details.
- Count again on today's images before planning from an old note: they were added, replaced and unpacked since.
- Measure each rule of a specification over all images, with a small program linked against the parser's
  library, so packed data counts too. The numbers say whether the parser or the images are wrong.
- Count the finding over all images, with one value in it that has to be plausible. Try the survey on an image with
  a known answer first, and print how many images it could read: one that finds nothing at all has a fault. Compare
  its count with the parser's before you quote it.
- Say what isn't known. A field without a proven meaning is shown with its value and no explanation.
- Then go on with `new-formats.md`.
