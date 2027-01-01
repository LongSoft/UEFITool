# The checks of the builder: findings, changes and new ones

Read this when a check of built images has a finding, and before you change one, write one, or give `tasks-check`
or `boot-test` a new part. Which check runs when is in `builder.md`. What a check does stands at the top of its
script (`rebuildcheck.py`, `boottest.py` and so on): read that first.

## To find the cause of a line

1. Repeat it alone. `tasks-check` prints the command with each finding: keep its `--task`, as `--filter` alone
   gives the image other tasks. Add `--work NEWDIR` here and in later runs: a check empties its folder first, and
   that is where the long run left its logs and files.
2. Is it new? Ask the programs from before your change the same: build `uefitool_snapshot` or `UEFIBuild` of the
   older commit in a tree of its own, and compare both logs.
3. Look at the bytes of the new image before you blame the builder: the line can come from a rule of the parser.
4. Read the whole block of the change in the log, and what the change itself did to the bytes: a body grows by the
   letter Z at its end, and shrinks to its first and last quarter. A microcode update grows by zeros and shrinks at
   its end, with right sizes and checksums (`tests/snapshot/layoutlog.cpp`).
5. Make the change alone: `uefitool_snapshot --remove PATH -o NEW.bin IMAGE` (also `--replace-item PATH FILE`,
   `--replace-body PATH FILE`, `--insert-behind PATH FILE`), then `uefitool_snapshot NEW.bin` for the new tree,
   whose paths can be others. `uefitool_snapshot --layout-log 24 LOG -o SNAP IMAGE` writes the log of one image.
6. After a fix, run the check with `--filter` and the names of all images with findings.
7. Make an image for it when only one real image reaches the case (`crafted-images.md`).

## The build log

`uefitool_snapshot --build-log FILE` builds the image anew from its tree, with every size and checksum calculated
by the builder's own code (`common/builderfields.*`). The log has a line for each thing that isn't as it was:

- `File header checksum: 5Ah, was 3Ch`: the field was wrong by itself.
- `..., as [0.2.11.4] changed`: it was right, and follows a change of that item.
- `File data checksum: 3Dh is right now, as [0.2.11.4] changed`: it was wrong, and the change made it right.
- `kept 3Ch, calculated 5Ah, covered by [0.5.2]`: a hash or signature of that item covers the field. The log names
  at most 16 such items. An item whose records didn't all fit covers everything.
- `Copied, its File data checksum can't follow a change, covered by [0.5.2]`: something in the item could be
  corrected, but the checksum over it has to stay for a hash. The whole item is as it was, without lines for what
  is in it.
- `Unpacked data: changed at 1A0h, packed data kept`: a build without a change packs nothing.
- `Header copied, it states 20000h bytes of a volume of 10000h`: the header of a volume that ends early stays
  whole, as a right checksum would make the parser believe its length. So does that of a volume which a flash map
  shows to go on.
- `Copied, its items have 8h bytes of its Ch`: the items don't fill their parent, a bug of the parser.

The second line of the log says how many bytes changed, and how many of them lie in no field the log names.

`harness.py rebuild-check` compares each log with the snapshot of the same parse. A line that only one side has is
a bug of the parser or of the builder, so never record a log before this check passes:

- Every "invalid" in an info has its line with the same two values, and the other way around.
- A change is the reason only for fields that cover it. A header checksum doesn't cover the data behind the header.
- A field that was wrong before stays wrong only where a record of a hash or signature covers it. If a change below
  makes it wrong, the item has to be copied.
- It can't see a checksum in unpacked data that should have followed a change, as that data isn't parsed again.

## Replaced items

`harness.py replace-check` changes a byte in one item of each kind, and in a second build in packed data, and puts
the bytes back. To judge its findings:

- **Hashes:** the check finds each hash and signature that breaks by comparing both images, and the builder has to
  name the same ones. This proves the ranges of the integrity records: a hash that breaks with no change in its
  ranges has a range that is too short, and one that stays valid over a change has one that is too long. Three
  cases are neither: the stored value or the key is in the replaced item, or the byte changes nothing in what
  packed data gives. A key without an item lies where the security info says.
- **A hash that several items hold** has its record on the first right one. Once that one is changed, another item
  has the record, which doesn't make up for it.
- **Hashes that no signature covers** are calculated anew. `hashread.py` finds them from the `stored-hash` records,
  without the builder. A covered hash stays, and so does the one at the same place of another boot block.
