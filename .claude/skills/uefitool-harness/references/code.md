# Rules for the code, with their reasons

Read this before writing parser code. `AGENTS.md` has the rules themselves. What `harness.py lint` finds and
explains by itself, such as casts, the byte order in `memcpy` and `?:`, or strings of Qt in varargs, isn't repeated
here.

- **Layout:** `harness.py format` runs clang-format on the lines changed since `--base` (default `HEAD`) and on
  whole new files. Format nothing else: other versions than 23 lay out some old lines differently.
  - A change to one line of a long statement, an enum or a braced list lays out all of it again.
  - Tables lined up by hand (`case` lists, bit-field macros, usage texts in one `<<` chain) go between
    `// clang-format off` and `// clang-format on`. So does a macro with a cast of a negative number,
    `((UINT8) -1)`.
  - The includes of a block are sorted by hand, in ASCII order.
  - A reformat may change the layout only: `harness.py same-code REF` proves it.
  - Format before you stage: git-clang-format can't write the index while other changes are open.
- **Image bytes:** `ByteReader` checks the range and copies, so `read` needs no `fits` in front of it.
  - `EFI_GUID` and `EFI_TIME` are packed too: UBSan doesn't report a misaligned copy of a whole structure.
  - A length in bytes that is read as words of 16 or 32 bits must be a multiple of the word size, or the last bytes
    are missing from the sum without a message.
  - A header that states its own length is copied up to the last whole field. Otherwise a field the length ends in
    has only a part of its bytes, and no check of ranges sees it. Test lengths that end inside each optional field.
- **Sizes:** widen one of two 32-bit fields before you multiply them. A sum of 64-bit sizes needs a largest value
  too. One function calculates a size for the parser, the info and the builder.
- **Byte order:** on a big-endian host the `LE_` types are classes. A field and a plain integer can't be the two
  results of `?:` or the arguments of `std::min` there, and a field has no `++`. `harness.py build --only lebytes`
  builds these classes here.
  - After a change to a structure, or to code or tests that read or write its fields, run
    `harness.py unit --only s390x --suites 'NAME*'` (`setup.md`): it finds plain integer types that `lebytes` and
    lint miss. A change to `littleendian.h` or to `LE_` field types needs the MSVC build too.
- **Work per entry:** a check for every table entry over data that the entries share costs entries times size. Do
  the shared part once, or bound the entries.
  - A copy per candidate costs the same: read the fields in place before you take a `mid()` of a whole image. So
    does a lookup of an ancestor, or of its records, for every item.
  - A question asked for every item is answered from a sorted list with a binary search.
  - Time the worst case that the size limits allow. It passes every check in front of the work it is about. Time it
    on the base branch too, to tell an old cost from a new one.
- **Limits on work** belong to the image, in `ParserContext`: packed data can hold thousands of tables that each
  stay below a limit of their own.
  - Data named by a table is hashed after `takeHashingBudget`, joined parts after `mayHashJoined`. Unpacked data
    goes through `mayUnpack`, a signature through `mayVerifySignature`, and a long list in an info through
    `RowLimit`.
  - Ask with the stated size before the work, and count what fails too: streams that fail at their end cost as much
    as good ones. Ask after the cheap test whether there is anything to do, or empty data uses up the limit.
  - A new container asks `hasRoomForItems` or `hasMaxItems` before it adds items. Test it with `itemsWithLimit` and
    several limits.
- **Patterns:** `makePattern` ORs mask bits into its output vectors, so give it empty ones for each pattern.
- **Records:** each one is a `record:` line of its item. Removing a field changes the line of every record of that
  kind: prove with `--expect ' field=[01]=>'` that nothing else changed. A new kind needs its line in `recordText`
  (`tests/snapshot/snapshot.cpp`), or it prints as `kind-N`.
- **Systems:** `common/filesystem.cpp` has a Windows half and a POSIX half that must behave alike. Change both.
  `windows.h` is included before our headers and after `#define NOMINMAX`, as it defines names that `basetypes.h`
  has too. Only a build on Windows shows that.
- **Bounds annotations:** the C that `-fbounds-safety` checks (LZMA, `common/crypto`) takes only the macros of
  `common/bounds_safety.h`: `__bidi_indexable` and `__indexable` change layouts that it shares with C++. A pointer
  to one past the end that is returned through a plain pointer type traps, even for an empty array.

## Info texts and messages

- **Info texts:** the model adds Offset, Full size, Header size and Body size, so an info starts with the item's
  own fields. A stored hash or checksum shows as its hex value and ", valid" or ", invalid, should be <expected>",
  and gets a message only when it is invalid. One line break goes between two parts: two show as an empty line,
  which `audit` flags.
  - `phrases` of `ItemInfo` breaks a line at every comma, so give reasons of a few words. `bitsByMask` names the
    bits of a value. Lines that are added later come from it too (`addInfoLine(item, line.lines())`), or they get
    too long with the first long value.
