# Rules for the code, with their reasons

Read this before writing parser code. `AGENTS.md` has the rules themselves.

- **Compatibility:** C++11 only. The code must still build with MSVC v141_xp and Qt 5.6.3 (Win32, qmake), as
  well as CMake with Qt 6 and Meson. Use no C++14 library calls (make_unique, generic lambdas), and check
  32-bit `size_t` arithmetic in 64 bits.
- **Layout:** `.clang-format` holds the style, and `harness.py format` applies it to the lines changed since
  `--base` (default `HEAD`) and to new files whole, through git-clang-format; `--check` only lists them.
  - The whole tree is formatted, but format only the lines you change: other clang-format versions lay out
    some old lines differently.
  - Touching any line of a multi-line statement, such as a constructor's initializer list, reflows all of it.
    Prefer a change that leaves such a statement alone, or take the reflow knowingly.
  - clang-format lays out some declarations with an overlong trailing comment differently on each pass;
    `format` and `lint` report it. Move such a comment above its declaration.
  - It finds Homebrew's LLVM, which isn't on PATH, or the clang-format `UEFITOOL_CLANG_FORMAT` names. The
    style was written against clang-format 23, and other major versions break some lines differently.
  - Tables lined up by hand, such as `case` lists with aligned values, `if (...) return` lists and bit-field
    macros, and usage texts built as one `<<` chain (UEFIExtract's), go between
    `// clang-format off` and `// clang-format on`. So does a macro with a cast of a
    negative number, `((UINT8) -1)`, which clang-format takes for a subtraction.
  - A long `+` chain gets one operand per line: build a long info text with one `info +=` per line.
  - New `#define`s get a paragraph of their own, and a new entry of a hand-aligned block fits its column. Moving
    defines out of such a block leaves the rest crooked, which only `lint --base` shows.
  - `format` doesn't sort includes: keep the includes of a block in ASCII order by hand.
  - clang-format lays out an enum or a braced list as one block, so adding one entry can re-indent all of it.
  - Vendored code is never formatted; our C code is.
  - A reformat must change layout only: `harness.py same-code REF` compares every own source changed since REF
    with line splices and whitespace removed, and lists the ones that differ in more. `same-code REF --file
    PATH --as REPO_PATH` compares an in-between version kept outside the tree.
- **Image bytes:** read structures from image data through `ByteReader` (`common/bytereader.h`), which checks
  the range and copies, instead of checking a size and casting a pointer.
  - `read` checks the range itself, so a `fits` in front of it is never needed.
  - Structures read from images are packed (`#pragma pack(push, 1)`), `EFI_GUID` and `EFI_TIME` included:
    image data has no alignment, and UBSan doesn't report a misaligned copy of a whole structure.
    `readUnaligned` is for plain integers only.
  - A byte length read as 16- or 32-bit words must be a multiple of the word size, or the last bytes drop
    out of the sum without a message.
- **Byte order:** images are little-endian, whatever the host is. `ByteReader` and `readUnaligned` give a
  plain integer, or an array of them, as its value; a structure is copied as its bytes.
  - The fields of two bytes or more of a structure read from an image are `LE_UINT16`, `LE_UINT32` and so on
    (`common/littleendian.h`). On a little-endian host they are its own integers. On a big-endian one they are
    classes that keep the bytes and give the value where it is used.
  - A C++ bit field has its bits at the other end on a big-endian host, so the bits of an integer are
    `LittleEndianBits<type, shift, width>` members of a union, on every host. As an argument of `usprintf`
    one takes a cast to an integer, which `-Wformat` asks for. Two of them as the two results of `?:` take
    one each: MSVC refuses them there (C2446) unless they have the same shift and width, and GCC and Clang
    don't mind, so lint's bits-ternary rule finds them.
  - A class and a plain integer can't be the two results of `?:` or the arguments of `std::min`: cast the
    field to its integer type. Only a big-endian host fails to compile it otherwise, and
    `-DU_LITTLE_ENDIAN_AS_BYTES` builds the classes on any host to show it (`harness.py build --only lebytes`).
  - An integer whose own bytes are used, as a signature to search for, data to hash or text to show, is an
    `LE_` variable: `const LE_UINT32 signature = ...`, then the cast of its address.
  - `memcpy` from image bytes into a plain integer is right on a little-endian host only, and tests do it as
    easily as parsers. No suite on such a host shows it, `lebytes` neither; lint's host-copy rule does.
  - After a change to a structure, or to code that reads or writes its fields, run the format's tests on a
    big-endian processor: `harness.py unit --only s390x --suites 'NAME*'` (`setup.md`). It takes seconds once
    the build is there, and shows what `lebytes` and lint can't, such as a field or variable of a plain
    integer type.
- **Casts:** pointer casts are `reinterpret_cast`, or `static_cast` for void pointers, downcasts and conversion
  operators (`toLocal8Bit()`); integer casts stay C-style. Keep `const`.
- **Work per entry:** a check repeated for every table entry over data the entries share costs entries times
  size: one 16 MB microcode update took 54 s. Do the shared part once, or bound the entries checked, and time
  the worst case the size limits allow.
  - A copy per candidate is the same cost: a `mid()` of a whole ROM before a probe that reads a few fields.
    Read the fields in place first (`amdEfsMayPointToDirectory` reads an AMD structure's directory pointers).
  - A question asked for every item, such as which ranges don't cover it, gets its answer sorted once and searched
    with a binary search.
  - A worst case satisfies every check the scan makes before its per-candidate work, the normal parser's own
    preconditions included; time it on the base branch too, to tell an old cost from a new one.
- **Patterns:** `makePattern` only resizes its output vectors and ORs mask bits into them, so give it empty
  vectors for each pattern.
- **Whitespace:** no trailing whitespace on new lines. The sources are clean of it, apart from vendored code and
  Markdown (where two trailing spaces break a line), so it only shows up as noise in diffs. `stage` warns of staged
  lines that carry it, and `commit-plan` refuses them, as it does with lines that clang-format would change: format
  the working tree before staging, because git-clang-format can't write the index while the working tree holds
  other changes.
- **Records:** the structs in `records.h` are between `clang-format off` and `on`, so a new field keeps
  the hand alignment. Each record is a `record:` line of its item, in the order added. Removing a field changes
  the line of every record of that kind in every baseline; prove nothing else moved with
  `--expect ' field=[01]=>'`. A new kind needs its line in `recordText` (`tests/snapshot/snapshot.cpp`);
  until then it prints as `kind-N SIZE:CRC`. Queries read the lines as `records`, and joined as `pdata`.
- **Platform halves:** `common/filesystem.cpp` has a Windows half and a POSIX half that must behave alike. A
  change to one is matched in the other, with the platform's own calls (MSVC's `_stat` misses a folder whose
  path ends in a separator).
- **Strings in common code:** `usprintf("%s", name.toLocal8Bit())` builds without Qt, but in Qt builds
  `toLocal8Bit()` is a QByteArray, which can't go through varargs. Concatenate instead,
  `UString("Name: ") + name`; lint's qt-varargs rule finds these in `common/` and `UEFITool/`.
- **Bounds annotations:** the C that `-fbounds-safety` checks (LZMA, `common/crypto`) takes only
  the ABI-neutral macros of `common/bounds_safety.h`: `U_COUNTED_BY`, `U_SIZED_BY`, their `_OR_NULL` forms,
  `U_NONNULL` and `U_NULLABLE`. `__bidi_indexable` and `__indexable` change struct layouts and calls shared
  with C++.
  - Parameters are `__single` by default, so leave that unwritten; locals are `__bidi_indexable` and carry
    their buffer's bounds.
  - A pointer to one past the end returned through a plain pointer type traps, even for an empty array.
  - Nullability completeness warnings fire only in headers. Check new annotations with `clang -fbounds-safety
    -Wall -Wextra -Wnullability-completeness -Wnullable-to-nonnull-conversion` on each checked C file, and
    compile the headers once as C++11.

## Info texts and messages

- **Info texts:** the model adds Offset, Full size, Header size and Body size to every item's info, so a
  parser's info for a new item starts with the item's own fields. A stored hash or checksum shows as its hex
  value and ", valid", or ", invalid, should be <expected>"; it gets a message only when invalid. One line
  break goes between two parts of an info: a part that ends in one, joined to a part that starts with one,
  shows as an empty line, which `audit` flags (snapshots drop a trailing line break, so text appended later,
  such as the brute-force note, is what shows it).
  - `ItemInfo` keeps lines to 60 characters, `phrases` by a break at every comma, so give reasons of a few words.
    `bitsByMask` names the bits of a value. A line that is added later comes from it too: `line.phrases(...)`, then
    `addInfoLine(item, line.lines())`. One put together by hand gets too long with the first image that has a long
    value.
- **Messages:**
  - Give the offset in the item a message is attached to, never a base, which means nothing inside
    compressed data.
  - Name the unknown value ("CPD extension of unknown type 1Bh found"), so `harness.py tally` can count them.
  - Give every message the item it is about, where there is one. Without it nothing can tell whether a change of an
    image has to do with the message.
  - Before you change a text, search the scripts of the skills for the old one, in short pieces: numbers and
    plurals are put in at run time, so the whole sentence stands nowhere.
  - Print what the image says, not what was calculated from it. An address outside of the image has no offset, and
    the difference of the two wraps at 32 bits.
  - A number stands in one place of the code. Two functions that share a message call a third one that adds it.
    Where the level depends on the image, make a `Message` with it and give that to `addMessage`.
  - The list shows one line of a message: what the reader has to know first stands in its first 120 characters.
  - A message about a value that isn't on a list, such as a processor, never comes in your corpus when the list was
    made from it. Count how often it comes in new downloads, before they go in.
  - No message for what every instance of a normal layout has: it is noise.

## Tests

- **Write it first** and see it fail for the reason you mean. If it fails for another one, find the missing
  precondition first. If it passes at once, it tests what was there already.
- **Take each new guard out once** and see its test fail: `harness.py mutate FILE 'OLD=>NEW'`. A test that
  something does NOT appear passes silently after a rename, so it needs this most.
  - It belongs to every new condition, before the commit: tests that were written first still miss some.
  - A limit has two cases, the largest value allowed and one more. The second one is right in every other respect,
    signed as the wrong code would read it, or it fails for another reason and proves nothing.
  - A rule with "or" has a case for each side alone, and one for neither.
  - For a whole new parser, take out its size function: every test of it has to fail.
  - A guard whose loss no test can show is first a question: can the case happen at all? If not, take it out.
  - It breaks a copy of the sources, with a build of its own, so the checkout and its builds stay as they are.
    `--jobs N` tries N faults at once, each in a copy and a build that are kept: worth it for ten faults or more.
  - For a script FILE of the skills, the tests in `test_NAME.py` have to notice, and nothing is built. Test names
    are then those of `unittest`, such as `LayoutCheck`.
  - Each fault ends as `noticed`, `endless` (as good), `MISSED` or `doesn't build`. The last one proves nothing:
    write it in another way. One that changes no result, as `<` for `<=` where both give the same, is no gap.
  - OLD has to stand exactly once in the file, so take enough of the line.
  - A list of faults worth keeping goes into a JSON file next to your notes, a list of objects with `file`, `old`,
    `new` and a `name` that says what the guard is for: `mutate --faults FILE --test 'NAME*' --test 'OTHER*'`.
- **Expected values** of hashes, checksums and codecs come from other software (Python's `hashlib` has SM3, too).
- **A layout in a test** has a real image behind it, or a comment that says it is assumed. Compare every assumed
  size with the size fields around it.
- **Values** look like those of real images: two fields never get the same value, and a derived one differs from
  what it is derived from. Name a made-up value as made up.
- **Count per item,** not over the whole tree, when you test records or messages.
- **Exact numbers:** a test of a limit expects the limit, not a range it lies in. That needs fixed data. Of made-up
  data a test says only what always holds: noise can hold a repeat by chance, and "all but one" is another number
  with the next generator.
- **Time:** a new test takes at most two seconds in the plain build (`unit -- -tc='NAME*' -d` prints it). The
  build with ThreadSanitizer and emulated machines need many times that. For data of 16 MB, pack with zlib, and see
  `plainFile` in `largeitems_tests.cpp`.
- **A search for the best result** (a packer) has one test against a search over everything, with small inputs.
- **Count up** over an index. A loop that counts an unsigned number down past 0 never ends.
- **Items come from the parser:** a test that makes tree items by hand proves nothing about how the parser makes
  them. Take them from a parsed image.
- **An order** ("before anything runs") needs two of the things that it orders.
- **Other compilers and systems** refuse what passes here:
  - MSVC works out the right side of `==` first: read a value into a variable before you compare it with another
    one that is read. It warns when a count is compared with a `bool`.
  - GCC reads `a.Field < sizeof(b) || c > LIMIT` in a template as the arguments of a template: put the part with
    `>` first.
  - GCC warns of `std::vector<T> v(1, a); v.push_back(b);`: make such a list from an array or a braced list.
  - An `LE_` integer or a structure that a read or another function fills begins with `= { }`, also when the result
    is checked first: GCC 11 can't see that it is set.
  - A statement draws one made-up number. Compilers call the arguments of a function in different orders, so two
    draws give other data on Windows.
  - `CHECK(bytes[0] == ...)` doesn't build with Qt 5 for a `UByteArray` that isn't const: use `at(0)`.
  - Qt 5 has no `std::string += QByteArray`, and `UString(std::string)` is only in the build without Qt: use
    `uFromUtf8` and `uToUtf8`.
  - A string with zero bytes gets its length by `sizeof`, not by hand, and `CHECK((a == b))` with two pairs of
    parentheses, or a failure prints raw bytes.
  - Windows changes the line ends of a file read as text, and can't remove one that is open: read it as binary, and
    close it first.
  - Tests of write-protected files ask `isRoot()`, as some jobs run as root. `tests/unit/test_folder.h` has what a
    test needs for files: `common/filesystem.cpp` isn't in the Qt builds.
- **Threads:** a thread hands its result over with an atomic value of our own. What only a lock inside Qt orders is
  a race for ThreadSanitizer, as Qt isn't built with it. A report that comes only sometimes is made to come always,
  with a pause in the test, before you fix it. `unit --only tsan --suites 'NAME*'` runs the suites with threads.
- **Complete structures:** a helper builds all of a structure, its signature included. Then a stricter reader
  doesn't break the tests that are about something else.
- **Numbers that don't fill their field,** such as a key with zeros at its top, belong to the tests of every check
  that reads numbers from an image.
- **The old code first:** for a format that moves, write the tests against the old code and see them pass there.
- **Helpers** for images are in `tests/unit/image_helpers.h`: sections, files and volumes (`ffsSection`, `ffsFile`,
  `ffsVolume`), an image whose last volume has a reset vector and can have a FIT (`topVolume`), Intel and AMD
  images (`intelImage`, `amdDirectory`), ME regions and CSE partitions, a whole PE image (`peWithSection`), a
  PKCS#7 signature of the EDK2 test key (`pkcs7SignatureHolding`), bytes from a string (`toBytes`), and questions
  to the result (`firstItem`, `childrenOf`, `hasMessage`, `messageLevel`, `pinsOf`).
  - Some fill in what a test may need to leave out: `fitTable` gives every entry a size.
  - An AMD directory with a right checksum inside of a PSP file (`amdImageWithPspFile`) is found first, as one of
    the image: give the inner one a wrong checksum.
  - A test that needs signed data signs it when it runs, with `weakTestKey` and `weakKeySignature`, so no private
    key is in the tree.
- **An image that isn't parsed as expected** is written to a file and looked at with `uefitool_snapshot`, before
  you guess at offsets.
- Protected ranges are only checked in the second pass, which needs the reset vector of `topVolume`.
- An info text starts with the base, offset and size lines, so look for a label as `"\nLabel: "`.
- **Messages of the shape:** a test image draws the messages its shape brings, such as a volume under 1000h, a
  store in a bare raw area or a BIOS region without a volume. Count the one message the test is about, and look
  status numbers up in `basetypes.h`. Data too short for a format is too short for every other one too: check the
  message, not the status.
- **Sizes and places:** a size meant to be too long exceeds the whole image. Test data stands at the offsets real
  files have, as alignment counts from the address. An early return is reached through a whole image, so know the
  checks in front of the parser.
- **Globals:** reach a GUID global through a function or a literal, never a static copy, which may be made before
  the global. A test that loads the GUID or the key database empties it again (`initGuidDatabase("")`): the other
  tests run without one.
- **doctest:** `-tc` splits its argument at commas. "THREW exception" with no failed assertion means a helper
  threw. A test case with subcases runs once for each of them and never without one, so what happens outside of
  all needs a subcase too.
- **Letters of two bytes** are one character of a `QString` and two of ours. Test names and texts with one.
- **Signatures:** EDK2's published test keys come first; `pkcs7SignatureHolding` makes a signature to break for the
  invalid case, and a signer name of the same length put in its place tests rules on names. The vectors of a new
  check come from a dump of what the parser hashes and a script that computes it apart from the parser, which is a
  cross-check too. New crypto takes the vectors of its RFC, parsed from the text, and then mutations of them.

## Traps seen more than once

- A field of a packed structure can't be passed as a const reference: copy it into a local first.
- `ByteReader` keeps a reference to its data: it can't be made from a temporary.
- The data of an empty byte array is a placeholder of one byte. Code that copies from `constData()` itself asks for
  that first, by the address of an empty array's data, or goes through `ByteReader`, which does: GCC can't look
  into the `isNull()` of every Qt.
- `signals`, `slots` and `emit` are macros in the GUI, so nothing in `common/` can have these names. Before you
  name a constant, search `common/utility.h`, which has macros too. Two sources must not each define a structure of
  one name outside of an anonymous namespace. Lint finds the first and the last of these.
- `TreeModel::addItem` gives an invalid index for an item without a byte.
- `getPaddingType` takes an empty array for data. Ask `isEmpty()` first.
- `findByBase` gives the deepest item with the first byte. For a field, go up until the item holds all of it.
  Where an item has to begin there, compare its `base` with the address, or a result lands on another item.
- An item that holds packed data is itself in the image, its children aren't: ask `compressed(parent)` before
  anything of them is taken for a place in the image. A search for an item by its hash skips them as well.
- A lookup of an ancestor, or of its records, for every item costs as much as a copy for every item.
- A hit with a count in it, such as a signature with a number of entries, is bounded twice: hits and entries.
- A size that bounds a buffer is the largest end of all entries, never the end of the last one: entries can share
  an offset, or go back. Test lists that do, and one with an empty entry.
- Every write at an offset from the image (`memcpy`, `[offset]`, `data() +`) has a check with the size of the same
  buffer. One compared a marker in the whole image, and changed it in a copy that ended earlier. The test for it: a
  region that ends in the middle of the marker, with more bytes behind it in the file.
- A program takes a field from the record of an item, never from a fixed place in its header: headers come in more
  than one size.
- Checks that hash data named by a table go through `takeHashingBudget`, and what is joined to be hashed through
  `mayHashJoined`. Unpacked data goes through `mayUnpack` before it is kept, a signature through
  `mayVerifySignature`, and a long list in an info through `RowLimit`.
- One limit for each table isn't enough: packed data can hold thousands of tables that each stay below it. The
  limits that count belong to the image, in `ParserContext`.
- A `std::map` with an index as its key is for looking up only. Its order differs between builds, so never print
  it.
- An info that ends in a line break gets more lines with `TreeModel::addInfoLine`.
- Data that is encoded, not compressed, still gets an item below it: `setUncompressedData` and
  `setCompressed(true)`.
- A lookup in a `std::map` uses `find`: `[]` adds an entry for every key it doesn't find.
- Overloads that differ only in the element type of a vector are ambiguous with libstdc++ and MSVC.
- `UByteArray` has no `append`, and `UString` no `trimmed`. `UByteArray(std::string)` fails with Qt 5; the tests
  have `toBytes`.
- Checksum functions take image bytes, never the words `readArray` gives.
- Byte-order code that works alike on every host still gets a test that runs on a little-endian one. A change to
  `littleendian.h`, to `LE_` field types or to their use in `?:`, `std::min` or varargs needs the MSVC build (the
  CI's Win32 job) too.

## Third-party code

- The copied libraries and their versions are listed in the README next to them. A change of ours is marked with
  `UEFITool:` in the code and listed there.
- An update starts with a comparison of the copy with the release it came from. It finds changes without a mark.
- Before copying a library in, tally what real data uses of it, and take only that. Take a release, and look at its
  license first.
- Compare the hash of its archive with a published one, and then each file of the copy with the archive. An empty
  line at the end of a file stops the commit (`git diff --check`): cut it off, and list that as a change of ours.
- One that only the window needs has a list of sources and a static library of its own, which `sourcelists.py` has
  to know.
- Its reader runs in a fuzz target for some minutes before anybody uses it (the `uefitool-fuzzing` skill).
- A library that comes or goes changes `THIRD-PARTY-LICENSES.txt` as well, and the list in the GUI's About box: ask
  the user about that one. Search the code for workarounds that were only there for the library.

## Documents

- Every name, limit and result in a document or a comment is looked up in the code before it is committed.
- Before a commit that changes a parser, search the documents and these references for what it touches, and correct
  them in the same commit.
- Example info blocks are copied from a snapshot, never made up. "Where it is" and "Layout" are traced to the code,
  and a README's claims of which format leads to which are searched for too.
- Who wrote or changed data is stated only after updates, dumps and versions were all looked at; otherwise the
  document describes the data.
