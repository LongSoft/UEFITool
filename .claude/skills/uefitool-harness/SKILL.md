---
name: uefitool-harness
description: Build, check and commit UEFITool parser changes with the local regression harness (snapshot baselines over the firmware corpus, tree invariant checks, Qt model tests, sanitizer runs, coverage, info text audits, a code lint for casts, unaligned reads and long lines, clang-format on changed lines). Use it for any change to common/ (FfsParser, NVRAM, ME, FIT, AMD parsers, TreeModel, the formats in common/formats), for reviewing snapshot differences, for re-recording baselines, for crafted test images, for splitting a working tree into commits, for checking what an intermediate commit or an older parser makes of an image, for timing a change and its worst cases, for brute-force detectors and GUI changes, and before every UEFITool commit, even when the user only says "fix this parser bug" or "commit it".
---

# UEFITool regression harness

The harness compares the parser's output on a local corpus of real firmware images with recorded baselines. A
change is ready when every difference it makes is one you meant, and every suite passes. `AGENTS.md` has the
rules for the code; this page has the way a change goes, and the references have the rest.

**Read a reference when its moment comes, not before:**

| Before you... | Read |
|---|---|
| write parser code, update a bundled library or change a document | `references/code.md` |
| teach the parser a new format, probe or item type | `references/new-formats.md` |
| add a check of a hash or signature, or read a `coverage=` mark | `references/new-formats.md`, What a check records |
| try to find out what unknown data is | `references/unknown-data.md` |
| review differences, ask the baselines something, or see what UEFIFind's mode is | `references/reviewing.md` |
| change how images are built (`ffsbuilder.*`, layouts, what is refused or asked) | `references/builder.md` |
| look into a finding of a check of built images, or change or write such a check | `references/builder-checks.md` |
| touch the brute-force search | `references/brute-force.md` |
| change the GUI, or build it with another Qt | `references/gui.md` |
| make an image for a rare branch or a worst case | `references/crafted-images.md` |
| name a cause in a message, split, rewrite or land commits, or change a script of a skill | `references/commits.md` |
| change UEFIExtract, UEFIFind or the options of UEFIBuilder, time a change, or read a lint, audit or crash report you don't know | `references/audits.md` |
| set up the corpus, the builds or the machines for CI's jobs | `references/setup.md` |
| touch `pspParse*`, `parseAMDImage` or the AMD fuzz target | `references/amd-psp.md` |
| touch the ME region, FPT, BPDT or CPD parsers in `common/formats/intel/` | `references/intel-me.md` |
| touch the FIT, Boot Guard or protected ranges | `references/intel-boot-guard.md` |
| touch `nvramparser.cpp` or a store of NVRAM volumes | `references/nvram.md` |

The formats in `common/formats/` have a document of their own next to the code: read that one instead.

## Ground rules

- **One tool:** every step is a command of `scripts/harness.py`, run with `python3 -I`. `--help` lists them all.
- **No shell loops:** write anything longer than one command as a Python script that stops at the first failure.
  zsh doesn't split `$LIST` into words, a glob without a match ends the whole line, a chain with `;` goes on
  after a failed step, and `| tail` hides its exit code.
- **The corpus is private:** `~/UEFITool-corpus` (`UEFITOOL_CORPUS`) holds vendor binaries. Nothing of it is
  uploaded, committed or named in the repository. Never print serial numbers, MAC addresses or product keys
  found in it.
- **Nobody else has your corpus.** Without one, the crafted images still work (`make_crafted.py`), and the
  `firmware-samples` skill adds your own.
- **Builds** are in `~/UEFITool-builds` (`UEFITOOL_BUILDS`). Each one knows which sources it was made from, and the
  steps that judge its output refuse one of other sources. Build again instead of passing `--as-built`.
