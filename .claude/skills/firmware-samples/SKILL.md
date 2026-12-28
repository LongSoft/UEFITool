---
name: firmware-samples
description: Unpack firmware packages and dumps, find the images in them, check them against the parser and add the new ones to the local test corpus in ~/UEFITool-corpus. Use it whenever the user has firmware files or a vendor update package (.exe, .cab) to add, wants images added to the corpus, removed or renamed in it, or wants to know whether the corpus holds a real sample of a format.
---

# Firmware samples for the UEFITool corpus

Every step goes through `scripts/samples.py` (`python3 -I`, see `--help`), rather than shell loops, which split
paths with spaces (or, in zsh, leave an unquoted `$LIST` unsplit). Paths can contain spaces, so lists have one
path per line. The corpus layout is in `references/corpus.md`.

## Ground rules

- **Stays local:** the images are vendor binaries. Never upload them or put them into the repo.
- **Vendor packages are never skipped:** `.exe`, `.EXE`, self-extractors, OEM and AMI packages,
  `.cab`. The tools:
  - innoextract;
  - BIOSUtilities in `~/UEFITool-corpus-tools/BIOSUtilities` by default, run from its own folder with the venv
    in `~/UEFITool-corpus-tools/venv` (`UEFITOOL_CORPUS_TOOLS` moves both). Its `-o` folder must exist first,
    otherwise it writes elsewhere;
  - 7zz, which also opens `.cab`;
  - unar, for RAR archives and RAR self-extractors: Homebrew's 7zz lists them but can't decode them, and
    leaves an empty file per entry.

  A missing tool is reported once and skipped, so install them all before unpacking.

## Where images come from

- **Your own devices:** dumps of their flash chips, and the vendor's update packages for them. They have no number
  and go in as `ROOT/<tag>-0-<label>/dl/`; add the tag first (`samples.py tag`).
- **A format only crafted images reach:** `harness.py coverage --only-in crafted` (the `uefitool-harness`
  skill) lists the parser code no real image reaches; those formats need images most. Support for a new
  format waits for its first real image (AGENTS.md, real samples first). The formats deferred so far are in
  `WANTED` in `scripts/samples.py`, with the text that shows them in a snapshot, and `check` names them (step
  4). Now: Boot Guard v2 manifests signed with an ECC key (key algorithm 0023h, signature scheme 18h ECDSA or
  1Bh SM2). When support for another format is deferred, add it there.

## Steps

A new corpus needs nothing in advance: the steps make `~/UEFITool-corpus` as they go.

