# Changing the builder

Read this before you change how images are built: `ffsbuilder.*`, the layouts, the comparison of trees, what is
refused, asked or noted, and the lists of changes. When one of its checks has a finding, or you change or write
one, read `builder-checks.md`.

## Which check runs when

Every change of the builder needs the first row, and the rows for what else it touches come on top of it. **S**
stands for `layout-check --steps 24 --sets crafted,fuzzregress` and `layout-check --every 40 --sets corpus`. "Over
every image" means a run without `--every`. In each image, `layout-check` makes 4 of its 24 kinds of changes,
unless `--steps` says otherwise.

| After a change of | Before each commit | Once a group of commits is done |
|---|---|---|
| anything in the builder | `rebuild-check` and `replace-check`, each with `--sets crafted,fuzzregress` | |
| a size, a checksum or a hash that is calculated | S | `rebuild-check`, `replace-check` and `layout-check` over every image |
| where items go, how code is linked, how trees are compared, what is refused or noted | S | `layout-check` over every image |
| the steps that make room for files | S, `tasks-check --task foreign-driver --every 50` | `layout-check` over every image, the same task with `--every 5`, `boot-test` |
| how data is packed, or how a compressed BIOS binary gets another size | S | `replace-check` over every image, `tasks-check --task amd-binary --task new-amd-binary` and the fuzz targets `deflate` and `lz4` |
| how headers get longer, or volumes become FFSv3 | `tasks-check --task large-volume --every 20` | the same task over every image, `layout-check` and `boot-test` |
| how files of coreboot are packed or move | `tasks-check --task coreboot-module --task coreboot-move` | `replace-check` and these tasks over every image, and `boot-test` with an image of coreboot |
| how microcode updates move, come or go | S, `tasks-check --every 40` with the four microcode tasks | `layout-check --steps 0` and `tasks-check --task larger-microcode --task smaller-microcode --task microcode-insert --task microcode-remove` over every image |
| which vendor hashes follow a change | `tasks-check --sets crafted --task unsigned-hash --task one-copy` | the same over every image, and `boot-test` |
| how the hashes of AMI or Insyde are calculated anew | `vendor-check --every 12` | `vendor-check` |
| which hashes and signatures the parser finds, and what they cover | `record`, then `verify-check --every 10` | `verify-check` |
| what the parser says about the ELF files of Qualcomm boards | `elf-check`, and `elf-check` with your folder of such files | the same, and `boot-test` |
| lists of changes, what is refused or asked | `tasks-check --every 40` | `tasks-check --every 5` |
| the text of a note, a question or a refusal | `gui-check` and `cli`, which compare such texts | `layout-check` over every image, which reads notes |
| how items are replaced, moved or linked | | `boot-test` |
| which messages the parser gives | `tasks-check --filter` over the images whose snapshots changed | |

The checks of the crafted and the fuzzregress set take a minute or two. `land` runs those of the builder once more,
but only over these two sets.

**Read a result like this:**
- The last line is `findings in X of Y images`, and `N tasks with findings in M images` for `tasks-check`, whose
  lines above it count each task. The exit code is 1 with any finding. Look at Y too: a check of no image finds
  nothing.
- `tasks-check` does two of its tasks in each image, dealt out in turn (`--tasks N`), or all that `--task` names.
  It lists the tasks that no image had an item for. One that you named has to find an item in some image, or it is
  an error. Done and refused are counted apart. A task that was done in no image proves nothing, whether it was
  refused everywhere or found nothing to change.
- `layout-check` and `replace-check` print `--show N` images. The logs of all images with findings are in the
  folder they name, and `--keep-logs` keeps the others too, to count outcomes or to compare two versions of the
  code. `tasks-check` keeps the files of each task with a finding by itself.
- **Count how often the new code ran,** in the logs. The crafted and the fuzzregress set reach few of the steps
  for more room, and the small changes of `layout-check` hardly any. Name the real images that reach it, and run
  those.