- **Checksums:** the CRC32 of a volume has no "invalid", as the parser only knows a right one, so a volume that had
  one must still have it. The checksum of an ACPI or Video BIOS table that was wrong stays wrong. One in an item of
  its own, which the byte can change, gets its right value again, so that byte can stay the same.
- **Bytes put back:** the image is as it was, but for fields that had been wrong and the ones over them. A volume
  that states more than its place has also gets another length.
- **`packed too large`** lists data that no longer fits its place. That is no fault, but many images with it mean
  that a packer got worse.
- **`other-tree`:** the byte turned its item into another one, as a directory with a wrong checksum isn't a
  directory. The bytes go back into the nearest item around it that is the same in both trees.

## Other sizes and places

`harness.py layout-check` lets files and sections grow, shrink, go away or double, each in a build of its own, and
compares both trees without the builder's help. The changes of the microcode updates of a FIT come on top of
`--steps N`. Each change has a block in the log:

- `# grow by 8h [0.1.0.0] section in the image`: the change, with the path in the image as it was.
- `built moved=1 linked=0 notLinked=0 grown=0 passed=0 reordered=0 widened=0 versions=0`, or `error 6 missing 40h`,
  which needs a reason (`EXPECTED_ERRORS`). `passed`, `reordered` and `widened` count what `RoomSteps` did, and
  `versions` the volumes that became FFSv3. `problem step 3 wasn't needed`: the build fits without its last step
  too.
- `image 5f1c...`: the SHA-256 of what was built, for `layout-compare OLD NEW`. Read there what `fails now` or
  `fails for another reason`. With no change expected, all are `the same`.
- `problem [0.1] now [0.1] has 2 items, not 3`: a difference between the trees that the change doesn't explain, and
  a finding. The one exception is an address that led to free space, where a file lies now, if the outcome asks
  about it (`moved-target`): FITs have entries for such places.
- `message [0.1] warning ...`: what the parser didn't say before. It is explained when it is about the new bytes, a
  hash over the change, or a second file of the same name.
- `effects`, `outcome` and `note`: what the builder tells the user. It has to fit the messages. Drivers start in
  another order (`start-order`) only when files were reordered, or when the change is in an Apriori file.
- `copy [0.0.2]`: where the copy of a doubled item is. Never work that out from paths, as a pad file can stand in
  front of it.

## What people do

`harness.py tasks-check` makes changes with UEFIBuild as users do, and looks for them in the saved image. A refusal
is a finding only for a reason that isn't in `REFUSALS` or `USUAL_REFUSALS`, or if a task is refused in all of 30
images or more. Many more refusals for one reason than before are worth a look too.

- **Microcode:** `fitread.py` reads the FITs from the bytes, without the parser, also those in copies of the BIOS.
  The entry of a new update has to be right behind that of its neighbour, unless the update came to an empty place
  that the FIT lists. Updates in slots with gaps, FITs in copies of the BIOS or in volumes without files, and
  updates alone in their file are rare: a slice of the images can miss them. A FIT that the tree doesn't show has
  to stay as it is.
- **`foreign-driver`** needs another order of files in some images. Files with one GUID have to keep their order,
  and a new start order has to be asked about.
- **`large-volume`** makes a volume larger than 16 MB. Only that one may become FFSv3, and the user has to be
  asked. Many images are refused, as a core can't read FFSv3.
- **`amd-binary`** needs noise in the module, as small changes make the stream shorter: our packer is better than
  the vendors'. `new-amd-binary` with more data than before has to be refused.
- **`coreboot-module`, `coreboot-move`:** `cbfsimage.py` reads both images as coreboot does. All other files have
  to be as they were, and a broken signature of verified boot has to be named by a question.
- **Hashes:** after every task `vendorhashes.py` reads the vendors' hashes from the bytes. One that was right has
  to be right again if it could follow the change (`hashread.py`). Any other one keeps its bytes and is asked
  about.

## Whether it boots

`harness.py boot-test` boots changed firmware of QEMU and VMware Fusion. Read its lines, not only the exit code: a
machine whose program or firmware isn't installed is `skipped`, which counts as no failure. The tests of hashes
need Clang and LLD, and those of Boot Guard `openssl`.

- **An image that must not start** gets its wrong byte where it spoils much. In a text it is one wrong byte of
  code, with which firmware may start.
