# Corpus, builds and backends

Read this to set the harness up, when a build is missing, before adding a build, backend or set, or to set up
the machines for CI's jobs (Platforms).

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
- **Data files the tests read:** `common/leakedkeys.pem`, the leaked-key list (only the snapshot tool's `--keys`
  takes another). Editing it changes the snapshots of the images holding its keys, so check and record it like a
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
  - `s390x` and `s390x-qt` are the unit tests on a big-endian processor, without and with Qt:
    `harness.py unit --only s390x --suites 'intel_fit*'`. They need `UEFITOOL_PLATFORMS` and its machine for
    `build_release_linux_s390x` (Platforms, below), which cross-compiles the working tree and runs the tests
    under QEMU's user mode. A machine that is off is started and stopped again when the config says how, as by
    `platforms`. For a parser `s390x` is enough while you work.
    - The machine keeps the builds of each checkout, by the name of its folder, in `DIR/s390x-NAME-kept`. The
      first one takes minutes. After that one format takes seconds, or a minute or two when a header changed
      that many sources include, and all tests of a build take some minutes.
    - A compiler warning counts as a problem, as in the CI job.
    - `all` leaves them out. They don't replace the CI job, which builds the programs too, or `s390x_system`,
      which has a kernel and a compiler of its own for the processor.
  - `tsan` is the Qt test build with ThreadSanitizer, for what the GUI does in threads. Its unit tests fail
    when two threads use the same data and one of them changes it: `build --only tsan`, then
    `unit --only tsan --as-built`. `all` leaves it out.
  - `gui-qt5` builds the GUI with qmake and Qt 5, the way the Windows release is built. To try a qmake build
    in the repository root without littering the checkout, copy the tracked files into a scratch folder
    (`git ls-files -z | rsync -a --from0 --files-from=- . SCRATCH`) and run qmake there; `CONFIG-=app_bundle`
    gives the Linux output on macOS.
  - On Windows, the same qmake build needs a Qt 5 made with that compiler. One that was unpacked instead of
    installed still holds the paths of the machine it was built on: write a `qt.conf` next to its `qmake`, and
    replace the paths in its `.pri` and `.prl` files. A Qt 6 in another folder than its own takes `qmake -qtconf
    FILE`, whose `Prefix` and `HostPrefix` name the folder.
  - A build with a newer SDK than CI's hides faults of the linker. Before a change of the macOS application's Qt
    lands, build it once with `-DCMAKE_OSX_SYSROOT=` and the SDK that the runner has.
  - Look at the names in a stripped program in a folder of its own: `atos` finds a dSYM next to it by itself.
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
- **Brute-force snapshots against the normal ones:** `changes`, `tally` and `itemdiff` take `--against qt`
  to compare a `bruteforce-nonqt` work dir with the normal baselines, which shows what the search adds. A new
  backend is recorded whole with `record --all`.

## Platforms

`harness.py platforms` runs CI's jobs on machines that a JSON file outside the repository describes, named by
`UEFITOOL_PLATFORMS`. Without one, every job is skipped. The repository holds no machine of anyone's.

- **machines**, by names of your own:
  - `shell`: `bash` or `powershell`, the shell of the jobs' steps; Windows jobs need `powershell`.
  - `dir`: an absolute folder on the machine, which holds a folder for each job. It must not lie in a folder named
    `UEFITool`, because warnings are matched to the tree by that name, and its name holds only letters, digits
    and `_ . / : \ -`, as it goes into the machine's commands unquoted.
  - `copy`: a command that reads a tar on its input and unpacks it into `@@workspace@@`, emptied first. The tar
    holds the commit's tree as `UEFITool/`, the job's script and a script for each step.
  - `run`: a command that runs `@@script@@` on the machine and passes its output on. A run waits for it as long
    as the job takes, which can be hours, so only the connection notices a machine that froze: give ssh
    `ServerAliveInterval` and `ServerAliveCountMax` for `run` and `copy`, with `-o` or in the host's entry of
    the ssh config, and it gives up on such a machine.
  - `up`, `start` and `stop`, all optional: a command that ends with 0 when the machine runs, and commands that
    start and stop it. `start` and `stop` go together. A run starts a machine whose `up` fails or is missing, and
    stops only what it started.
  - `host`, optional: machines with the same one take turns while the others run side by side, such as two
    systems in one virtual machine.
  - `values`: the placeholders of the jobs' steps on this machine.
  - The commands run on this computer and are lists of words. A word that starts with `~/` is a path in the
    home folder here.
  - A virtual machine and its copy on another computer announce the same name on the network. Give each a name of
    its own, or take the address from the virtualization software.
- **jobs**, by their keys in `main.yml`, and `s390x_system`: `machine`; `values`, which add to the machine's and
  win over them; `env`, variables for the job's steps, whose values may name the shell's own (`$PATH`,
  `$env:PATH`).
