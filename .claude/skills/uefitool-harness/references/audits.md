# Audits, triage and timing

Read this when lint or an audit reports something you don't know, when a tool crashes, and before timing a change.

## Audits and static analysis

- **Code:** `harness.py lint` lists C-style pointer casts and conversions to string and byte array classes in every
  own source, reads through a `reinterpret_cast` to a multi-byte type that isn't packed, `?:` whose two results are
  `LittleEndianBits` fields, which MSVC refuses (C2446), fields of packed structures in headers that keep the
  host's byte order (a plain integer of two bytes or more, or a named C++ bit field), lines over 115 columns added
  since `--base` (default `HEAD`, leaving out a line whose text was already that long there), changed lines that
  clang-format would change, changed files that clang-format lays out differently on a second pass, menu access
  keys and shortcuts shared in `UEFITool/uefitool.ui`, lists of sources of the build systems that don't agree
  (`scripts/sourcelists.py`), structures a header declares outside its packing, `toLocal8Bit()` given to
  `usprintf`, unit tests outside one anonymous namespace, and message numbers used twice or not listed once (the
  docstring of `scripts/lint.py` names each rule, also those left out here). Run it before staging; it must report
  nothing. Our C code (`common/crypto`, `bounds_safety.h`) gets the line and format checks only. The line rule also
  reads Python scripts and CMake and Meson files, and a spelling rule finds a term written the way the project
  doesn't, across line breaks and comment marks: brute-force takes its dash everywhere but in the snapshot section
  header.
  - **Shape:** lint also checks changed C++ lines against the rules for readable code in `AGENTS.md`
    (`scripts/shape.py`). Numbers, parameters and levels are checked by clang-tidy, which takes each source's
    compile commands from the first of the `root`, `plain`, `qt` and `fuzz` builds that compiles it, so the
    tests are checked too. A source that none of them knows yet is a finding.
    A "hint" line, about code more than 4 levels deep, isn't a finding. Lines of tests that only moved to another
    `*_tests.cpp` keep their shape; parser code that moves is checked.
  - `lint --no-shape` is for a commit that only moves code, and for checking a whole branch with older commits.
  - Levels count from the function body, which is level 1, and `case X: {` is a level of its own: leave each
    case early. The initializers of a `static const` table are no unnamed numbers, and neither are the length of
    a field in a header, the size a `static_assert` gives a structure, and an index inside an array whose
    declaration gives its length as a number (a field behind a structure's name, or an array of the same file).
    Test cases (`*_tests.cpp`) spell out the bytes they expect and need no names; the tests' helpers do. A
    level that one of doctest's macros opens (`CHECK`, `REQUIRE`) isn't counted.
- **Info texts and messages:** `harness.py audit` reads every qt and brute-force baseline in a minute or more
  (longer next to a fuzzing campaign), reduces lines to shapes, and flags format leftovers, hex and decimal values
  that disagree, stray spaces, empty `()`, `0x` numbers, empty info lines and words not in the dictionary
  (`anomalies.txt` and `words.txt` in its out dir). Many rules are noisy, so read the anomalies by rule. It reads
  what is recorded, so a new line is only seen after `record`, and it keeps most cores busy, so not beside virtual
  machines on this computer.
- **Labels of info lines** are words with one capital letter at the start, and acronyms in capitals: "Number of
  entries", "Region ID", "Platform_ID". `audit` fails on any other label in the baselines, `check` on one that its
  brute-force runs show for the first time, and `lint` on one in an added line of `common/`. A name with a
  spelling of its own, such as GbE, goes into `LABEL_NAMES` of `info_audit.py`, a new acronym into `ACRONYMS`.
  The Security tab follows the same rule: "KM SVN", not the specification's KmSvn. A label has no
  contraction and no comma, as the text behind a comma reads as a second label.
- **Length of info lines:** at most 60 characters. `ItemInfo` breaks lists, flags, results and phrases by itself;
  details go on lines of their own below, indented by two spaces. `audit` fails on a longer line in the baselines,
  and `check` on one that its brute-force runs show for the first time. A hash or key alone on its line and hex
  dumps may be longer, and so may a text read from the image, whose label goes into `IMAGE_TEXTS` of
  `info_audit.py`.
- **Analyzer and spelling:** `harness.py build --only root` builds the GUI and tools from the repo root with
  Qt 6, exports `compile_commands.json`, and checks that the GUI still builds. Then `harness.py analyze` runs
  clang's static analyzer on the project's own sources, and codespell when it is installed, with vendored
  code skipped and the project's names (TE, FPT, ABL...) ignored. Analyzer findings can be false
  positives on paths earlier checks rule out, so read the code before changing anything.
- **Warnings:** fix a warning where it is, also in vendored code (keep the change small).
- **Command-line tools:** `harness.py cli` runs UEFIExtract and UEFIBuild of the root and Meson builds, or of the
  one that is there (`--builds root,meson` asks for both), where they must fail, on an empty volume it writes, and
  checks that each one says why on stderr. It also runs dumps by GUID, item name and section type, with and without
  `-t`, to a relative `-o`, checks the files they write and that no empty folders stay, runs searches with every
  option, whose whole output it compares, and prints each tool's usage once. The other suites don't look at the
  arguments, the texts and the exit codes of the tools, so run it after changing one, and add a case for a dump or
  usage fix. Read the usage whenever a change touches what a tool returns or accepts: nothing else checks it.
  - Every option, mode, scope, change, kind of item and answer that a usage text names needs a run that
    succeeds, and every exit code of UEFIBuild a run that ends with it. `scripts/usagewords.py` reads them from
    the text, and `cli` fails and names what has no case. If the form of a usage changes, its patterns follow.
  - A new option needs a success case that only the option's own path can pass (for UEFIExtract's `-p`, a
    pattern the image's raw bytes don't hold, found in decompressed data), and a failure case for each refusal.
    Dump cases take an optional pattern.
  - `UEFIExtract image find all PATTERN` finds something exactly when `-p PATTERN` finds it in some item, also a
    match that crosses two sections in decompressed data. Keep it so when you change one of them.
  - The scopes `header` and `body` don't follow the headers of the tree's items: only those of volumes, files,
    sections, regions, images and capsules count as headers. The header of a video BIOS table or an ACPI table
    is data of its file. Otherwise each new format parser would move matches from `body` to `header`, and scripts
    would lose them. A parser that adds an item type for an outer container adds it to `hasFirmwareHeader`.
