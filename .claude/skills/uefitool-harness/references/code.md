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
    macros, and usage texts built as one `<<` chain (UEFIExtract's and UEFIFind's), go between
    `// clang-format off` and `// clang-format on`. So does a macro with a cast of a
    negative number, `((UINT8) -1)`, which clang-format takes for a subtraction.
  - A long `+` chain gets one operand per line: build a long info text with one `info +=` per line.
  - clang-format lays out an enum or a braced list as one block, so adding one entry can re-indent all of it.
  - Vendored and generated code is never formatted; our C code is.
  - A reformat must change layout only: `harness.py same-code REF` compares every own source changed since REF
    with line splices and whitespace removed, and lists the ones that differ in more. `same-code REF --file
    PATH --as REPO_PATH` compares an in-between version kept outside the tree.
- **Image bytes:** read structures from image data through `ByteReader` (`common/bytereader.h`), which checks
  the range and copies, instead of checking a size and casting a pointer.
  - Structures read from images are packed (`#pragma pack(push, 1)`), `EFI_GUID` and `EFI_TIME` included:
    image data has no alignment, and UBSan doesn't report a misaligned copy of a whole structure. Apple
    arm64 libc++ keeps short strings at offset 0, so the sanitizer build here never even sees a misaligned
    Kaitai field; other platforms put it at offset 1. `readUnaligned` is for plain integers only.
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
    one each: MSVC refuses them there (C2446) unless they have the same shift and width.
  - A class and a plain integer can't be the two results of `?:` or the arguments of `std::min`: cast the
    field to its integer type. Only a big-endian host fails to compile it otherwise, and
    `-DU_LITTLE_ENDIAN_AS_BYTES` builds the classes on any host to show it.
  - An integer whose own bytes are used, as a signature to search for, data to hash or text to show, is an
    `LE_` variable: `const LE_UINT32 signature = ...`, then the cast of its address.
- **Casts:** pointer casts are `reinterpret_cast`, or `static_cast` for void pointers, downcasts and conversion
  operators (`toLocal8Bit()`); integer casts stay C-style. Keep `const`.
- **Work per entry:** a check repeated for every table entry over data the entries share costs entries times
  size: one 16 MB microcode update took 54 s. Do the shared part once, or bound the entries checked, and time
  the worst case the size limits allow.
  - A copy per candidate is the same cost: a `mid()` of a whole ROM before a probe that reads a few fields.
    Read the fields in place first (`amdEfsMayPointToDirectory` reads an AMD structure's directory pointers).
  - A worst case satisfies every check the scan makes before its per-candidate work, the normal parser's own
    preconditions included; time it on the base branch too, to tell an old cost from a new one.
- **Patterns:** `makePattern` only resizes its output vectors and ORs mask bits into them, so give it empty
  vectors for each pattern.
- **Whitespace:** no trailing whitespace on new lines. The sources are clean of it, apart from vendored code,
  `common/generated` and Markdown (where two trailing spaces break a line), so it only shows up as noise in
  diffs. `stage` and `commit-plan` refuse staged lines that carry it, and `commit-plan` also refuses staged
  lines that clang-format would change: format the working tree before staging, because git-clang-format
  can't write the index while the working tree holds other changes.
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
- **Messages:**
  - Give the offset in the item a message is attached to, never a base, which means nothing inside
    compressed data.
  - Name the unknown value ("CPD extension of unknown type 1Bh found"), so `harness.py tally` can count them.
  - No message for what every instance of a normal layout has: it is noise.

## Kaitai parsers

- **Kaitai:** edit `common/ksy/*.ksy`, then run `python3 kaitai_regenerate.py`. Check that only the generated
  files you meant changed: the script regenerates all of them and applies the fixes its `FIXES` list holds.
  - Run it on a clean tree first: no change shows that the installed compiler matches the one the generated
    files came from. Otherwise every generated file changes, and the `.ksy` edit is hard to see.
  - Prove a change to `FIXES` on a `git archive` export of HEAD: the script must reproduce HEAD's generated
    files apart from what the change means to fix.
  - Kaitai's exception texts can be quoted in messages, but a stream failure (`std::ios_base::failure`) gets a
    fixed text: its `what()` differs between C++ libraries.
  - A long `.ksy` expression can be split over lines inside single quotes. Confirm the generated C++ is
    byte-identical to the one-line version.
  - `_io.pos` counts from the start of the stream the item was parsed from, not from the structure (the FIT
    parsers seek to the item's offset), so size a field from header fields, never from `_io.pos`.
  - An `if:` on a parent's instance picks between layouts. The getter of a field whose `if:` is false returns
    an unset value, so branch on the condition before calling it.
- **Getters:** Kaitai getters return byte fields by value. Copy a field into a local once; never call the
  getter inside a per-byte loop.

## Tests

- **Write it first** and see it fail for the reason you mean. If it fails for another one, find the missing
  precondition first. If it passes at once, it tests what was there already.
- **Take each new guard out once** and see its test fail: `harness.py mutate FILE 'OLD=>NEW'`. A test that
  something does NOT appear passes silently after a rename, so it needs this most.
- **Expected values** of hashes, checksums and codecs come from other software (Python's `hashlib` has SM3, too).
- **Values** look like those of real images: two fields never get the same value, and a derived one differs from
  what it is derived from. Name a made-up value as made up.
- **Count per item,** not over the whole tree, when you test records or messages.
- **Helpers** for images are in `tests/unit/image_helpers.h`: sections, files and volumes (`ffsSection`, `ffsFile`,
  `ffsVolume`), an image whose last volume has a reset vector and can have a FIT (`topVolume`), Intel and AMD
  images (`intelImage`, `amdDirectory`), and questions to the result (`firstItem`, `childrenOf`, `hasMessage`,
  `messageLevel`, `pinsOf`).
- Protected ranges are only checked in the second pass, which needs the reset vector of `topVolume`.
- Raw areas of an image are fixed, so an item in one tests the fixed case only. Test the movable one as well.
- An info text starts with the base, offset and size lines, so look for a label as `"\nLabel: "`.

## Traps seen more than once

- A field of a packed structure can't be passed as a const reference: copy it into a local first.
- `ByteReader` keeps a reference to its data: it can't be made from a temporary.
- `getPaddingType` takes an empty array for data. Ask `isEmpty()` first.
- `findByBase` gives the deepest item with the first byte. For a field, go up until the item holds all of it.
- A lookup of an ancestor, or of its records, for every item costs as much as a copy for every item.
- A hit with a count in it, such as a signature with a number of entries, is bounded twice: hits and entries.
- Checks that hash data named by a table go through `takeHashingBudget`.
- `setFixed(true)` goes up to the root. Code that undoes it starts at the item and goes up, too.
- A `std::map` with an index as its key is for looking up only. Its order differs between builds, so never print
  it.
- An info that ends in a line break gets more lines with `TreeModel::addInfoLine`.
- Data that is encoded, not compressed, still gets an item below it: `setUncompressedData` and
  `setCompressed(true)`.

## Third-party code

- The copied libraries and their versions are listed in the README next to them. A change of ours is marked in the
  code and listed there.
- A library that comes or goes changes `THIRD-PARTY-LICENSES.txt` as well, and the list in the GUI's About box: ask
  the user about that one. Search the code for workarounds that were only there for the library.

## Documents

- Every name, limit and result in a document or a comment is looked up in the code before it is committed.
- Before a commit that changes a parser, search the documents and these references for what it touches, and correct
  them in the same commit.
