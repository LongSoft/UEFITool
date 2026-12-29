# Changing the builder

Read this before you change how images are built: `ffsbuilder.*`, the layouts, the comparison of trees, what is
refused, asked or noted, and the lists of changes. For a finding of a check, or to change or write one, read
`builder-checks.md`.

## Which check runs when

Every change needs the first row, and the rows for what else it touches on top of it. **S** stands for
`layout-check --steps 24 --sets crafted,fuzzregress` and `layout-check --every 40 --sets corpus`; without
`--steps`, an image gets 4 of the 24 kinds of changes. **All** means over every image, without `--every`.

| After a change of | Before each commit | Once a group of commits is done |
|---|---|---|
| anything in the builder | `rebuild-check` and `replace-check`, each with `--sets crafted,fuzzregress` | |
| a size, a checksum or a hash that is calculated | S | all: `rebuild-check`, `replace-check`, `layout-check` |
| where items go, how code is linked, how trees are compared, what is refused or noted | S | all: `layout-check` |
| the steps that make room for files | S, `tasks-check --task foreign-driver --every 50` | all: `layout-check`; the task with `--every 5`, `boot-test` |
| how data is packed, or a compressed BIOS binary gets another size | S | all: `replace-check`, `tasks-check --task amd-binary --task new-amd-binary`; the fuzz targets `deflate` and `lz4` |
| how headers get longer, or volumes become FFSv3 | `tasks-check --task large-volume --every 20` | all: the same task, `layout-check`; `boot-test` |
| how files of coreboot are packed or move | `tasks-check --task coreboot-module --task coreboot-move` | all: `replace-check`, these tasks; `boot-test` with an image of coreboot |
| how microcode updates move, come or go | S, `tasks-check --every 40` with `--task` for `larger-microcode`, `smaller-microcode`, `microcode-insert` and `microcode-remove` | all: `layout-check --steps 0`, these tasks |
| which vendor hashes follow a change | `tasks-check --sets crafted --task unsigned-hash --task one-copy` | all: these tasks; `boot-test` |
| how the hashes of AMI or Insyde are calculated anew | `vendor-check --every 12` | all: `vendor-check` |
| which hashes and signatures the parser finds, and what they cover | `record`, then `verify-check --every 10` | all: `verify-check` |
| what the parser says about the ELF files of Qualcomm boards | `elf-check`, also with your folder of such files | the same, `boot-test` |
| lists of changes, what is refused or asked | `tasks-check --every 40` | `tasks-check --every 5` |
| the text of a note, a question or a refusal | `gui-check` and `cli`, which compare such texts | all: `layout-check`, which reads notes |
| how items are replaced, moved or linked | | `boot-test` |
| which messages the parser gives | `tasks-check --filter` over the images whose snapshots changed | |

Over every image, a check that builds images takes an hour or more: give it copies of the programs (Long steps in
`SKILL.md`). `land` runs the checks of the builder only over the crafted and the fuzzregress set.

**Read a result like this:**
- `findings in X of Y images`: look at Y too, as a check of no image finds nothing. `0 of 24 changes in each`,
  after `--steps 0`, means that only microcode updates were changed, not files or sections.
- `tasks-check` deals two tasks out to each image (`--tasks N`), or does all that `--task` names. A task that was
  done in no image, only refused or without an item, proves nothing.
- **Count how often the new code ran,** in the logs, and compare that with the number you counted when you planned
  the change. The crafted set hardly reaches the steps for more room: name real images that do.
- `N images have changes that can't be made` is no finding. Compare its numbers with those from before: a builder
  that refuses everything has no findings.
- **Refusals that got worse** show in no check, as only built images are judged. Run `layout-check --keep-logs`
  with the programs from before and after the change, and read `layout-compare OLD NEW`.
- Many findings have few causes: sort the lines by their shape, with paths and numbers masked. After a fix, run
  every image with that finding (`--filter`), not one.

## The parts of the builder

- `ffsbuilder.*` replaces, inserts and removes items, corrects the fields over them, and packs changed data again
  (`packedstream.*` tells which items hold some). `FfsBuilder::log` says what it decided and why.
