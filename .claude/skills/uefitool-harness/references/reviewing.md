# Checking a change and reviewing its differences

Read this before the first review of a change, and whenever a difference needs a proof.

## The steps

1. **Build:** `harness.py build`. The first run configures plain, Qt 6 and sanitizer builds. Every build
   turns on `-Wall -Wextra` and is kept free of warnings, so `build` fails on a warning as on an error. It only
   sees what it compiles: `build --only all --clean` compiles every build again, to see every warning.
2. **Change the code** by the rules of `code.md`, then run `harness.py format` to lay out the lines you
   changed, instead of wrapping and aligning them by hand.
   - Make an edit across several places from a script that reads the files from disk and checks every anchor
     before writing any: an edit that stops halfway leaves a header changed and its source not. Anchor a block
     on its first and last lines, not on text `format` may have wrapped since.
   - Rename an identifier as a whole word, outside comments and strings, and read the comment hits: a plain
     replace changes the same word in prose, and the slip lands unnoticed.
   - After writing or changing a unit test, run `harness.py unit --only plain,qt,san` (under a minute; `--suites
     'NAME*'` picks suites, `unit -- -tc='NAME*'` tests), before any check that takes minutes. Only the sanitizer
     build sees a read behind the end of a test's own data.
3. **Rebuild and check:** `harness.py build && harness.py check`. It checks every set and backend, and lists
   the images that changed and the new ones without a baseline. `--sets` and `--backends` narrow it down.
   - The corpus `qt` run checks the model test of the same parse too, through the Qt snapshot tool's
     `--modeltest`, so each build parses the corpus once. The model test keeps its own baselines and work dir
     (`corpus-modeltest-qt`); `record` still records it as its own backend, with `uefitool_modeltest`, whose
     output is the same. The build log goes along in the same way (`corpus-buildlog-qt`, see The build log).
   - A check takes minutes: start it through the agent's background mode and wait for its notice, never with
     a shell `&` or `nohup`, which give none, nor on `pgrep -f` with the command's text, which matches the
     waiting shell itself.
   - Several small fixes can share one check: prove each kind of change apart with `changes --expect`, then
     commit them one by one.
   - While iterating, `check --quick` checks only the corpus's quick set (see The quick set below), and
     crafted and fuzzregress whole. Before a commit, check the whole corpus.
   - Run `harness.py unit` before reviewing: a test that pins the old behavior belongs with the differences
     it explains.
   - Settle labels and texts before a long check. A check started on a tree that changes meanwhile can't be
     recorded: stop it and start again.
   - `check --holds` matches any line of an image's qt baseline, so anchor the pattern on the item line.