- **Fusion** runs its AArch64 firmware only on a Mac with an Apple processor. That firmware has no PEI modules.
  Other machines may be running in Fusion: start and stop only by the path of the settings file.
- **Coreboot:** `UEFITOOL_COREBOOT_IMAGE` names an image for QEMU's `q35` with a UEFI payload, a serial console and
  an empty file of some megabytes. The payload needs some KB of free space behind it and then another file: with
  free space only, the large driver doesn't move it, and with a file right behind it, the small one does. It must
  not stop at a wizard on its first start.
- **Steps for more room:** `step 2 gains too little to be tested` means that the packer or the firmware is another
  one, not that the builder is wrong: prepare the image so that the step gains more. A new step can take the
  subject from the test of a later one (`size_for_step`).
- **Another order of drivers** is started ten times (`STARTS_OF_ANOTHER_ORDER`), as firmware can crash in only some
  of its starts.
- **Hashes:** the verifier of the next section runs as a driver and reads the flash of the machine. A wrong hash
  without a question fails the test, and so do a question about a right one and a hash that nobody finds. The hash
  files lie in another volume than the drivers, as no hash can cover itself (`hashimages.py`). In the sealed image
  the initial boot block holds them, so UEFIBuild has to ask. Nothing in the machine enforces the manifests.
- **AArch64:** the first page of the flash and what no volume uses aren't mapped, and a driver that reads there
  ends in an exception (`readable` in `bootmachines.py`).

When you change it:
- **A start that fails once** isn't a flaw of the emulator until it is counted. Start the untouched firmware as
  often as yours, in a loop around the function of `boottest.py` that starts the machine.
- **After a change of a helper,** run the whole boot test, not only one machine.
- **A new machine:** find out which of its volumes have PEI modules or a core, how its shell writes a character
  (one byte or two), and where its serial port is. A driver writes to that by address: the ACPI tables state it for
  a port of the PNP0501 kind.
- **Prepared data** is packed as tightly as the builder does it (LZMA without bits of context), or the test gets
  room that it means to take away.

## A second opinion on hashes

`scripts/verifier/` holds a program in C that finds hashes and signatures in an image, and says whether each is
right and what it covers. It is written from the documents of the formats and shares no code with the parser, the
builder or `vendorhashes.py`. Keep it so: when the two differ, read the document before the parser's code, and add
there what it lacks. It knows only these:

| Mechanism | Covers by |
|---|---|
| `ami-v2`, `ami-v3`, `insyde` | address |
| `phoenix` | offset from the start of the flash; without a clear flash map from the first volume of the raw file or the image that holds it |
| `dell-volume-hash`, `lenovo-obb-digest` | whole volumes |
| `key-manifest-signature`, `boot-policy-signature` | the manifests that the FIT leads to, up to the signature |
| `boot-guard-ibb` | the addresses in the boot policy, those with the flags 0 together |
| `boot-policy-key` | the modulus of the policy's key; the parser has no record of it |

`harness.py verify-check` compares it with the records in the baselines, so `record` a change of the parser first.

- It unpacks nothing: hashes in packed data are counted and not compared.
- It tries every offset of an image that can be at 4 GB, and a hash is right if it is for one of them. When the
  image holds the same bytes twice, either place is right.
- The parser has no records of the manifests of a backup boot block, and one hash for each part of the initial boot
  block, where a policy can have one for each algorithm. The comparison allows for both, but a wrong signature is
  always a finding.
- **After a change of the comparison,** run it over the crafted images and over every image or an even slice, never
  only over those that had findings. An exception, or another way to read an image such as with its boot blocks
  swapped, counts only for the mechanism it was made for, or it hides faults. What an exception leaves out is
  counted.
- **A new format** gets its tests in `test_verifier.py` first, then the code in C, then its name in `MECHANISMS` of
  `verifycheck.py`. Read numbers byte by byte, and check each place with `is_inside` or `range_at` first: images
  state ranges that aren't in them.
- `manifests.py` makes manifests and a FIT for the tests, with keys that `openssl` makes for each run. No key
  belongs into the repository.

## The ELF files of Qualcomm boards

`harness.py elf-check` compares the parser's snapshots, made now, with what `elfread.py` and `elfsigned.py` read
from the bytes. Give it folders of such files too, as most hold no volumes and aren't in the corpus. What both get
wrong shows nowhere, so change `elfread.py` by the page of the format, never by the parser's code. `elfimages.py`
makes such files for tests. The signature of the table of hashes doesn't keep the hashes from following a change.

