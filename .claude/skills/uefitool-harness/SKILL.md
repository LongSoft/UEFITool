---
name: uefitool-harness
description: Build, check and commit UEFITool parser changes with the local regression harness (snapshot baselines over the firmware corpus, tree invariant checks, Qt model tests, sanitizer runs, coverage, info text audits, a code lint for casts, unaligned reads and long lines, clang-format on changed lines). Use it for any change to common/ (FfsParser, NVRAM, ME, FIT, AMD parsers, TreeModel, Kaitai .ksy files), for reviewing snapshot differences, for re-recording baselines, for crafted test images, for splitting a working tree into commits, for checking what an intermediate commit or an older parser makes of an image, and before every UEFITool commit, even when the user only says "fix this parser bug" or "commit it".
---

# UEFITool regression harness

The harness compares the parser's output on a local corpus of real firmware images with recorded baselines,
and checks the tree contract on every item. A change is ready when every difference it makes is one you meant,
and every suite passes. The tool for each step is `scripts/harness.py` (run with `python3 -I`, see `--help`).
Use it rather than shell loops: quoting, word splitting and globbing went wrong too often (zsh doesn't split
an unquoted `$LIST` into words, so `for f in $LIST` runs once, over all of it).

## Where things are

- **Repo:** the checkout this skill is in. Tests are a separate CMake project in `tests/`.
- **Corpus:** `~/UEFITool-corpus` by default (`UEFITOOL_CORPUS`). It holds vendor binaries, so it stays local
  and nothing from it is uploaded or committed.
  - Each contributor builds their own with the `firmware-samples` skill.
    Without one, the crafted set still works: `make_crafted.py` writes every crafted image but the
    few made from corpus images.
  - `images/` and `snapshots/<backend>/<name>.snap.gz` (gzipped baselines)
  - `crafted/` (hand-made images for code no real image reaches) and `fuzz-regressions/` (former fuzzer
    findings)
  - Layout: the `firmware-samples` skill's `references/corpus.md`. Adding images: that skill.
- **Check work dirs:** `~/UEFITool-builds/check-work/<set>-<backend>/` holds `results.json` (each image's
  status), `diffs/<name>.diff` and `new/<name>.snap` for the changed and new images.
- **Data files the tests read:** `common/leakedkeys.pem`, the leaked-key list (`UEFITOOL_LEAKED_KEYS` names
  another). Editing it changes the snapshots of the images holding its keys, so check and record it like a
  parser change.
- **Tools to install:** `DEVELOPMENT.md` in the repository lists them.
- **Builds:** `~/UEFITool-builds/{plain,qt,san,fuzz,cov}` by default (`UEFITOOL_BUILDS`). They are durable;
  scratchpad builds are lost.
  - CMake builds use Ninja when it is on PATH, and find Qt 6 the usual way (`CMAKE_PREFIX_PATH` or PATH).
  - With libc++ (macOS), the test builds run it in extensive hardening mode, and with Apple clang they compile
    the C decompressors and digests with `-fbounds-safety`. Both trap on a bad access (see Triage).
  - `qt5` is the Qt test build against Qt 5: the first Qt 5 qmake among `UEFITOOL_QMAKE5`, `qmake-qt5` and
    `qmake` on PATH, and Homebrew's `qt@5`. Its CTest checks the same `qt` baselines, so Qt 5 and Qt 6 must
    parse alike; the Windows release is built with Qt 5.
  - `fuzz` needs a clang with libFuzzer, which Apple's clang lacks: `CC` and `CXX`, Homebrew's LLVM, or clang
    on PATH.
  - `cov` is an unoptimized build with source coverage (`-fprofile-instr-generate`).
  - `gui-qt5` builds the GUI with qmake and Qt 5, the way the Windows release is built. To try a qmake build
    in the repository root without littering the checkout, copy the tracked files into a scratch folder
    (`git ls-files -z | rsync -a --from0 --files-from=- . SCRATCH`) and run qmake there; `CONFIG-=app_bundle`
    gives the Linux output on macOS.
  - `root` builds the GUI and tools from the repo root with Qt 6, and `meson` the tools with Meson.
