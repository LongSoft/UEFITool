---
name: uefitool-harness
description: Build, check and commit changes of UEFITool with the local regression harness (snapshot baselines over a firmware corpus, checks of the tree and of built images, unit tests, sanitizers, window tests, lint, coverage). Use it for any change to common/, UEFITool/, UEFIExtract/ or UEFIBuild/, for reviewing snapshot differences, recording baselines, making crafted images, finding out what unknown data is, timing a change, splitting a working tree into commits, landing a branch, and before every UEFITool commit, even when the user only says "fix this parser bug" or "commit it".
---

# UEFITool regression harness

The harness compares what the parser prints for a local corpus of real firmware images with recorded baselines. A
change is ready when every difference it makes is one you meant, and every suite passes. `AGENTS.md` has the
rules for the code, this page the way a change goes, and the references the rest.

**Read a reference when its moment comes, not before:**

| Before you... | Read |
|---|---|
| write parser code, update a bundled library or change a document | `references/code.md` |
| teach the parser a new format, probe, item type, or check of a hash or signature | `references/new-formats.md` |
| try to find out what unknown data is | `references/unknown-data.md` |
| review differences or a whole branch, or ask the baselines something | `references/reviewing.md` |
| change how images are built (`ffsbuilder.*`, layouts, what is refused or asked) | `references/builder.md` |
| look into a finding of a check of built images, or change such a check | `references/builder-checks.md` |
| touch the brute-force search | `references/brute-force.md` |
| change the GUI, or build it with another Qt | `references/gui.md` |
| make an image for a rare branch or a worst case | `references/crafted-images.md` |
| split, rewrite or land commits, or change a script of a skill | `references/commits.md` |
| change UEFIExtract or UEFIBuild's options, time a change, or read a report you don't know | `references/audits.md` |
| set up the corpus, the builds or the machines for CI's jobs | `references/setup.md` |
| touch the parsers of AMD images | `references/amd-psp.md` |
| touch the ME region, FPT, BPDT or CPD | `references/intel-me.md` |
| touch the FIT, Boot Guard or protected ranges | `references/intel-boot-guard.md` |
| touch the stores of NVRAM volumes | `references/nvram.md` |

Each format in `common/formats/` also has a document of its own next to the code.

## Ground rules

- **One tool:** every step is a command of `scripts/harness.py`, run with `python3 -I`. `--help` lists them all.
- **The corpus is private:** `~/UEFITool-corpus` (`UEFITOOL_CORPUS`) holds vendor binaries. Nothing of it is
  uploaded, committed or named in the repository. Never print serial numbers, MAC addresses or product keys
  found in it. Nobody else has your corpus: without one, the crafted images still work (`make_crafted.py`), and
  the `firmware-samples` skill adds your own.
- **No shell loops:** write anything longer than one command as a Python script that stops at the first failure.
  zsh doesn't split `$LIST` into words, a glob without a match ends the line, and a chain with `;` goes on after a
  failed step.
- **Keep the exit code and the whole output:** `harness.py check > LOG 2>&1; echo $?`, and read the file before you
  note a result or commit. Behind `| tail` or before another command, a run with findings ends with 0.
- **Nothing checked is no pass:** look for `skipped`, `left out` and the number of images in the output.
- **Builds** are in `~/UEFITool-builds` (`UEFITOOL_BUILDS`). A step refuses a build of other sources. Build again
  instead of passing `--as-built`, and join a build and its run with `&&`.
- **Long steps:** start them in the background, and don't change or build sources while a run reads them. A program
  built again halfway mixes two versions in one result. Work on in one of two ways:
  - give the run copies of the programs: `harness.py copy-programs DIR`, then `UEFITOOL_BUILDS=DIR` and
    `--as-built` for the run, `changes` and `record`. Scripts and `common/leakedkeys.pem` aren't copied;
  - or write the next change in a copy of the checkout with a builds folder of its own. Files brought over from
    there need new dates (`cp`, `tar xmf`), or a build takes them for compiled.
- **Share the processors:** builds and checks take every core, so give each `--jobs` when several run. `ctest` and
  `land` have no such option: run nothing beside them. A brief for
  another agent names the number of processes, its own scripts included. Two runs of `unit` for one build disturb
  each other. With Qt, the number of assertions differs from run to run: that alone is no fault.
- **Specifications:** uefi.org and several vendors refuse scripts. Ask the user for the PDF or the passage
  instead of guessing from memory.

## The tree contract