- **Long steps:** a whole check takes minutes. Start it through the agent's background mode and wait for its
  notice. Don't change or build sources while a run reads them: give the run copies of the programs with
  `harness.py copy-programs DIR`, and start it with `UEFITOOL_BUILDS=DIR` and `--as-built`. Its results lie in DIR
  too, so `changes` and `record` get the same `UEFITOOL_BUILDS`. Scripts and `common/leakedkeys.pem` aren't copied:
  leave those alone until it ends. A program built again halfway mixes two versions in one result. Copy after the
  last fix, not before it, and join a build and its run with `&&`: after a failed build, the old program passes.
  - Or write the next change in a copy of the checkout with a builds folder of its own, and bring only its files
    over afterwards. Give them new dates (`cp`, `tar xmf`): with their old ones, a build takes them for compiled.
    The number of unit tests tells whether the new ones ran.
  - **Its result:** send all output to a file and keep the exit code, `harness.py check > LOG 2>&1; echo $?`. Read
    the whole file before you note a result or commit, and never in the same call. Behind `| tail`, a run with
    findings ended with 0.
  - Builds and checks take every core. When several sessions or agents work at once, give each `--jobs`.
  - A command that takes more than a minute: look at the load first. One busy core of many is a step to split.
- **Specifications:** uefi.org and several vendors refuse scripts. Ask the user for the PDF or the passage
  instead of guessing from memory.

## The tree contract

The tree contract is checked at the end of every parse (`common/parserinvariants.cpp`), which reports each
violation as a message, so a violation changes the snapshot. `uefitool_treecheck` prints only the parse status
and the violations, for triage, the fuzz targets and the fuzzer findings. The contract:
- an item's base, offset and size match its bytes in the image;
- children lie in their parent's body, in offset order, and tile it without gaps (R2);
- no two items cover the same range (R4);
- an item whose data goes on at another place of the image (`SPLIT_ITEM_RECORD`) is the one exception: its
  children lie in the whole of its data, and the rest is also an item of its own at its place. Its data must
  match both places (R9).

Any violation is a parser bug, never a baseline to record. Fix the parser.

## The way of a change

1. **Build:** `harness.py build`. A warning fails it, as an error does.
2. **Write the test first,** and see it fail for the reason you mean. Then change the code, and run `harness.py
   unit` (seconds; `unit -- -tc='NAME*'` picks tests). Expected values come from a known answer, never from the
   function being tested.
   - A new test runs with both string types and the sanitizers: `unit --only plain,qt,san`. Only the last one sees
     a read behind the end of the test's own data. The tests of the text search are in the Qt builds only.
   - Then break the new code: `harness.py mutate FILE 'OLD=>NEW'...`. Each variant no test notices is a missing
     test, or a condition that isn't needed.
   - Last, `harness.py format` and `harness.py lint`. Its slow half (clang-format, clang-tidy) runs when the quick
     rules find nothing: run it again after a fix, or with `--all`. A test or a line changed after step 4 makes the
     long check run again. `no build compiles it` about a new source means that its build comes first.
   - Edit by hand before you format: it moves lines, and an edit by exact text misses them afterwards.
3. **Try it on real images:** `check --names IMAGE...` or `check --holds 'REGEX'` (by a line of their baselines)
   for the images the change is about, `check --quick` for a small set with every branch and kind of item. A
   fix found on the way starts this step again.
   - Count apart from the parser what the change should show, with a script, `query` or `reach`, before the long
     check: its result is compared with that number, image by image. Count over the whole corpus, not over a group
     that you looked at for another reason.
4. **Check everything:** `harness.py build && harness.py check`. It begins with lint's quick rules, the ones for
   the shape of code too, so a pass of `lint --no-shape` doesn't mean that it starts. `passed before` in its output
   is the stamp of an earlier run on the same sources, and `--again` makes a new one. It lists the changed images
   and the new ones without a baseline. It ends with 0 also when images changed, unless you give `--strict`: read
   its lines. It names labels and info lines that break the rules as well, so when you filter its output, drop only
   the lines that begin with `changed:`. The folders of a check that still runs hold a part of the images: take no
   number from them.
5. **Review every change:** `harness.py changes ~/UEFITool-builds/check-work/<set>-<backend>`.
   - An image that lost a volume or file is a regression, unless you can say why the old tree was wrong.
   - Prove the rest with rules: `--expect 'REGEX=>REPLACEMENT'` for rewritten text, `--added` and `--removed`
     for lines, `itemdiff` for items that only moved to another path.
   - Thousands of changed images: `harness.py review FOLDER` names only those where an item or message went away
     without a counterpart, or a message is new. Read all of them.
   - Compare the number of changes with the number you expected. Fewer is a bug too.
   - "Invalid" on an undamaged vendor image puts the parser under suspicion first, not the image.
   - After a change of the builder, or of a size or checksum of volumes, files or sections, also the checks of
     built images: the table in `references/builder.md` says which ones, and over which images.