- **Messages:**
  - Give the offset in the item that the message is about, never a base, which means nothing in compressed data.
    Give every message its item: nothing else tells whether a change has to do with it.
  - Name the unknown value ("CPD extension of unknown type 1Bh found"), so `harness.py tally` can count them.
  - Print what the image says, not what was calculated from it: the offset of an address outside of the image wraps
    at 32 bits.
  - A number stands in one place, so functions that share a message call one that adds it. Where the level depends
    on the image, give a `Message` with it to `addMessage`.
  - What the reader has to know first stands in the first 120 characters: the list shows one line.
  - Before you change a text, search the skills' scripts for short pieces of the old one.
  - A message about a value that isn't on a list never comes in your corpus when the list was made from it. Count
    it in new downloads, before they go in.
  - No message for what every instance of a normal layout has.

## Files and lists that programs exchange

- **Every place that writes a file** is tried on a full disk, over an older file, and over the image itself.
  `writeBufferIntoFile` keeps an older file until all new bytes are written.
- **Every file a program reads** is tried empty, with Windows line ends, with a UTF-8 mark at its start, and
  through a pipe as well as from a file.
- **A state has a variable of its own.** Don't conclude it from others: "the file was read" isn't "its size isn't
  0".
- **What cuts output** reports it at the same place, and its test asks for the report, not only for the size.
- **A list of names** that other programs read is open, unless a wrong guess does harm, as in a list of changes.
  Try each reader with names that don't exist yet.
- **One fact has one code.** Look for the same fact elsewhere before you make a new code or message number, and
  search every program for the old form when a common one is agreed.
- **Several streams in one file:** ask whether a list can begin at this line, before you ask whether it looks like
  the beginning of one.
- **An example file** is what a program prints, and a test compares the two. Files whose bytes matter get `-text`
  in `.gitattributes`, or `text eol=lf`. `git checkout-index` into an empty folder shows what others get.

## Tests

- **Write it first** and see it fail for the reason you mean. If it passes at once, it tests what was there
  already. For a fix, put the old code back once: a made-up image can be refused for another reason, and then the
  test passes without the fix.
- **Take each new guard out once,** before the commit: `harness.py mutate FILE 'OLD=>NEW'` has to make a test fail.
  `--faults LIST.json` tries a whole list, such as every limit switched off, each in a build of its own.
  A test that something does NOT appear passes silently after a rename, so it needs this most.
  - A limit has two cases, the largest value allowed and one more. The second is right in every other respect, or
    it fails for another reason.
  - A rule with "or" has a case for each side alone, and one for neither. A refusal has a test of its reason.
  - For a whole new parser, take out its size function: every test of it has to fail.
  - A guard whose loss no test can show: can the case happen at all? If not, take the guard out.
  - `doesn't build` proves nothing: write the fault in another way. One that changes no result is no gap.
- **Expected values** of hashes, checksums and codecs are published ones or come from other software (Python's
  `hashlib` has SM3 too), one of them for data of an odd size. New crypto takes the vectors of its RFC, parsed from
  the text, and then mutations of them.
- **A layout in a test** has a real image behind it, or a comment that says it is assumed. Compare every assumed
  size with the size fields around it.
- **Values** look like those of real images. Two fields never get the same value, and a derived one differs from
  its source. Every check that reads numbers is tested with zeros at the top of one, such as a key.
- **Count per item,** not over the whole tree, when you test records or messages. A test of a limit expects the
  exact number, from fixed data. Of made-up data a test says only what always holds.
- **Time:** a new test takes at most two seconds in the plain build (`unit -- -tc='NAME*' -d` prints it):
  ThreadSanitizer and emulated machines need many times that. For 16 MB of data see `plainFile` in
  `largeitems_tests.cpp`.
- **A packer's search** is compared with a search over everything, with small inputs.
- **Items come from the parser.** A test that makes tree items by hand proves nothing about how it makes them.
- **An order** ("before anything runs") needs two of the things that it orders.
- **Complete structures:** a helper builds all of a structure, its signature included, so a stricter reader doesn't
  break tests that are about something else.
- **Test the old code first** when a format moves to other files.
- **Threads:** a thread hands its result over with an atomic value of our own: what only a lock inside Qt orders is
  a race for ThreadSanitizer. Make a report that comes only sometimes come always, with a pause in the test, before
  you fix it. `unit --only tsan --suites 'NAME*'` runs the suites with threads.
- **Other compilers and systems** refuse what passes here:
  - MSVC evaluates the right side of `==` first. When both sides read from a stream, read each into a variable of
    its own before you compare them. It warns when a count is compared with a `bool`.
  - GCC takes `a.Field < sizeof(b) || c > LIMIT` in a template for template arguments: put the part with `>` first.
    It warns of `std::vector<T> v(1, a); v.push_back(b);`: use a braced list.
  - Qt 5 has no `std::string += QByteArray` and no `UByteArray(std::string)` (use `toBytes`).
    `UString(std::string)` is only in the build without Qt: use `uFromUtf8` and `uToUtf8`.
  - Windows changes the line ends of a file read as text, and can't remove one that is open.
  - Tests of write-protected files ask `isRoot()`, as some jobs run as root. `tests/unit/test_folder.h` has what a
    test needs for files: `common/filesystem.cpp` isn't in the Qt builds.
