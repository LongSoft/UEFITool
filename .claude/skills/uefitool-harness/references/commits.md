# Commits, landing and the scripts themselves

Read this before splitting work into commits, rewriting a branch, landing it, or changing a script of a skill.

- **One commit per fix.** `harness.py commit MESSAGE FILE...` keeps the other changes aside while it checks and
  commits these files, and brings them back.
- **The commit command** is `git commit -F MESSAGE`, or the one that `UEFITOOL_COMMIT_CMD` names, which gets the
  message file as its last argument. Use the local one when the user has set it up.
- **Name the files you add,** never `git add -A`: it takes along what programs left in the checkout.
- **AGENTS.md** says what each part does, and `builder.md` what each part of the builder does. Read the section of
  the part you changed: nothing else checks it.
- **What this computer can't show** is tried before the commit:
  - code inside of `_WIN32`: `platforms --tree --only build_release_windows_32`;
  - code or tests that read or write numbers of an image: `unit --only s390x`. `++` on such a field compiles
    everywhere but on a big-endian host.

## Messages

- An imperative title, an empty line, then prose: what went wrong, on which input, and what the code does now.
  `commit` and `commit-plan` refuse lines over 72 characters. No `Co-Authored-By` or other Claude line.
- Write it from the staged diff (`git diff --cached --stat`, the functions it adds), not from memory, which leaves
  out half of it.
- Check each claim about old or new behavior, each "because", and each sentence about a specification against real
  output or the text, or leave it out. A cause is proven by taking the fix out again and seeing the fault come
  back, in a clean build.
- A preparatory commit names the work after it only relatively ("a later change").

## Splitting a file into commits

- `harness.py hunks FILE` lists the unstaged hunks, cut at every unchanged line. `harness.py stage FILE [N...]
  [--func RX] [--text RX] [--not-text RX] [--count N]` stages the chosen ones. With `--count`, a selector that
  matches more or less than you meant stops.
- When one hunk holds two fixes, write the in-between version of the file elsewhere and stage it with
  `stage FILE --from PATH`.
- Never split with `git apply --cached --unidiff-zero`: once a hunk is left out, it puts the others in wrong
  places without an error.
- Every commit must compile on its own: `harness.py compile-staged` tries the staged sources with the plain and Qt
  builds' flags. A staged header stands for the sources that include it. The sources of the programs are mostly in
  the root build only: give `--builds plain,root`. For the GUI also run `build --only gui-qt5`, as an include that
  lands inside of a Qt 6 condition fails only there.
- The unit tests and lint see the whole working tree, not the staged part. To test one part alone, commit it in a
  worktree of its own, or use `commit MESSAGE FILE...`.
- `harness.py snapshot-at index [NAME...]`, after staging, or `snapshot-at REF` shows what an intermediate commit
  parses, against the qt baselines of a set (`--set`, `--filter`). Review with `changes`.

## Many commits at once

`harness.py commit-plan PLAN.json` stages, compiles and commits each commit of a plan in turn, and stops at the
first problem. "file" and "compile" paths are relative to the repository, "message" and "from" paths to the plan:

```json
{"commits": [{"message": "01.txt",
              "stage": [{"file": "common/formats/uefi/uefi_depex.cpp", "func": "parseDepexSectionBody",
                         "count": 2},
                        {"file": "common/formats/uefi/uefi_depex.h", "from": "01/uefi_depex.h"},
                        {"file": "common/old.cpp", "delete": true}],
              "compile": ["common/formats/uefi/uefi_depex.cpp"]}]}
```

- `--simulate` stages and compiles every commit on top of the one before without committing: run it before the real
  run. `--dry-run` does so with the next commit only, `--first N` resumes and `--last N` stops after commit N.
- `"compile"` lists what to compile in place of the staged sources, for those that no build has.
- A plan starts from a clean index: after `git rm`, `git mv` or a stopped plan, run `git reset -q`.
- It only compiles. Run lint, the unit tests and the long check once over the end state first, and look at the
  lines that two of the commits change: a long one that a later commit fixes stops the series halfway.