- **What UEFIExtract writes:** no check has baselines of its reports, dumps and lists of GUIDs. Before a change
  that can touch them, save the old programs with `harness.py copy-programs DIR --only root`. After it, `harness.py
  extract-compare DIR --every 40` names each file that is new, gone or different, and the first line that differs
  in a text. Every difference has to be one the change is for. Never run UEFIExtract on the corpus by hand: it
  follows a link to its image and writes next to the real file, so copy the image first.
- **Trees in UTEF:** `harness.py utef-check` holds what `UEFIExtract IMAGE utef` writes against the schema and
  against the rules on items that a schema can't say (`scripts/uteftree.py`): offsets, places, the order of the
  items, joined data and the items that continue them. Run it after a change to `common/utef/`, to the tree or to
  a parser that splits an item, once with `--every 40` and with `--every 1` before a release. A new rule of
  `common/utef/utef.md` on items goes into that script, with a test that breaks it.

## Warnings about what is missing

A warning that nothing protects something is wrong as soon as one check is unknown to the parser:
- **Wording:** "no known signature covers", never "no signature covers".
- **Who could cover it?** Search all unpacked data for hashes of the range, and look at the unknown files next
  to the table, before the warning lands.
- **Tally it by what it names** (`harness.py tally WORK 'REGEX'` before recording), with the names of
  `guids.csv`: that shows at once whether the hits are of the right kind. Look at each group of hits. One of
  them can be a fault of older code, such as a parser that records no places for its hashes.
- **Compare it** with an independent count over the baselines, image by image. Unit tests pass while an
  exception is missing that only real images have, such as files of default variables.

**A rewording:** search all tests for each phrase of the new text first. A test that counts messages by a part
of their text also counts another message that now has the same words.

## Triage

- **"crashed (signal 5)"** in `check` or a suite is a trap, not a signal from the parser: a failed libc++
  hardening check or a `-fbounds-safety` check, at an optimized frame and without a message.
  - Hardening: rebuild with `_LIBCPP_HARDENING_MODE_DEBUG` to get the failed assertion printed. The mode is part
    of libc++'s ABI tag, so files built in different modes link fine.
  - Bounds: build the C file with `-fbounds-safety -O0` and a driver without the flag; lldb then stops with
    "Bounds check failed: ..." at the line.
- Fuzzer findings become regression images through the `uefitool-fuzzing` skill.
- **A fault of a big-endian host only:** put `__builtin_bswap32` behind the suspected read. It fails on this
  host with the same counts then.

## Timing

`harness.py time --set corpus --backend qt` runs one backend twice; the second run counts, the first warms
the file cache. Time on a quiet machine: a fuzzing campaign or a build running next to it makes the numbers
meaningless. `check` runs backends side by side, so its times can't show a slowdown of 10 to 20%.

- **Against the commit before:** `harness.py time-compare REF [--largest N] [--brute-force]` builds REF's
  snapshot tool, runs it and the plain build's one after the other image by image, and lists the images whose
  time or peak memory grew the most. A new per-offset check needs this per-image view: a total hides it.
  Without REF it times the plain build alone and lists the slowest images. Over the whole corpus it takes
  hours, so give `--filter` or `--largest`. The sources may change while it runs; the builds may not.
- **Worst cases:** `harness.py worst-case [REGEX]` times each worst case of `make_crafted.py` with its peak
  memory, and gives the ratios for cases made at two sizes, which must stay near the size ratio. Time is not
  the only cost: an item costs about 4 KB in the tree, and nested sections copy their bytes up to the nesting
  limit, so data that makes an item every few bytes takes gigabytes in linear time.
- **Where the time goes:** `sample PID 5` on the slowest image's run, started from a Python script, not a shell
  `&`. Measure a guessed fix before keeping it: one that seemed cheaper made a detector slower.
