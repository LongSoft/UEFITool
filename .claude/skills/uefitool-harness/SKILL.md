---
name: uefitool-harness
description: Build, check and commit UEFITool parser changes with the local regression harness (snapshot baselines over the firmware corpus, tree invariant checks, Qt model tests, sanitizer runs). Use it for any change to common/ (FfsParser, NVRAM, ME, FIT, AMD parsers, TreeModel, Kaitai .ksy files), for reviewing snapshot differences, for re-recording baselines, and before every UEFITool commit, even when the user only says "fix this parser bug" or "commit it".
---

# UEFITool regression harness

The harness compares the parser's output on about 1,200 real firmware images with recorded baselines, and
checks the tree contract on every item. A change is ready when every difference it makes is one you meant,
and every suite passes. The tool for each step is `scripts/harness.py` (run with `python3 -I`, see `--help`).
Use it rather than shell loops: quoting, word splitting and globbing went wrong too often.

## Where things are

- **Repo:** the checkout this skill is in. Tests are a separate CMake project in `tests/`.
- **Corpus:** `~/UEFITool-corpus`. It holds vendor binaries, so it stays local and nothing from it is
  uploaded or committed.
  - `images/` and `snapshots/<backend>/`
  - `crafted/` (hand-made images for bugs no real image reaches) and `fuzz-regressions/` (former fuzzer
    findings)
  - Layout, curation and adding images: the `firmware-samples` skill.
- **Builds:** `~/UEFITool-builds/{plain,qt,san,fuzz}`. They are durable; scratchpad builds are lost.
  - CMake builds use Ninja when it is on PATH, and find Qt 6 the usual way (`CMAKE_PREFIX_PATH` or PATH).
  - `qt5` is the Qt test build against Qt 5: the first Qt 5 qmake among `UEFITOOL_QMAKE5`, `qmake-qt5` and
    `qmake` on PATH, and Homebrew's `qt@5`. Its CTest checks the same `qt` baselines, so Qt 5 and Qt 6 must
    parse alike; the Windows release is built with Qt 5.
  - `fuzz` needs a clang with libFuzzer, which Apple's clang lacks: `CC` and `CXX`, Homebrew's LLVM, or clang
    on PATH.
  - `gui-qt5` builds the GUI with qmake and Qt 5, the way the Windows release is built.
  - `root` builds the GUI and tools from the repo root with Qt 6, and `meson` the tools with Meson.
- **Snapshot backends:**
  - `nonqt` and `qt`: full trees and messages.
  - `treecheck-nonqt` and `treecheck-qt`: parse status and invariant violations.
  - `modeltest-qt`: QAbstractItemModelTester failures.
- **Snapshot sets:**
  - `corpus`: all five backends.
  - `crafted`: `nonqt`, `qt` and `modeltest-qt`.
  - `fuzzregress`: the two treecheck backends and `modeltest-qt`.

## The tree contract

The tree contract is checked by `uefitool_treecheck` (`common/parserinvariants.cpp`):
- an item's base, offset and size match its bytes in the image;
- children lie in their parent's body, in offset order, and tile it without gaps (R2);
- no two items cover the same range (R4).

Any violation is a parser bug, never a baseline to record. Fix the parser.

## Workflow for a change

1. **Build:** `harness.py build`. The first run configures plain, Qt 6 and sanitizer builds.
2. **Change the code.** Mind the constraints below.
3. **Rebuild and check:** `harness.py build && harness.py check`. It runs `snapshots.py check` for every set
   and backend, and lists the images that changed.
4. **Review every change:** `harness.py changes ~/UEFITool-builds/check-work/<set>-<backend>`. It shows, per image:
   - the root type, before and after;
   - item, volume and file counts;
   - new skip, overlap and truncation messages;
   - images that lost a volume or file, listed at the end.

   A lost volume or file is a regression unless you can say why the old tree was wrong. For a closer look, read
   the diff in `<work>/diffs/<name>.diff`, or run `~/UEFITool-builds/plain/uefitool_snapshot <image>`.
5. **Record intended changes:** `harness.py record --set corpus --backends nonqt,qt --from-work <work dir>`.
   Record each backend that changed, from its own work dir.
6. **Run the suites:** `harness.py ctest`. Plain, Qt and sanitizer must all pass. ASan uses
   `detect_leaks=0`, because LeakSanitizer doesn't run on macOS arm64.
7. **Commit,** only when the user asks.
   - One commit per fix.
   - When two fixes share a file, stage hunks with `harness.py stage <file> <hunk numbers>`, then compile the
     staged file on its own before committing.

## Static analysis

`harness.py build --only root` builds the GUI and the command-line tools from the repo root with Qt 6. It
exports `compile_commands.json`, and also checks that the GUI still builds. Then `harness.py analyze` runs clang's
static analyzer on every project source in it: no vendored libraries, no Kaitai output. Some of its findings are
false positives on paths that earlier checks already rule out, so read the code before changing anything.
`harness.py build --only meson` compiles the tools with Meson, which switches on more warnings and catches
what the CMake builds don't show.

Fuzzer findings become regression images through the `uefitool-fuzzing` skill. Bugs no real image or
fuzzer input shows get a crafted image from `scripts/make_crafted.py`.

## Code constraints

- **Compatibility:** C++11 only. The code must still build with MSVC v141_xp and Qt 5.6.3 (Win32, qmake), as
  well as CMake with Qt 6 and Meson. Use no C++14 library calls (make_unique, generic lambdas), and check
  32-bit `size_t` arithmetic in 64 bits.
- **Line length:** new code at most 115 columns. Comments are 2 to 4 lines and say why, not what.
- **Issue numbers:** don't mention them in code.
- **Kaitai:** edit `common/ksy/*.ksy`, then run `./kaitai_regenerate.sh` from the repo root. Check that only the
  generated files you meant changed: the script regenerates all of them and post-processes them with sed.
  - A long `.ksy` expression can be split over lines inside single quotes. Confirm the generated C++ is
    byte-identical to the one-line version.
- **Getters:** Kaitai getters return byte fields by value. Copy a field into a local once; never call the
  getter inside a per-byte loop.
- **Image parsers:** Intel and AMD image parsers run on whole images and capsule bodies only, never on FFS
  file or section contents. Keep both vendors alike.

## Commits

- **No attribution:** no `Co-Authored-By` or other Claude line.
- **Stays local:** nothing is pushed and no PR is opened.
- **Message:** an imperative title, then prose wrapped at about 72 columns: what went wrong, on which input,
  and what the code does now.
- **File modes:** keep them as they are.

## Reference

- `references/amd-psp.md`: AMD PSP structures and the address rules the AMD parser follows. Read it before
  touching `pspParse*`, `parseAMDImage` or the AMD fuzz target.
