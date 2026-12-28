# The checks of the builder: findings, changes and new ones

Read this when a check of built images has a finding, and before you change one, write one, or give `tasks-check`
or `boot-test` a new part. Which check runs when is in `builder.md`.

## To find the cause of a line

1. Repeat it alone. `tasks-check` prints the command with each finding. Give the image's name and `--task`, as an
   image gets its tasks by its place in the list, and with `--filter` it has another place. Add `--work NEWDIR`:
   the command empties its folder first, and that is where the long run left the files of the finding.
2. Ask the program from before your change the same (`UEFIBuild` or `uefitool_snapshot --insert-behind`). A
   question or a refusal that it has as well isn't new.
3. Look at the bytes of the new image before you blame the builder: the line can come from a rule of the parser.
4. Read the whole block of the change in the log, not only the line. Look at what the change itself did to the
   bytes: a body grows by the letter Z at its end, and shrinks to its first and last quarter. An update grows by
   zeros and shrinks at its end, with right sizes and checksums (`changesOf` and `resizedUpdate` in
   `tests/snapshot/layoutlog.cpp`).
5. Make the change alone: `uefitool_snapshot --remove PATH -o NEW.bin IMAGE` (also `--replace-item PATH FILE`,
   `--insert-behind PATH FILE`), then `uefitool_snapshot NEW.bin` for the new tree.
   `uefitool_snapshot --layout-log 24 LOG -o SNAP IMAGE` writes the log of one image. Paths are those of one image:
   after a change they can be others, so read the snapshot of the new image before you use one there.
6. Run the check again with `--filter` and the names of all images with findings, and with a `--work` of its own,
   or it empties the folder with the logs of the long run. Later code may have fixed some.
7. Make an image for it when only one real image reaches the case (`crafted-images.md`).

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
- `Unpacked data: changed at 1A0h, packed data kept`: a build without a change packs nothing, so nothing of it
  reaches the image. Any other build packs changed data again.
- `Copied, its state isn't valid`: a deleted or unfinished file, taken whole.
- `Header copied, it states 20000h bytes of a volume of 10000h`: the header of a volume that ends early stays
  whole, as a right checksum would make the parser believe its length.
- `Copied, its items have 8h bytes of its Ch`: the items don't fill their parent, a bug of the parser.

The second line of the log says how many bytes of the image changed, and how many of them lie in no field the log
names.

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
    files follow. A hash that something covers stays, and so does the one at the same place of another boot block.
    In a replaced item only the hash of a flash descriptor is new.
  - The checksum of an ACPI or Video BIOS table follows a change in it if it was right. One that was wrong stays,
    and one the change made right by chance is corrected when the byte is put back.
  - The bytes of a signature can have room next to it. The parser tells whether a change there breaks it.
- A packed file of coreboot can get another size, move, and leave an empty file. `cbfsread.py` follows the lines of
  the log about that: the files have to make up a file system without gaps or overlaps, and only their places may
  have other bytes.
- The changes of items on a recovery path are the ones the builder names.
- With the bytes back, the image is as it was. Only a field that had been wrong, and the ones over it, differ.
- An item with its own bytes in its place, and zeros for its checksums, changes nothing but its wrong fields: the
  builder calculates what the vendor did, with the sizes of header and tail read from the bytes. A volume that
  states more than its place has also gets another length.
- A hash that no signature covers follows a field that these two builds correct, and so do the fields over it.

A second build does the same to an item in packed data, one for each compression that can be packed. Its sections
of the log begin with `packed`:

- The data of each packed section around the change is compared as the image is: only the byte and the fields over
  it may differ. In the image, the packed bytes may differ too, as the packer is another one than the vendor's.
- A compressed BIOS binary of AMD's can get another size, which its header states. The sizes of the section and the
  file around it differ by as many bytes then. One in no file takes bytes of the padding behind it or leaves more
  there, and the log has a line with their number.
- Data that gets too long for its place is listed under `packed too large` and left out of the build. That is no
  fault: the command prints how many images have some. Many of them at once mean that a packer got worse.
- Hashes, fields and recovery paths are compared as above.

After a change to the check, try it on builders with a fault: leave out a field, an effect, or a part of a range.
A check that still passes proves nothing about that part. Quicker for a rule of the check alone: a real log, with a
fault put in by hand, such as a hash without its field or with one byte more.

