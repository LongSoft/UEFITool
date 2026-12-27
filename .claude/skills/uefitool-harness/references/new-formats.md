# New formats, probes and item types

Read this before teaching the parser to recognize anything new.

## Before the parser

- **Read it in Python first,** over all samples, together with the first draft of the format's page. A rule that is
  too narrow shows then, and not after the parser is written. Later the two are compared, item by item.
- **Survey a table** over many images before you parse it, and what follows its end. What always held is the check
  of its form.
- **For every value of a version field,** print one real sample: a field can have another place, or be gone.
- **A known format** (a picture, a compression) is compared with its own reference program, on every different
  sample that the corpus has. Count each feature in the samples: that also says what needs no code. The baselines
  tell in seconds which images hold an item type (`harness.py reach`).
- **What ends a walk?** Entries that follow each other without a count end where the firmware stops, such as at the
  end of an area of the flash map. Look for that limit in the firmware's source.
- **A flag or a type nobody knows** ends a walk only if the layout behind it can't be read. Where samples show that
  it stays the same, accept the flag exactly as they have it, show its value, and give it no name. One such flag
  had turned half a store of variables into a padding.
- **A store that firmware writes entry by entry:** ask what it does with an entry that a power failure cut off. It
  mostly steps over it, so a parser that ends there loses the rest without a message. Look for stores that end in a
  padding with data.
- **Data of a single machine,** such as serial numbers and keys: show names, sizes and states, never the contents.
- **Where does firmware unpack it?** Over itself, and with how much room, is in the source and in no field.
- **A comparison that differs everywhere** is usually wrong itself.

## Probes

A probe for a format no real image holds waits for one (AGENTS.md, real samples first): there is nothing to
calibrate it on. A probe that recognizes data by a heuristic, such as a signature followed by a length, is
calibrated on the corpus before it is final:
1. Write it permissively and run `check`.
2. `harness.py tally <work dir> 'REGEX'` counts what the first group of REGEX matches on the added lines
   (signatures, checksum results, item types), with an image for each value. Read the rare values: false
   positives hide there.
3. Tighten the probe, and check that no line was removed except the ones it should change: a probe must not
   take over data another parser found.

- Require a positive marker of what follows a header, such as a variable's start, never only "not the empty
  pattern": a minimized image has garbage there.
- Code carries templates: drivers hold volume headers with zero or wrong checksums, and modules hold copies of
  other structures. A probe that reads PE and TE bodies or other code requires the structure's own checksum.
- A structure cut short by the end of the data needs content in the part that is there: a valid header alone
  matches the header copies tools and drivers keep.
- Tally a probe without a searchable signature (a few letters, a length and an 8-bit checksum) by signature and
  by the fields it doesn't check. A value repeated across many images is one chance hit copied, not
  independent evidence.
- Look for claims that cover other finds: a size from an unchecked header field can swallow a real structure
  after it, which shows only as lost volumes or files.
- Look for false starts: a header found by chance before a real structure, whose size ends where that one
  starts, borrows its validation. The prefix must validate on its own bytes, and must not hold the start of a
  stronger structure running past it.
- Tighten a probe on the crafted set first and read its diff: a stricter rule can undo a decision a crafted
  image pins down, which the corpus may not show.
- To find which images use a layout, or what a checksum covers, survey the image bytes, not the snapshots:
  a layout the parser doesn't know yet doesn't show in them. For a checksum, compute it over each candidate
  range in every image, then tally which range matches.
- Before choosing where a format is dispatched, tally the kinds of section it comes in. Try a rule on dumps of
  boards as well as on updates: a board rewrites data and leaves fill behind it.
- Before designing items and info lines, count the entries of the worst image and measure the longest value.
  After the check, tally every new info line and its empty values; an empty value shows as `empty`.
- Before writing "no image holds X", search every image at hand, not only the corpus: the ones that only a boot
  test uses count too.
