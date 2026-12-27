# Commits, landing and the scripts themselves

Read this before splitting work into commits, rewriting a branch, landing it, or changing a script of a skill.

- **Some of the changed files:** `harness.py commit MESSAGE FILE...` keeps the other changes aside while it checks
  and commits these, and brings them back.
- **One commit per fix.** When several fixes share files, split them by hunks:
  - `harness.py hunks FILE` lists the unstaged hunks, cut at every unchanged line (`-U0`), so neighbouring
    fixes are separate hunks.
  - `harness.py stage FILE [N...] [--func RX] [--text RX] [--not-text RX] [--count N]` stages the chosen hunks
    straight into the index. Give `--count` so a selector that matches more or less than you meant stops.
  - When one hunk holds two fixes, write the in-between version of the file elsewhere and stage it with
    `stage FILE --from PATH`.
  - The unit tests and lint see the whole working tree, not the staged part. To test one part alone, commit it
    in a worktree of its own, or bring the file to that state and use `commit MESSAGE FILE...`.
  - `harness.py compile-staged` compiles the staged version of the staged sources, from an export of the index,
    with the plain and Qt builds' flags; a staged header stands for the sources that include it. Every commit
    must compile on its own.
  - UEFIExtract and UEFIFind sources are only in the root and Meson builds, and the plain and Qt builds skip
    them without a word: give `--builds plain,root` when a commit touches them. The same goes for the GUI
    (`UEFITool/`): `--builds root`, and `build --only gui-qt5` for its qmake and Qt 5 build.
  - `commit` runs format, lint, the builds and their unit tests, but no `check`: that one comes first, by hand.
    `commit-plan` only compiles each commit, so run lint and the unit tests over the end state before it.
