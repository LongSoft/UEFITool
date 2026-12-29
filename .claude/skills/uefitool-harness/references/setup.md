# Corpus, builds and backends

Read this to set the harness up, when a build is missing, before adding a build, backend or set, or to set up
the machines for CI's jobs (Platforms).

- **Tools to install:** `DEVELOPMENT.md` in the repository lists them.
- **Folders:** corpus, builds, fuzz data and the tools for vendors' packages lie in `~/UEFILab`.
  `scripts/places.py` is the only script that names them, with the variable that moves each.
- **Corpus:** `~/UEFILab/corpus` (`UEFITOOL_CORPUS`). The `firmware-samples` skill adds images, and its
  `references/corpus.md` has the layout. Without a corpus, `make_crafted.py` writes every crafted image but the few
  made from corpus images. Only the images of the corpus manifest are checked: a stray file is named and left out.
- **Check work dirs:** `~/UEFILab/builds/check-work/<set>-<backend>/` holds `results.json` (each image's
  status), `diffs/<name>.diff` and `new/<name>.snap` for the changed and new images.
- **Snapshot sections** (`tests/snapshot/snapshot.cpp`): `## tree` (each item: its line, fields, records
  and info), `## messages`, `## brute force` (only in brute-force mode: the head line of each find),
  `## security`, `## addresses` and `## result`.
- **`common/leakedkeys.pem`,** the leaked-key list, is read by the tests and embedded in the GUI. Editing it
  changes the snapshots of the images holding its keys, so check and record it like a parser change, run
  `build --only root` before opening the GUI, and never edit it while `land` runs.

## Builds

They are in `~/UEFILab/builds` (`UEFITOOL_BUILDS`), use Ninja when it is on PATH, and find Qt 6 the usual way
(`CMAKE_PREFIX_PATH` or PATH). `build --only KIND` makes one, and `--only all` leaves out `s390x`, `tsan` and
`wasm`.

| Build | What it is |
|---|---|
| `plain`, `qt`, `san` | the tests without Qt, with Qt 6, and with the sanitizers |
| `qt5` | the Qt tests with Qt 5, on the same `qt` baselines: both must parse alike |
| `lebytes` | `plain` with the `LE_` integers as the classes that a big-endian host has |
| `s390x`, `s390x-qt` | the unit tests on a big-endian processor (below) |
| `wasm` | the unit tests as WebAssembly, whose `size_t` is 32 bits as in the Windows release. Needs Emscripten |
| `tsan` | the Qt tests with ThreadSanitizer, for what the GUI does in threads |
| `fuzz` | the fuzz targets. Needs a clang with libFuzzer (`CC` and `CXX`), which Apple's clang lacks |
| `cov` | an unoptimized build with source coverage |
| `root` | the GUI and the tools from the root of the repository, with Qt 6 |
| `meson` | the tools with Meson |
| `gui-qt5` | the GUI with qmake and Qt 5, the way the 32-bit Windows release is built |

- With libc++ (macOS), the test builds run in extensive hardening mode, and with Apple clang they compile the C
  decompressors and hashes with `-fbounds-safety`. Both trap on a bad access (Triage in `audits.md`).
- **`s390x`** needs `UEFITOOL_PLATFORMS` and its machine for `build_release_linux_s390x` (Platforms), which
  cross-compiles the working tree and runs the tests under QEMU's user mode:
  `harness.py unit --only s390x --suites 'intel_fit*'`. The machine keeps the builds, so the first one takes
  minutes and later ones seconds for one format. The CI job builds the programs too.
- An update of the macOS SDK breaks `meson` and `gui-qt5` at their next configure: run `meson setup --wipe` in the
  meson folder, and delete the gui-qt5 folder.
- A variant of the plain build is an entry of `BUILD_OPTIONS` in `harness.py`, run with `ctest --full --only KIND`.
  After a target was built with cmake directly, `check` refuses the build as stale until `harness.py build` runs.
- **qmake by hand:** copy the tracked files into a scratch folder (`git ls-files -z | rsync -a --from0
  --files-from=- . SCRATCH`) and run it there. `CONFIG-=app_bundle` gives the Linux output on macOS.
- **An unpacked Qt** still holds the paths of the machine it was built on. Qt 5 needs a `qt.conf` next to its
  `qmake`, and new paths in its `.pri` and `.prl` files. A Qt 6 takes `qmake -qtconf FILE`, whose `Prefix` and
  `HostPrefix` name the folder.