Every parse ends with a check of the tree (`common/parserinvariants.cpp`), which reports each violation as a
message, so it changes the snapshot. `AGENTS.md` has the contract. Its rules in the messages are R2 (children tile
their parent's body), R4 (no two items cover the same range) and R9 (an item in two parts matches both places). A
violation is a parser bug, never a baseline to record. `uefitool_treecheck IMAGE` prints only the violations.

## The way of a change

The order is format, build, unit tests, lint, check. The first failure ends the round.

1. **Write the test first,** and see it fail for the reason you mean. Expected values come from a known answer,
   never from the function being tested.
2. **Change the code,** then `harness.py format`, `harness.py build` (a warning fails it) and `harness.py unit`
   (seconds; `unit -- -tc='NAME*'` picks tests).
   - A new test runs with both string types and the sanitizers: `unit --only plain,qt,san`.
   - Then break the new code: `harness.py mutate FILE 'OLD=>NEW'...`. A variant no test notices is a missing test,
     or a condition that isn't needed.
   - `harness.py lint` needs the builds `plain,qt,root,fuzz`. Its slow half runs when the quick rules find nothing,
     so run it again after a fix, or with `--all`.
3. **Try it on real images:** `check --names IMAGE...` or `check --holds 'REGEX'` (by a line of their baselines)
   for the images the change is about, `check --quick` for a small set with every branch and kind of item. Count
   over the whole corpus, apart from the parser, what the change should show (a script, `query` or `reach`), and
   compare that number with the result of the long check.
4. **Check everything:** `harness.py build && harness.py check`. It ends with 0 also when images changed, unless
   you give `--strict`: read its lines. `passed before` is the stamp of an earlier run on the same sources, and
   `--again` makes a new one. The folders of a check that still runs hold only a part of the images.
5. **Review every change:** `harness.py changes ~/UEFITool-builds/check-work/<set>-<backend>`.
   - An image that lost a volume or file is a regression, unless you can say why the old tree was wrong.
   - "Invalid" on an undamaged vendor image puts the parser under suspicion first, not the image.
   - Prove the rest with rules: `--expect 'REGEX=>REPLACEMENT'` for rewritten text, `--added` and `--removed`
     for lines, `itemdiff` for items that only moved to another path. For thousands of images, `harness.py review
     FOLDER` names those that lost an item or message, or have a new message. Read all of them.
   - Fewer changes than expected is a bug too.
   - After a change of the builder, of a size or checksum of volumes, files or sections, or of the hashes that the
     parser finds, run the checks of built images that the table in `references/builder.md` names.
6. **Record what you meant:** `harness.py record --from-check`.
7. **Run the suites:** `harness.py ctest`, and lint again when anything changed. A changed source goes back to
   step 4.
8. **Commit,** only when the user asks: `harness.py commit MESSAGE`. It checks the layout, and runs lint, the test
   builds, the GUI build and the unit tests first, and commits nothing when one of them fails.

For a commit that only moves code, run `harness.py compare REF` before the commit: what the parser at REF and the
new one print may not differ. It takes the corpus alone, so run it again with `--set crafted` and
`--set fuzzregress`. Two runs of one set and mode need a `--work` each.

## Before a branch lands

Read its whole range of commits once more, as a reviewer who asks what the author assumed in the code and in the
tests alike: no suite shows that. Then run `harness.py land --base REF`, and `harness.py platforms`.

`platforms` runs the build and test steps of every CI job for HEAD (`--tree`: for the working tree) on the machines
of the config that `UEFITOOL_PLATFORMS` names (`references/setup.md`). The compilers there refuse and warn of
things that no build here does, so run it in the middle of a long stage too. For the byte order alone,
`harness.py unit --only s390x` takes seconds. A job ends as one of:
- `ok`: every step passed, with no compiler warning that `ALLOWED` in `platforms.py` doesn't name;
- `failed`: a step failed, a warning outside the list came up, or the machine didn't answer;
- `changed`: CI changed the job since its steps were copied, so it didn't run: copy them again;
- `not mirrored`: CI has a job that `platforms.py` lacks;
- `skipped`: no machine runs it, or it needs a token that only CI has (`SERVICE_JOBS`). That is not a pass: name
  the skipped jobs when you report.

**Before a release** come the steps that `land` leaves out. They use every core, so run one after the other:
- the checks of built images over the whole corpus, `replace-check` among them, and `boot-test` with every machine;
- `utef-check --every 1`, as a fault can be in a handful of trees only;
- `verify-check`, `elf-check`, and `vendor-check` with `UEFIEMULATE` exported;
- `gui-check` on Windows and Linux too, as some faults of the window show only there;
- `analyze`, `unit --all` (which has `tsan`), and a fuzzing campaign for new code (the `uefitool-fuzzing` skill);
- `guids.py` and `version.py check` (`references/commits.md`).

## What the user decides

- **More than one way to fix it:** measure each alone against the same base with `check` and `changes`, and bring
  the numbers.
- **Support that only crafted images reach:** list it (`coverage --only-in crafted`), don't remove it.
- **Names and texts of the tree:** show them in the GUI before you finish (`harness.py gui IMAGE`). A name that
  reads well in a diff can still mislead in the tree.
- **Pushing and pull requests:** only when the user asks.

**A failure that doesn't repeat** has a cause all the same. Run the test 20 to 60 times under load, with a trace
after some seconds (`faulthandler.dump_traceback_later` in Python).

When an issue is said to be fixed, run its own commands and their obvious variants on its sample. Check a TODO
against the format and the corpus before you write code for it, as it may be settled already.
