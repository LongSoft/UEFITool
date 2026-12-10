# AGENTS.md

Instructions for coding agents working on UEFITool (the `new_engine` branch and branches off it).

## What this is

UEFITool parses UEFI firmware images into a tree. The same engine drives three programs:
- the Qt GUI (`UEFITool/`);
- UEFIExtract (`UEFIExtract/`), which dumps the tree and writes reports;
- UEFIFind (`UEFIFind/`), which searches the tree.

The engine is in `common/`. It builds with Qt types (`QByteArray`, `QString`) or with its own replacements
(`ubytearray.h`, `ustring.h` on bstrlib). Every change must work both ways.

- **`ffsparser.cpp`:**
  - images, capsules, Intel descriptors, volumes, files, sections and raw areas;
  - BPDT, CPD and IFWI;
  - the AMD PSP parser (`pspParse*`, `parseAMDImage`).
- **Format parsers:** `meparser.cpp`, `nvramparser.cpp` (NVAR, VSS, EVSA, FTW, Phoenix, Insyde, Apple stores)
  and `fitparser.cpp` (FIT, Boot Guard).
- **Kaitai:** `common/ksy/*.ksy` are the sources of the Kaitai parsers in `common/generated/`. Regenerate
  with `python3 kaitai_regenerate.py` and never edit generated files by hand.
- **Tree:** `treemodel.*` and `treeitem.*`.
  - An item's header, body and tail never change after it is created; there are deliberately no methods to
    update them.
  - Changes to the tree add new items and mark the old ones for removal (item actions), which keeps the tree's
    state easy to reason about and the future builder simpler to write.
  - Parsers create items from the bytes they find; they never rewrite the bytes of one already in the tree.
- **Parsing data:** `parsingdata.h`, read and written with `TreeModel::parsingData` and `setParsingData`.
  - It keeps facts found while parsing an item, such as a volume's empty byte, FFS version, used space or the
    free space cut off its end, or a file's empty byte.
  - The future image builder reads them from there instead of parsing items again.
  - When a parser finds something the builder will need, store it in the item's parsing data, in a field
    without padding before it (the size asserts in `parsingdata.h` guard that).
- **Tree contract:** `parserinvariants.*` checks it on every parsed image:
  - items match their bytes in the image (base, offset and size);
  - children lie in their parent's body, in offset order, and cover it without gaps;
  - no two items overlap.

  A violation is a parser bug.
- **Not implemented yet:** image reconstruction (`ffsbuilder.*`, `ffsops.*`).

## Building

- **GUI and command-line tools:** `cmake -S . -B build && cmake --build build` (Qt 6), or qmake with
  `UEFITool/uefitool.pro` (Qt 5 or Qt 6).
- **UEFIExtract and UEFIFind alone:** `cmake UEFIExtract`, or `meson`.
- **Tests:** a separate CMake project in `tests/`:
  - unit tests (doctest);
  - snapshot, treecheck and Qt model tests over a local firmware corpus;
  - libFuzzer targets;
  - options `UEFITOOL_TESTS_USE_QT`, `UEFITOOL_TESTS_SANITIZE`, `UEFITOOL_TESTS_FUZZ` and `UEFITOOL_CORPUS`.
- **Corpus:** it holds vendor binaries, is not in this repository, and must never be committed or uploaded.

## Rules for code

- **C++11:** the code must keep building with MSVC v141_xp and Qt 5.6.3 for 32-bit Windows. Use no C++14
  library calls, and do size and offset arithmetic on values from the image in 64 bits, because `size_t` is 32
  bits there.
- **Untrusted input:** every size, count and offset comes from an untrusted image. Check it against the data
  before reading, and bound loops and recursion; nesting limits exist for this.
- **Reading image bytes:** read structures through `ByteReader` (`common/bytereader.h`), which checks the
  range, instead of casting pointers into the data. Structures read from images are packed, because image
  data has no alignment; `readUnaligned` is for plain integers.
- **Casts:** write pointer casts as `reinterpret_cast` or `static_cast`, so a search finds them.
- **Kaitai getters** return byte fields by value. Take a copy once instead of calling a getter per byte.
- **Line length:** new code at most 115 columns. Comments are 2 to 4 lines and explain why.
- **Layout:** `.clang-format` holds the style. Format the lines you change with `git clang-format` (the
  harness's `format` command), and leave older lines as they are.
- **Issue numbers:** don't put them in code.
- **Image parsers:** Intel and AMD image parsers run on whole images and capsule bodies, never on the contents
  of FFS files or sections. Treat both vendors alike. The brute-force mode is the exception: there, raw file
  and section bodies are tried as Intel and AMD images first.

## Workflow

The project skills in `.claude/skills/` hold the procedures, with Python scripts for every step:
- `uefitool-harness`: build, check snapshots, review differences, record baselines, run the suites, commit.
- `uefitool-fuzzing`: libFuzzer campaigns, triage, regression images.
- `firmware-samples`: collecting and adding corpus images.

A parser change is done when:
- every snapshot difference it makes is intended and recorded;
- `harness.py lint` reports nothing;
- no corpus image loses a volume or file;
- the plain, Qt and sanitizer suites pass.

Commits:
- one per fix;
- an imperative title, then a prose body explaining the failure, the input that shows it, and the new
  behavior;
- no AI attribution lines;
- commit only when asked, and push or open pull requests only when asked.