- **How many images had something to do?** Compare that with the number you counted when you planned the change.
- `N images have changes that can't be made` is a note with the reasons, and no finding. Compare its numbers with
  those of a run before your change: a builder that refuses everything has no findings.
- Thousands of findings have a handful of causes. Sort the lines by their shape first, with paths and numbers
  masked.
- **Refusals that got worse** show in no check, as the checks only judge images that were built. Keep the logs of
  `layout-check` from before and after the change, and read `layout-compare OLD NEW` (`builder-checks.md`).
- After a fix, run it on every image with that finding (`--filter`), not on one: a fix for the case you thought of
  helped one of seventeen.

A check that builds images takes an hour or more over every image; `verify-check` and `elf-check` build none and
take minutes. Give the long ones copies of the programs (Long steps in `SKILL.md`), and note the commit of the
programs and of the script next to its result.

## The parts of the builder

`builderfields.*` calculates sizes and checksums with code of its own, not the parser's, so that builder and parser
check each other. What is allowed, refused or asked is decided in `common/`, for every program alike.

- `ffsbuilder.*` replaces items by others of any size, inserts and removes files and sections, and corrects the
  fields over them. Packed data with a change in it is packed again, and its section gets the size of the new
  stream; where nothing around it has the room, the build fails and says how many bytes it lacks. `packedstream.*`
  tells which items hold packed data. AMD's compressed BIOS binary is one outside of sections, and takes room from
  the empty padding behind it.
- `volumelayout.*` and `layout.*` give the files of a volume new places when sizes change, with pad files in
  the room between them. A volume in a file or section grows by whole blocks when it lacks room, but never one
  that ends at 4 GB, as its addresses count from there.
- A build that lacks room for files takes the steps of `RoomSteps`, one after the other, until it fits, and only
  then: files that pass those that have to stay, drivers of packed volumes in another order, and as the last
  resort a larger LZMA window. The last two are questions. `fileorder.*` makes the orders, and `startorder.*`
  knows which files firmware starts by their order. The log names each volume with another order
  (`otherOrdersIn`), and anywhere else one is a fault.
- `microcodelayout.*` gives the microcode updates in a file, volume or region new places when one of them gets
  another size. Only those move that entries of a FIT lead to. `fitentries.*` writes these entries.
- `cbfslayout.*` does it for the files of coreboot's file system. Only packed ones move, into empty files.
- `renewedhashes.*` tells which vendor hashes no signature covers, by the records of where they are stored
  (`ParserContext::addStoredHash`), and calculates them over a new image. New data from the user keep the hashes
  and checksums they come with. The hash of a flash descriptor is an exception, and so are the checksums of ACPI
  and Video BIOS tables in a new body.
- `itemplaces.*` tells which items have to stay where they are, and why: the parser's pins, cores, code that
  can't be linked anew, items whose addresses others keep, and those a list of changes asks to keep.
  `rebaseimage.*` and `newcode.*` link code that moved or is new for the place it runs at. The other code of a
  volume tells what new code is linked for, and where that is linked in more than one way, the build fails.
- Every build keeps a log of what it decided and why (`FfsBuilder::log`).
- `volumeversion.*` tells which volumes can become FFSv3, for files of 16 MB and more.
- `buildeffects.*` compares the parsed result with the image as it was: the hashes and signatures that break,
  the checksums that only the info of an item calls wrong, the recovery paths that changed, and the messages and
  items that are new.
- `treecomparison.*` compares both trees with the changes in hand: every item they don't touch has to be there
  with its bytes, and it tells which new item is which old or inserted one.
- `buildoutcome.*` sorts what these find into refusals, questions only the user can decide (`RiskKinds`) and
  notes, in words for users. A build with a refusal isn't saved, and there is no way around one.
- `buildreport.*` puts changes, outcomes and the build log into lines of text for users.
- `buildsession.*` keeps the list of changes to an opened image and turns down those that don't fit it or each
  other. `tryChanges` builds, parses and judges in one call that changes nothing, so it can run in a thread.