- **`Info.plist`** isn't written again in a build folder that has one: check a change of it in a fresh folder, with
  CMake and with qmake of both Qt versions.
- A newer SDK than CI's hides faults of the linker: build a change of the macOS application's Qt once with
  `-DCMAKE_OSX_SYSROOT=` and the SDK that the runner has.

## Backends and sets

- **Snapshot backends:**
  - `nonqt` and `qt`: full trees and messages, from the plain and the Qt build.
  - `treecheck-nonqt` and `treecheck-qt`: parse status and invariant violations.
  - `modeltest-qt`: QAbstractItemModelTester failures.
  - `buildlog-nonqt` and `buildlog-qt`: what isn't as it was when the image is built anew from its tree.
  - `bruteforce-nonqt`, `bruteforce-treecheck-nonqt` and `bruteforce-modeltest-qt`: the same with `--brute-force`.
- **Snapshot sets:** `SETS` in `harness.py` has the backends of each. `corpus` has no treecheck runs, as every
  parse reports violations as messages, and no `nonqt`, as the tree of `bruteforce-nonqt` holds the normal one.
- `changes`, `tally` and `itemdiff` take `--against qt` to show what the brute-force search adds in a
  `bruteforce-nonqt` work dir.
- A new backend is recorded whole with `record --all`.

## Platforms

`harness.py platforms` runs CI's jobs on machines that a JSON file outside the repository describes, named by
`UEFITOOL_PLATFORMS`. The repository holds no machine of anyone's. A skipped job leaves the programs of an older
run in its folder: read the last line for the count of jobs.

- **machines**, by names of your own:
  - `shell`: `bash` or `powershell`, the shell of the jobs' steps; Windows jobs need `powershell`.
  - `dir`: an absolute folder on the machine, which holds a folder for each job. No folder above it may be named
    `UEFITool`, because warnings are matched to the tree by that name, and its name holds only letters, digits
    and `_ . / : \ -`.
  - `copy`: a command that reads a tar on its input and unpacks it into `@@workspace@@`, emptied first.
  - `run`: a command that runs `@@script@@` on the machine and passes its output on. Only the connection notices a
    machine that froze: give ssh `ServerAliveInterval` and `ServerAliveCountMax` for `run` and `copy`.
  - `up`, `start` and `stop`, all optional: a command that ends with 0 when the machine runs, and commands that
    start and stop it (both or none).
  - `host`, optional: machines with the same one take turns, such as two systems in one virtual machine.
  - `values`: the placeholders of the jobs' steps on this machine.
  - The commands run on this computer and are lists of words. A word that starts with `~/` is a path in the
    home folder here.
- **jobs**, by their keys in `main.yml`, and `s390x_system`: `machine`; `values`, which win over the machine's;
  `env`, variables for the job's steps, whose values may name the shell's own (`$PATH`, `$env:PATH`).