A changed byte can turn its item into another one: a directory with a wrong checksum isn't a directory. The parser
then finds other items there, the log says `other-tree`, and the bytes go back into the nearest item around it that
is the same in both trees.

To replace an item of any image by hand, use `uefitool_snapshot --replace-body PATH FILE -o NEWIMAGE IMAGE`, or
`--replace-item` for the item with its header. PATH is the item's number in the snapshot, such as 0.3.1, and the
effects of the change go to stdout.

## Other sizes and places

`harness.py layout-check` makes `--steps N` changes in every image, each in a build of its own: files and sections
grow by 1h, 8h and 1000h, shrink, go away or are doubled. The changes of the microcode updates of a FIT come on top
of these N. It parses every result and compares both trees without the builder's help. Each change has a block in
the log:

- `# grow by 8h [0.1.0.0] section in the image`: the change. Paths are those of the image as it was.
- `built moved=1 linked=0 notLinked=0 grown=0 passed=0 reordered=0 widened=0 versions=0`, or
  `error 6 missing 40h`. A build may fail for lack of room or an item that has to stay, and then gives a reason
  (`EXPECTED_ERRORS`). `passed`, `reordered` and `widened` count what the steps for more room did (`RoomSteps`).
  Such a build is made once more without its last step, and `problem step 3 wasn't needed` says that it fits
  without that one too. `versions` counts the volumes that became FFSv3, which has to be asked about, and so
  does a larger window (`widened`).
- `image 5f1c...`: the SHA-256 of what was built. `harness.py layout-compare OLD NEW` compares the logs that two
  runs with `--keep-logs` left in their folders. Run it for every change to the builder, with the programs from
  before and after it, and read what `fails now` or `fails for another reason`: the checks only judge images that
  were built, so a refusal that got worse shows nowhere else. With no change expected, all have to be `the same`.
- `problem [0.1] now [0.1] has 2 items, not 3`: a difference between the trees that the change doesn't explain, the
  item before and after it. These come from the comparison of the check itself, and each is a finding. The one
  exception is an address that led to free space, where a file that passed others lies now, if the outcome asks
  about it (`moved-target`): FITs have entries for such places.
- `message [0.1] warning ...`: what the parser says now and didn't before. It is explained when it is about the new
  bytes themselves, about a hash over the change, or about a second file of the same name.
- `effects`, `outcome` and `note`: what the builder tells the user. The outcome has to fit the messages and
  effects.
- `copy [0.0.2]`: where the copy of a doubled item is. A check reads where things are from the log, and never works
  it out from paths, as a pad file can stand in front of the copy.

## What people do, and whether it boots

`harness.py tasks-check --every 5` does with UEFIBuild what people change most: a newer microcode update, a
larger driver or option ROM, a driver more or less, and a patch. It finds the items by itself and looks for the
change in the image that was saved. A refusal is no fault, but read the reasons it counts: a new one, or many more
of one, is worth a look. A task that is refused in all images is a finding once there are 30 of them.

Two of its tasks give a microcode update another size, and then `fitread.py` reads the FIT from the bytes of both
images, without the parser: each entry has to lead to the update it led to, or to the new one. That includes the
FITs in copies of the BIOS, which no pointer leads to. After a change of how updates move, do them in every image
that has a FIT, with `--task larger-microcode` and `--task smaller-microcode`. `harness.py layout-check --steps 0`
makes only such changes too, to the first, a middle and the last update of each image, and compares the trees.

The tasks `microcode-insert` and `microcode-remove` change the number of updates, and with it that of the entries.
`fitread.py` then works out from the old bytes which entries each FIT has to have, and compares them in their
order: a new one right behind that of the neighbour, unless the update came to an empty place that the FIT lists.
The new update is for a CPU that doesn't exist, and in every second image it is as small as one can be. Many
images refuse it for lack of room. Updates in slots with gaps, FITs in copies of the BIOS or in volumes without
files and updates that are alone in their file take other paths through the code. They are rare, so a slice of the
images can miss them. A FIT that the tree doesn't show is in data that the tool doesn't take apart, and has to
stay as it is.

