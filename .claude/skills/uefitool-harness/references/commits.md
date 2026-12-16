# Commits, landing and the scripts themselves

Read this before splitting work into commits, rewriting a branch, landing it, or changing a script of a skill.

- **One commit per fix.** When several fixes share files, split them by hunks:
  - `harness.py hunks FILE` lists the unstaged hunks, cut at every unchanged line (`-U0`), so neighbouring
    fixes are separate hunks.
  - `harness.py stage FILE [N...] [--func RX] [--text RX] [--not-text RX] [--count N]` stages the chosen hunks
    straight into the index. Give `--count` so a selector that matches more or less than you meant stops.
  - When one hunk holds two fixes, write the in-between version of the file elsewhere and stage it with
    `stage FILE --from PATH`.
  - `harness.py compile-staged` compiles the staged version of the staged sources, from an export of the index,
    with the plain and Qt builds' flags; a staged header stands for the sources that include it. Every commit
    must compile on its own.
  - UEFIExtract and UEFIFind sources are only in the root and Meson builds, and the plain and Qt builds skip
    them without a word: give `--builds plain,root` when a commit touches them. The same goes for the GUI
    (`UEFITool/`): `--builds root`, and `build --only gui-qt5` for its qmake and Qt 5 build.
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
  - Every run prints each commit's own diffstat: check the message against it.
  - A plan that stages a file whole and stages it again in a later commit is refused: the whole file would
    carry the later change into the earlier commit, and compiling can't tell. Give the earlier commit an
    in-between version with `"from"`, which works for files new in that commit too.
  - Give every commit its own `"from"` version of a file that more than two commits touch: text and function
    selectors written early grab later hunks once neighbouring changes merge into one hunk. Write the versions
    from the last back, undoing one commit's change at a time in a scratch copy, by removing named blocks.
    `commit-plan` warns when a `"from"` version adds lines the working tree lacks, the sign of a version
    written before another change.
- **The next step while a long one runs:** freeze the finished step as a Git tree and go on. Copy the index file,
  then run `git add` and `git write-tree` with `GIT_INDEX_FILE` set to the copy; `git read-tree TREE` brings the
  step back for its commit. One comparison of the last step covers those below it.
- **Output of an intermediate commit:** compiling proves little about what a commit parses.
  `harness.py snapshot-at index [NAME...]`, after staging it, or `snapshot-at REF` builds the snapshot tool
  from those sources in a scratch build (`~/UEFITool-builds/at`, seconds when little changed) and checks it
  against the qt baselines over a set (`--set`, `--filter`); review with `changes`.
- **The commit command:** `git commit -F <message>`, or the command `UEFITOOL_COMMIT_CMD` names, which gets the
  message file as its last argument. Use the local command when the user has set one up.
- **No attribution:** no `Co-Authored-By` or other Claude line.
- **Publishing:** push or open a pull request only when the user asks.
- **Message:** an imperative title, then prose wrapped at about 72 columns: what went wrong, on which input,
  and what the code does now. Write it from the staged diff (`git diff --cached --stat`, the functions it
  adds), not from memory of the work: messages drafted from memory left out half of what their commits held.
  Before each claim of what the parser does, read the new crafted image's snapshot and one corpus diff per
  kind of change: messages drafted from a review's wording claimed what the snapshots disproved.
- **Hashes in the repository:** `.git-blame-ignore-revs` names commits. Search the tracked files for hashes before
  and after any rewrite.
- **Hashes outside the repository:** a reword gives every later commit a new hash; map the ones quoted outside
  the repository, such as the crafted README's, to the new commits.
- **File modes:** keep them as they are.

## Releases and repository scripts

- **Version:** `version.h` names the next release. `python3 version.py bump [major|minor|patch]` raises that part
  of it, the minor one by default. Only when the version is released, `version.py release` adds it, dated today,
  at the top of the AppStream metadata's releases. `version.py check`, which every suite runs, fails when the
  metadata lists a newer release than `version.h`. Never edit either by hand.
- **New Python scripts** in the repository follow `version.py` and `tests/*.py`: a shebang, a docstring saying
  what the script does and how to run it, no copyright header.

## The skill's own scripts

Skill text is for every contributor: write it without the paths of one machine and without what only one corpus
holds. An agent's sandbox may refuse writes under the builds folder (`build`, `check`, `record`, `ctest`,
`commit-plan`, and `--against`, whose diffs go to the work dir) and under `.claude/skills`; run those where
they can write.

`harness.py selftest` runs the unit tests of every skill's scripts (`<skill>/tests/test_*.py`, synthetic data
only, no corpus needed). Run it after changing any of them, and add a test for what you changed.

A process pool fails in an agent's sandbox, which refuses its semaphores: give a new one the fallback to one
process that `snapread.scan` has, and use a thread pool for work that runs other programs. In the sandbox,
`diff` can't read its standard input either: give it files, and treat an exit status above 1 as an error.

## Landing a branch

1. `harness.py lint --base REF --no-shape` and `format --base REF --check` first, REF being the commit the branch
   lands on. Without `--base` they see only the last change, and a table changed over several commits can come out
   crooked.
2. `harness.py land --base REF [--compare REF]` runs everything: the audit, all builds, the unit tests in
   WebAssembly, the whole check, the complete suites with Qt 6, Qt 5 and the sanitizers, the tools and the
   comparison in UEFIFind's mode. It moves no branch. After "BUILDS DONE" the sources may change again.
3. Move the branch with a fast-forward, when the user said so.

**Onto a new commit of the remote:** try every commit in memory first, with `git merge-tree --write-tree
--merge-base=C^ NEW C`, which lists the conflicts and touches nothing. Then replay on a temporary branch and
compare it: the messages, the `git patch-id` of each pair, and the difference of both tips, which must be the
remote's commit alone. The same comparison proves that dropping a commit took nothing else along.

## More about messages

- Every claim about old behavior, and every "because", is checked against real output or left out.
- `harness.py commit` refuses lines over 72 characters. Let a script wrap them.
- New files need `git add -N` before `lint` and `format` see them. Name the new paths only.