- **Snapshot backends:**
  - `nonqt` and `qt`: full trees and messages.
  - `treecheck-nonqt` and `treecheck-qt`: parse status and invariant violations.
  - `modeltest-qt`: QAbstractItemModelTester failures.
  - `bruteforce-nonqt`, `bruteforce-treecheck-nonqt` and `bruteforce-modeltest-qt`: the same tools with
    `--brute-force`, the mode that also searches the data no parser explained (`common/ffsbruteforce.cpp`).
- **Snapshot sets:**
  - `corpus`: the five normal backends, `bruteforce-nonqt` and `bruteforce-treecheck-nonqt`.
  - `crafted`: `nonqt`, `qt`, `modeltest-qt`, `bruteforce-nonqt` and `bruteforce-modeltest-qt`.
  - `fuzzregress`: the treecheck and modeltest backends of both modes.
- **Brute-force snapshots against the normal ones:** `changes`, `tally` and `itemdiff` take `--against nonqt`
  to compare a `bruteforce-nonqt` work dir with the normal baselines, which shows what the search adds. A new
  backend is recorded whole with `record --all`.

## The tree contract

The tree contract is checked by `uefitool_treecheck` (`common/parserinvariants.cpp`):
- an item's base, offset and size match its bytes in the image;
- children lie in their parent's body, in offset order, and tile it without gaps (R2);
- no two items cover the same range (R4).

Any violation is a parser bug, never a baseline to record. Fix the parser.

## Workflow for a change

1. **Build:** `harness.py build`. The first run configures plain, Qt 6 and sanitizer builds. Every build
   turns on `-Wall -Wextra` and is kept free of warnings, so `build` fails on a warning as on an error. It only
   sees what it compiles: `build --only all --clean` compiles all nine builds again, to see every warning.
2. **Change the code.** Mind the constraints below, then run `harness.py format` to lay out the lines you
   changed, instead of wrapping and aligning them by hand.
3. **Rebuild and check:** `harness.py build && harness.py check`. It checks every set and backend, and lists
   the images that changed and the new ones without a baseline. `--sets` and `--backends` narrow it down.
   A full check takes tens of minutes: start it in the background and wait on its process ID or its output
   file, never on `pgrep -f` with the command's text, which matches the waiting shell itself.