1. **Set up:** put each sample into `ROOT/<source>-<number>-<label>/dl/`. The source is a short lowercase tag (see
   the corpus's `meta/projects.json`), the number is 0 or tells samples of one source apart, and the name gives
   every later step the sample's origin. A file saved without an extension is fine: archives are recognised by
   their first bytes. A folder goes in with `samples.py stage SOURCE... ROOT/<folder>`, which zips folders, because
   `unpack` skips folders in `dl/` (it says so for each).
2. **Unpack:** `samples.py unpack ROOT`. It runs innoextract, BIOSUtilities, 7zz and unar on installers, 7zz or
   unar on archives (and on archives inside them, found by name or first bytes, tar by its `ustar` at 101h), 7zz on
   shell scripts with an archive appended (Dell's Linux `.BIN` packages), then BIOSUtilities over everything
   unpacked, which opens the flash tools' own self-extractors (Insyde iFdPacker, for one). It also opens the
   archives in what it unpacked, up to eight levels deep, and programs that carry an archive after their code with
   7zz (Intel's ME update tool with its `me.bin`), and decodes five vendor formats itself: ThinkPad `.FL1`, Dell
   `$RBU`, HP's signed BIOS packages, Microsoft's Surface capsules, and Intel flash images behind controller
   firmware (see `references/corpus.md`). For a format nothing opens, unpack it by hand into `x/` and add an
   unpacker with a test. Intel's `.BIO` updates need a dump of the same board to become an image:
   `scripts/intel_bio.py`, see `references/intel-bio.md`. Folders in `dl/`, such as the one megadl leaves, are
   skipped.
3. **Collect:** `samples.py collect ROOT --out ROOT/candidates.txt --exclude <earlier lists>`. It keeps files
   of 64 KB to 256 MB that aren't Windows programs, pictures, text or archives, and aren't already in the corpus or
   an earlier list.
4. **Check:** `samples.py check ROOT/candidates.txt`. Every candidate goes through the harness builds:
   - plain treecheck: parse status and violations;
   - sanitizer treecheck;
   - Qt model test;
   - the root item type.

   It runs the builds as they are, so build first. A `BAD` line is a parser bug to fix before anything is added
   (see the `uefitool-harness` skill), or an image that takes over 30 seconds: try that one again on a quiet
   machine. A `NOFW` line parsed, but the parser found nothing in it but padding, such as a second SPI chip's dump:
   don't pick it. ME region files and the update images of ME 8 and later parse as ME regions, ME 6 and 7 update
   images as ME update images, and files holding one CSE partition, such as Integrated Sensor Hub updates, as that
   partition: all are firmware to pick. Each line counts the image's messages, and the leaked-key messages follow
   it. A `wanted:` line names a format whose support waits for a real image: pick the image, and tell the user. A
   `TEXT` line is a text file, such as hex records with a capsule header, which curate leaves out.

   Read the messages of the good ones as well: an error on an undamaged vendor image, or an offset that can't be,
   is more often a mistake of the parser than of the image. The descriptor's checks (IFD-012 and IFD-013) can be
   right on a coreboot image: look at the bytes that differ.
   - Group the warnings of all new images by their number, and look at one image for each number that several
     undamaged ones have. A rule that is too strict shows this way.
   - An image of a processor that `common/knownprocessors.cpp` lacks makes UEFITool ask its user for a sample. Once
     the images are parsed right, the processor goes into that list, as a change of its own.
   - Two images are compared by their files, as a set of GUIDs and body hashes. A script that sums the data of
     FFS files leaves out the 2-byte tail of FFSv1 files.
   - Write a GUID as UEFITool shows it, never as the hex of its first bytes.
5. **Pick:** `samples.py pick ROOT/candidates.txt`. It copies the files to
   `~/UEFITool-corpus/downloads/projects-picked/` as `<source>-<number>-<label>-<file>`, after its sample
   folder, and records where each came from in `meta/projects-picked-sources.json`. A file it picked before
   from the same path, with the same content, is skipped, so a list can be picked again after a stop.
   - Pick only the images: `collect` keeps ELF files (Qualcomm XBL images are ELF), so a Linux package's
     tools show up as candidates. Write the paths to keep into a list of their own.
   - From a vendor package, take its BIOS image, never the package when the flash image can be taken out of
     it. A signed container whose kind of signature the corpus lacks is a sample of the container too.
   - No microcode updates alone, no controller firmware alone, and no recovery tools.
   - A vendor's files of one flash, one per chip, are joined into one image of the whole flash; a dump of a
     second chip alone stays unpicked (`NOFW`). BIOS Guard packages are joined by their block addresses,
     without the backup copies.
   - A file on the corpus's exclusion list is left out, with the reason. Read it again when the parser has learned
     something since: a container that was replaced by the image in it is a sample of the container today. `pick
     --again` brings such a file back.
   - A Windows program is left out, whatever its name ends in (`.fd` and `.rom` too): take the image out of it. In
     flashers it is often a resource that begins with `$_IFLASH_BIOSIMG` and the size.
   - A new source tag needs an entry in the corpus's `meta/projects.json`: `samples.py tag TAG DESCRIPTION`. The
     name comes from the first folder of the path that looks like `<tag>-<number>-`, and one with an unknown tag,
     such as your own folder named after a date, is refused.
6. **Curate:** `samples.py curate`. It stops first when a build the corpus backends run is stale, or when
   unpacking fails. It rebuilds the manifest and `images/`, then checks every old name still holds the same file;
   otherwise it restores `images/` and `corpus.json` and stops. Then it records baselines for the new images on
   the corpus set's backends, and fails with the names left without baselines when recording does.
   - Stop before this step while a parser change is open: the new baselines would record the unfinished
     change. Curate when the working tree's parser is the committed one.
   - Curate swaps `images/`, so no `check`, `record` or `distill` may run meanwhile.
   - It prints each new name with its source. Names never change once recorded, so read them now; an origin
     that starts with a known tag but has no number stops it before anything is named. Renaming images added by
     mistake is in `references/corpus.md`.
   - `LEFT OUT:` names each file picked since the last time that it didn't take, with the reason. Find out why.
   - It wants current builds. While somebody changes the parser, give it copies of the programs of the last commit
     (`harness.py copy-programs DIR`, `UEFITOOL_BUILDS=DIR`, `--as-built`).
   - Only files with a strong firmware signature get in; weak-only matches stay out. The signatures are `HINTS` in
     `scripts/unpack.py`; most capsule GUIDs and the mark of a PFR capsule count only at the start of a file. The
     flash of a Thunderbolt controller counts only with the pointers that lead to its labels.
   - Curate rebuilds only the projects manifest. After changing `HINTS`, run `samples.py rehint` to
     recompute the hints of every manifest, then `curate`, and check that no image was added or lost.
   - Finish with `harness.py check`; nothing old may change.
7. **Sort into the quick set:** `harness.py distill --add NAME...` with the new names (it needs the `cov`
   build). A new image joins the quick set only when it takes a branch direction or shows a tree shape the set
   lacks, and says which; otherwise it stays in the full corpus only. Without a quick set yet, run `harness.py
   distill` once.

## The scripts' tests

`samples.py`, `unpack.py` and `curate.py` have unit tests in `tests/`; run them with the harness skill's
`harness.py selftest` after changing any of them, and add a test for the change. Corpus names must never
change, so a test pins down how each kind of file is named. A test of a format takes one real header as fixed
bytes, not the constants the code under test uses.