6. **Record what you meant:** `harness.py record --from-check`, which takes every set and backend the last check
   changed images in.
7. **Run the suites:** `harness.py ctest`.
8. **Lint again** when anything changed since step 2: it must report nothing. A source it makes you change goes
   back to step 4.
9. **Commit,** only when the user asks: `harness.py commit MESSAGE`. It checks format and lint, builds the test
   builds `plain,qt,qt5,san,lebytes` and the GUI, and runs the unit tests first, and commits nothing when one of
   them fails.

For a commit that only moves code, `harness.py compare REF` compares what the parser at REF and the new one print,
in UEFIFind's mode too, which no baseline holds. Nothing may differ. Run it before the commit, not after it. It
ends with 1 when images changed, and takes the corpus alone: run it again with `--set crafted` and
`--set fuzzregress`. Its `--modes` are `normal`, `brute` and `find`. Runs of other sets can go side by side, and
two of one set and mode need a `--work` each. It compares the plain build, so don't build while it runs, or give it
copies.

Before a branch lands, read its whole range of commits once more, as a reviewer who asks what the author assumed in
the code and in the tests alike: no suite shows that. Then `harness.py land --base REF` runs the steps that every
change needs, so don't put a landing together by hand. **Before a release** come the ones it leaves out:
- `platforms`, and `boot-test` with every machine: one that needs a variable or a program is only `skipped`;
- the checks of built images over the whole corpus, `verify-check`, `vendor-check` and `elf-check` (`builder.md`);
- `analyze`, `unit --all` (which has `tsan`), and a fuzzing campaign for new code (the `uefitool-fuzzing` skill);
- `guids.py` and `version.py check` (`references/commits.md`).

They use every core, so run one after the other. `platforms` works on other machines and can go beside them, if
those aren't virtual machines on this one.

CI builds on systems this computer isn't: Windows with MSVC and MinGW, Linux with older compilers and Qt, FreeBSD
and big-endian s390x. Before a branch lands, `harness.py platforms` runs every CI job's build and test steps for
HEAD on the machines of a local config (`references/setup.md`, Platforms), and puts the logs in
`UEFITOOL_BUILDS/platforms/HASH/` (`HASH-tree/` with `--tree`). Run it in the middle of a long stage too: the
compilers there refuse and warn of things that no build here does. `--only JOB` runs one, `--parallel N` several
machines at once, and `--tree` the working tree in place of HEAD, for a fault that only one system shows. For the
byte order alone, `harness.py unit --only s390x` runs the unit tests of the working tree on a big-endian
processor, in seconds for one format (`references/setup.md`). Each job of `platforms` ends as one of:
- `ok`: every step passed, with no compiler warning that `ALLOWED` in `platforms.py` doesn't name;
- `failed`: a step failed, a warning outside the list came up, or the machine didn't answer;
- `changed`: CI changed the job since its steps were copied, so it didn't run: copy them again;
- `not mirrored`: CI has a job that `platforms.py` lacks;
- `skipped`: no machine runs it. That is not a pass: name the skipped jobs when you report.

## What the user decides

- **More than one way to fix it:** try one at a time, measure each alone against the same base with `check` and
  `changes`, and bring the numbers.
- **Support that only crafted images reach:** list it (`coverage --only-in crafted`), don't remove it.
- **Names and texts of the tree:** show them in the GUI before you finish (`harness.py gui IMAGE`). A name that
  reads well in a diff can still mislead in the tree.
- **Pushing and pull requests:** only when the user asks.

**A failure that doesn't repeat** has a cause all the same. Run the test 20 to 60 times under load, with a trace
after some seconds (`faulthandler.dump_traceback_later` in Python): one that hung once showed a fault of a library.

When an issue is said to be fixed, run its own commands and their obvious variants on its sample. Before writing
code for a TODO, check it against the format and the corpus: it may ask for what is settled already. Replace a
settled one by a comment with the reason.