- `itemcopies.*` finds the other places that hold the same file, section or volume, packed or relinked.
- The GUI's part is in `UEFITool/` (`gui.md`), the console tool's in `UEFIBuilder/`: arguments, console, exit
  codes.
- `files.*` reads files, and writes them whole or not at all, for the console tool and the GUI.
- `changelist.*` reads and writes lists of changes as text files. `changelist.md` is their format, for users.
  `listresolver.*` finds the items their lines mean in an image, and names the items of changes for a list.
  `listfiles.*` reads the files a list names, and saves a list with those it needs.

## Rules for code that changes images

- **Question or note?** What can keep firmware from starting, and depends on code in the image that nobody can
  identify, is a question, never a note, whatever EDK2 does. Steps for more room go from the one with the least
  risk to the one with the most. The user should be asked as little as possible: before a step comes with a
  question on top of an earlier one, try it without that earlier step.
- **Ask both images.** Whether the image can take a change ("do the cores read FFSv3?") is asked of the new image
  as well, as another change of the list can bring another core.
- **Same size** doesn't mean that nothing around the item changes, as its header can get another size. Search for
  the comparisons with `fullSize` when something new can change inside of an item.
- **A function of the parser that the builder begins to use** gets its rulings and limits read again. A walk over
  files that went a little too far was a cosmetic fault of the parser, and with the builder it wrote where the
  firmware never looks. The same goes for a helper that gets another kind of caller: its comment says what it
  doesn't cover.
- **A rule about what firmware can load** is compared once with the firmware's own code, over all sizes around the
  limit: copy the function from its public source into a small C program outside of the repository, and compare its
  answer with the builder's for each size in a loop. Builder, unit test and check had the same fault when all three
  came from one sentence of a document.
- **A rule that holds files back** is counted before the commit: how many it holds on every machine of `boot-test`
  and in a slice of the images. One held more than half of the drivers of one machine. Then run the whole
  `boot-test`, not only the machine that failed.
- **Count first.** Before the code, count over the baselines how often each case of a rule happens, with a script
  on `snapread.py` or with `query`. That holds for what a plan says and for "most images" in a document too. A
  default or a majority that the builder relies on is counted, and it reports or fails where an image disagrees.
- **Parse the result.** What was changed is parsed again, and what the parser says about it decides. A right
  checksum over a wrong length made the next parse worse, and no comparison of bytes showed that. To say what a
  change breaks, compare what the parser says about both images; don't guess it from where a value lies.
- **Try it on real images.** Before the commit, `UEFIBuilder IMAGE LIST --plan` on images with the format, and a
  small script that makes the change in all of them. Unit tests of the builder were green where one real image had
  a signature over the hash. Every limit that a document names is tried this way as well.
- **Facts come from records,** not from the bytes of a header: files of older Phoenix firmware have their GUID at
  another offset (`fileGuidOf`), and `base()` of an item in split data isn't its place in the image.
- **What only the parser knows** gets a record that says nothing of the format, such as `COPIED_RANGES_RECORD`.
- **A copy that firmware restores from:** when it writes a part anew from another place, a change of that part
  works until the next start only. Ask that of every copy that a format describes, and let the builder note it.
- **Every alignment the parser checks** (FILE-007, VOL-012) is one the builder keeps: `endProblemOf` in
  `volumelayout.cpp`, `lostCodeAlignment` in `ffsbuilder.cpp`.
- **Paddings change.** The parser joins empty bytes with unknown data next to them, so the size and the place of a
  padding can change while its data stays. A comparison of trees has a test with unknown data next to each kind of
  item that can shrink.
- **Same bytes twice:** compare by place, not by contents, wherever an image can hold two equal copies.
- **A rule that leaves something as it is** gets a test in which the item also moves. One that compares an old and
  a new item says what it does when neither can be read.
- **A rule in `treecomparison.*`** is tested through a build too, not only on its own.
- **Packed data:** a stream that has to fill a place is filled inside its format, never behind its end, as firmware
  can read a field from the end of the place. Ask what the firmware's unpacker reads: ours takes more.

