# Audits, triage and timing

Read this when lint or an audit reports something you don't know, when a tool crashes, and before timing a change.

## Audits and static analysis

- **Code:** the docstring of `scripts/lint.py` names each rule of `harness.py lint` and its reason. Our C code
  (`common/crypto`, `bounds_safety.h`) gets the line and format checks only.
  - **Shape:** changed C++ lines are checked against the rules for readable code in `AGENTS.md`
    (`scripts/shape.py`). clang-tidy checks numbers, parameters and levels, with the compile commands of the first
    of the `root`, `plain`, `qt` and `fuzz` builds that compiles the source. One that none of them knows is a
    finding.
  - A "hint" line, about code more than 4 levels deep, isn't a finding. Levels count from the function body, which
    is level 1, and `case X: {` is a level of its own: leave each case early.
  - `lint --no-shape` is for a commit that only moves code, and for checking a whole branch with older commits.
- **Info texts and messages:** `harness.py audit` reads every qt and brute-force baseline and flags format
  leftovers, hex and decimal values that disagree, stray spaces, `0x` numbers, empty info lines and words not in
  the dictionary (`anomalies.txt` and `words.txt` in its out dir). It sees a new line only after `record`.
- **Labels of info lines** are words with one capital letter at the start, and acronyms in capitals: "Number of
  entries", "Region ID", "KM SVN", not a specification's KmSvn. A label has no contraction and no comma, as the
  text behind a comma reads as a second label. A name with a spelling of its own, such as GbE, goes into
  `LABEL_NAMES` of `info_audit.py`, a new acronym into `ACRONYMS`.
- **Length of info lines:** at most 60 characters. `ItemInfo` breaks lists, flags, results and phrases by itself;
  details go on lines of their own below, indented by two spaces. A hash or key alone on its line and hex dumps may
  be longer, and so may a text read from the image, whose label goes into `IMAGE_TEXTS` of `info_audit.py`.
- **Analyzer and spelling:** after `harness.py build --only root`, `harness.py analyze` runs clang's static
  analyzer on the project's own sources, and codespell when it is installed. The analyzer also reports paths that
  earlier checks rule out.
- **Warnings:** fix a warning where it is, also in vendored code (keep the change small).

## Command-line tools

- `harness.py cli` runs UEFIExtract and UEFIBuild of the root and Meson builds (`--builds root,meson` asks for
  both). No other suite looks at their arguments, texts and exit codes, so run it after changing one, and add a
  case. Read the usage it prints, too.
  - Everything that a usage text names needs a run that succeeds, and every exit code of UEFIBuild a run that ends
    with it. `scripts/usagewords.py` reads them from the text: if the form of a usage changes, its patterns follow.
  - A new option needs a success case that only the option's own path can pass (for UEFIExtract's `-p`, a pattern
    found only in decompressed data), and a failure case for each refusal, which checks the reason too.
  - Every text file a program reads gets a case with Windows line ends and one with a UTF-8 mark in front: a `\r`
    left in a line finds nothing, without an error.
  - Every program gets a case with a path of more than 260 letters. A manifest that allows long paths does nothing
    until the user also sets a registry value.
- **On Windows** `harness.py` doesn't start, so `cli` never runs there. Before a release, try there by hand what
  only Windows shows: names with letters of other languages, long paths with the registry value off, line ends, and
  the output in a console window.
- `UEFIExtract image find all PATTERN` finds something exactly when `-p PATTERN` finds it in some item, also a
  match that crosses two sections in decompressed data. Keep it so when you change one of them.
- The scopes `header` and `body` count only the headers of volumes, files, sections, regions, images and capsules.
  Otherwise each new parser would move matches from `body` to `header`, and scripts would lose them. A
  parser that adds an item type for an outer container adds it to `hasFirmwareHeader`.
- **What UEFIExtract writes** has no baselines. Before a change that can touch reports, dumps or lists of GUIDs,
  save the old programs with `harness.py copy-programs DIR --only root`. After it, `harness.py extract-compare DIR`
  names each file that is new, gone or different, in every 40th image without `--every N`. Never run UEFIExtract on
  the corpus by hand: it follows a link to its image and writes next to the real file, so copy the image first.
- **Trees in UTEF:** `harness.py utef-check` holds what `UEFIExtract IMAGE utef` writes against the schema and the
  rules on items that a schema can't say (`scripts/uteftree.py`). Run it after a change to `common/utef/`, to the
  tree or to a parser that splits an item; it takes every 40th image without `--every N`. A new rule of
  `common/utef/utef.md` on items goes into that script, with a test that breaks it. The script must not be stricter
  than the text.

## Warnings about what is missing

A warning that nothing protects something is wrong as soon as one check is unknown to the parser:
- **Wording:** "no known signature covers", never "no signature covers". "Invalid" is only for a signature that
  opens to another hash: one that no known key opens isn't verified.
- **Who could cover it?** Search all unpacked data for hashes of the range, and look at the unknown files next
  to the table, before the warning lands.
- **Tally it by what it names** (`harness.py tally WORK 'REGEX'` before recording), with the names of
  `guids.csv`, and look at each group of hits. One can be a fault of older code, such as a parser that records no
  places for its hashes.
- **Compare it** with an independent count over the baselines, image by image. Unit tests pass while an
  exception is missing that only real images have, such as files of default variables.
- **After a change that finds more hashes,** list the images whose IMG-009, IMG-012 or IMG-014 changed: the first
  valid hash in an image switches these warnings on for all its other volumes. They are right, but tell the user.

**A new text about a verdict:** before recording, print for each changed image the records that lead to it, and
compare them with the text: "invalid signature" can turn out to be a wrong hash between two valid signatures.

**A rewording:** search all tests for each phrase of the new text first. A test that counts messages by a part
of their text also counts another message that now has the same words.

## Triage

- **"crashed (signal 5)"** in `check` or a suite is a trap, not a signal from the parser: a failed libc++
  hardening check or a `-fbounds-safety` check, at an optimized frame and without a message.
  - Hardening: rebuild with `_LIBCPP_HARDENING_MODE_DEBUG` to get the failed assertion printed.
  - Bounds: build the C file with `-fbounds-safety -O0` and a driver without the flag; lldb then stops with
    "Bounds check failed: ..." at the line.
- **A fault of a big-endian host only:** put `__builtin_bswap32` behind the suspected read. It fails on this
  host with the same counts then.

## Timing

Time on a quiet machine: a build or a fuzzing campaign next to it makes the numbers meaningless. `check` runs
backends side by side, so its times can't show a slowdown of 10 to 20%.

- **One backend:** `harness.py time --set corpus --backend qt` runs it twice. The second run counts, as the first
  warms the file cache.
- **Against the commit before:** `harness.py time-compare REF [--largest N] [--brute-force]` lists the images whose
  time or peak memory grew the most. A new per-offset check needs this view: a total hides it. Without REF it lists
  the slowest images. The whole corpus takes hours, so give `--filter` or `--largest`. The sources may change while
  it runs; the builds may not.
- **Worst cases:** `harness.py worst-case [REGEX]` times each worst case of `make_crafted.py` with its peak
  memory, and gives the ratios for cases made at two sizes, which must stay near the size ratio. Time is not
  the only cost: an item costs about 4 KB in the tree, and nested sections copy their bytes up to the nesting
  limit, so data that makes an item every few bytes takes gigabytes in linear time.
- **Where the time goes:** `sample PID 5` on the slowest image's run, started from a Python script. Measure a
  guessed fix before keeping it.