- **Many commits at once:** `harness.py commit-plan PLAN.json` stages, checks whitespace, compiles and commits
  each commit of a plan in turn, and stops at the first problem. The plan:
  `{"commits": [{"message": "01.txt", "stage": [{"file": "common/formats/uefi/uefi_depex.cpp", "func":
  "parseDepexSectionBody", "count": 2}, {"file": "common/formats/uefi/uefi_depex.h"}], "compile":
  ["common/formats/uefi/uefi_depex.cpp"]}]}`. "file" and "compile" paths
  are relative to the repository, "message" and "from" paths to the plan.
  - `--simulate` stages and compiles every commit on top of the one before without committing, then resets
    the index. Run it before the real run. `--dry-run` stages and compiles the next commit only, `--first N`
    resumes and `--last N` stops after commit N.
  - Before staging anything, it refuses a plan naming a file that isn't there, or an export folder it can't write
    (an agent's sandbox can refuse the builds folder).
  - `{"file": PATH, "delete": true}` stages a file's removal.
  - A plan starts from a clean index: after `git rm` or `git mv`, run `git reset -q` and name each removal with
    `"delete": true`. A stopped plan leaves its stage in the index, so reset it before the next run as well.
    `compile-staged` names the removed sources it leaves out.
  - Every run prints each commit's own diffstat: check the message against it.
  - A plan that stages a file whole and stages it again in a later commit is refused: the whole file would
    carry the later change into the earlier commit, and compiling can't tell. Give the earlier commit an
    in-between version with `"from"`, which works for files new in that commit too.
  - Give every commit its own `"from"` version of a file that more than two commits touch: text and function
    selectors written early grab later hunks once neighbouring changes merge into one hunk. Write the versions
    from the last back, undoing one commit's change at a time in a scratch copy, by removing named blocks.
    `commit-plan` warns when a `"from"` version adds lines the working tree lacks, the sign of a version
    written before another change.
- **The next step while a long one runs:** give the run copies of the programs (`copy-programs`, Long steps in
  `SKILL.md`), and go on in the checkout. A run without copies asks once, at its start, whether the build is
  current, and notices nothing that is built later. What only the copy's build shows, such as a crash or cut texts,
  can come from mixed old and new objects: prove it in a clean build first.
- **Several finished steps in one tree:** freeze each as a Git tree before the next one comes in. Copy the index
  file, then run `git add` and `git write-tree` with `GIT_INDEX_FILE` set to the copy. `git read-tree TREE` brings
  the step back for its commit. The comparison with the baselines is only needed for the last step, as it shows the
  changes of all.
- **A finished tree into a series of commits:** the points meet in shared files, such as type lists, build lists
  and tables of messages. Save the state after each point. A script then writes the tree after commit N, builds and
  tests it, commits it and goes on. Two things make the long check of the finished tree count for the last commit:
  - lint, `selftest` and the check of the commit command pass once on the finished tree, before the first commit.
    Otherwise a line that is too long stops the series after a full build;
  - at the end, every changed file is compared byte by byte with the finished tree.

  The finished tree says nothing about the commits in the middle: a line that is too long in one, and fixed by a
  later one, stops the series there. `--simulate` compiles each, but runs no lint, so look at the lines that two of
  the commits change.
- **Output of an intermediate commit:** compiling proves little about what a commit parses.
  `harness.py snapshot-at index [NAME...]`, after staging it, or `snapshot-at REF` builds the snapshot tool
  from those sources in a scratch build (`~/UEFITool-builds/at`, seconds when little changed) and checks it
  against the qt baselines over a set (`--set`, `--filter`); review with `changes`.
- **Several agents at once:** each gets a copy of a tree in which lint passes to its end, a message and a list of
  files of its own. Tell each one what CI would find later, such as `unit --only s390x` for code that reads
  numbers.
- **Did it go in?** Send the output of a commit to a file, and look at its exit code and at `git status` before you
  note it as done: behind a pipe the code is that of the last program.
- **Two trees that changed the same files** are brought together with three versions of each file
  (`git merge-file`, with the common commit in the middle), never by copying one over the other: a function that
  only one side had was gone. A script then shows for every changed file where it comes from.
- **AGENTS.md** says what each part does, and `builder.md` what each part of the builder does. Read the section of
  the part you changed: nothing else checks it.
- **The commit command:** `git commit -F <message>`, or the command `UEFITOOL_COMMIT_CMD` names, which gets the
  message file as its last argument. Use the local command when the user has set one up.
- **No attribution:** no `Co-Authored-By` or other Claude line.
- **Publishing:** push or open a pull request only when the user asks.
- **Message:** an imperative title, then prose wrapped at about 72 columns: what went wrong, on which input,
  and what the code does now. Write it from the staged diff (`git diff --cached --stat`, the functions it
  adds), not from memory of the work: messages drafted from memory left out half of what their commits held.
  Before each claim of what the parser does, read the new crafted image's snapshot and one corpus diff per
  kind of change: messages drafted from a review's wording claimed what the snapshots disproved.
  A preparatory commit names the work after it only relatively ("a later change"). Work done after a design was
  agreed is read against it line by line before the commit.
- **Hashes in the repository:** `.git-blame-ignore-revs` names commits. Search the tracked files for hashes before
  and after any rewrite.
- **Hashes outside the repository:** a reword gives every later commit a new hash; map the ones quoted outside
  the repository, such as the crafted README's, to the new commits.
- **File modes:** keep them as they are.

## Moving code between files

A move changes no behavior: lint it with `--no-shape`, commit it with `commit --move`, which does the same, and
prove it with a check that changes nothing.
- Grep every moved name in `common/`, `tests/` and the programs, and give each user the new include itself, never
  one through a header that is going away. The test helpers, the fuzz targets (`tests/fuzz/fuzz_common.h`, build
  `fuzz`) and the message tests saw whatever a shared header included: build them too.
- Statics go before their callers, and static and inline helpers that only the moved code calls move with it.
  Rename call sites with one regular expression and check the total count.
- Test helpers that another test file still calls go to `tests/unit/image_helpers`, with default arguments only
  in the declaration.
- A new virtual of `ParserContext` needs both stand-ins, in `parsercontext_tests.cpp` and `formats_tests.cpp`.
- Helper types become `struct CamelCase`; layouts read from images stay in the packed block. A member named like a
  parameter hides it, which MSVC warns about (C4458).
- A file-scope initializer that copies a moved global depends on the order files are initialized in: check it.
- Update the source lists (`common/sources.cmake`, `common/meson.build`, `UEFITool/uefitool.pro` with its line
  continuations, `tests/CMakeLists.txt` and the tools' own), the include guard and the test suite's name. Message
  rows move to the format's `.md`, and every `.md` is searched for the moved names. `cmake --build DIR -- -k 0`
  lists every error at once.
- Search the tests of the skills for the old file names as well, and run `harness.py selftest` at once: a
  fixture that writes a renamed file can write one file twice.
- Rewrap moved lines over 115 columns, and run `lint --no-shape` before the check.
- A merged file keeps every copyright line of the code moved into it.
- Search the moved constants' values and the helpers' bodies for twins elsewhere, and merge those in a commit of
  their own after the move.

## Reshaping moved code

A reshape brings moved code to the rules of AGENTS.md without changing what it does, in a commit after the move.
- Commit the move first, or keep its formatted files in a plan folder, before a script reshapes them.
- Read the whole old function first, and list its info lines, messages and special values in order; check the
  draft against that list. Compare each rewritten early return with the old condition.
- Exact replacements go before re-indenting, with runs of whitespace matched as equal. Anchor them on the last
  match: a moved file starts with declarations of the same names.
- Bind the fields of the context a body uses to local references.
- Run `lint --base <the commit before the move>`, and lint after every edit.
- Count each wording that stays in the baselines. A branch no image reaches gets a characterization test that
  passes on the move too; while the check runs, craft one image per early return.
- Old bugs found on the way go into commits of their own after the reshape.

## Releases and repository scripts

- **Version:** `version.h` names the next release. `python3 version.py bump [major|minor|patch]` raises that part
  of it, the minor one by default. Only when the version is released, `version.py release` adds it, dated today,
  at the top of the AppStream metadata's releases. `version.py check`, which every suite runs, fails when the
  metadata lists a newer release than `version.h`. Never edit either by hand.
- **GUID names:** `python3 guids.py` adds what is new in the list of the LVFS to `common/guids.csv`. It keeps the
  names that are there, so read the new ones it prints, and expect changed names in the baselines. Do it for every
  release, in a commit for the list alone. `guids.py check`, which every suite runs, fails on a line that is wrong
  or in the wrong place.
- **A script that downloads** names itself with a generic client name: some servers refuse Python's own.
- **Steps of a workflow** (`main.yml`) can be tried as they are written: give a `run` block to `bash -eo pipefail`
  in a copy of a build folder.
- **New Python scripts** in the repository follow `version.py` and `tests/*.py`: a shebang, a docstring saying
  what the script does and how to run it, no copyright header.

## The skill's own scripts

Skill text is for every contributor: write it without the paths of one machine and without what only one corpus
holds. An agent's sandbox may refuse writes under the builds folder (`build`, `check`, `record`, `ctest`,
`commit-plan`, and `--against`, whose diffs go to the work dir) and under `.claude/skills`; run those where
they can write.

`harness.py selftest` runs the unit tests of every skill's scripts (`<skill>/tests/test_*.py`, synthetic data
only, no corpus needed). Run it after changing any of them, and add a test for what you changed.
- A lint finding that looks wrong is reproduced in `test_lint.py`, and the lint is fixed, never the code bent
  around it.