- `builderfields.*` calculates sizes and checksums with code of its own, so that builder and parser check each
  other.
- `volumelayout.*` and `layout.*` give files new places, with pad files between them. A volume in a file or section
  grows by whole blocks, but never one that ends at 4 GB, as its addresses count from there.
- `RoomSteps` are tried one after the other, only until the build fits: files pass those that have to stay, drivers
  of packed volumes get another order, the LZMA window grows. The last two are questions. `fileorder.*` makes the
  orders, `startorder.*` knows which files firmware starts by their order. An order that the log doesn't name
  (`otherOrdersIn`) is a fault.
- `microcodelayout.*` moves the microcode updates that a FIT leads to, `fitentries.*` writes its entries, and
  `cbfslayout.*` moves packed files of coreboot into empty ones.
- `renewedhashes.*` calculates vendor hashes that no signature covers, by the records of
  `ParserContext::addStoredHash`. New data from the user keep their hashes and checksums, except the hash of a
  flash descriptor and the checksums of ACPI and Video BIOS tables in a new body.
- `rebaseimage.*` and `newcode.*` link code that moved or is new. The other code of a volume tells for which place;
  where that isn't linked in one way, the build fails.
- `itemplaces.*` tells which items have to stay where they are, and why; `volumeversion.*` which volumes can become
  FFSv3, for files of 16 MB and more; `itemcopies.*` where else the same item is.
- `buildeffects.*` finds what broke or is new in the parsed result, and `treecomparison.*` whether every item that
  the changes don't touch is there with its bytes. `buildoutcome.*` sorts this into refusals, questions
  (`RiskKinds`) and notes, and `buildreport.*` makes text of it.
- `buildsession.*` turns down changes that don't fit the image or each other. `tryChanges` builds, parses and
  judges, and changes nothing, so it can run in a thread.
- `changelist.*` reads and writes lists as text (`changelist.md`), `utef/changes.*` and `utef/changeswriter.cpp` as
  UTEF (`utef/utef.md`). `listresolver.*` finds their items, `listfiles.*` their files, and `utef/outcomewriter.*`
  writes what changes lead to. `files.*` writes files whole or not at all.

## Rules for code that changes images

- **Question or note?** What can keep firmware from starting, and depends on code that nobody can identify, is a
  question. Steps go from the least risk to the most. Before a step brings a second question, try it without the
  step of the first.
- **Who reads this byte?** Ask it of each hash, checksum, offset and address of a format. The fields that the
  builder writes already don't show it.
- **One rule for a stored value:** the builder writes what the parser checks, also in special cases such as a file
  without data.
- **Ask both images** whether they can take a change ("do the cores read FFSv3?"), as the list can bring another
  core.
- **Same size** doesn't mean that nothing around the item changes, as its header can get another size. Look at the
  comparisons with `fullSize`.
- **A function of the parser that the builder begins to use** gets its limits read again. A walk that goes a little
  too far is harmless in the parser, but the builder writes there.
- **What firmware can load** is compared with the firmware's own code: copy the function from its public source
  into a small program outside of the repository, and compare the answers for all sizes around the limit. A fault
  in the text of a document gets into builder, test and check alike.
- **Count first,** over the baselines, how often each case of a rule happens (`query`, `snapread.py`), also where a
  document says "most images". Where the builder relies on a majority, it reports or fails if an image disagrees.
  Count the files that a rule holds back on every machine of `boot-test`.
- **Parse the result:** what the parser says about both images shows what a change breaks, not where a value lies.
- **Try it on real images** before the commit: `UEFIBuild IMAGE LIST --plan` in all images with the format, and at
  every limit that a document names. Unit tests lack the signatures of real images.
- **Facts come from records,** not from header bytes: older Phoenix files have their GUID at another offset
  (`fileGuidOf`), and `base()` of an item in split data isn't its place in the image.
- **A copy that firmware restores from** undoes a change at the next start. Look for one in every format, and let
  the builder note it.