- The end state says nothing about the commits in the middle, such as a helper used before the commit that brings
  it. After the run, build each commit in a worktree with a builds folder of its own and run its unit tests.
- **"from" versions:** when more than two commits change a file, write the version of the file for each of them.
  Selectors pick the wrong hunks once changes stand next to each other. Begin with the last commit, and take out
  the change of one commit at a time.
  - One made from an older base takes out what was committed since, without a word.
  - A late fix goes into the "from" version of its commit too. Without it `--simulate` passes, as a later commit
    brings the whole file.
- Every run prints each commit's diffstat: check the message against it.

**Several finished steps in one tree:** freeze each before the next one comes in. Copy the index file, then run
`git add` and `git write-tree` with `GIT_INDEX_FILE` set to the copy; `git read-tree TREE` brings the step back for
its commit. Only the last step needs the check. At the end, compare every changed file with the finished tree.

**Two trees that changed the same files** are brought together with `git merge-file` and the common commit in the
middle, never by copying one over the other: that loses what only one side has.

## Moving code between files

A move changes no behavior: lint it with `--no-shape`, commit it with `commit --move`, and prove it with a check
that changes nothing.
- Grep every moved name in `common/`, `tests/` and the programs, and give each user the new include itself, never
  one through a header that is going away. Build `fuzz` too: its targets see what `tests/fuzz/fuzz_common.h`
  includes.
- Helpers that only the moved code calls move with it. Test helpers that another test file still calls go to
  `tests/unit/image_helpers`, with default arguments only in the declaration.
- A new virtual of `ParserContext` needs both stand-ins, in `parsercontext_tests.cpp` and `formats_tests.cpp`.
- Helper types become `struct CamelCase`; layouts read from images stay in the packed block. A member named like a
  parameter hides it, which MSVC warns about (C4458).
- A file-scope initializer that copies a moved global depends on the order in which files are initialized.
- Update the source lists (`common/sources.cmake`, `common/meson.build`, `UEFITool/uefitool.pro`,
  `tests/CMakeLists.txt` and the tools' own), the include guard and the test suite's name. Message rows move to the
  format's `.md`. Search every `.md` and the tests of the skills for the old names, and run `harness.py selftest`.
- A merged file keeps every copyright line of the code moved into it.
- Twins of the moved code elsewhere are merged in a commit of their own after the move.

**Reshaping** moved code to the rules of AGENTS.md is a commit of its own after the move. Read the whole old
function first, list its info lines, messages and special values in order, and check the new one against that list.
Compare each early return with the old condition. A branch no image reaches gets a test that passes on the move
too. Run `lint --base <the commit before the move>`. Old bugs found on the way go into commits after it.

## Releases and repository scripts

- **Version:** `version.h` names the next release, and `python3 version.py bump [major|minor|patch]` raises it.
  Only when the version is released, `version.py release` adds it, dated today, to the AppStream metadata. Never
  edit either by hand. `version.py check` fails when the metadata lists a newer release than `version.h`.
- **GUID names:** `python3 guids.py` adds what is new in the list of the LVFS to `common/guids.csv`, for every
  release, in a commit for the list alone. It keeps the names that are there: read the new ones it prints.
  - `check` shows nothing for this file, as the baselines are made without it. Compare what the plain build's
    `uefitool_snapshot` prints with `--guids OLD` and `--guids NEW`, on images that hold such GUIDs: only a name of
    the same GUID may differ. Then run `gui-check` with a new `root` build.
- **A script that downloads** names itself with a generic client name: some servers refuse Python's own.
- **Steps of a workflow** (`main.yml`) can be tried as they are written: give a `run` block to `bash -eo pipefail`
  in a copy of a build folder.
- **New Python scripts** in the repository follow `version.py`: a shebang, a docstring saying what the script does
  and how to run it, no copyright header.

## The skill's own scripts

Skill text is for every contributor: write it without the paths of one machine and without what only one corpus
holds. The hash of an image names it as well as its file name does.

`harness.py selftest` runs the unit tests of every skill's scripts (`<skill>/tests/test_*.py`, synthetic data
only). Run it after changing any of them, and add a test for what you changed. Its last lines name what the skipped
tests lack. One class runs as `python3 -I tests/test_x.py Class`.
- A check that matches nothing, or can't run, fails: one that passes in silence looks like a result.
- A finding of a script says what was done, what came of it, and what was expected.
- A lint finding that looks wrong is reproduced in `test_lint.py`, and the lint is fixed, never the code bent
  around it. Try a new or tighter rule on the whole tree, and on the commit before its fix.