4. **Review every change:** `harness.py changes ~/UEFITool-builds/check-work/<set>-<backend>`. Per image:
   - the root type, before and after;
   - item, volume and file counts;
   - skipped, overlap and truncation messages, before and after;
   - images that lost a volume or file, listed at the end.

   A lost volume or file is a regression unless you can say why the old tree was wrong. For a closer look, read
   the diff in `<work>/diffs/<name>.diff`, or run `~/UEFITool-builds/plain/uefitool_snapshot <image>`.

   Prove that a change does only what you meant:
   Write every rule in single quotes, so the shell leaves `$`, `\` and `[` alone.
   - **Rewritten text:** `--expect 'REGEX=>REPLACEMENT'`, repeated, is applied to both lines of every changed
     pair, and the pairs that still differ are listed. A rule can rewrite old text into new (`'Xh$=>h'`), or
     blank out a field the change may touch, such as an entry name in item lines and in the messages that
     quote it. Rules match leftmost, so start their alternatives with a fixed word or a letter class that
     excludes `:`; a rule starting `.+ at offset` would swallow a `parseRawArea: ` prefix on one line only.
   - **Added or moved lines:** pairs then join unrelated lines. `--added REGEX` and `--removed REGEX` drop
     the lines a change may add or remove, `--expect` rules rewrite the rest, and each diff's removed and
     added lines must then be equal as multisets. A fix that only adds items is proven by
     `--added '^(\[[0-9.]+\] (Raw|Store) .*|  .*)$'` (the new kinds, and any indented detail line) with
     `--removed` naming only what it should remove: a changed old item still leaves a removed line.
   - **Renumbered items:** an inserted item renumbers every path after it, so `changes` and `tally` count
     those items as changed. `harness.py itemdiff WORKDIR` matches old and new items by kind, name, base,
     offset and size instead, and lists what was removed, added or changed.
   - **Info moved to a new item:** neither proves it. Compare the full snapshots with the baselines: fold
     the old item's moved lines away, drop the new item's block, require the rest to be equal, and compare
     the moved fields with the new item's.

   After a probe change, look at the marking changes too (`BootGuardMarking` and the like): a probe that takes
   bytes over moves what other checks mark. To see what the old code made of an image, such as a crafted one for
   the fix, use `snapshot-at` (see Commits). For a change to names, types or texts the GUI shows, open an example
   image in the root build's GUI (`open -n ~/UEFITool-builds/root/UEFITool/UEFITool.app --args IMAGE` on macOS) and
   let the user look before you finish: names that read well in a diff can still mislead in the tree.
5. **Record intended changes:** `harness.py record --set corpus --backends nonqt,qt --from-work <work dir>`.
   It records the changed images and the new ones. Record each backend that changed, from its own work dir.
6. **Run the suites:** `harness.py ctest`. Plain, Qt and sanitizer must all pass. ASan uses
   `detect_leaks=0`, because LeakSanitizer doesn't run on macOS arm64.
7. **Commit,** only when the user asks. See Commits.

**Alternatives:** when a fix can go more than one way, prototype one at a time: save each as a patch, measure
it alone against the same base with `check` and `changes`, undo it, and bring the numbers to the user.

**Issues and TODOs:** when an issue is said to be fixed, replay its own commands, and their obvious variants
(other modes, other flags), on its sample in the corpus. Before writing code for a TODO, check it against the
format and the corpus: it may ask for what the format or the tree already settles. Replace a settled TODO with
a comment giving the reason.

## Reading snapshots

Questions about what the parser makes of the corpus are answered from the baselines, not with scripts that
parse the snapshot format again (`scripts/snapread.py` reads it, with items in compressed data at base `-`):
- `harness.py tree SNAP [--depth N] [--grep RX]`: an image's items. SNAP is a snapshot file or an image name.
- `harness.py item-at SNAP OFFSET...`: the items whose bytes hold each image offset, outermost first.
- `harness.py messages REGEX [--group chain|FIELD]`: the baselines' messages, counted by image, by the item
  chain above the item they name, or by an info field in its subtree (`--group 'Machine type'`).
- `harness.py query EXPR`: the items a Python expression is true for, over their fields, such as
  `"type == 'Volume' and 'usedSpace=0h' in pdata and parent['type'] == 'Region'"`.
- `harness.py find-bytes HEX... [--reversed]`: the image offsets of byte patterns, and the items holding them.
  Bytes inside compressed data aren't found; UEFIFind's pattern file mode searches those, slowly.

## New probes

A probe that recognizes data by a heuristic, such as a signature followed by a length, is calibrated on the
corpus before it is final:
1. Write it permissively and run `check`.
2. `harness.py tally <work dir> 'REGEX'` counts what the first group of REGEX matches on the added lines
   (signatures, checksum results, item types), with an image for each value. Read the rare values: false
   positives hide there.
3. Tighten the probe, and check that no line was removed except the ones it should change: a probe must not
   take over data another parser found.

- Require a positive marker of what follows a header, such as a variable's start, never only "not the empty
  pattern": a minimized image has garbage there.
- To find which images use a layout, or what a checksum covers, survey the image bytes, not the snapshots:
  a layout the parser doesn't know yet doesn't show in them. For a checksum, compute it over each candidate
  range in every image, then tally which range matches.

## Crafted images

Code that no real image reaches gets a crafted image from `scripts/make_crafted.py`, and bugs hide there: the
info texts and messages of rare branches were where most of them were.

1. **Find the gaps:** `harness.py build --only cov`, then `harness.py coverage` lists the code no image of the
   sets reaches, by function, with the lines that build texts counted apart (`gaps.txt` in its out dir).
2. **Build an image** for each gap worth reaching: a function in `make_crafted.py`, added to `main()`.
   Images that change a corpus image are made only when that image is there.
3. **Check and record:** `make_crafted.py --only NAME OUT` writes one image to look at first; then run
   `make_crafted.py`, look at the snapshot of the new image, and record it by name on all three crafted
   backends. `harness.py ctest` lists the images without a baseline, with the record command for them.
4. **After the commit:** add the image's row to `crafted/README.md` in the corpus, with the commit hash of the
   fix it pins down; the hash only exists once the fix is committed.

- Images made from a corpus image find it by SHA-256 through `corpus.json`, so no corpus file name is in the
  repository.
- Follow format rules read from a build tool's source, and write the image in `make_crafted.py`; don't build or
  run third-party build tools for it. Name in a comment what each offset of a research table points at.
- Narrowing a parser's entry can take a branch away from a crafted image: check the crafted coverage again.

`make_crafted.py --worst-case NAME OUT` writes an input at a parser's size limits, such as a microcode update
with 699,000 extended signatures, to time a loop's worst case by hand. Those inputs are slow by design and
never recorded.

`harness.py coverage --only-in crafted` lists what only crafted images reach. A real sample of those formats is
worth more than the crafted one; the `firmware-samples` skill collects them.

## Audits and static analysis

- **Code:** `harness.py lint` lists C-style pointer casts in every own source, reads through a
  `reinterpret_cast` to a multi-byte type that isn't packed, lines over 115 columns added since `--base`
  (default `HEAD`, leaving out a line whose text was already that long there), changed lines that
  clang-format would change, changed files that clang-format lays out differently on a second pass, menu
  access keys and shortcuts shared in `UEFITool/uefitool.ui`, and added lines holding a term of the list
  `UEFITOOL_LEAK_TERMS` names (a file kept outside the repository). Run it before staging; it must report
  nothing. Our C code (`common/crypto`, `common/digest`, `bounds_safety.h`) gets the line and format checks
  only.
- **Info texts and messages:** `harness.py audit` reads every nonqt baseline in seconds, reduces lines to
  shapes, and flags format leftovers, hex and decimal values that disagree, stray spaces, empty `()`, `0x`
  numbers and words not in the dictionary (`anomalies.txt` and `words.txt` in its out dir). Many rules are
  noisy, so read the anomalies by rule.
- **Analyzer and spelling:** `harness.py build --only root` builds the GUI and tools from the repo root with
  Qt 6, exports `compile_commands.json`, and checks that the GUI still builds. Then `harness.py analyze` runs
  clang's static analyzer on the project's own sources, and codespell when it is installed, with vendored and
  generated code skipped and the project's names (TE, FPT, ABL...) ignored. Analyzer findings can be false
  positives on paths earlier checks rule out, so read the code before changing anything.
- **Warnings:** fix a warning where it is, also in vendored code (keep the change small). Warnings in
  `common/generated` are fixed in the `.ksy` source or in the `FIXES` of `kaitai_regenerate.py`.
- **Command-line tools:** `harness.py cli` runs UEFIExtract and UEFIFind of the root and Meson builds where they
  must fail, on an empty volume it writes, and checks that each one says why on stderr. It also runs dumps by
  GUID, item name and section type, with and without `-t`, to a relative `-o`, checks the files they write
  and that no empty folders stay, and prints each tool's usage once. No other suite runs the tools, so run it
  after changing either, and add a case for a dump or usage fix. Read the usage whenever a change touches
  what a tool returns or accepts: nothing else checks it.

## Triage

- **"crashed (signal 5)"** in `check` or a suite is a trap, not a signal from the parser: a failed libc++
  hardening check or a `-fbounds-safety` check, at an optimized frame and without a message.
  - Hardening: rebuild with `_LIBCPP_HARDENING_MODE_DEBUG` to get the failed assertion printed. The mode is part
    of libc++'s ABI tag, so files built in different modes link fine.
  - Bounds: build the C file with `-fbounds-safety -O0` and a driver without the flag; lldb then stops with
    "Bounds check failed: ..." at the line.
- Fuzzer findings become regression images through the `uefitool-fuzzing` skill.

## Timing

`harness.py time --set corpus --backend nonqt` runs one backend twice; the second run counts, the first warms
the file cache. Time on a quiet machine: a fuzzing campaign or a build running next to it makes the numbers
meaningless.

## Code constraints

- **Compatibility:** C++11 only. The code must still build with MSVC v141_xp and Qt 5.6.3 (Win32, qmake), as
  well as CMake with Qt 6 and Meson. Use no C++14 library calls (make_unique, generic lambdas), and check
  32-bit `size_t` arithmetic in 64 bits.
- **Line length:** new code at most 115 columns. Comments are 2 to 4 lines and say why, not what.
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
- **Casts:** pointer casts are `reinterpret_cast`, or `static_cast` for void pointers, downcasts and conversion
  operators (`toLocal8Bit()`, bstrlib's `operator const char*`); integer casts stay C-style. Keep `const`.
- **Work per entry:** a check repeated for every table entry over data the entries share costs entries times
  size: one 16 MB microcode update took 54 s. Do the shared part once, or bound the entries checked, and time
  the worst case the size limits allow.
- **Whitespace:** no trailing whitespace on new lines. The sources are clean of it, apart from vendored code,
  `common/generated` and Markdown (where two trailing spaces break a line), so it only shows up as noise in
  diffs. `stage` and `commit-plan` refuse staged lines that carry it, and `commit-plan` also refuses staged
  lines that clang-format would change: format the working tree before staging, because git-clang-format
  can't write the index while the working tree holds other changes.
- **Parsing data:** the structs in `parsingdata.h` are between `clang-format off` and `on`, so a new field keeps
  the hand alignment. Removing a field changes the pdata line of every item of that kind in every baseline;
  prove nothing else moved with `--expect ' field=[01]=>'`.
- **Platform halves:** `common/filesystem.cpp` has a Windows half and a POSIX half that must behave alike. A
  change to one is matched in the other, with the platform's own calls (MSVC's `_stat` misses a folder whose
  path ends in a separator).
- **Strings in common code:** `usprintf("%s", name.toLocal8Bit())` builds without Qt, but in Qt builds
  `toLocal8Bit()` is a QByteArray, which can't go through varargs. Concatenate instead,
  `UString("Name: ") + name`; lint's qt-varargs rule finds these in `common/` and `UEFITool/`.
- **Info texts:** the model adds Offset, Full size, Header size and Body size to every item's info, so a
  parser's info for a new item starts with the item's own fields. A stored hash or checksum shows as its hex
  value and ", valid", or ", invalid, should be <expected>"; it gets a message only when invalid.
- **Messages:**
  - Give the offset in the item a message is attached to, never a base, which means nothing inside
    compressed data.
  - Name the unknown value ("CPD extension of unknown type 1Bh found"), so `harness.py tally` can count them.
  - No message for what every instance of a normal layout has: it is noise.
- **Issue numbers:** don't mention them in code.
- **Bounds annotations:** the C that `-fbounds-safety` checks (digests, LZMA, Tiano, `common/crypto`) takes only
  the ABI-neutral macros of `common/bounds_safety.h`: `U_COUNTED_BY`, `U_SIZED_BY`, their `_OR_NULL` forms,
  `U_NONNULL` and `U_NULLABLE`. `__bidi_indexable` and `__indexable` change struct layouts and calls shared
  with C++.
  - Parameters are `__single` by default, so leave that unwritten; locals are `__bidi_indexable` and carry
    their buffer's bounds.
  - A pointer to one past the end returned through a plain pointer type traps, even for an empty array.
  - Nullability completeness warnings fire only in headers. Check new annotations with `clang -fbounds-safety
    -Wall -Wextra -Wnullability-completeness -Wnullable-to-nonnull-conversion` on each checked C file, and
    compile the headers once as C++11.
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
- **Image parsers:** Intel and AMD image parsers run on whole images and capsule bodies only, never on FFS
  file or section contents. Keep both vendors alike. The brute-force mode is the exception: there, raw file
  and section bodies are tried as Intel and AMD images first.
- **A new item type** needs, besides `types.h` and `types.cpp`:
  - the checks that group types (such as `isAmdContainer`);
  - `uniqueItemName` in `common/utility.cpp`, which names extracted files (entry types add their text);
  - the GUI in `UEFITool/uefitool.cpp`: menu enabling, context menu, and the extract save dialog.

  Subtypes are `UINT8`: a value of 256 or more wraps without an error, only a `-Wconstant-conversion`
  warning. Groups start at multiples of ten; look for a free range below 256. Only `harness.py build --only
  root` compiles the GUI, so build it.
- **GUI actions:** exports use a save dialog per item (`QFileDialog::getSaveFileName`), not a folder picker. A
  new action is disabled in `UEFITool::init()`, which runs before every parse, and enabled only when there is
  something to act on. Menu texts built from data double their ampersands. A shortcut joins the family of its
  group (Ctrl+Shift for the variants of an action); lint reports shared access keys and shortcuts.
- **A new file:** a header goes into the `HEADERS` of `UEFITool/uefitool.pro`, which only `harness.py build
  --only gui-qt5` checks. It takes the copyright header of an existing file, with the file name and year
  changed.

## Releases and repository scripts

- **Version:** `python3 version.py bump` raises the version in `version.h` and adds the release, dated today, at
  the top of the AppStream metadata's releases; `version.py check`, which every suite runs, fails when the two
  disagree. Never edit either by hand.
- **New Python scripts** in the repository follow `version.py` and `tests/*.py`: a shebang, a docstring saying
  what the script does and how to run it, no copyright header.

## Commits

- **One commit per fix.** When several fixes share files, split them by hunks:
  - `harness.py hunks FILE` lists the unstaged hunks, cut at every unchanged line (`-U0`), so neighbouring
    fixes are separate hunks.
  - `harness.py stage FILE [N...] [--func RX] [--text RX] [--not-text RX] [--count N]` stages the chosen hunks
    straight into the index. Give `--count` so a selector that matches more or less than you meant stops.
  - When one hunk holds two fixes, write the in-between version of the file elsewhere and stage it with
    `stage FILE --from PATH`.
  - `harness.py compile-staged` compiles the staged version of the staged sources, from an export of the index,
    with the plain and Qt builds' flags; a staged header stands for the sources that include it. Every commit
    must compile on its own.
  - UEFIExtract and UEFIFind sources are only in the root and Meson builds, and the plain and Qt builds skip
    them without a word: give `--builds plain,root` when a commit touches them. The same goes for the GUI
    (`UEFITool/`): `--builds root`, and `build --only gui-qt5` for its qmake and Qt 5 build.
- **Many commits at once:** `harness.py commit-plan PLAN.json` stages, checks whitespace, compiles and commits
  each commit of a plan in turn, and stops at the first problem. The plan:
  `{"commits": [{"message": "01.txt", "stage": [{"file": "common/ffsparser.cpp", "func": "parseDepex",
  "count": 2}, {"file": "common/ffs.h"}], "compile": ["common/ffsparser.cpp"]}]}`. "file" and "compile" paths
  are relative to the repository, "message" and "from" paths to the plan.
  - `--simulate` stages and compiles every commit on top of the one before without committing, then resets
    the index. Run it before the real run. `--dry-run` stages and compiles the next commit only, `--first N`
    resumes and `--last N` stops after commit N.
  - Before staging anything, it refuses a plan naming a file that isn't there, a message holding a term of the
    `UEFITOOL_LEAK_TERMS` list, or an export folder it can't write (an agent's sandbox can refuse the builds
    folder). It stops when a new commit is dated before its parent.
  - `{"file": PATH, "delete": true}` stages a file's removal.
  - Every run prints each commit's own diffstat: check the message against it.
  - A plan that stages a file whole and stages it again in a later commit is refused: the whole file would
    carry the later change into the earlier commit, and compiling can't tell. Give the earlier commit an
    in-between version with `"from"`, which works for files new in that commit too.
  - Give every commit its own `"from"` version of a file that more than two commits touch: text and function
    selectors written early grab later hunks once neighbouring changes merge into one hunk. Write the versions
    from the last back, undoing one commit's change at a time in a scratch copy, by removing named blocks.
    `commit-plan` warns when a `"from"` version adds lines the working tree lacks, the sign of a version
    written before another change.
- **Output of an intermediate commit:** compiling proves little about what a commit parses.
  `harness.py snapshot-at index [NAME...]`, after staging it, or `snapshot-at REF` builds the snapshot tool
  from those sources in a scratch build (`~/UEFITool-builds/at`, seconds when little changed) and checks it
  against the nonqt baselines over a set (`--set`, `--filter`); review with `changes`.
- **The commit command:** `git commit -F <message>`, or the command `UEFITOOL_COMMIT_CMD` names, which gets the
  message file as its last argument. Use the local command when the user has set one up.
- **No attribution:** no `Co-Authored-By` or other Claude line.
- **Publishing:** push or open a pull request only when the user asks.
- **Message:** an imperative title, then prose wrapped at about 72 columns: what went wrong, on which input,
  and what the code does now. Write it from the staged diff (`git diff --cached --stat`, the functions it
  adds), not from memory of the work: messages drafted from memory left out half of what their commits held.
- **File modes:** keep them as they are.

## The skill's own scripts

Skill text lands in the repository and is public like code: no personal paths, corpus sizes, sample names or
sources. An agent's sandbox may refuse writes under the builds folder (`build`, `check`, `record`, `ctest`,
`commit-plan`) and under `.claude/skills`; run those where they can write.

`harness.py selftest` runs the unit tests of every skill's scripts (`<skill>/tests/test_*.py`, synthetic data
only, no corpus needed). Run it after changing any of them, and add a test for what you changed.

## Reference

- `references/amd-psp.md`: AMD PSP structures and the address rules the AMD parser follows. Read it before
  touching `pspParse*`, `parseAMDImage` or the AMD fuzz target.
- `references/intel-me.md`: Intel ME region layouts (FPT, IFWI, BPDT, CPD) and what the ME parsers rely on.
  Read it before touching `meparser.cpp` or the BPDT and CPD parsers in `ffsparser.cpp`.
- `references/nvram.md`: NVRAM store layouts the parser meets (unused and unsized VSS stores, Insyde FDC,
  HP and Acer volumes). Read it before touching `nvramparser.cpp`.
- `references/intel-boot-guard.md`: the FIT, ACMs, key manifests and boot policies, their signatures and what
  `fitparser.cpp` checks. Read it before touching `fitparser.cpp` or the Boot Guard `.ksy` files.
- **Specs:** uefi.org refuses automated downloads, as do several vendor sites. Ask the user for the PDF or the
  passage instead of guessing from memory.