- **Placeholders:** `@@workspace@@` (the job's folder) and `@@script@@` are given. The jobs need:
  - `build_release_macos`: `@@qt@@`, the static universal Qt 6.8.6 that CI unpacks to `/opt`.
  - `build_release_windows_32`: `@@qt5@@`, the static Qt 5.6.3 for x86 and MSVC 2017, and `@@vcvars32@@`, the
    `vcvars32.bat` of the Visual Studio that has the v141_xp toolset.
  - `build_release_windows_64`: `@@qt@@`, the static Qt 6.12.1 for x64 and MSVC 2022.
  - `build_release_linux_tools`: `@@x64_emulator@@`, `qemu-x86_64` on a machine with another processor, and an
    empty text on one for x64.
- **What the machines need** is what CI's setup steps install, which the copies leave out:
  - Ubuntu 22.04 for `build_release_linux`, `build_test_linux_meson` and `build_test_linux_fuzzer`, with Ninja and
    clang.
  - Ubuntu 24.04 for `build_release_linux_s390x`, with the s390x cross compiler, QEMU in user mode and Qt for
    s390x. `unit --only s390x` also needs Ninja and Python there.
  - Alpine Linux 3.25 for `build_release_linux_tools`, with bash. A folder with its root file system is enough,
    entered with `chroot`, with `/dev` and `/proc` mounted there. The libraries that CI's containers have in
    `/sysroot` go into `/sysroot-x86_64` and `/sysroot-s390x`.
  - FreeBSD 14 with bash, CMake and qt6-base.
  - Windows with Visual Studio 2022 or its Build Tools and the v141_xp toolset, CMake, and both static Qts. For
    MinGW: Qt 6.5.0 for MinGW and its compiler, put on `PATH` through `env`.
  - macOS with Xcode's tools and the static Qt.
  - `s390x_system`, which isn't one of CI's: a big-endian Linux with CMake, Ninja and Qt 6.
- **Trying a fix there:** the folder of a job stays as a ready build, with the sources in `UEFITool/` and the
  tests' build in `build/tests/` (Windows) or `build-tests/`: copy one changed file into it, build there, and run
  the one test with `-tc=NAME*`. The next run empties the folder.
- **Several at once:** one machine of each host runs, side by side; `--parallel N` runs fewer. `s390x_system` takes
  some hours, as it builds and tests under emulation, the others minutes.
- **Warnings:** an entry of `ALLOWED` in `platforms.py` names the jobs, the path in the tree, the flag or code of
  the warning, and why it stays. A warning without a place has the path `''` and its kind as the key
  (`ld: ignoring duplicate libraries`).
- **CI changes:** `selftest` fails and the job doesn't run until `platforms.py` has the new steps and the
  fingerprint that `harness.py platforms --fingerprints` prints, in the same commit. A new job goes there too, or
  into `SERVICE_JOBS` when it needs a token of CI. Try a job with a container in that container.
- **Programs to hand out:** those of `build_release_macos` are neither stripped nor signed, and lack the licenses,
  as the copy leaves out what CI does last.
- **Windows:**
  - A source that needs `windows.h` includes it before our headers and defines `NOMINMAX` first. Both sides define
    `min`, `max` and some types, which only MSVC refuses.
  - A file that tests compare byte for byte gets `eol=lf` or `-text` in `.gitattributes`: a checkout there changes
    the line ends.
  - PowerShell 5.1 reads a script without a byte order mark in the code page of the system, takes typographic
    quotes for quotes, and runs no script of several lines from its input: send files.
  - A build with `--parallel` and no number starts everything at once, which 8 GB of memory don't hold.
  - `ssh -tt` gives a real console, a run without it a pipe: what a program shows can differ. No file can be called
    `con` with any ending, and nothing is unreadable by its permissions.
- **Linux** shows how a program ends without memory (`RLIMIT_AS`), which macOS ignores. The static tools are linked
  with musl: a "static" program with glibc still loads parts of it with `dlopen`, whatever `file` and `ldd` say.
- **Virtual machines:** shut them down before a reboot of this computer, or a lock can stay next to the disk. A
  copy on another computer announces the same name on the network: give each a name of its own.

For example, with made-up machines:

```json
{
  "machines": {
    "linux-vm": {
      "shell": "bash", "dir": "/var/tmp/platforms",
      "run": ["ssh", "-o", "ServerAliveInterval=30", "-o", "ServerAliveCountMax=4", "linux-vm",
              "bash --noprofile --norc @@script@@"],
      "copy": ["ssh", "-o", "ServerAliveInterval=30", "-o", "ServerAliveCountMax=4", "linux-vm",
               "rm -rf @@workspace@@ && mkdir -p @@workspace@@ && tar -x -f - -C @@workspace@@"]
    },
    "windows-vm": {
      "shell": "powershell", "dir": "C:/p",
      "run": ["ssh", "windows-vm", "powershell -NoProfile -ExecutionPolicy Bypass -File @@script@@"],
      "copy": ["ssh", "windows-vm",
               "rm -r -fo -ea 0 @@workspace@@; mkdir -fo @@workspace@@ > $null; tar -x -f - -C @@workspace@@"],
      "up": ["ssh", "-o", "ConnectTimeout=5", "windows-vm", "exit"],
      "start": ["~/vms/windows.py", "start"],
      "stop": ["~/vms/windows.py", "stop"]
    }
  },
  "jobs": {
    "build_release_linux_s390x": {"machine": "linux-vm"},
    "build_test_windows_mingw": {
      "machine": "windows-vm",
      "env": {"PATH": "C:/Qt/Tools/mingw1120_64/bin;C:/Qt/6.5.0/mingw_64/bin;$env:PATH"}
    },
    "build_release_windows_32": {
      "machine": "windows-vm",
      "values": {"qt5": "C:/qt/qt-5.6.3-static-x86-msvc2017",
                 "vcvars32": "C:/BuildTools/VC/Auxiliary/Build/vcvars32.bat"}
    }
  }
}
```