- **Helpers** for images, signatures and questions to the result are in `tests/unit/image_helpers.h`: look there
  before you build a structure by hand.
  - `fitTable` gives every entry a size, so it hides a missing one.
  - An AMD directory with a right checksum inside of a PSP file (`amdImageWithPspFile`) is found first, as one of
    the image: give the inner one a wrong checksum.
  - Signed data is signed when the test runs, with `weakTestKey` and `weakKeySignature`, so no private key is in
    the tree. `pkcs7SignatureHolding` has a signature of EDK2's public test key, to break for the invalid case.
- **An image that isn't parsed as expected:** write it to a file and look at it with `uefitool_snapshot`, before
  you guess at offsets. Protected ranges are only checked in the second pass, which needs the reset vector of
  `topVolume`.
- **What a test looks for:** a label as `"\nLabel: "`, as an info begins with the base, offset and size. One
  message, counted by its text, as the shape of a small image brings others. The message and not the status, as
  data too short for one format is too short for all.
- **Sizes and places:** a size meant to be too long exceeds the whole image. Test data stands at the offsets that
  real files have, as alignment counts from the address.
- **Globals:** reach a GUID global through a function or a literal, never a static copy, which may be made before
  it. A test that loads the GUID or key database empties it again (`initGuidDatabase("")`).
- **doctest:** `-tc` splits its argument at commas. "THREW exception" without a failed assertion means that a
  helper threw. What happens outside of all subcases needs a subcase too. `CHECK((a == b))` with two pairs of
  parentheses keeps raw bytes out of the output.
- **Letters of two bytes** are one character of a `QString` and two of ours. Test names and texts with one.

## Traps seen more than once

- A field of a packed structure can't be passed as a const reference: copy it into a local first.
- `ByteReader` keeps a reference to its data: never make it from a temporary.
- An empty byte array has a placeholder of one byte. Code that copies from `constData()` asks for that first, or
  goes through `ByteReader`.
- `common/utility.h` has macros: search it before you name a constant.
- `TreeModel::addItem` gives an invalid index for an item without a byte.
- `getPaddingType` takes an empty array for data. Ask `isEmpty()` first.
- `findByBase` gives the deepest item with the first byte. For a field, go up until the item holds all of it. Where
  an item has to begin there, compare its `base` with the address.
- An item that holds packed data is in the image, its children aren't: ask `compressed(parent)` before you take
  anything of them for a place in the image. A search for an item by its hash skips them too.
- Items added after the pass that fills the gaps need `parseGaps` for themselves. Test the same contents once
  inside and once outside of a volume.
- A signature with a count in it is bounded twice: hits and entries.
- The size of a buffer is the largest end of all entries, never the end of the last one: entries can share an
  offset or go back. Test such lists, and one with an empty entry.
- Every write at an offset from the image (`memcpy`, `[offset]`, `data() +`) is checked against the size of the
  same buffer, never of another copy. Test a region that ends in the middle of the data, with more bytes behind it.
- A program takes a field from the record of an item, never from a fixed place in its header: headers come in more
  than one size.
- A `std::map` with an index as its key is for looking up only: its order differs between builds. Look up with
  `find`, as `[]` adds an entry for every key it doesn't find.
- Data that is encoded, not compressed, still gets an item below it: `setUncompressedData` and
  `setCompressed(true)`.
- Overloads that differ only in the element type of a vector are ambiguous with libstdc++ and MSVC.
- Checksum functions take image bytes, never the words that `readArray` gives.
- A loop that counts an unsigned number down past 0 never ends: count up.

## Third-party code

- The README next to the copied libraries lists their versions and our changes, which are marked with `UEFITool:`
  in the code. An update starts with a comparison of the copy with its release, which finds changes without a mark.
- Before you copy a library in, tally what real data uses of it, and take only that. Take a release, look at its
  license first, and compare the hash of its archive with a published one, then each file with the archive. An
  empty line at the end of a file stops the commit: cut it off, and list that as a change of ours.
- One that only the window needs has a list of sources and a static library of its own (`sourcelists.py`).
- Its reader runs in a fuzz target for some minutes before anybody uses it (the `uefitool-fuzzing` skill).
- A library that comes or goes changes `THIRD-PARTY-LICENSES.txt` and the list in the About box: ask the user about
  that one. Search the code for workarounds that were only there for it.

## Documents

- Look up every name, limit and result in the code before the commit. Copy example info blocks from a snapshot.
- Before a commit that changes a parser, search the documents and these references for what it touches, and correct
  them in the same commit.
- Say who wrote or changed data only after you looked at updates, dumps and versions. Otherwise describe the data.