4. **Review every change:** `harness.py changes ~/UEFITool-builds/check-work/<set>-<backend>`. Per image:
   - the root type, before and after;
   - item, volume and file counts;
   - skipped, overlap and truncation messages, before and after;
   - images that lost a volume or file, listed at the end, with each lost volume and file named under the image.

   A lost volume or file is a regression unless you can say why the old tree was wrong. For a closer look, read
   the diff in `<work>/diffs/<name>.diff`, or run `~/UEFITool-builds/plain/uefitool_snapshot <image>`.

   Prove that a change does only what you meant:
   Write every rule in single quotes, so the shell leaves `$`, `\` and `[` alone.
   - **Rewritten text:** `--expect 'REGEX=>REPLACEMENT'`, repeated, is applied to both lines of every changed
     pair, and the pairs that still differ are listed. A rule can rewrite old text into new (`'Xh$=>h'`), or
     blank out a field the change may touch, such as an entry name in item lines and in the messages that
     quote it. Rules match leftmost, so start their alternatives with a fixed word or a letter class that
     excludes `:`; a rule starting `.+ at offset` would swallow a `parseRawArea: ` prefix on one line only.
   - **Added or moved lines:** pairs then join unrelated lines. `--added REGEX` and `--removed REGEX` drop
     the lines a change may add or remove, `--expect` rules rewrite the rest, and each diff's removed and
     added lines must then be equal as multisets. A fix that only adds items is proven by
     `--added '^(\[[0-9.]+\] (Raw|Store) .*|  .*)$'` (the new kinds, and any indented detail line) with
     `--removed` naming only what it should remove: a changed old item still leaves a removed line.
   - **Renumbered items:** an inserted item renumbers every path after it, so `changes` and `tally` count
     those items as changed. `harness.py itemdiff WORKDIR` matches old and new items by kind, name, base,
     offset and size instead, and lists what was removed, added or changed. It also counts the items whose
     address info lines were gained, lost or changed (`--addresses` lists them): finding a VTF gives many items
     addresses, which is not the same as moving the ones they had.
   - **Only added lines:** `changes --superset` lists, per image, the baseline lines a new snapshot lacks; a
     change that should only add must leave none.
   - **One section:** `changes --section NAME` lists the images whose other sections changed, for a change that
     adds or rewrites one section.
   - **Compare folders:** `changes`, `kinds` and `tally` read the folders `compare` writes too, with their rules,
     but have no snapshots to count items in. A work dir of a backend its set no longer has is refused.
   - **Thousands of changed images:** `harness.py review FOLDER` takes a check's work dir or a folder of `compare`
     and leaves out what only moved or was added. Read every image it names, the damaged ones too: a new message
     there is where a probe that takes too much shows first.
   - **What kinds of change:** `harness.py kinds WORK` counts the added and removed lines by kind (item type,
     message with its numbers taken out, info key), and `harness.py parents WORK [TYPE] [--offsets]` the new
     items by their type and their parent's type. Two runs prove that a change made only the kinds it meant.
   - **Info moved to a new item:** neither proves it. Compare the full snapshots with the baselines: fold
     the old item's moved lines away, drop the new item's block, require the rest to be equal, and compare
     the moved fields with the new item's.
   - **One message changed:** list the baselines that hold it (`reach REGEX`), compare those whole (`compare REF
     --holds REGEX`), then compare everything with an `--expect` rule for its number. Crafted and fuzzregress may
     hold no instance.
   - **A preparatory commit** that should change nothing is proven inside the next commit's check, by a tally of
     what that commit adds.
   - **Recipes.** The lines of a snapshot have fixed shapes:
     - an item is `[path] Type / Subtype | name | text`, with its base and marks on the next line; its info lines
       are `  | Label: value` (never anchor a rule with `^\|`), and a message is `[path] level CODE: text`, with
       `[-]` when it names no item;
     - a snapshot's sections are `## tree`, `## messages`, `## brute force` (in that mode), `## security`,
       `## addresses` and `## result`, so a script that stops at the first `## ` reads nothing.

     `--added` and `--removed` see the lines before `--expect` rewrites them. Rules needed again and again:
     - paths that shift: `--expect '^\[[0-9.]+\] (.*)$=>[] \1'`;
     - the lines every new item brings:
       `--added '^  \| (Base|Offset|Full size|Header size|Body size|Address|Header address|Data address): .*$'`;
     - the brute-force summary: `--expect 'search found [0-9]+ items=>search found N items'`;
     - renumbered integrity groups: `--expect 'group=[0-9]+=>group=N'`;
     - a batch of kinds of change: one `changes` call with all their rules.

   After a change of a probe or a check, run `harness.py review WORK --marks`: it counts the items with another
   `coverage=` by kind, old and new mark. A probe that takes bytes over moves what the ranges of other checks
   cover, and hundreds of items can turn invalid without one message. To see what the old code made of an image,
   such as a crafted one for the fix, use `snapshot-at` (`commits.md`). For a change to names, types or texts the
   GUI shows, open an example image in the root build's GUI (`harness.py gui IMAGE`, `gui.md`) and let
   the user look before you finish: names that read well in a diff can still mislead in the tree.
5. **Record intended changes:** `harness.py record --from-check` takes the snapshots of the last check for every
   set and backend it changed or has new images in, so nothing is parsed again. `record --set SET --backends B
   --from-work <work dir>` records one of them alone.
6. **Run the suites:** `harness.py ctest`, after recording. Plain, Qt and sanitizer must all pass.
   - It builds the builds it runs first (`--no-build` runs them as built).
   - It leaves out the corpus tests that the last check of the same binaries proved, once their changes are
     recorded, as they would parse the whole corpus again for nothing; and the sanitizer build's corpus tests.
   - Run `harness.py ctest --full` once before a branch lands: the sanitizer's corpus run finds what the
     others can't.
   - Record new crafted images first, or their suites fail for want of a baseline.
   - ASan uses `detect_leaks=0`, because LeakSanitizer doesn't run on macOS arm64.
7. **Commit,** only when the user asks, by `commits.md`.

**Alternatives:** when a fix can go more than one way, prototype one at a time: save each as a patch, measure
it alone against the same base with `check` and `changes`, undo it, and bring the numbers to the user.

**Issues and TODOs:** when an issue is said to be fixed, replay its own commands, and their obvious variants
(other modes, other flags), on its sample in the corpus. Before writing code for a TODO, check it against the
format and the corpus: it may ask for what the format or the tree already settles. Replace a settled TODO with
a comment giving the reason.

## The quick set

The full corpus takes minutes per check, and every image added makes it slower. The quick set
(`meta/quick-set.json` in the corpus) is the few images that together take every branch direction of the parser
sources, in normal and in brute-force parsing, and show every tree shape (item types, records, info keys,
messages, FIT entry types, security lines) that the whole corpus does, picked cheapest first by check time.

- **Make it:** `harness.py build --only cov`, then `harness.py distill`. It profiles every image twice with the
  coverage build, a profile each, and keeps each outcome of each condition as a feature, as coverage-guided
  fuzzers count edges: a line reached shows one outcome only, and the failing ones are where bugs hide.
- **Use it:** `check --quick` while iterating; `check` over the whole corpus before every commit. A quick check
  also takes the images added since the set was made.
- **New images:** `distill --add NAME...` profiles them and the quick set on the current code. An image joins
  the set only when it brings a feature the set lacks, and the command says which.
  It takes about twenty minutes: start it in the background.
- **Distill again** when `check --quick` says so: the parser sources changed by more than a thousand lines
  since the set was made, or a whole-corpus check made a kind of change (the shape of a diff line) no image of
  the set shows. New branches and code moved around shift the set over time, and the full check notices the
  misses.

## Reading snapshots

Questions about what the parser makes of the corpus are answered from the baselines, not with scripts that
parse the snapshot format again (`scripts/snapread.py` reads it, with items in compressed data at base `-`):
- `harness.py tree SNAP [--depth N] [--grep RX]`: an image's items. SNAP is a snapshot file or an image name.
- `harness.py item-at SNAP OFFSET...`: the items whose bytes hold each image offset, outermost first.
- `harness.py reach REGEX...`: for each pattern, how many images of each set have a baseline line it matches,
  with examples. Run it before a long check, to know where a change will show and whether crafted and
  fuzzregress reach it; `check --holds` and `compare --holds` then take only those images.
- `harness.py messages REGEX [--group chain|FIELD]`: the baselines' messages, counted by image, by the item
  chain above the item they name, or by an info field in its subtree (`--group 'Machine type'`).
- `harness.py query EXPR`: the items a Python expression is true for, over their fields, such as
  `"type == 'Volume' and 'usedSpace=0h' in pdata and parent['type'] == 'Region'"`.
- `harness.py find-bytes HEX... [--reversed]`: the image offsets of byte patterns, and the items holding them.
  `--decompressed` parses each image once more with the plain build and searches the uncompressed data of its
  items too, mapping each hit to the innermost item holding it (`--brute-force` for finds).
- `harness.py body IMAGE PATH -o OUT [--part header|body|whole] [--brute-force]`: an item's bytes by its tree
  path, also inside compressed data, where the item has no place in the image.
- `harness.py survey EXPR [--before N] [--after N]`: the items a query selects, grouped by the image bytes
  around their base, to settle what precedes or starts a structure across the corpus.

## The build log

The snapshot tool can also build the image anew from its tree (`--build-log FILE`, or `--rebuild` for the log in
place of the snapshot), with every size and checksum of volumes, files and sections calculated by the builder's
own code (`common/builderfields.*`). The log has a line for each thing that isn't as it was:

- `File header checksum: 5Ah, was 3Ch`: the field was wrong by itself.
- `..., as [0.2.11.4] changed`: it was right, and follows a change of that item.
- `File data checksum: 3Dh is right now, as [0.2.11.4] changed`: it was wrong, and the change made it right.
- `kept 3Ch, calculated 5Ah, covered by [0.5.2]`: a hash or signature of that item covers the field. The log
  names at most 16 such items. An item whose records didn't all fit covers everything.
- `Copied, its File data checksum can't follow a change, covered by [0.5.2]`: something in the item could be
  corrected, but the checksum over it has to stay for a hash. The whole item is as it was, and nothing in it has a
  line of its own.
- `Unpacked data: changed at 1A0h, packed data kept`: nothing packs data, so nothing of it reaches the image.
- `Copied, its state isn't valid`: a deleted or unfinished file, taken whole.
- `Header copied, it states 20000h bytes of a volume of 10000h`: the header of a volume that ends early stays
  whole, as a right checksum would make the parser believe its length.
- `Copied, its items have 8h bytes of its Ch`: the items don't fill their parent, a bug of the parser.

The second line says how many bytes of the image changed, and how many of them lie in no field the log names.

`harness.py rebuild-check` compares each log with the snapshot of the same parse. All of this must hold:

- A field wrong by itself is "invalid" in the info of its item, with the same two values, and every "invalid" has
  its line.
- A change is the reason only for fields that cover it. A header checksum doesn't cover the data behind the header.
- A field is kept exactly where the hash and signature records of the snapshot cover it, and the log names the
  items that hold them. It was wrong before the rebuild too: a field that only a change below makes wrong can't be
  kept, the item has to be copied.
- An item copied for a hash has such a field, and something under the field that could be corrected.
- No byte changed outside of the fields, and the changed image parses as before, without a new message.

A line that only one side has is a bug of the parser or of the builder, so never record a log before this check
passes. It needs no baselines: `--only san` runs it with the sanitizers, and `--sets fuzzregress` on damaged
images, which have no recorded logs. One thing it can't tell is a checksum in unpacked data that should have
followed a change below it and has no line, as unpacked data isn't parsed again.

## Replaced items

`harness.py replace-check` inverts the last body byte of one item of each kind in every image, all in one build,
parses the result, puts the bytes back, and then replaces one file, section and volume of each kind by its own
bytes with blank checksums. The log of `uefitool_snapshot --replace-log FILE` has a section for each step. All of
this must hold:

- One item of each kind is replaced, and only its byte and the fields over it change.
- No field is wrong in the changed image that wasn't wrong before with the same two values. A wrong one over the
  change has to become right. The CRC32 of a volume has no such line, as the parser only knows a right one, so a
  volume that had one must still have it.
- The check compares the hashes and signatures of both images one by one, by their kind and the bytes they cover,
  and the builder has to name the same effects: each hash over a change, and each that is wrong, gone or can't be
  verified any more. This proves the ranges of the integrity records. A hash that breaks with no change in its
  ranges has a range that is too short, and one that stays valid over a change has a range that is too long.
  - A stored value lies in the item that holds the hash, so one can break when the replaced item is that one or
    lies in it. A signature also breaks when the key it is verified with is the replaced item.
  - A hash of unpacked data can stay valid when the byte changes nothing in what the packed data gives.
  - A hash that no signature covers is calculated anew. `hashread.py` finds these from the `stored-hash` records of
    the snapshot, without the builder: just they have to be new, right, and no effect, and the checksums of their
    files follow. What covers a hash in one boot block keeps the one in the same place of another block. In a
    replaced item only the hash of a flash descriptor is new.
  - The checksum of an ACPI or Video BIOS table follows a change in it if it was right. One that was wrong stays,
    and one the change made right by chance is corrected when the byte is put back.
  - The bytes of a signature can have room next to it. The parser tells whether a change there breaks it.
- The changes of items on a recovery path are the ones the builder names.
- With the bytes back, the image is as it was. Only a field that had been wrong, and the ones over it, differ.
- An item with its own bytes in its place, and zeros for its checksums, changes nothing but its wrong fields: the
  builder calculates what the vendor did, with the sizes of header and tail read from the bytes. A volume that
  states more than its place has also gets another length.

A second build does the same to an item in packed data, one for each compression that can be packed. Its sections
of the log begin with `packed`:

- The data of each packed section around the change is compared as the image is: only the byte and the fields over
  it may differ. In the image, the packed bytes may differ too, as the packer is another one than the vendor's.
- Data that gets too long for its place is listed under `packed too large` and left out of the build. That is no
  fault: the command prints how many images have some. Many of them at once mean that a packer got worse.
- Hashes, fields and recovery paths are compared as above.

After a change to the check, try it on builders with a fault: leave out a field, an effect, or a part of a range.
A check that still passes proves nothing about that part.

A changed byte can turn its item into another one: a directory with a wrong checksum isn't a directory. The parser
then finds other items there, the log says `other-tree`, and the bytes go back into the nearest item around it that
is the same in both trees.

`harness.py boot-test` shows that such an image also works. It gives items of the firmware that comes with QEMU
other bytes, some of them in packed data, boots it, and waits for the shell. UEFIBuilder of the `root` build makes
these images, from lists as users write them. One of the images gets the same file with nothing corrected. It must
not boot, or the test would prove nothing.

`harness.py tasks-check --every 5` does with UEFIBuilder what people change most: a newer microcode update, a
larger driver or option ROM, a driver more or less, and a patch. It finds the items by itself and looks for the
change in the image that was saved. A refusal is no fault, but read the reasons it counts: a new one, or many more
of one, is worth a look.

Two of its tasks give a microcode update another size, and then `fitread.py` reads the FIT from the bytes of both
images, without the parser: each entry has to lead to the update it led to, or to the new one. That includes the
FITs in copies of the BIOS, which no pointer leads to. After a change of how updates move, do them in every image
that has a FIT, with `--task larger-microcode` and `--task smaller-microcode`. `harness.py layout-check --steps 0`
makes only such changes too, to the first, a middle and the last update of each image, and compares the trees.

After every task `vendorhashes.py` reads the hashes of AMI, Dell, Insyde, Lenovo, Phoenix and the flash descriptor
from the bytes of both images, without the parser. One that was right has to be right again if it could follow the
change (`hashread.py` tells that by the records), and any other one keeps its bytes and is asked about. Three
tasks are for these corrections: `unsigned-hash` changes something under a hash that can follow, in every volume it
stands for, `one-copy` in one of the volumes alone, and `table-checksum` patches an ACPI or Video BIOS table. After
a change of which hashes follow, do the first two in every image.

To replace an item of any image by hand, use `uefitool_snapshot --replace-body PATH FILE -o NEWIMAGE IMAGE`, or
`--replace-item` for the item with its header. PATH is the item's number in the snapshot, such as 0.3.1, and the
effects of the change go to stdout.

## Judging a difference

- **Invalid on a genuine image** is our mistake until proven otherwise. The same wrong checksum in unrelated
  images means a wrong rule. Count the valid ones of the same layout in other images, then try other choices of
  the covered data. Only then is it the image, and one such image gets a note, not a rule.
- **A message in many good images:** group the hits by the file or item that holds the bytes. Most come from one
  or two kinds, and those are data the parser misreads.
- **New records** are tallied by the type and name of the item they land on, not only by result: two valid
  hashes on the wrong items look fine in a total.
- **A comparison with a script of yours** goes item by item, by image and base. Totals that nearly agree can
  hide two gaps.
- **Protected or not** is counted with the parser's own marks, not with the records: a signature over a few
  bytes makes no volume protected.
- **Bytes that move** between neighbouring items, as a partition that ends earlier, are proven by the union of
  their bytes per image.
- **New lines in front of a statement** can cut it off from its comment. Read the diff for that.
- **A file of invalid size:** look at the file in front of it.
- **A mismatch that moves** with the item means a wrong base.
- **A fix that hands data to another parser** can show a bug of that parser. Fix that one in its own commit, first.
- **Brute-force differences** with no change in the normal tree: ask what the normal parse makes of the same
  structure elsewhere. Finds that were wrong before go, and finds that the normal parse takes over move.
- **Messages that are gone:** for each kind, say what it said and where the fact shows now.
- **After a fix that moves items,** compare the addresses as well (`itemdiff --addresses`).
- **Reading a proof** and committing are two steps: a result scrolled past in the same command proves nothing.
- **Counting items** of two snapshots: count the item blocks only. The summary of the brute-force search at the end
  lists items again.
- **One image where the parser and a script of yours disagree** is worth the time: compare both step by step. A key
  with zeros at its top, or a sum that wraps at 32 bits, shows in no other way.
- **An image nobody understands:** find out what it is first. It can be cut, damaged, joined from chips in the
  wrong order, or hold no UEFI at all.
- **Crash regression images** are damaged on purpose: set them apart when reading invalid results.
- **A pin that comes or goes** needs a reason for each kind of item it is on: tally the pins per item type. A field
  masked in a proof comes with a tally of that field.
- **A proof or survey script** is tried on a case with a known answer first, and fails when it compared nothing.
  - It reads the list of its images after what writes the list has ended.
  - After a change of the snapshot's format, every image differs from what an older parser prints. Take the new
    fields out of both sides before you compare.
  A loop with fallbacks reports which one decided, and a surprising tally is checked on one image by hand.
  - Write progress to a file, never through `tail`, which shows nothing until the end.
  - A process pool needs a `__main__` guard, and `python3 -I` doesn't find modules next to the script
    (`sys.path.insert`).
  - `$TMPDIR` differs inside and outside an agent's sandbox: keep a step's scratch files under the builds folder.
  - Machine data (DMI and SMBIOS values): print headers and sizes only. Masking printable runs doesn't hide binary
    values.

Baselines are gzipped, and their info lines start with `  | `. Read them with `snapread.py` or the commands above,
as macOS's `zcat` doesn't take them.

## UEFIFind's default mode

UEFIFind parses UEFI PI and what leads to it (the context's `nonPiParsing` off), and everything with `deep`.
- A new parser of raw areas decides whether it runs in that mode. Gate it by narrowing what the search looks for,
  never by returning early from a shared function, and check every caller of `parseRawArea` that parses a part.
- Parsers dispatched after the `nonPiParsing` check don't run in that mode. Checks at the end of the parse do: ask
  of each new one whether it makes sense while most tables stay whole.
- `harness.py cli` pins the mode's results: run it. `compare HEAD --modes find` shows what the mode lost or
  gained: tally the item types removed and added per image, and name each kind in the commit message.