- **Placeholders:** `@@workspace@@` (the job's folder, `DIR/JOB`) and `@@script@@` are given. The jobs need:
  - `build_release_macos`: `@@qt@@`, the static universal Qt 6.8.6 that CI unpacks to `/opt`.
  - `build_release_windows_32`: `@@qt5@@`, the static Qt 5.6.3 for x86 and MSVC 2017, and `@@vcvars32@@`, the
    `vcvars32.bat` of the Visual Studio that has the v141_xp toolset.
  - `build_release_windows_64`: `@@qt@@`, the static Qt 6.12.1 for x64 and MSVC 2022.
  - `build_release_linux_tools`: `@@x64_emulator@@`, `qemu-x86_64` on a machine with another processor, and an
    empty text on one for x64.

  A placeholder without a value, or a job on a machine of another shell, stops the run before any machine
  starts, and the message names the job and the placeholder.
- **What the machines need** is what CI's setup steps install, which the copies leave out:
  - Ubuntu 22.04 for `build_release_linux`, `build_test_linux_meson` and `build_test_linux_fuzzer`: the
    packages of their `Get Qt` and `Get Deps` steps, Ninja and clang.
  - Ubuntu 24.04 for `build_release_linux_s390x`: the packages of its first step, the s390x cross compiler,
    QEMU in user mode and Qt for s390x. `unit --only s390x` also needs Ninja and Python there.
  - Alpine Linux 3.25 for `build_release_linux_tools`, with bash. A folder with its root file system is enough,
    which the machine's `run` and `copy` enter with `chroot`, with `/dev` and `/proc` mounted there. It needs the
    packages of the job's first step. CI has a container for each processor with its libraries in `/sysroot`: here
    they go into `/sysroot-x86_64` and `/sysroot-s390x` with the same command.
  - FreeBSD 14 with bash, CMake and qt6-base.
  - Windows with Visual Studio 2022 or its Build Tools and the v141_xp toolset, CMake, and both static Qts. For
    MinGW: Qt 6.5.0 for MinGW and its compiler, put on `PATH` through `env`.
  - macOS with Xcode's tools and the static Qt.
  - `s390x_system`, which isn't one of CI's: a big-endian Linux with CMake, Ninja and Qt 6.
- **Trying a fix there:** `platforms --only JOB --tree` sends the working tree, so a test that only one system
  fails is seen to fail and to pass before there is a commit. The folder of a job (`DIR/JOB`) stays as a ready
  build, with the sources in `UEFITool/` and the tests' build in `build/tests/` (Windows) or `build-tests/`: copy
  one changed file into it, build there, and run the one test with `-tc=NAME*`, which takes minutes. The next run
  of the job empties the folder.
- **Several at once:** one machine of each host runs, side by side; `--parallel N` runs fewer. A second run with
  the same config is refused, as both would use the same folders and stop each other's machines. `s390x_system` is
  the slowest by far, as it builds and tests under emulation: about an hour for the unit tests of each build, and
  some hours in all. The other jobs take minutes. Read the last line for the count of jobs,
  and the exit code.
- **Windows:**
  - Windows has PowerShell 5.1. It reads a script without a byte order mark in the code page of the system, takes
    typographic quotes for quotes, and runs no script of several lines from its input: send files.
  - A build with `--parallel` and no number starts everything at once, which 8 GB of memory don't hold. The MinGW
    job needs more than 4 GB on the disk.
  - `ssh -tt` gives a real console, a run without it a pipe: what a program shows can differ. No file can be called
    `con` with any ending, and nothing is unreadable by its permissions.
- **Linux** shows how a program ends without memory (`RLIMIT_AS`), which macOS ignores. The static tools for x64
  can be built and run on arm64 as well, with clang and `qemu-x86_64`. `chroot` into a folder with nothing but the
  program shows that it needs nothing else. `file` calls a program static that still loads parts of glibc with
  `dlopen`, so they are linked with musl.
- **Before a reboot of this computer,** shut the virtual machines down. One that was killed can leave a lock next
  to its disk that looks like another computer's.
- **Warnings:** a job fails on a compiler or linker warning that `ALLOWED` in `platforms.py` doesn't name. An
  entry names the jobs, the path in the tree, the flag or code of the warning, and why it stays. A warning
  without a place, such as a linker's or a compiler driver's, has the path `''` and its kind as the key
  (`ld: ignoring duplicate libraries`), or its flag or code when it has one. The result line gives the count of
  warnings and how many the list allows.
- **CI changes:** a job whose block in `main.yml` changed since its steps were copied doesn't run. Copy its
  steps again, and put in the fingerprint that `harness.py platforms --fingerprints` prints.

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
      "run": ["ssh", "-o", "ServerAliveInterval=30", "-o", "ServerAliveCountMax=4", "windows-vm",
              "powershell -NoProfile -ExecutionPolicy Bypass -File @@script@@"],
      "copy": ["ssh", "-o", "ServerAliveInterval=30", "-o", "ServerAliveCountMax=4", "windows-vm",
               "rm -r -fo -ea 0 @@workspace@@; mkdir -fo @@workspace@@ > $null; tar -x -f - -C @@workspace@@"],
      "up": ["ssh", "-o", "ConnectTimeout=5", "windows-vm", "exit"],
      "start": ["~/vms/windows.py", "start"],
      "stop": ["~/vms/windows.py", "stop"],
      "values": {"vcvars32": "C:/BuildTools/VC/Auxiliary/Build/vcvars32.bat"}
    }
  },
  "jobs": {
    "build_release_linux_s390x": {"machine": "linux-vm"},
    "build_release_windows_32": {
      "machine": "windows-vm",
      "values": {"qt5": "C:/qt/qt-5.6.3-static-x86-msvc2017"}
    },
    "build_test_windows_mingw": {
      "machine": "windows-vm",
      "env": {"PATH": "C:/Qt/Tools/mingw1120_64/bin;C:/Qt/6.5.0/mingw_64/bin;$env:PATH"}
    }
  }
}
```
