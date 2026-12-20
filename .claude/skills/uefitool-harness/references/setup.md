# Corpus, builds and backends

Read this to set the harness up, when a build is missing, or before adding a build, backend or set.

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
- **Snapshot sections** (`tests/snapshot/snapshot.cpp`): `## tree` (each item: its line, fields, records
  and info), `## messages`, `## brute force` (only in brute-force mode: the head line of each find),
  `## security`, `## addresses` and `## result`. Only the corpus manifest's images are checked: a stray file in
  `images/` is named and left out.
- **Data files the tests read:** `common/leakedkeys.pem`, the leaked-key list (`UEFITOOL_LEAKED_KEYS` names
  another). Editing it changes the snapshots of the images holding its keys, so check and record it like a
  parser change. The GUI embeds it as a Qt resource: run `build --only root` before opening the GUI after a
  change, and never edit it while `land` runs.
- **Tools to install:** `DEVELOPMENT.md` in the repository lists them.
- **Builds:** `~/UEFITool-builds/{plain,qt,san,fuzz,cov}` by default (`UEFITOOL_BUILDS`). They are durable;
  scratchpad builds are lost.
  - CMake builds use Ninja when it is on PATH, and find Qt 6 the usual way (`CMAKE_PREFIX_PATH` or PATH).
  - With libc++ (macOS), the test builds run it in extensive hardening mode, and with Apple clang they compile
    the C decompressors and hashes with `-fbounds-safety`. Both trap on a bad access (Triage in `audits.md`).
  - `qt5` is the Qt test build against Qt 5: the first Qt 5 qmake among `UEFITOOL_QMAKE5`, `qmake-qt5` and
    `qmake` on PATH, and Homebrew's `qt@5`. Its CTest checks the same `qt` baselines, so Qt 5 and Qt 6 must
    parse alike; the Windows release is built with Qt 5.
  - `fuzz` needs a clang with libFuzzer, which Apple's clang lacks: `CC` and `CXX`, Homebrew's LLVM, or clang
    on PATH.
  - `cov` is an unoptimized build with source coverage (`-fprofile-instr-generate`).
  - `lebytes` is the plain test build with `-DU_LITTLE_ENDIAN_AS_BYTES`: the `LE_` integers of image structures
    are the classes a big-endian host has. Its suites check the `nonqt` baselines on every set, so a field read
    as the host's own integer, or a class where a plain integer is needed, fails here and not only on a
    big-endian host. `commit` runs its unit tests, and `land` its suites.
  - `gui-qt5` builds the GUI with qmake and Qt 5, the way the Windows release is built. To try a qmake build
    in the repository root without littering the checkout, copy the tracked files into a scratch folder
    (`git ls-files -z | rsync -a --from0 --files-from=- . SCRATCH`) and run qmake there; `CONFIG-=app_bundle`
    gives the Linux output on macOS.
  - On Windows, the same qmake build needs a Qt 5 made with that compiler. One that was unpacked instead of
    installed still holds the paths of the machine it was built on: write a `qt.conf` next to its `qmake`, and
    replace the paths in its `.pri` and `.prl` files.
  - `root` builds the GUI and tools from the repo root with Qt 6, and `meson` the tools with Meson. An update
    of the macOS SDK breaks the meson and gui-qt5 builds at their next configure: run `meson setup --wipe` in
    the meson folder, and delete the gui-qt5 folder.
  - A variant of the plain build is an entry of `BUILD_OPTIONS` in `harness.py`, run with `ctest --full --only
    KIND`. A target built with cmake directly makes the next `check` refuse its build as stale until
    `harness.py build` runs.
  - `wasm` builds the unit tests as WebAssembly, whose `size_t` is 32 bits as in the Windows release:
    `harness.py unit --only wasm` runs them with node. It needs Emscripten, so `--only all` leaves it out.
- **Snapshot backends:**
  - `nonqt` and `qt`: full trees and messages, from the plain and the Qt build.
  - `treecheck-nonqt` and `treecheck-qt`: parse status and invariant violations.
  - `modeltest-qt`: QAbstractItemModelTester failures.
  - `buildlog-nonqt` and `buildlog-qt`: what isn't as it was when the image is built anew from its tree.
  - `bruteforce-nonqt`, `bruteforce-treecheck-nonqt` and `bruteforce-modeltest-qt`: the same tools with
    `--brute-force`, the mode that also searches the data no parser explained (`common/bruteforce.cpp`).
- **Snapshot sets:**
  - `corpus`: `qt` with `modeltest-qt` and `buildlog-qt` from the same run, and `bruteforce-nonqt`. The parser
    checks the tree contract at the end of every parse and reports violations as messages, which every snapshot
    holds, so the corpus needs no treecheck runs. A brute-force tree holds the normal one, so `bruteforce-nonqt`
    stands for the plain build's normal trees too.
  - `crafted`: `nonqt` and `qt`, each with its build log, `modeltest-qt`, `bruteforce-nonqt` and
    `bruteforce-modeltest-qt`.
  - `fuzzregress`: the treecheck and modeltest backends of both modes.
- **UEFIFind's mode** parses only UEFI PI and what leads to it, and has no baselines. `harness.py compare REF
  --modes find` compares its trees between the plain build and the parser at REF, which a commit that moves code
  needs.
- **Brute-force snapshots against the normal ones:** `changes`, `tally` and `itemdiff` take `--against qt`
  to compare a `bruteforce-nonqt` work dir with the normal baselines, which shows what the search adds. A new
  backend is recorded whole with `record --all`.
