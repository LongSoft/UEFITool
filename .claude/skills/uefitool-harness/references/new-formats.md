# New formats, probes and item types

Read this before teaching the parser to recognize anything new. A format that no real image holds waits for one
(AGENTS.md, Real samples first).

## Before the parser

- **Read it in Python first,** over all samples, together with the first draft of the format's page: a rule that is
  too narrow shows then. Later compare the parser with it.
- **Survey a table** and what follows its end over many images. What always held is the check of its form.
- **For every value of a version field,** print one real sample: a field can have another place, or be gone.
- **A known format** (a picture, a compression) is compared with its own reference program on every different
  sample.
- **What ends a walk?** Entries without a count end where the firmware stops, such as at the end of an area of the
  flash map. Look for it in the firmware's source.
- **An unknown flag or type** ends a walk only if the layout behind it can't be read. Otherwise accept the flag
  exactly as the samples have it, and show its value without a name.
- **A store that firmware writes entry by entry** can hold an entry that a power failure cut off. Firmware mostly
  steps over it, and so does the parser as long as the size of the entry can be trusted. Otherwise the rest becomes
  a padding, with a message (`nvram.md`). Look for stores that end in a padding with data.
- **Data of a single machine,** such as serial numbers and keys: show names, sizes and states, never the contents.

## Probes

Calibrate a probe on the corpus before it is final:
1. Write it permissively and run `check`.
2. `harness.py tally <work dir> 'REGEX'` counts what the first group of REGEX matches on the added lines
   (signatures, checksum results, item types), with an image for each value. Read the rare values: false positives
   hide there.
3. Tighten it, first on the crafted set, whose images pin down rare decisions. No line may be removed except the
   ones it should change.

What a probe asks for:
- **A positive marker** of what follows a header, such as a variable's start, never only "not the empty pattern": a
  minimized image has garbage there.
- **The checksum of the structure,** where it reads PE and TE bodies or other code, which hold copies of volume
  headers and other structures.
- **Content,** where the end of the data cuts a structure short: a valid header alone matches copies of headers.
- **Three bytes or more, or a second fact.** One byte is there by chance in packed data, and the item then cuts
  through real ones. A tag in code counts only with its container. Without a signature, reserved bytes that are the
  same in all real items can tell them from code.
- **Two fields that agree,** also behind a GUID: the GUID alone can stand in front of other data.
- **The shape of an embedded structure,** not a list of wanted IDs: IDs from doubtful headers fill it and push the
  real ones out.
- **The format,** not the one file you know: a GUID on a list can mark another format in another image. In a
  vendor's table it can have big-endian numbers, so search for both byte orders.

What goes wrong:
- **It takes other finds away.** A size from an unchecked field can swallow a real structure behind it, which shows
  only as lost volumes or files. Both sides of a boundary you moved must still parse, also in brute-force mode.
- **It starts too early.** Bytes in front of a real structure can look like a header, and then the real structure
  behind them passes the test in its place. Refuse a find that has the start of a stronger structure in its bytes.
- **It chooses a layout by the hash that verifies,** or takes the first of several that should be one. That hides
  damage, as a changed copy looks fine. Choose by a field or a distance, count that rule over all images, and test
  it with one damaged copy of two.
- **Its size table gives 0 for an unknown type.** Refuse a record of size 0, or the walk never ends.
- **It costs too much,** as it runs at every hit of its signature. The first test is cheap, and what it reads
  behind the header has a bound: the next signature, a limit of entries, or the first wrong entry (`readArray`
  copies everything first).
  - `RawAreaSearch::isCovered` tells whether a hit lies in a broken item that was read already. A probe that has to
    read all of an item asks `RawAreaSearch::mayRead` first.
  - Time it on a file full of the signature, at two sizes, and count how many hits get past the first conditions.

How to count:
- Survey the image bytes, not the snapshots: a layout the parser doesn't know doesn't show in them.
- A value repeated across many images is one chance hit copied, not independent evidence.
- Before you choose where a format is dispatched, tally the kinds of section it comes in. Try a rule on dumps of
  boards as well as on updates: a board rewrites data and leaves fill behind it.