## What the vendors' own code says

Firmware of AMI and Insyde has a module that checks the vendor's hashes at each start. `harness.py vendor-check`
lets [UEFIEmulate](https://github.com/LongSoft/UEFIEmulate) run it: with the original, with one changed byte in one
range after another until it notices one, and with images after UEFIBuild removed or added a driver. `UEFIEMULATE`
names the folder of its clone and has to be exported. Without it, the check fails.

| Word | Means |
|---|---|
| `right` | the changed byte gave another result, and the new image the same one as the original. No copy of a hash is the old one |
| `unused` | the module rejects the original or notices no changed byte, or no driver is under a hash that can follow. Such an image shows nothing |
| `refused` | UEFIBuild refused the change, or asked about a hash |
| `finding` | the module rejects the new image, nothing changed under the hash, a hash is still the old one, or a program failed |

- A module that never notices anything probably lacks an answer from the rest of the firmware, such as a register,
  a timer that moves on, or the address of Insyde's flash map. Those are in `vendorrun.py`, and UEFIEmulate's
  `--log` prints what a module asks for.
- If the parser puts other bytes in place of a field before it hashes a range, prove here that the firmware does so
  too. Otherwise a changed field hides under a hash called valid.

## Writing a check

- **Three changes** are possible for each kind of item: something in it, all of it, and its body. Two changes at
  once find what one doesn't.
- **Count first** in how many images it has something to do, and write beside the check what it can't reach. Boot
  Guard signs nearly every hash file of a vendor, so a check of hashes that can follow a change works on copies
  without the pointer to the FIT.
- **Put faults in,** as a check that sees nothing also says "0 findings". Break the code it checks, one fault for
  each thing it should see, on an image that has the case: leave out a field, an effect or a part of a range, let
  the builder do nothing or half, and break something that parser and builder share. `mutate` runs only the unit
  tests. For a rule of the check alone, change a real log by hand.
- **Builders with faults** are made in a plain copy of the tree: `rsync` without `.git`, then an empty `git init`,
  as `build` asks git for the list of files, and `UEFITOOL_BUILDS` set to another folder. Put each fault behind an
  environment variable, so that one build serves all, and count how often it fires: one that never does looks like
  a blind check.
- **A comparison of two builds** starts with a proof that they differ in the case it is about.
- **Another program as the judge** says only what it looks at: a vendor's module calls an image right in which
  nothing changed, too.
- **What limits the firmware** is taken from its source, and the check does what the firmware does, without
  calculating a limit. Otherwise it shares the builder's fault.
- **A second reader** of a format, in Python, is compared with the parser over all images once, and each difference
  is explained before the check counts.
- **Random changes** to small made-up volumes are cheap and find wrong refusals.
- **An even slice** first (`--every 5`), after each change of a check too: `--every 40` can miss a fault of the
  check.
- **Exemptions:** each `continue` is a class of findings nobody sees. It has a condition of its own that is proven
  with the format, a test, and a count that is printed. An excuse that always fits, such as "a hash covers it",
  hides faults.
- **A crash** of the tool, a log without an end and a line it doesn't know are findings.
- **It knows items by their place,** never by name or contents, as two items can share both. Names of types and
  subtypes come from the `...ToUString` functions.
- **It reads fields** of a log, never its sentences, and compares everything: only what it prints is shortened.
- **Read the check again** when the builder learns something: "packed data keeps its size" became wrong that way.
- "Can be changed" is said of a format only after the fields of a changed image were looked at. A checksum that
  only the info calls wrong brings no message.
- **Numbers in a report** come from the final code: repeat the survey after the last fix, and explain each number
  that moved from the bytes.

## Writing a task for `tasks-check`

- The new bytes have to differ from the old ones, or the tool says that nothing changes. A stream packed with the
  vendor's own settings can be the same one.
- A line of a list names an item by its path only below a line `image` with the SHA-256 of the image.
- Take files from `changeable_files`: it passes over volumes of older Phoenix firmware.
- Change data, not code: code without relocations is refused, and rightly. Cap the noise, or few images have the
  room.
- Name the refusals that are right for it (`REFUSALS`).
- Hashes that can follow need a copy without the pointer to the FIT, as in `vendor-check`.
- Run it alone once, with `--task NAME --every 5`, and compare the number of images it changed with the number you
  counted.