- A probe runs at every hit of its signature, so what it reads behind the header needs a bound: the next
  signature, a limit of entries, or reading one by one up to the first wrong entry. `readArray` before any check
  copies everything each time. Time it on a file full of the signature, at two sizes.
  A broken item that is read anew at every hit inside of it is asked for with `RawAreaSearch::isCovered`, and a
  probe that has to read all of an item to know it asks `RawAreaSearch::mayRead` first.
  Count how many hits get past the first conditions, or the file times nothing.
- Data without a signature: reserved bytes that are the same in all real items tell them from code that looks
  alike.
- A table of record sizes that gives 0 for an unknown type refuses a record of size 0, or the walk never ends.
- Find embedded structures by their shape, not by a list of wanted IDs: IDs read from doubtful headers fill the
  list and push the real ones out.
- A tag stands inside programs too. Count the finds of the normal and of the brute-force mode apart, and read
  those that only one mode has.
- A GUID in a table of a vendor can have big-endian numbers. Search the images for it in both byte orders: the
  right one is the name of another item.

## A format found in raw areas

- **Its entry** in the table of `common/formats/formats.cpp` has the value to search for, a function that tells the
  size, and one that adds the items. Two formats with the same signature are two entries with one value, and a
  second fact tells them apart, such as a field with a name.
- **What nobody knows in its body** goes through `(void)parseRawArea(context, item)`, and the function returns
  U_SUCCESS once its item is there. A body without anything known isn't U_SUCCESS: passed on, that result makes the
  caller add the same bytes again as a padding.
- **The item just added** is the index that `addItem` returns, never the last child: while a gap is filled, that is
  another one.
- **Test it** in a bare raw area, behind the files of a volume, and between the items of an AMD image
  (`placeAmdDirectories`). Two items of different parents that touch are made with an Intel image of two regions.
- **Data that only look like it** are tested for messages too, not only for items. The search refuses an item that
  runs past the data by itself, with "is cut short", which hides a size function without a bound.
- **Damaged copies:** take one real structure, and change each field, its tag and its sizes (0 and too large), and
  cut it off. Ask of each case whether a message says what was lost.

## What else a new format needs

Each of these was forgotten once, and showed only in a check of many minutes or not at all:
- **The brute-force search:** a format that can lie inside a file goes into `cutsRawArea` of
  `common/bruteforce.cpp`, or the search loses the file around it. Test it with the format in a file in a
  padding file, and compare in brute-force mode. A type the search doesn't look into takes its finds away: look at
  the images that lose volumes or files in that mode.
- **The place behind the files of a volume:** a format of the raw area tables is found there as well, as an item
  of the volume. Test it.
- **The size function** is asked at every hit. It reads headers and bounded sizes only, at the offset it is
  given, and asks `isBodyOfRawFile` where the whole body of a raw file could be meant. Time it on an image full of
  hits.
- **What has to stay in its place** gets a pin where the parser learns it: data that firmware finds by its address,
  writes to at run time, or that the parser can't explain. Data found by a GUID needs none. Test it with
  `pinCount`.
- **A format found by its GUID** still compares two of its fields with each other. The GUID alone can stand in
  front of other data.
- **The fuzzers' dictionary:** its signature goes into `tests/fuzz/*.dict` in the same commit. `uefitool_seeds`
  makes seeds of every item type by itself.
- **The document:** somebody who didn't write the parser, such as a fresh agent, checks its numbers and examples
  against the images.
- **Labels:** look for the fact in other formats (`harness.py reach 'Current copy'`), and take their label for it.
- **A new processor** goes into `common/knownprocessors.cpp` once its first images are parsed right, or UEFITool
  goes on asking its users for them.
- **The audit:** run `harness.py audit` on the new texts, after recording and before the commit, as it reads the
  baselines. The check runs a part of it only.
- **A text of the image in the info:** its label goes into `IMAGE_TEXTS` of `info_audit.py` in the same commit, or
  the first image with a long one fails the check much later.
- **Finds that are gone:** in the brute-force differences, look for items that went away, not only for new ones. A
  picture found inside of an ME image cut the search there, and the image wasn't found any more. A container that
  states its own size belongs into `bruteForceCutAt`.