## What a new freedom is tried with

A freedom is anything the builder may do that it couldn't before: another size, another place, another order, a new
kind of item that can be changed. All checks on real images change one thing at a time, so these cases need unit
tests:

- **Every way in:** a change of something in the item, of its body, and of the whole item, each with data of the
  user's own file. The checks of new data stand where data come in, and a whole new file took another way in.
- **Bad data:** no bytes, a few bytes of text, two items in place of one, and an item cut short.
- **A second change** in the same list to everything the rule looks at, in both orders: another core, a filler of
  another size, the file next to it. Nearly every fault that a review found needed two.
- **Files:** an empty pad file that stays, two files with one GUID, a new file next to the volume top file, data
  behind the free space.
- **Volumes:** two side by side, one in another whose outer one lacks the room, and one with its addresses from its
  end, as a volume top file at 4 GB has them: a change of its size moves every address in front.
- **Sizes:** the exact limit, one byte less and one more. Data that has to fill its place is tried with each gap
  from 0 to 20 bytes: empty blocks of a stream leave out one of them.
- **Two freedoms at once.** A larger volume that also got another order showed what neither showed alone.
- **The session too:** `BuildSession::add` and `tryChanges`, not only `FfsBuilder::build`. The session turned new
  data down, with a wrong reason, that the builder could already take.
- **`findByBase`** returns the innermost item at a place, which is often not the one a test means.
- **Made-up data** for packed sections has some order in it and no headers. Packers store noise as it is, and the
  parser then finds the volume header inside the stream. Data of 16 MB goes into a `zlibSection`, as LZMA and Tiano
  need seconds for it.
- **After the fix** of a rule, put the old mistake back and see which tests notice it.

## What belongs to a change

- **Another size or place:** its rule in `replacecheck.py` and its line in the replace log
  (`tests/snapshot/replacelog.cpp`), in the same commit, for data nested in packed data too. Findings that are left
  "for later" hide real ones.
- **A new kind of item that can be replaced:** its check in `dataFaultOf`.
- A field that is calculated anew: its label in `rebuildcheck.py` (`LABELS`, `PLACES` or `IN_BLOCKS`, and
  `OVER_DATA` when it covers data) and its rule in `replacecheck.py`, with their tests. `replace-check` over real
  images shows a place that is missing, `rebuild-check` doesn't.
- A number in `ReplaceErrors`: its words in `EXPECTED_ERRORS` of `layoutcheck.py`.
- A message about a hash or a signature: `isAboutOwnHash` in `buildoutcome.cpp`.
- **A task** of `tasks-check` that does it as a user would, and a row in the table above.
- Another text of a note or a question: search `scripts/` and `tests/` of the skill for the old one, as some checks
  read notes, and one image in thousands can be the only one that shows it.
- A new kind of refusal: read the bytes of the refused images for what the refusal says is missing.

## Which bytes a signature covers

The records of the parser say it, and a check that reads them has the blind spots of the parser. So a claim about
signatures is proven from the bytes: what was signed and right in the old image is right in the new one, or the
builder asked. The same goes for a backup of the boot block, which nothing points to:

1. Find the boot policies in the bytes: search `__ACBP__`. A second one, as far from the first as the backup is
   from the main block, is the backup's own.
2. Read the ranges it signs from its IBB segments (the structures are in
   `common/formats/intel/intel_boot_policy.h`). The backup's
   policy names addresses at the top of the flash, as the main one does.
3. Hash the bytes of the backup in place of those of the main block: the chipset swaps both, so an address at the
   top is read from the backup, lower by the distance of the two.
4. When the digest is the one in the policy, the backup is signed. A hash at a place in the signed ranges stays as
   it is, and so does the one at the same place of the main block (`common/renewedhashes.cpp`). Whether the
   policy's own signature is right makes no difference: the builder leaves alone what somebody signed.

A FIT without a pointer to it is mostly part of such a second copy, with microcode updates of its own.