- Resolve paths before you compare them: `/tmp` is `/private/tmp` on macOS.
- A program that a test ends early gets SIGKILL: after `os.abort()` some systems show the user a crash each time.
- A script that imports a script and then writes it sets `sys.dont_write_bytecode` first, or the next run takes the
  compiled old one for current.
- Never name a script like a module of Python: `dis.py` hides the real one from everything in its folder.
- A folder of a test has a made-up name that doesn't look like a home folder.

**An agent's sandbox** may refuse writes under the builds folder and under `.claude/skills`. It also refuses the
semaphores of a process pool: give a new one the fallback to one process that `snapread.scan` has, and use a thread
pool for work that runs other programs. `diff` can't read its standard input there: give it files, and treat an
exit status above 1 as an error.

**A changed page** is tested like code. One fresh agent answers tasks that somebody would have from the old page
and another one from the new page, with file and line for each step, and "own idea" where no page helped. The
second one also compares every command, option, file and function named with the sources.
`harness.py rewrap PAGE.md` wraps paragraphs with a new line that is too long.

## Landing a branch

1. `harness.py lint --base REF --no-shape` and `format --base REF --check` first, REF being the commit the branch
   lands on. Without `--base` they see only the last change.
2. `harness.py land --base REF`, in a checkout without changes. It runs what every change needs, up to the complete
   suites, and moves no branch. After "BUILDS DONE" the sources may change again, but no build may run, no baseline
   may be recorded, and no script of the skill may change before the end. Wait for its exit and its READY TO LAND
   line; never grep its log for "failed", as the WebAssembly line reads "0 failed".
3. Move the branch with a fast-forward, when the user said so. Its commits need their final author before a push.

**What passed isn't run again:** `check` of whole sets, `ctest` and `compare` remember the sources, images and
baselines they passed on, so a stopped landing goes on where it was. `--again` runs a step all the same: after a
fix to a script that overlooked failures, with a new compiler or Qt, or when a result looks like chance. Land once
per round of work, not once per commit.

**Recording after a check made in another folder:** `record --from-check` wants the programs that the check ran, or
current ones. Commit, build `plain` and `qt`, run `check --names` on the changed images, and record from that.

**Onto a new commit of the remote:** try every commit in memory first, with `git merge-tree --write-tree
--merge-base=C^ NEW C`, which lists the conflicts and touches nothing. Then replay on a temporary branch, in a
worktree of its own (`git worktree add --no-track`), and compare the messages, the `git patch-id` of each pair, and
both tips, whose difference must be the remote's commit alone.
- Move the branch with `git reset --keep`, in the worktree that has it checked out (`git worktree list`).
- Run the unit tests, `version.py check` and `guids.py check` on the result: a commit that the remote has in
  another form leaves lines at other places, which no conflict shows. Compare what each job of `main.yml` builds
  with what it packs, as a job can lack the branch's new program without a conflict.

**Merging instead:** resolve and `git add` the files (`git merge --abort` refuses before that). When the merge
changes jobs in `main.yml`, `selftest` fails until their copies in `platforms.py` follow (`setup.md`, Platforms).

**Hashes:** a rewrite gives every later commit a new hash. `.git-blame-ignore-revs` names commits: search the
tracked files for hashes before and after it, and map the ones quoted elsewhere, such as in the crafted README.
