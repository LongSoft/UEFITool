# Finding out what unknown data is

Read this when a padding holds data nobody explained, or a structure has a field without a name.

## Where to look first

1. **Rank the gaps** of the current baselines by their first bytes. What many unrelated images share comes first.
2. **Would a flash chip ever hold it like that?** If not, it is packaging of an update, and belongs to the unpack
   scripts.
3. **Who points to it?** Search the image for its flash address and its offset, in both byte orders. Look at what
   stands right in front of it, and 32 or 64 KB before it.
4. **What follows it?** Behind one unexplained item there are often more of its kind.
5. **Group the pieces by the region, volume or file they are in.** Paddings of one size behind every store or file
   of a kind are a trailer nobody parsed.
6. **Encrypted or packed data** has no structure to find: check its entropy first.

## Fields

- Try every field that looks like a size, an offset or an address before any search over all values, also 1 to 4
  bytes further on: a header can begin earlier than its tag. Test each origin of an offset against the item's own
  position.
- A size of 64 bits whose upper half is always 0 can be one of 32 bits with attributes behind it.
- A field with one value in all images is an observation, not a rule: don't test for it.
- Compare blocks that verify with blocks that don't: the field in which they differ is the one you misread.
- A size is proven by a signature or checksum that fails when it is one byte off. A checksum of 8 bits, or one over
  blank data, proves nothing.
- The size of a table divided by the number of pages or ranges it is about gives the size of an entry.
- Try a checksum as an 8-, 16- and 32-bit sum and as CRC32, over the item, over its parent from the start, and over
  the parent up to the item's end. One stored value over many different headers is no checksum of them.
- The same wrong checksum in unrelated images means that your rule is wrong. A hash that differs everywhere was
  made over other bytes: try each range before and after, and the same data with fields zeroed.
- Take field offsets from the C structure, not from counting by hand.
- What the number of a setting means is told by the modules that ask for it and the questions of the setup.
- Two copies of a structure in one image prove a table about them: every entry has to fit both, those of FFFFFFFFh
  left out. With one copy changed on purpose the test has to fail.

## Keys, signatures and hashes

- A value of 64 or 96 bytes is a point on P-256 or P-384 if it satisfies the curve's equation. Random data doesn't.
- A modulus is always odd and has its top bit set, over all images; a signature isn't and hasn't. Look for one at
  every multiple of 4 bytes, in both byte orders.
- An RSA signature opened with the right public key shows its padding. With PSS, the opened data gives the hash
  function and the length of the salt.
- An ECDSA signature and its message give two possible public keys. The one that two signatures share is right.
- The field that names the scheme can be wrong. The parser's rule is what verifies on real images; the info says
  both.
- A search by hashing finds a candidate for a layout, never the rule. That is proven by a field that states the
  range, or by every image that has the structure.

## What protects a range

- Hash every range that nothing covers with SHA-1, SHA-256, SHA-384, SHA-512 and SM3, and search the image and all
  unpacked data for the digests. The place of a hit is the table. The search has to find a hash you know already,
  or it proves nothing.
- For the range of a stored hash, hash from every item boundary to every other one, with the table in front and
  with single fields blanked, then tally the rule over all images. Start where the ranges that you know begin.
- Compare an unexplained hash with the hash of no data first (SHA-256: `e3b0c442...`). It can also be that of an
  earlier state: try the same range of other versions of the image before you call it wrong.
- A budget of hashed bytes that a search shares with its checks turns into false "not found" results.
- Before the parser says "not verified" for a reason, such as encrypted data, try the check without the exception:
  the reason is often wrong.

## Compression

- Try the known ones first: EFI 1.1 and Tiano with their header of two sizes, LZMA with its 13 bytes, zlib.
- A chain of sizes in front of the data is the sign of pieces of 64 KB, each packed on its own.
- A stream that fails after a good beginning is damaged, or cut, or has bytes in between. Encrypted data fails at
  once.
- For an unknown packing, an unpacked release of another version is the plaintext, and the firmware's own decoder
  gives the rules.

## Who made it

- Texts in the data also name the libraries in it. Look for a copyright line or a build path.
- Controller firmware shows its processor by its first bytes: jumps of an 8051, or a table of vectors of an ARM
  core.
- The code that loads the data tells offsets from sizes and gives the order of the checks. Search it for the tag as
  a constant, in both byte orders.

## Before it goes into the parser

- Walk the whole structure before you name it by its first part.
- Check in the bytes what a note says, and count again on today's images.
- Count the finding over all images, with one value in it that has to be plausible. Try the survey on an image with
  a known answer first, and print how many images it could read.
- Measure each rule of a specification with a small program linked against the parser's library, so packed data
  counts too.
- Say what isn't known. A field without a proven meaning is shown with its value and no explanation.
