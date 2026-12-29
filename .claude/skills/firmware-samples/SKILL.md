---
name: firmware-samples
description: Unpack firmware packages and dumps, find the images in them, check them against the parser and add the new ones to the local UEFITool test corpus. Use it whenever the user has firmware files or a vendor update package (.exe, .cab) to add, wants images added to, removed from or renamed in the corpus, or asks whether it holds a real sample of a format.
---

# Firmware samples for the UEFITool corpus

Every step is a command of `scripts/samples.py` (`python3 -I`, see `--help`). Lists have one path per line, as
paths can contain spaces. `references/corpus.md` has the layout of the corpus, its names, and the vendor formats
that `unpack` knows.

## Ground rules

- **Stays local:** the images are vendor binaries. Never upload them or put them into the repository.
- **Never skip a vendor package** (`.exe`, `.cab`, self-extractors, packages of OEMs and AMI). A missing tool is
  reported once and skipped, so install all of them first:
  - innoextract and 7zz;
  - unar, for RAR: Homebrew's 7zz lists such archives, but leaves an empty file for each entry;
  - BIOSUtilities with a venv, in `~/UEFILab/tools/corpus-tools` (`UEFITOOL_CORPUS_TOOLS`). When you run it by
    hand, its `-o` folder must exist, or it writes elsewhere.

## Which images are wanted

- **Formats that only crafted images reach** need real ones most: `harness.py coverage --only-in crafted` (the
  `uefitool-harness` skill) lists their code.
- **Formats whose support waits for a real image** are in `WANTED` in `scripts/samples.py`, with the text that
  shows them in a snapshot. `check` names them. Add a format there when its support is deferred.
- **Your own devices:** dumps of their flash chips, and the vendor's updates for them.

## Steps

The steps make the corpus, `~/UEFILab/corpus`, when it isn't there.

1. **Set up:** put each sample into `ROOT/<source>-<number>-<label>/dl/`. Every later step takes the origin from
   this name. The source is a tag of lowercase letters from the corpus's `meta/projects.json`
   (`samples.py tag TAG DESCRIPTION` adds one), and the number tells its samples apart, or is 0. A folder goes in
   with `samples.py stage SOURCE... ROOT/<folder>`, which zips it, as `unpack` skips folders in `dl/`.
2. **Unpack:** `samples.py unpack ROOT` opens installers, archives, and archives inside them, whatever their names
   end in. What nothing opens, unpack by hand into `x/`, and add an unpacker with a test. Intel's `.BIO` updates
   aren't whole images: see `references/intel-bio.md`.
3. **Collect:** `samples.py collect ROOT --out ROOT/candidates.txt --exclude <earlier lists>` lists the files of 64
   KB to 256 MB that can be images and are new.
4. **Check:** build first, then `samples.py check ROOT/candidates.txt`. It parses every candidate with the plain,
   sanitizer and Qt builds. Its marks:
   - `BAD`: a bug of the parser, to fix before anything is added, or an image that takes over 30 seconds. Try that
     one again on a quiet machine.
   - `NOFW`: the parser found only padding, such as in the dump of a second chip. Don't pick it.
   - `TEXT`: a text file, such as hex records. Curate leaves it out.
   - `wanted:`: a format that waits for a real image. Pick it, and tell the user.

   ME regions, ME update images and files with one CSE partition, such as updates of the Integrated Sensor Hub, are
   firmware to pick.

   **Read the messages of the good ones too.** An error on an undamaged vendor image, or an offset that can't be,
   is more often a mistake of the parser than of the image.
   - Group the warnings of the new images by their number, and look at one image for each number that several have:
     a rule that is too strict shows this way.
   - The descriptor's checks (IFD-012 and IFD-013) can be right on a coreboot image: look at the bytes that differ.
   - When UEFITool asks for a sample because of the processor, add it to `common/knownprocessors.cpp` once the
     images are parsed right, as a change of its own.
   - Compare two images by their files, as a set of GUIDs and body hashes. FFSv1 files can have a tail of 2 bytes,
     which isn't part of the body. Write GUIDs as UEFITool shows them, not as the hex of their bytes.
5. **Pick:** `samples.py pick LIST` copies the files to the corpus's `downloads/projects-picked/`, with the name of
   the sample folder in front. It can run again after a stop. Write the paths to keep into a list of their own:
   - Take the images only: `collect` keeps ELF files, as Qualcomm's XBL is one, so tools for Linux are in its list.
   - Take the flash image, not the package it came from, and never both. A signed container is a sample of its own
     only when the corpus lacks its kind of signature.
   - No microcode or controller firmware alone, and no recovery tools.
   - Join the files of one flash, one for each chip, into one image. Join BIOS Guard packages by their block
     addresses, without the backup copies.
   - `pick` leaves out Windows programs, whatever their names end in. Flashers often hold the image as a resource,
     which begins with `$_IFLASH_BIOSIMG` and the size.
   - It also leaves out files on the exclusion list, and says why. The reason can be out of date when the parser
     has learned something since: `--again` brings such a file back.
6. **Curate:** `samples.py curate` rebuilds `images/`, checks that every old name still has the same file (or puts
   everything back), and records baselines for the new images.
   - **Not while a parser change is open:** the new baselines would record it. Or give curate copies of the
     programs of the last commit (`harness.py copy-programs DIR`, then `UEFITOOL_BUILDS=DIR` and `--as-built`).
   - No `check`, `record` or `distill` may run meanwhile, as `images/` is replaced.
   - Read each new name right after it. Only images just added can still get another name
     (`references/corpus.md`, Names).
   - Find out why for each file it names as `LEFT OUT:`. Only files with a strong signature of firmware get in
     (`HINTS` in `scripts/unpack.py`). Some count only at the start of a file, such as most capsule GUIDs.
   - After changing `HINTS`: `samples.py rehint`, then `curate`, and check that no image was added or lost.
   - Finish with `harness.py check`: nothing old may change.
7. **Quick set:** `harness.py distill --add NAME...` with the new names (it needs the `cov` build). An image joins
   only when it takes a branch or shows a shape of tree that the set lacks. Without a quick set, run
   `harness.py distill` once.

## The scripts' tests

After a change of a script, add a test in `tests/` and run `harness.py selftest`. Names in the corpus must never
change, so a test holds how each kind of file is named. A test of a format takes a header as fixed bytes, not the
constants of the code it tests.