- Count the entries of the worst image and measure the longest value before you design items and info lines. Tally
  every new line afterwards: an empty value shows as `empty`.
- Count the finds of the normal and the brute-force mode apart, and read those that only one of them has.
- "No image holds X" is true after a search of every image at hand, also those that only a boot test uses.
- A rule of the hardware needs the datasheet and a second place in the image that says the same. A name with a
  vendor in it needs proof of who owns the structure.

## A format found in raw areas

- **Its entry** in the table of `common/formats/formats.cpp` says how it is found. Two formats with the same
  signature are two entries, and a second fact tells them apart. A format that begins like a volume on purpose
  needs an exception where a volume wins.
- **The size function** is asked at every hit. It reads headers and bounded sizes only, at the offset it is given,
  and asks `isBodyOfRawFile` where the whole body of a raw file could be meant.
- **What nobody knows in its body** goes through `(void)parseRawArea(context, item)`, and the function returns
  U_SUCCESS once its item is there. Any other result makes the caller add the same bytes again as a padding.
- **The item just added** is the index that `addItem` returns, never the last child: that differs while a gap is
  filled.
- **Test it** in a bare raw area, behind the files of a volume, and between the items of an AMD image
  (`placeAmdDirectories`). An Intel image of two regions gives two items of different parents that touch.
- **Data that only look like it** are tested for messages too: "is cut short" shows a size function without a
  bound.
- **Damaged copies:** change each field of one real structure, its tag and its sizes (0 and too large), and cut it
  off. Does a message say each time what was lost?

## What else a new format needs

Each of these is easy to forget, and shows only in a long check or not at all:
- **The brute-force search:** a format that can lie inside a file goes into `cutsRawArea` of
  `common/bruteforce.cpp`, or the search loses the file around it. A container that states its own size goes into
  `bruteForceCutAt`. Test the format in a file in a padding file, and look for items that went away in that mode.
- **What has to stay in its place** gets a pin where the parser learns it: data that firmware finds by its address,
  writes to at run time, or that the parser can't explain. Data found by a GUID needs none. Test it with
  `pinCount`.
- **The fuzzers' dictionary:** its signature goes into `tests/fuzz/*.dict` in the same commit.
- **The document:** somebody who didn't write the parser, such as a fresh agent, checks it against the images.
- **Labels:** take the label that other formats have for the same fact (`harness.py reach 'Current copy'`).
- **A text of the image in the info:** its label goes into `IMAGE_TEXTS` of `info_audit.py`, or the first image
  with a long one fails the check much later.
- **The audit:** run `harness.py audit` after recording and before the commit, as it reads the baselines.
- **A new processor** goes into `common/knownprocessors.cpp` once its first images are parsed right, or UEFITool
  goes on asking for them.
- **What is left over:** list the paddings with data inside and behind its items. Many that begin or end alike are
  a part of the format nobody parsed.
- **Old tests and scripts:** when an item gets another type or text, search the tests for counts of the old one
  that expect 0, and the skills' scripts for the text. Both find nothing and give no error.

## Items, types and files

- **What gets an item:** an entry with fields of its own does, a header that only describes another item doesn't.
  Signatures behind a table go into the tail of its item, blank fill behind an item is its alignment, and what was
  unpacked has an item below it.
- **Its text** is a name read from the item's own bytes, and is a labeled line of the info as well.
- **Bodies nobody parsed** go through the brute-force search (`bruteForceSearchable`).
- **A new item type** goes at the end of `ItemTypes`, and needs besides `types.h` and `types.cpp`:
  - the checks that group types, such as `isAmdContainer`;
  - `uniqueItemName` in `common/utility.cpp`, which names extracted files;
  - the GUI in `UEFITool/uefitool.cpp`: menu enabling, context menu, and the save dialog. Only
    `harness.py build --only root` compiles it;
  - in `tests/snapshot/snapshot.cpp`, a line in `recordText` for each new kind of record, and
    `integrityMechanismName` for a new `IntegrityMechanisms` value.
- **Subtypes** tell variants of one format apart and never repeat the type. Groups of them start at multiples of
  ten. They have 8 bits: one of 256 or more wraps with only a `-Wconstant-conversion` warning.
