# Checking a change and reviewing its differences

Read this before the first review of a change, and whenever a difference needs a proof. `SKILL.md` has the steps
of a change; this page has what to know at each of them.

## Before and during a check

- **An edit in several places** goes through a script that checks every anchor before it writes any file: one that
  stops halfway leaves a header changed and its source not. Anchor a block on its first and last lines, as
  `format` may have wrapped the others.
- **Rename** whole words only, outside of comments and strings, and read the hits in comments. A plain replace
  changes the same word in prose, and nobody notices.
- **Warnings:** a build shows only those of what it compiles. `build --only all --clean` shows all of them.
- **Settle labels and texts** before a long check, and run the unit tests: one that pins the old behavior belongs
  with the differences it explains.
- **`check --holds`** matches any line of a baseline, so anchor the pattern on the item line.
- **The corpus's `qt` run** also writes the model test (`corpus-modeltest-qt`) and the build log
  (`corpus-buildlog-qt`, see The build log in `builder-checks.md`), each with baselines of its own.
- **The suites:** run `ctest --full` once before a branch lands. Without it, `ctest` leaves out the corpus tests of
  the sanitizer build, which find what the others can't. Record new crafted images first, or their suites fail.

## Proving a change with rules

`harness.py changes WORKDIR` shows the counts of items, volumes and files of each image, and what it lost. The
whole diff is in `WORKDIR/diffs/NAME.diff`. Write rules in single quotes, so that the shell leaves `$`, `\` and `[`
alone.

- **Rewritten text:** `--expect 'REGEX=>REPLACEMENT'`, repeated, is applied to both lines of each changed pair, and
  the pairs that still differ are listed. Begin a rule with a fixed word: `.+` at its beginning can take more of
  one line than of the other.
- **Added or moved lines** make pairs of unrelated lines. `--added REGEX` and `--removed REGEX` drop the lines a
  change may add or remove, before `--expect` rewrites the rest. What is left has to be equal on both sides.
- **Renumbered items:** a new item changes every path behind it. `harness.py itemdiff WORKDIR` matches items by
  kind, name, base, offset and size instead. After a fix that moves items, look at `--addresses` too. `changes
  --moved` leaves out the lines that only have another path.
- **Only added lines:** `changes --superset` lists the baseline lines that a new snapshot lacks: none may be left.
- **One section:** `changes --section NAME` lists the images whose other sections changed.
- **Many changed images:** read every image that `harness.py review FOLDER` names, the damaged ones too: a probe
  that takes too much shows there first. `kinds WORKDIR` counts the changed lines by kind, and each kind needs one
  reason. `parents WORKDIR` counts the new items by their parent's type.
- **Info that moved to a new item** is proven by none of these. Fold the moved lines away, drop the block of the
  new item, require the rest to be equal, and compare the moved fields.
- **Coverage marks:** after a change of a probe or a check, run `harness.py review WORKDIR --marks`. A probe that
  takes bytes over moves what other checks cover, and hundreds of items can turn invalid without one message.
- **What the old code made of an image,** such as a crafted one for the fix: `snapshot-at` (`commits.md`).

The shapes of the lines:
- An item is `[path] Type / Subtype | name | text`, with its base and marks on the next line. Its info lines are
  `  | Label: value`, so never anchor a rule with `^\|`. A message is `[path] level CODE: text`, with `[-]` when it
  names no item.
- The sections are `## tree`, `## messages`, `## brute force` (in that mode), `## security`, `## addresses` and
  `## result`. A script that stops at the first `## ` reads nothing.

Rules needed again and again:
- shifted paths: `--expect '^\[[0-9.]+\] (.*)$=>[] \1'`;
- the lines that every new item brings:
  `--added '^  \| (Base|Offset|Full size|Header size|Body size|Address|Header address|Data address): .*$'`;
- a fix that only adds items: `--added '^(\[[0-9.]+\] (Raw|Store) .*|  .*)$'`, with the new types, and `--removed`
  with only what it should remove: an old item that changed still leaves a removed line;
- the summary of the brute-force search: `--expect 'search found [0-9]+ items=>search found N items'`;
- renumbered integrity groups: `--expect 'group=[0-9]+=>group=N'`.

## The quick set

`check --quick` takes the few images that together take every branch direction of the parser and show every shape
of the tree (`meta/quick-set.json` in the corpus), and those added since.

- **Make it:** `harness.py build --only cov`, then `harness.py distill`. Over a large corpus it takes hours, so run
  it on a computer that nobody waits for. Make it again when `check --quick` says so.
- **New images:** `distill --add NAME...` takes an image in only when it brings something new, and says what.

## Reading snapshots

Ask the baselines with these commands, not with a script that parses the format again. They are gzipped, and
macOS's `zcat` doesn't take them: a script of yours uses `snapread.py`.
- `tree` shows the items of an image, and `item-at` those that hold an offset.
- `reach REGEX...` counts the images with a matching line. Run it before a long check, to know where a change will
  show and whether the crafted images reach it.
- `messages REGEX [--group chain|FIELD]` counts messages by image, by the items above, or by an info field.
- `query EXPR` lists the items for which a Python expression is true, such as
  `"type == 'Volume' and 'usedSpace=0h' in pdata and parent['type'] == 'Region'"`. `survey EXPR` groups them by the
  bytes around their base.
- `find-bytes HEX...` finds bytes and the items that hold them, with `--decompressed` in unpacked data too.
- `body IMAGE PATH -o OUT` writes the bytes of an item, also of one in packed data.

The `Length` in the info of a volume is that of its block map, not that of the volume.

## Judging a difference

- **Which images can change?** Search them all for the mark of the format (`find-bytes`), and give the list to
  `check --names`. The mark alone stands in more images than the format.
- **A message in many good images:** group the hits by the item that holds the bytes. Most come from one or two
  kinds of data that the parser misreads.
- **A size that fits isn't enough** for an item: a record in free space can have one by chance, and the tree stays
  consistent. Look at new items of an unknown type or with a wrong checksum.
- **A file of invalid size:** look at the file in front of it. A mismatch that moves with the item means a wrong
  base.
- **Bytes that move** between neighbours are proven by the union of their bytes for each image.
- **A pin that comes or goes** needs a reason for each type of item. Tally each field that a proof masks.
- **A fix that hands data to another parser** can show a bug there. Fix that one first, in a commit of its own.
- **Brute-force differences** without a change in the normal tree: ask what the normal parse makes of the same
  structure elsewhere.
- **Messages that are gone:** say for each kind what it said, and where the fact shows now.
- **An image nobody understands** can be cut, damaged, joined in the wrong order, or no UEFI at all: find out
  first. Crash regression images are damaged on purpose, so set them apart.
- **Changes of others in the same tree** mix with yours. Copy the programs before your first edit
  (`copy-programs`), and compare what the old and the new `uefitool_snapshot` print.
- **Read the diff of the code too:** new lines can cut a statement off from its comment, and a script can replace
  text in structures that you didn't mean.

## Verdicts and warnings

- **Invalid in a genuine image** is our mistake until proven otherwise. The same wrong checksum in unrelated images
  means a wrong rule. Count the valid ones of that layout, then try other choices of the covered data. A single
  image that stays invalid gets a note, not a rule.
- **A rule that holds in all your images** can lack a case of newer boards. Where a genuine file from outside is
  invalid, look for a type or a table entry in it that no verified image has.
- **"Invalid" is only for a signature that opens to another hash.** One that no key opens is "not verified". Before
  you write the rule of a new check, calculate it over every real image apart from the parser's code.
- **A new "not verified"** can hide a range that the parser doesn't try. Try every selection of the parts against
  the stored hash, with a hash known to be valid as the control.
- **A field replaced for a hash,** by FFh for example, needs a proof that the firmware replaces it, or the info
  says that it is an assumption. If every image has that value anyway, a changed field hides under a "valid" hash.
- **Where there is nothing to check,** as in a file without data, the parser's rule has to be the one the builder
  writes by. Snapshots never show a verdict that was always wrong.
- **A mark that passes on,** as "signed" does, needs a test with a broken link at each place of the chain: the
  signature, the hash of the key, and each hash between them.
- **New results** are tallied by the type and name of their item: two valid hashes on the wrong items look fine in
  a total. Count what is protected by the parser's marks, not by the records.
- **Before you record** new invalid results, compare the reason in each changed image with the text of the message:
  the signature can be right, and a hash behind it wrong.
- **A warning in genuine images** isn't false because they are genuine. Look its rule up in the specification: if
  the image breaks it, the warning stays, if need be with a better text. If the firmware never checks that data,
  the result stays in the info of the item, and a message about it has the level info and a number of its own.
- **A rule about addresses** needs positive proof of what the image is. Try it with update packages: they can hold
  the flash in parts, and a pointer in them leads to wrong places.
- **A state that silences a message** belongs to one item. A flag for the whole image hides errors that have
  nothing to do with it.

## Proof and survey scripts

- Try the script on a case with a known answer first. It has to fail when it compared nothing.
- Compare item by item, by image and base, as totals that nearly agree can hide two gaps. Where the parser and the
  script disagree on one image, compare both step by step.
- Count the item blocks only: message lines and the summary of the brute-force search begin like items.
- After a change of the snapshot's format, take the new fields out of both sides before you compare.
- A loop with fallbacks reports which one decided. A copy of the code that a script imports has to be the one after
  the fix.
- A process pool needs a `__main__` guard, and `python3 -I` finds no modules next to the script without
  `sys.path.insert`. `$TMPDIR` differs inside and outside of an agent's sandbox: use the builds folder.
- Of machine data (DMI, SMBIOS) print headers and sizes only. Masking printable runs doesn't hide binary values.

## Reviewing the whole project

Checks compare with what the program said before, so they never find what was always wrong. Reviewers who read
every file do, each with one theme: numbers and limits; verdicts; the way from opening to saving, for each broken
image that is saved without a word; one change made in the window, by UEFIBuild and by a list; and what our texts
say against what the code does. What they ask:
- **Of each check:** what does it pass over in silence?
- **Of a test that holds a rule:** where does the format say so? A test can have recorded the fault.
- **Of a decoder's wrapper:** does it use the sizes that the decoder says it read and wrote? Try a stream that ends
  early, and one with bytes behind it.
- **Of the coverage:** it shows rules that nobody tests, but no fault that needs two things at once. Send every
  kind of input through every way in, such as a file and a pipe.
- **Of a format's document:** can somebody who hasn't seen the code write a reader from it? Compare that reader
  with ours over altered examples, with an accepted one for every kind of thing in the format.
- **Of a shortened text:** does each statement still say the same? Somebody who didn't write it compares them.

A brief for several reviewers limits the processes of each, their own scripts included: `--jobs` holds back only
the harness.