- **What is left over:** once the format is done, list the paddings with data inside and behind its items. Many
  that begin or end alike are a part of the format nobody parsed.
- **Old tests and scripts:** when an item gets another type or text, search the tests for counts of the old one
  that expect 0, and the skills' scripts for the text. Both go on without an error and find nothing.

## Item types and files

- **A new item type** needs, besides `types.h` and `types.cpp`:
  - the checks that group types (such as `isAmdContainer`);
  - `uniqueItemName` in `common/utility.cpp`, which names extracted files (entry types add their text);
  - the GUI in `UEFITool/uefitool.cpp`: menu enabling, context menu, and the extract save dialog;
  - a line in the snapshot's record printer (`recordText` in `tests/snapshot/snapshot.cpp`) for each record
    kind it adds, and `integrityMechanismName` there for a new `IntegrityMechanisms` value.

  The image parsers' info starts with a line break, as it is appended to the info of the section holding the
  image: a new item made from it would start with an empty line.

  Types and subtypes are 8 bits. The compiler refuses a type too many, but a subtype of 256 or more wraps with
  only a `-Wconstant-conversion` warning. The parts of one format share a type and have subtypes. Groups of these
  start at multiples of ten; look for a free range below 256. Only `harness.py build --only
  root` compiles the GUI, so build it.
- **A new file:** takes the copyright header of an existing file, with the file name and year changed.
  - A source of `common/` goes into `common/sources.cmake`, which all CMake builds share, and into the lists of
    `common/meson.build` and `UEFITool/uefitool.pro`. A header goes into the `HEADERS` of the latter, and a
    `*_tests.cpp` only into `tests/CMakeLists.txt`.
  - A format in `common/formats/` has its `.cpp`, `.h`, `.md` and `_tests.cpp` next to each other. A table of many
    names goes into a `_names.cpp` that is named after the format and needs no other files.
  - Lint compares these lists with each other and with the files that are there.

## More about probes

- **Scan the signature first,** over all images and by alignment. A tag found in code counts only with its
  container.
- **What a find cuts:** look at the sizes of the items next to new ones, and at files and volumes in brute-force
  mode. Both sides of a boundary you moved must still parse.
- **A 4-byte tag is compared whole** in a switch. The search asks at every byte, so its first test has to be cheap.
- **Recognize the format,** not the one file you know. A GUID on a list can mark another format in another image.
- **Who owns the structure?** Find that out before it gets a name with a vendor in it.
- **A rule of the hardware** is checked against the datasheet and against a second place in the image that says the
  same.
- **Never choose a layout by the hash that verifies,** and never take the first or the last of several that should
  be one. It hides damage: a changed copy looks fine. Find a rule by the layout, such as the distance to the end of
  the copy, count it over all images, and test it with one damaged copy of two.
- **One byte is no signature.** In packed data it is there by chance, and the item then cuts through real ones:
  compare three bytes or more, or a second fact.
- **A false find that goes away** becomes padding again: list those apart from what you meant to change.

## Items

- Types are those of the format, added at the end of `ItemTypes`. A subtype tells variants apart and never repeats
  the type. The text is a name read from the item's own bytes, and is a labeled line of the info as well.
- An entry with fields of its own gets an item. A header that only describes another item doesn't.
- Signatures behind a table go into the tail of its item. Blank fill behind an item is its alignment.
- What was unpacked has an item below it.
- Bodies with code or data nobody parsed go through the brute-force search: `bruteForceSearchable` asks by type.

## Signatures, keys and hashed ranges

- "Invalid" only when the signed data is certain. A signature over data picked out of more data is "not
  verified", with the reason.
- Calibrate the sanity bounds of a signature format on the corpus.
- **Copies:** what stores a hash of its own bytes is verified by that hash, never by comparing it with the first
  copy. A copy can be right where the original isn't. The info of each says whether it is the same as the others.
- **A wrong hash that is excused** because another one holds: compare the places in the image, not the addresses
  that the hashes state. With the BIOS in there twice, both copies state the same ones, and a damaged one is
  hidden. Test that, and two ranges with one start and different sizes.