The task `foreign-driver` puts a driver that packs badly into the volume with the DXE core. Some images only have
room for it once their files get another order, so it is the one to run after a change of these steps. It reads the
files from the bytes: all others have to be there as they were, those with one GUID in their order, and a new start
order has to be asked about. An image without enough room takes all steps, which can last a minute.

The task `large-volume` puts a file of zeros into the first FFSv2 or FFSv3 volume of 15 MB or more that lies in a
section with a short header, and makes it larger than 16 MB. In packed data the zeros take next to no room. The
section around the volume needs a longer header then, which only FFSv3 has. The volume has to begin where it did,
no other volume may become FFSv3, and the user has to be asked about the one that does. Many images are refused, as
a core can't read FFSv3. This task names the reasons that are right for it, and a refusal for any other one is a
finding.

The task `amd-binary` changes a module in a compressed BIOS binary. Small changes make the stream shorter, as our
packer is better than the vendors', so every second image gets noise in half of its largest module. The task
unpacks the binary from the bytes of the new image with Python's zlib: the header has to state where the stream
ends. `new-amd-binary` replaces a whole binary: by one with the same data in a stream of another size, or by one
with more data, which has to be refused.

The tasks `coreboot-module` and `coreboot-move` change a module in a packed file of coreboot: a little, so that the
file mostly stays in its place, or with so much noise that it has to move into an empty file. `cbfsimage.py` goes
through the files of both images as coreboot does, without the parser, up to the end of the area of the flash map
that they start in. All other files have to be where and as they were, each stream has to unpack to the size its
header states, and hashes that were right have to be right again. The module also verifies the signatures of
verified boot: one that breaks has to be named by a question.

After every task `vendorhashes.py` reads the hashes of AMI, Dell, Insyde, Lenovo, Phoenix, the flash descriptor and
the segments of ELF files from the bytes of both images, without the parser. One that was right has to be right
again if it could follow the change (`hashread.py` tells that by the records), and any other one keeps its bytes
and is asked about. Three tasks are for these corrections: `unsigned-hash` changes something under a hash that can
follow, in every volume it stands for, `one-copy` in one of the volumes alone, and `table-checksum` patches an ACPI
or Video BIOS table. After a change of which hashes follow, do the first two in every image.

`harness.py boot-test` shows that such an image also works. It gives items of the firmware that comes with QEMU
and VMware Fusion other bytes, some of them in packed data, boots it, and waits for the shell. UEFIBuild of the
`root` build makes these images, from lists as users write them. One of the images gets the same file with nothing
corrected. It must not boot, or the test would prove nothing. Read its lines, not only the exit code: a machine
whose program or firmware isn't installed is `skipped`, and that counts as no failure.

The AArch64 firmware of QEMU also starts its drivers from a volume of more than 16 MB. The volume in flash has the
PEI core in it, so the builder refuses to make it FFSv3, and the test does that itself first. The same large volume
in one of version 2 must not start, and the firmware says why.

The machines are in `bootmachines.py`. Fusion runs its AArch64 firmware only on a Mac with an Apple processor. That
firmware goes from a SEC core straight to the DXE core, so nothing with PEI modules is tested there. Other machines
may be running in Fusion, so start and stop only by the path of the settings file. A driver writes to the serial
port of its machine by address: another machine needs its own, which the ACPI tables state for a port of the
PNP0501 kind.

`boot-test` also starts coreboot, if `UEFITOOL_COREBOOT_IMAGE` names an image for QEMU's machine `q35` with a UEFI
payload, a serial console and an empty file of some megabytes. None is installed with QEMU, so it is `skipped`
without the variable. The payload gets a new driver, once in its place and once so large that it has to move. The
same payload packed with LZ4 is started as well, if it fits into the largest empty file: only repeats of one byte
are packed in it, so no other packer is needed. Do this after a change of how coreboot's files are packed or move.

The payload has no shell: a start ends when its boot manager finds nothing to boot, and the new driver has to have
written its line before that. A wrong byte in a text of LZ4 is only one wrong byte of code, with which the firmware
may start, so the image that must not start has it in the first token.