- **The info of an image parser** starts with a line break, as it is appended to that of a section. A new item
  doesn't need it.
- **A new file** takes the copyright header of an existing one, with the file name and year changed. Lint names the
  lists of sources that lack it.

## Signatures, keys and hashed ranges

- **"Invalid" only when it is certain** what was signed. A signature over data picked out of more data, or one that
  no key opens, is "not verified", with the reason. Calculate a new check apart from the parser's code over every
  real image, before you write the rule.
- **Before "invalid",** try the other byte order and the other places that the format allows: images of one vendor
  had both.
- **A byte replaced for a hash,** such as FFh in place of a stored field, needs proof that the firmware replaces
  it. Otherwise a change there hides under a valid hash, and the info says that it is an assumption.
- **Copies:** what stores a hash of its own bytes is verified by that hash, never by comparing it with the first
  copy. The info of each says whether it is the same as the others.
- **A wrong hash that is excused** because another one holds: compare the places in the image, not the addresses
  that the hashes state, as two copies of a BIOS state the same ones. Test that, and two ranges with one start and
  different sizes.
- **New protected ranges** need the signature of the manifest that holds them verified as well, or they count as
  protected by nothing (IMG-014).
- **Hashed ranges** go through `isUsedRange`. Test a new table with entries of size 0 and without an address. A
  size of 0 mostly has a meaning of its own: look it up in the source that verifies it. An area a map lists twice
  is one record.
- **After fixing a fallback,** list every input that reaches it, and test each.
- **What the parser puts together,** such as the flash image that an update writes, is proven by hashes that
  somebody signed over it. A range that nothing states is found by a search and proven on every copy.
- **Test vectors** are signed with a key that is thrown away. Give certificates fixed dates.
- **After a new verifier,** tally the reasons for "not verified" and read the DER of each kind
  (`openssl asn1parse`).
- **Nothing fits?** Try starts and ends a few bytes off, then a hash as the signed message, then other hash
  functions.
- **Never read a private key file:** ask its owner for the public half, and search for that with `find-bytes`, in
  both byte orders (`--reversed`).

## What a check records

A result in the info tells nothing to the rest of the parser. The marks of the tree, the Verification tab and the
warnings about missing protection read the records. A snapshot shows the mark of each item as
`coverage=full:valid`: covered in full by a signature, or by hashes that one protects. `partial` covers a part of
the item, `invalid` and `not-verified` say that at least one of its checks is so, and `:hashed` at the end that no
known signature protects the hashes. Read the marks of a real image before you say that hashes count as signed.

- `addIntegrity` names the bytes a hash or signature covers, with the result, and `addSignatureBlock`, right behind
  the records of its group, the place of the hash, key or signature itself.
- The parser of a table records the place of each entry. A hash without a place counts as lying in its whole item,
  and if nothing covers one byte of that item, all its ranges count as only hashed, though the table is signed.
- **What can't be checked** needs a record too, or nothing asks about a change there and the Verification tab
  leaves it out: `addUnplacedHash` adds one without a range, and `keepPartInImage` one for the part that is in the
  image. It gets a group of its own, as in one with others it would take their result.
- A record's range stays inside of the item. Test it with a size field that is too large, and with an item cut
  short.
- An item in unpacked data (`compressed=1`) has no place in the image, so it gets results in its info and no
  records.
- `harness.py unrecorded` lists the results without a record. Every kind in it has a reason.
- Hashes over other parts of the image are verified at the end of the parse: keep the item with `verifyLater`, and
  call the check where the group numbers of the records before it stay the same, or every snapshot with a record
  changes. Where the order of checks matters (`intel-boot-guard.md`), that order comes first.

Cases to test of each new check:
- two layouts of the structure: name the field in the bytes that chooses one;
- a range of no bytes, a hash of zeros (not set) and an erased item: none of them is valid or invalid;
- the limit of hashed bytes used up (`takeHashingBudget`): the answer is "not verified". A helper that returns
  false for "differs" and for "not hashed" calls genuine data invalid;
- a damaged key, a second signature block, and the same structure twice;
- a chain (signature, key hash, hash) broken at each of its places: the mark is passed on from item to item.