- **A record's range** stays inside of the item, also where nothing is verified. Test it with a size field that is
  too large, and with an item cut short.
- **New protected ranges** need the signature of the manifest that holds them verified as well, or they count as
  protected by nothing (IMG-014). The first protected volume of an image also brings IMG-009, IMG-010 and IMG-012
  for its others: look at all four in the comparison.
- An area a map lists twice is one record. Hashed ranges go through `isUsedRange`; a new table of them gets a
  unit test with entries of size 0 and entries without an address. A size of 0 mostly has a meaning of its own, and
  isn't an empty range: look it up in the source that verifies it.
- A signature that can't be verified needs a record over what it covers all the same, or nothing asks about a
  change there.
- A hash whose range isn't known or lies outside of the image needs a record too, or the Verification tab leaves
  it out: `addUnplacedHash` adds one without a range, and `keepPartInImage` one for the part that is there.
- After fixing a fallback, list every input that reaches it, and test each: "the maps disagree" was fixed, and
  "there is no map" still went the old way.
- Before a signature or a hash counts as invalid, try the other byte order and the other places that the format
  allows: images of one vendor had both.
- A range that can't be checked gets a record of its own. In one group with others it gets their result, and the
  part that nobody verified is hidden.
- What the parser puts together, such as the flash image that an update writes, is proven by hashes that somebody
  signed over it.
- Test vectors are signed with a key that is thrown away. List all vectors that the whole plan needs first, and
  give certificates fixed dates.
- After a new verifier, tally the reasons for "not verified" and read the DER of each kind (`openssl
  asn1parse`). A count from an earlier search is no expectation.
- A range nothing states is found by a search, and proven on every copy. A field that only agrees with the data
  is noted, not relied on.
- A module that holds a sample key can be a list of keys to refuse.
- Nothing fits? Try starts and ends a few bytes off, as a header can be left out, then a hash as the signed
  message, then other hash functions.
- Before the first check: an item in unpacked data (`compressed=1`) has no place in the image, so it gets
  results in its info and no records.
- The public half of a key is searched for with `find-bytes`, in both byte orders (`--reversed`). A private key
  file is never read: ask its owner for its public half (`openssl rsa -in KEY -pubout`).

## What a check records

A result in the info tells nothing to the rest of the parser. The marks of the tree, the Verification tab and
the warnings about missing protection read the records. A snapshot shows them as `record:` lines, and the mark
of each item as `coverage=full:valid`: covered in full by a signature, or by hashes that one protects. `partial`
covers a part of the item, `invalid` and `not-verified` say that at least one of its checks is so, and `:hashed`
at the end that no known signature protects the hashes.

- `addIntegrity` names the bytes a hash or signature covers, with the result. `addSignatureBlock`, right behind
  the records of its group, names the place of the hash, key or signature itself. `parsercontext.h` has both.
- A hash without a place of its own counts as lying in its whole item. If nothing covers one byte of the item that
  holds the table, all its ranges count as only hashed, though the table is signed. So the parser of a table
  records the place of each entry.
- Read the marks in the snapshot of a real image before you say that hashes count as signed: `:hashed` means
  they don't.
- `harness.py unrecorded` lists the results without a record. Every kind in it has a reason.
- Hashes over other parts of the image are verified at the end of the parse: keep the item with `verifyLater`,
  and call the check where the group numbers of the records before it stay the same, or every snapshot with a
  record changes. Where the order of checks matters (`intel-boot-guard.md`), that order comes first.
- What turns from "not verified" into "valid" changes items elsewhere. List them with `harness.py review WORK
  --marks`.

Cases to test of each new check, as each was wrong once:
- two layouts of the structure: name the field in the bytes that chooses one. "The one whose hash is valid" hides
  damage;
- a range of no bytes, a hash of zeros (not set) and an erased item: none of them is valid or invalid;
- the limit of hashed bytes used up (`takeHashingBudget`): the answer is "not verified". A helper that returns
  false for "differs" and for "not hashed" calls genuine data invalid;
- a damaged key, a second signature block, and the same structure twice.