QEMU's AArch64 firmware is also started from an ELF file with the hashes of its segments, as Qualcomm boards have
them (`SignedElf`). QEMU starts the loader of `elfloader.c` first. It hashes each segment where the firmware will
run from, compares it with the table in the file, and turns the machine off if one is wrong. The file with a new
driver has to run, and the same file with the old hash must not. The loader doesn't look at signatures.

Its images for the steps that make room (`RoomSteps`) are prepared to need one: the free space is filled up but for
what the step under test lacks, which the log of a build without any free space says. When it stops with
`step 2 gains too little to be tested`, the packer or the firmware of the machine is another one, and nothing is
wrong with the builder yet: prepare the image so that the step gains more. `size_for_step` gives the driver a size
that only the step under test can make room for, so a new step in front of it can leave the test without its
subject. Only the x86-64 firmware shows that a packed file can pass another one, as nothing passes one in a volume
with a SEC core or the PEI core.

An image whose drivers start in another order starts ten times (`STARTS_OF_ANOTHER_ORDER`). Firmware can crash in
only some of its starts when a driver comes before one that it needs, so one good start proves nothing.

The tests of hashes in `boot-test` put the verifier of the next section among the drivers, where it reads the flash
of the running machine. `hashimages.py` makes the hash files a vendor's build would have, over the volume with the
drivers. They lie in another volume, as no hash can cover itself. Three images are booted: as prepared, after
UEFIBuild added a driver, and the changed one with the old hashes. In the last one each hash whose bytes changed
has to be wrong. What UEFIBuild asked has to agree with the verifier: a wrong hash without a question fails the
test, and so does a question about a right one. Its log has to state each hash it calculated anew, and the verifier
has to find as many hashes of each kind as the image has. A hash that nobody finds is no right one. These tests
need Clang and LLD in the PATH, and are `skipped` without them.

On x86-64 these images also have a FIT and signed manifests of Boot Guard (`signed_images`), if `openssl` is
installed. The key is made for the run and deleted before the first start. Nothing in the machine enforces the
manifests; only the verifier reads them. In the open image, the initial boot block doesn't hold the hash files,
so UEFIBuild can calculate them anew. In the sealed one it does. There UEFIBuild has to ask before it breaks
a signature or leaves a hash wrong, and the machine has to find those wrong and no others.

A driver can't read all of the flash on AArch64: the first page and what no volume uses aren't mapped, and reading
there ends in an exception. `readable` in `bootmachines.py` says what can be read.

## A second opinion on hashes

`verifier/` holds a program in C that finds hashes and signatures in an image and says of each whether it is
right and what it covers. It is written from the documents of the formats and shares no code with the parser, the
builder or `vendorhashes.py`. Keep it so: when the two differ, read the document again before you look at the
parser's code, and when the document doesn't say it, add a sentence there. The program knows only what this list
has:

| Mechanism | Covers by |
|---|---|
| `ami-v2`, `ami-v3`, `insyde` | address |
| `phoenix` | offset from the start of the flash; without a clear flash map from the first volume of the raw file or the image that holds it |
| `dell-volume-hash`, `lenovo-obb-digest` | whole volumes |
| `key-manifest-signature`, `boot-policy-signature` | the manifests that the FIT leads to, up to the signature |
| `boot-guard-ibb` | the addresses in the boot policy, those with the flags 0 together |
| `boot-policy-key` | the modulus of the policy's key; the parser has no record of it |

`harness.py verify-check` compares it with the records in the baselines, over every image in a few minutes. It
reads what `record` wrote and not what the parser says now, so record a change of the parser first. A hash of a
vendor that comes out right proves that we know what it covers. The program doesn't unpack anything, so it
counts what lies in packed data and doesn't compare it. It tries every offset of an image that can be at 4 GB, and
a hash is right if it is for one of them. When the image holds the same bytes twice, either place is right.

The parser verifies the manifests of the last boot block only, so those of a backup have no records, and it records
one hash for each part of the initial boot block, though a policy can have one for each algorithm. The comparison
allows for both, but a wrong signature is a finding even if the parser has no record of it.

`manifests.py` makes manifests and a FIT for the tests, signed with keys that `openssl` makes for each run. No key
belongs into the repository.

After a change of the comparison, run it over every image or an even slice, never only over those that had
findings: a rule for equal verdicts made false findings in images that had none before. An exception is as narrow
as its reason, and what it leaves out is counted: one for the text "Boot block backup" alone hid right verdicts.