- Before tightening a rule, run a loose scan of the whole tree and keep its hits as test input. Run a new rule
  once on an export of the commit before its fix, and compare the counts.
- An exemption by line pattern is tested on clang-format's other layouts of the same code too.
- Functions that read Git are tested against the empty tree. A pathspec `*` crosses slashes.
- One test class runs as `python3 -I tests/test_x.py Class`.
- A program that a test ends early gets SIGKILL. After `os.abort()` some systems show the user a crash each time.
- A script that imports a script and then writes it sets `sys.dont_write_bytecode` first, or the next run takes the
  compiled old one for current.
- A new kind of line in a log goes into the stand-in logs of the tests too.
- Never name a script like a module of Python: `dis.py` hid the real one from everything in its folder.
- A folder of a test has a made-up name. One that looks like a home folder can stop a commit command that looks for
  private paths.
- `harness.py rewrap PAGE.md` wraps the paragraphs with a new line that is too long for lint, and leaves the
  others.

**A changed page** is tested like code. Write tasks that somebody would have, without a hint at the answer. A fresh
agent answers them from the old pages and another one from the new ones, both with the file and the line for each
step, and "own idea" where no page helped. Ask the second one also to compare every command, option, file and
function that the pages name with the scripts and the sources. That finds what lint can't: advice that contradicts
itself, pointers to sections that moved, and passages that no table leads to. Text that changes no answer isn't
needed.