- **Every alignment the parser checks** (FILE-007, VOL-012) is one the builder keeps (`endProblemOf`,
  `lostCodeAlignment`).
- **Paddings change:** the parser joins empty bytes with unknown data next to them, so a padding can get another
  size and place. Test a comparison with unknown data next to each kind of item that can shrink.
- **Same bytes twice:** compare by place, not by contents.
- **A rule that leaves something as it is** gets a test in which the item also moves. One that compares an old and
  a new item says what it does when neither can be read.
- **Packed data** is filled up inside its format, never behind its end, as firmware can read a field from the end
  of the place. Ask what the firmware's unpacker reads: ours takes more.
- **Never skip a word in a line of a list.** It can narrow the change (`2/3` in a patch), and without it more is
  changed than the line says. The test that reads written lists back needs every kind of line with every choice.

## What a new freedom is tried with

A freedom is anything the builder may do that it couldn't before: another size, place or order, or a new kind of
item to change. The checks on real images change one thing at a time, so unit tests have to try:

- **Every way in:** a change in the item, of its body, and of the whole item, each with data of the user's own
  file.
- **Bad data:** no bytes, a few bytes of text, two items in place of one, an item cut short.
- **A second change** to everything the rule looks at, in both orders: another core, a filler of another size, the
  file next to it. Most faults need two. Also one item goes and another of its size comes, with one between them
  that stays.
- **Files:** an empty pad file that stays, two with one GUID, one next to the volume top file, data behind the free
  space.
- **Volumes:** two side by side, one in another that lacks the room, and one with a volume top file at 4 GB, where
  a change of size moves every address in front.
- **Sizes:** the exact limit, one byte less and one more. For data that has to fill its place, try each gap from 0
  to 20 bytes: empty blocks of a stream can't fill every one.
- **Two freedoms at once,** such as a larger volume with another order.
- **The session too:** `BuildSession::add` and `tryChanges` can turn down what `FfsBuilder::build` takes.

In these tests, `findByBase` returns the innermost item at a place, often not the one you mean. Made-up data for
packed sections has some order and no headers: packers store noise as it is, and the parser finds the headers in
the stream. 16 MB go into a `zlibSection`, as LZMA and Tiano need seconds. A test of a refusal checks its reason.

## What belongs to a change

- **Another size or place:** its rule in `replacecheck.py` and its line in `tests/snapshot/replacelog.cpp`, in the
  same commit, for packed data too. Findings left for later hide real ones.
- **A new kind of item that can be replaced:** its check in `dataFaultOf`.
- **A new way to name an item in a list:** the same field in the exported tree.
- **A field that is calculated anew:** its label in `rebuildcheck.py` (`LABELS`, `PLACES` or `IN_BLOCKS`, and
  `OVER_DATA` when it covers data) and its rule in `replacecheck.py`, with tests. Only `replace-check` over real
  images shows a missing place.
- **A number in `ReplaceErrors`:** its words in `EXPECTED_ERRORS` of `layoutcheck.py`.
- **A message about a hash or a signature:** `isAboutOwnHash` in `buildoutcome.cpp`.
- **A task** of `tasks-check` that does it as a user would, and a row in the table above.
- **Another text of a note or a question:** search `scripts/` and `tests/` of the skill for the old one.
- **A new kind of refusal:** read the bytes of refused images for what it says is missing. Add its reason for every
  task that can meet it (`REFUSALS` in `taskscheck.py`), or a right refusal is a finding.

## Which bytes a signature covers

A check that reads the parser's records has the parser's blind spots, so prove from the bytes that what was signed
and right is right in the new image, or that the builder asked. For a backup of the boot block, which nothing
points to (`common/formats/intel/intel_boot_policy.md`):

1. Search `__ACBP__`. A second policy, as far from the first as the backup is from the main block, is the backup's.
2. Its IBB segments name addresses at the top of the flash, as the chipset swaps both blocks. Hash the bytes lower
   by the distance of the two.
3. If the digest is the one in the policy, the backup is signed, whether or not the policy's own signature is
   right. A hash in the signed ranges stays as it is, and so does the one at the same place of the main block.