A new format gets its tests in `test_verifier.py` first, then the code in C, then its name in `MECHANISMS` of
`verifycheck.py`. Read numbers byte by byte, and check each place with `is_inside` or `range_at` before you read
there: images state ranges that aren't in them.

## The ELF files of Qualcomm boards

`elfread.py` reads these files, their hashes and signatures from an image's bytes, with the arithmetic of
`elfsigned.py`, and shares no code with the parser. `harness.py elf-check` compares it with the snapshots that the
parser makes now, so nothing has to be recorded first. It takes files and folders too: run it over all the files
you have, as most of them hold no volumes and aren't in the corpus. What both get wrong shows nowhere, so change
`elfread.py` by the page of the format and never by the parser's code.

`elfimages.py` makes such files for tests, crafted images and the boot test. The tests sign them with keys that
they make for each run. `tasks-check` takes the hashes of segments for vendor hashes (`vendorhashes.py`), and
`hashread.py` knows that the signature of their table doesn't keep them from following a change.

## What the vendors' own code says

Firmware of AMI and Insyde has a module that checks the vendor's hashes at each start. `harness.py vendor-check`
lets [UEFIEmulate](https://github.com/LongSoft/UEFIEmulate) run it, which runs single modules of a firmware.
`UEFIEMULATE` names the folder of its clone, and without it the check is skipped. The Python in its `.venv` is
used if there is one.

For each image the module runs with the original, then with one changed byte in one range after another until
it notices one, and last with the image after UEFIBuild removed a driver from that range. If that is right, it
runs once more for an image with a driver added next to the DXE core, where AMI's hash may have to cover more.

| Word | Means |
|---|---|
| `right` | the changed byte gave another result, and the new image the same one as the original. No copy of a hash is the old one |
| `unused` | the module rejects the original, or notices no changed byte, or no driver is under a hash that can follow. Such an image shows nothing |
| `refused` | UEFIBuild refused the change, or asked about a hash |
| `finding` | the module rejects the new image, nothing changed under the hash, a hash is still the old one, or a program failed |

- A module reads only one copy of the hashes, such as the last flash map of an image. For the others the check only
  looks at the bytes: a hash can't stay the same when a byte under it changed.
- Where Boot Guard signs the file with the hashes, no hash in it can follow. The check works with a copy without
  the pointer to the FIT, as if nothing were signed. The module still hears that Boot Guard found the boot block
  right, as some versions check nothing otherwise.
- A verdict can be anything: a status code and an endless loop, the boot mode, a PPI, a byte in a HOB. So the check
  compares all of that instead of knowing one. A module that passes on the hash it calculated has to give the one
  that the new image holds.
- What the module needs from the rest of the firmware is in `vendorrun.py`: the value of a register, a timer that
  moves on, or the address of Insyde's flash map. A module that never notices anything probably needs one more such
  answer. UEFIEmulate's own `--log` (see its `README.md`) prints what a module asks for.
- A vendor without any image that is `right` fails the check if there were many of its images, or if UEFIBuild
  refused one: nothing was shown then.
- Insyde's module looks only at boot volumes that can't change. The other areas of the map are for other modules.

## Writing a check

- **Three changes** are possible for each kind of item: something in it, all of it, and its body. Both important
  faults of one feature were in the second, and all checks tried only the first.
- **What it can't reach** is written beside the check. One that changes a byte never made packed data grow, as our
  packer is better than the vendors'.
- **A line of the log with a reason** names the change in that very item, which only a test with two changed items
  can tell.
- **Count first** in how many images it has something to do. Boot Guard signs nearly every hash file of a vendor,
  so a check of hashes that can follow a change had few images until it worked on copies without the pointer to the
  FIT.
- **Put faults in.** "0 findings" over every image is also what a check says that sees nothing. Break the code it
  checks, one fault for each thing it should see, and see each one found, on an image that has the case. `mutate`
  doesn't do this, as it runs only the unit tests.
- **Builders with faults** are made in a plain copy of the tree: `rsync` without `.git`, then an empty `git init`,
  as `build` asks git for the list of files. Put each fault behind an environment variable of its own. One build
  (`UEFITOOL_BUILDS` set to another folder) then serves all of them, and without a variable it is the comparison.
  - Print that the fault happened, and count it. One that never fires looks like a check that sees nothing.
  - Among the faults are a builder that does nothing, one that does half, results that vanish, and one that parser
    and builder share.
- **A comparison of two builds** starts with a proof that they differ in the case it is about: both had the change
  once.
- **Another program as the judge** says only what it looks at. A vendor's module called an image right in which
  nothing had changed, as it calls the original right too.
- **Each `continue`** in a comparison is a class of findings nobody sees. Go through them one by one, with a test
  each.
- **Names** of types and subtypes come from the `...ToUString` functions, never from memory, with a test for each.
- **What limits the firmware** is listed from its source before the code, and the check does what the firmware
  does, without calculating a limit. An independent check had the builder's fault, as both came from the same
  picture.
- **Random changes** to small made-up volumes, judged by rules of their own, are a cheap net: 10,000 take half a
  minute, and they found refusals that no other check saw.
- **An even slice** first (`--every 5`), after each change of a check too: `--every 40` had no image that showed a
  fault of the check itself.
- **What the task's own files bring** (a copied driver brings all that it has) is left out of a count that compares
  the old and the new image.
- **A crash** of the tool, a log without an end and a line it doesn't know are findings, not images without one.
- **Every exemption** has a condition of its own, is proven with the format, and is counted and printed. An excuse
  that always fits, such as "a hash covers it", hides faults. What an independent reader leaves out is printed too.
- **It knows items by their place,** never by name or contents: names are for people, and two items can share one.
- **It reads fields** of a log, never its sentences.
- **It compares everything** and shortens only what it prints.
- **A second reader** of a format, in Python, is compared with the parser over all images once, and each difference
  is explained before the check counts. Some are faults of the parser.
- **Read the check again** when the builder learns something: one written for "packed data keeps its size" was
  wrong once it could grow.
- **Look where a thing nearly always is** before you search everywhere: five times faster, with the same result.
- **Processes, not threads,** for work in Python itself (with a `__main__` guard), and threads for other programs.
- "Can be changed" is said of a format only after the fields of a changed image were looked at. A checksum that
  only the info calls wrong brings no message.

**Numbers in a report** come from the final code. Repeat the survey after the last fix, and give each number that
moved its reason from the bytes. How often users are asked is such a number.

## Writing a task for `tasks-check`

- The new bytes have to differ from the old ones, or the tool says that nothing changes. A stream packed with the
  vendor's own settings was the same one.
- A line of a list names an item by its path only below a line `image` with the SHA-256 of the image.
- Take files from `changeable_files`: it passes over volumes of older Phoenix firmware.
- Change data, not code. Code without relocations is refused, and rightly.
- Cap the noise. Half of a module as noise had room in one image, and with a cap in three.
- Name the refusals that are right for it (`REFUSALS`). Any other one is a finding.
- Hashes that can follow need a copy without the pointer to the FIT, as in `vendor-check`.
- Run it alone once, with `--task NAME --every 5`: `--every` without it deals the tasks out over the images, and a
  fault stayed unseen that way.
- Before you call it clean, compare the number of images it changed with the number you counted.

## Changing the boot test

- **A start that fails once** isn't a flaw of the emulator until it is counted. Start the untouched firmware of the
  machine as often as yours, each only until all drivers ran: 40 starts take about a minute. A crash now and then
  came from the order of two drivers. So one good start proves nothing about an order either. No command starts an
  image more than once: write a loop around the function of `boottest.py` that starts the machine, and count the
  bad starts of both images over the same number.
- **After a change of a helper** in `boottest.py`, run the whole boot test, not only the machine you had in mind.
- **A new machine:** find out first which of its volumes have PEI modules or a core, how its shell writes a
  character (one byte or two), and where its serial port is.
- **Prepared data** is packed as tightly as the builder does it (LZMA without bits of context), or it has room that
  the test means to take away.
- **An image that must not start** gets its wrong byte where it spoils much.
- **A test that looks for wrong results** counts the right ones too: without the pointer to the FIT nothing was
  found, and so nothing was wrong.
- **Code before the firmware:** QEMU's `-device loader,file=FILE,cpu-num=0` starts it, as a boot loader would run.
