# Developing UEFITool

This is for people and coding agents who want to build, test and change UEFITool. The rules for code are in
[AGENTS.md](AGENTS.md); the procedures, with a Python script for every step, are the skills in
`.claude/skills/`, which can be run by hand as well.

## Tools

Needed for everything:
- a C++11 compiler: Clang, GCC or MSVC;
- CMake 3.22 or newer, and Ninja, which the scripts use when it is on PATH;
- Qt 6 for the GUI built with CMake; qmake builds take Qt 5 or Qt 6;
- Python 3.10 or newer, for the test scripts and the skills;
- Git.

Needed for some tasks:
- **Formatting:** clang-format and git-clang-format from LLVM. The style in `.clang-format` was written
  against clang-format 23; other major versions break some lines differently. `UEFITOOL_CLANG_FORMAT` names
  the binary when it isn't on PATH.
- **Qt 5 builds:** a Qt 5 qmake, to check that the GUI still builds the way the Windows release is built.
  The scripts take `UEFITOOL_QMAKE5`, `qmake-qt5` or `qmake` from PATH.
- **Meson,** for the second build of the command-line tools.
- **codespell,** for spelling in comments and texts.
- **Booting changed images:** QEMU for AArch64 and x86-64 with the firmware of its own releases
  (`edk2-aarch64-code.fd`, `edk2-x86_64-code.fd`). Homebrew's `qemu` has both. Some Linux packages leave these
  files out, and `harness.py boot-test` then skips the machine. Its tests of hashes also need Clang, LLD
  (`lld-link`, `ld.lld`) and `openssl`, and are skipped without them.
- **Fuzzing:** a Clang with libFuzzer, such as LLVM's own; Apple's Clang has none. Set `CC` and `CXX` to it.
- **Collecting firmware samples:** the GitHub CLI (`gh`), innoextract, 7-Zip (`7zz`), unar, and
  BIOSUtilities with its requirements in a Python venv.

### Installing them

- **macOS with Homebrew:** `brew install cmake ninja qt python git llvm meson codespell`; add `qt@5` for Qt 5
  builds, `qemu lld` to boot changed images, and `gh innoextract sevenzip unar` for samples. LLVM and `qt@5` are
  keg-only, and the scripts find them through `brew --prefix`.
- **Debian and Ubuntu:** `sudo apt install build-essential cmake ninja-build qt6-base-dev python3 git clang
  clang-format meson codespell`; add `qtbase5-dev qt5-qmake` for Qt 5 builds, and `gh innoextract 7zip
  unar` for samples.
- **Windows:** Visual Studio with the C++ tools, CMake and Qt. Releases are built with MSVC v141_xp and Qt 5.6.3
  for 32-bit Windows, so the code must keep building there.

## Building

Build in a separate folder, never in the repository root, where the binaries would take the names of the
source folders.
- **GUI and command-line tools, Qt 6:** `cmake -S . -B build && cmake --build build`.
- **GUI with qmake, Qt 5 or Qt 6:** `mkdir build-qmake && cd build-qmake && qmake ../UEFITool/uefitool.pro &&
  make`.
- **One of the command-line tools alone:** `cmake -S UEFIExtract -B build-uefiextract && cmake --build
  build-uefiextract`, and the same for `UEFIBuild`; or `meson setup build-meson && meson compile -C build-meson`
  for both.
- **Speed:** add `--parallel 4` to `cmake --build` to compile several files at once.
- **Build type:** programs are built as Release unless `-DCMAKE_BUILD_TYPE` or Meson's `--buildtype` names
  another type; the tests default to RelWithDebInfo. Visual Studio takes it from `cmake --build build --config
  Release` instead.

Programs built together link the same libraries (`common/CMakeLists.txt`): `uefitool_common` for the engine without
Qt, `uefitool_c` for the C sources, `uefitool_builder` for what changes images, and `uefitool_webp` for the WebP
pictures the GUI shows. The GUI compiles the engine's C++ sources itself, with Qt's types.

The parsing engine in `common/` builds with Qt types or with its own replacements, `ubytearray.h` and
`ustring.h`. Every change must build both ways: the GUI uses the first, the command-line tools the second.

## Testing

The tests are a CMake project of their own in `tests/`:

```
cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests
```

- `-DUEFITOOL_TESTS_USE_QT=ON` builds the engine against Qt Core instead of these replacements.
- `-DUEFITOOL_TESTS_SANITIZE=ON` builds with AddressSanitizer and UndefinedBehaviorSanitizer.
- `-DUEFITOOL_TESTS_FUZZ=ON` builds the libFuzzer targets only, with a Clang that has libFuzzer. With AFL++'s
  `afl-clang-fast` and `afl-clang-fast++` as `CC` and `CXX`, the same targets run under `afl-fuzz`.
- **Unit tests** (doctest) always run.
- **Image tests** run when `UEFITOOL_CORPUS` points to a folder of firmware images with recorded snapshots of
  the parser's output; set it before the first configure. They compare the parsed tree of every image with
  its snapshot, check the tree contract on every item, and run Qt's model tester. Such images are vendor
  binaries: keep them local, and never commit or upload them.

The tree contract, checked by `common/parserinvariants.cpp` on every parsed image, is that items match their
bytes in the image, children tile their parent's body in offset order, and no two items overlap. A violation
is a parser bug.

## The harness

`.claude/skills/uefitool-harness/scripts/harness.py` (run it with `python3 -I`, see `--help`) does all of the
above in one place, with its builds in `~/UEFITool-builds` (`UEFITOOL_BUILDS`):
- `build` configures and builds the plain, Qt and sanitizer test builds, and on request the root, Meson, Qt 5,
  fuzzing and coverage builds;
- `format` formats the lines changed since a base, and `lint` checks the code rules;
- `check` compares the parser's output on every image with its snapshot, `changes` reviews the differences,
  and `record` stores the intended ones;
- `ctest` runs the plain, Qt and sanitizer suites;
- `hunks`, `stage`, `compile-staged` and `commit-plan` split a working tree into commits that each build.

The skills describe the whole workflow: `uefitool-harness` for changes, `uefitool-fuzzing` for fuzzing
campaigns, and `firmware-samples` for adding test images. `make_crafted.py` builds test images for
parser paths no real image reaches.

## Changing the code

Read [AGENTS.md](AGENTS.md) first. In short:
- the code stays C++11, and size and offset arithmetic on values from an image is done in 64 bits;
- every size, count and offset comes from an untrusted image, so check it before reading, and bound loops
  and recursion;
- read image structures through `ByteReader` (`common/bytereader.h`), as packed structures whose integers
  have the `LE_` types of `common/littleendian.h`, because a host can be big-endian;
- write pointer casts as `reinterpret_cast` or `static_cast`;
- new code stays within 115 columns, with short comments that say why;
- format the lines you change with `git clang-format`, and leave older lines as they are;
- parsers add new items instead of changing the bytes of items already in the tree, and keep the facts the
  image builder needs as records of the item (`common/records.h`);
- support for a new format, variant, compression or signature scheme waits for a real image that uses it;
  crafted images test what real ones don't reach, and support only they reach today stays until real samples
  are found for it or it is dropped.

A change is done when every difference it makes in the parser's output is intended, the lint reports
nothing, no image loses a volume or file, and the plain, Qt and sanitizer suites pass.

## Commits

One commit per fix, with an imperative title and a body that explains what was wrong, what kind of input shows
it, and what the code does now. Don't put issue numbers into code.