A process pool fails in an agent's sandbox, which refuses its semaphores: give a new one the fallback to one
process that `snapread.scan` has, and use a thread pool for work that runs other programs. In the sandbox,
`diff` can't read its standard input either: give it files, and treat an exit status above 1 as an error.

## Landing a branch

1. `harness.py lint --base REF --no-shape` and `format --base REF --check` first, REF being the commit the branch
   lands on. Without `--base` they see only the last change, and a table changed over several commits can come out
   crooked.
2. `harness.py land --base REF [--compare REF]` refuses a checkout with changes. It runs the format, lint, the
   audit, `selftest`, the builds that have tests, the unit tests in WebAssembly, the tools, the checks of the
   builder and of the window on the small sets, the comparison in UEFIFind's mode, the whole check, and last the
   complete suites with Qt 6, Qt 5, the sanitizers and `lebytes`. It moves no branch. After "BUILDS DONE" the
   sources may change again, but no build may run and no baseline may be recorded before the end. Wait for its exit
   and its READY TO LAND line; never grep its log for "failed", as the WebAssembly line reads "0 failed". A FAILED
   comparison in UEFIFind's mode lists differences to review, as `compare` does; once they are reviewed and meant,
   `land --expect 'REGEX=>REPL'` gives that comparison the rules that prove them.
3. Move the branch with a fast-forward, when the user said so.

`land` runs each step as a new process, so a script of the skill that is edited meanwhile changes what its later
steps run. Documents may change. Without `--compare` it leaves out the comparison in UEFIFind's mode and says so:
give it when `common/` changed. The branch isn't ready to be pushed before its commits have their final author.

**What passed isn't run again:** `check` of whole sets, `ctest` and `compare` remember what they passed on
(`passed.json` in the builds folder): the sources of their builds, and the images and baselines. The same step on
the same ones says when it passed and ends. So a landing that stopped goes on where it was after a review, one
right behind a check by hand repeats nothing, and one that only changes documents or skills takes minutes.
- `--again` runs a step all the same: after a fix to a script that overlooked failures, with a new compiler or
  Qt, or when a result looks like chance.
- When the comparison or the check finds something, the long suites don't start: the fix would need them again.
- Land once per round of work, not once per commit.

**Onto a new commit of the remote:** try every commit in memory first, with `git merge-tree --write-tree
--merge-base=C^ NEW C`, which lists the conflicts and touches nothing. Then replay on a temporary branch and
compare it: the messages, the `git patch-id` of each pair, and the difference of both tips, which must be the
remote's commit alone. The same comparison proves that dropping a commit took nothing else along.
- Do it in a worktree of its own (`git worktree add --no-track`, which leaves the config alone), and move the
  branch there with `git reset --keep`. `git worktree list` tells who has a branch checked out: only there can it
  be moved.
- Run the unit tests, `version.py check` and `guids.py check` on the replayed tree. A commit that the remote has in
  another form leaves lines at other places, which no conflict shows.
- A job that builds program by program merges without a conflict and then lacks the branch's new program. Compare
  what each job of `main.yml` builds with what it packs.

## More about messages

- Every claim about old behavior, and every "because", is checked against real output or left out. The same goes
  for a sentence about what a specification says or what other firmware does.
- A cause is proven by taking the fix out again and seeing the fault come back, in a clean build.
- `harness.py commit` and `commit-plan` refuse lines over 72 characters. Let a script wrap them.
- `lint`, `format` and `commit` see new files by themselves. A new source needs `harness.py build --only root`
  before lint can judge its shape.
