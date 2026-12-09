---
name: firmware-samples
description: Collect firmware images for the UEFITool test corpus from public issue trackers of firmware projects, LVFS and vendor BIOS packages, unpack them, check them against the parser and add the new ones to ~/UEFITool-corpus. Use it whenever the user wants more samples, mentions a vendor update package (.exe, .cab), asks to look through another project's issues for images, wants a real sample of a format only crafted images cover, or wants images added to the corpus.
---

# Firmware samples for the UEFITool corpus

Every step goes through `scripts/samples.py` (`python3 -I`, see `--help`), rather than shell loops, which split
paths with spaces (or, in zsh, leave an unquoted `$LIST` unsplit). Paths can contain spaces, so lists have one
path per line. The corpus layout is in `references/corpus.md`.

## Ground rules

- **Stays local:** the images are vendor binaries. Never upload them or put them into the repo.
- **Read only:** reading public issues with `gh`, and downloading public files, is fine. Never comment, open
  issues or post anywhere.
- **Blocked downloads:** some vendor and file-hosting servers refuse scripts.
  Don't work around a refusal or a denied permission.
  Give the user the full URLs, ask them to download the files, and ask where they saved them.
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

## Sources

- **Issue trackers** of projects that parse firmware: their attachments and the links in issues and comments.
  Pull requests carry attachments too.
- **LVFS:** public firmware cabinets are at `https://fwupd.org/downloads/<hash>-<name>.cab`. Links to older
  mirrors (rhcloud, bare IP addresses) map to the same path there; many cabinets are withdrawn and gone.
- **Vendor update packages,** unpacked with the tools above.
- **Local packages:** files the user supplies, or packages from a vendor's download pages, have no issue. They
  go in as `ROOT/<tag>-0-<label>/dl/`, with issue 0 and no issues JSON; add the tag first (`samples.py tag`).
- **Lists of affected products** in published research, such as on leaked signing keys, name the models whose
  images carry a rare key or format; those models' vendor downloads are a source.
- **Forums** about BIOS modding and Intel ME firmware: their threads are full of
  dumps, regions and packages that are rare elsewhere.
  - **Attachments:** `samples.py discourse TOPIC_URL` lists the attachments of every page of a topic as
    `<host>-<topic> #<post> <url> <file name>`. Discourse serves a topic as JSON (`/t/<id>.json?page=N`, 20
    posts per page), and attachments are relative `/uploads/short-url/` links that download without a login.
  - **Other links:** `samples.py discourse TOPIC_URL --links` lists the links to other sites with the link's
    text and the post's. Links to pixeldrain, Mega or cloud drives are often dead. A post's links can come in
    another order than the files it names, so read the post, and keep one link per download folder.
  - **Read only:** never post or log in.
- **A format only crafted images reach:** `harness.py coverage --only-in crafted` (the `uefitool-harness`
  skill) lists the parser code no real image reaches; look for images of those formats.

## Steps

1. **Issues:** `samples.py issues OWNER/REPO ROOT/issues/<project>.json` for each tracker. It reads issues, pull
   requests and every comment through gh's paginated REST API; `gh issue list` fails on big repos ("unexpected
   end of JSON input"), and dumps without comments miss most links. Then `samples.py links
   ROOT/issues/*.json` lists the attachments and links with firmware extensions as `<file> #<issue> <url>`,
   never shortened, because the URLs are used to download.
   - `--wide` lists every link that isn't a picture or a repo page: many samples sit behind links without an
     extension (cloud drives, vendor pages). GitHub's `user-attachments/assets` links are always pictures.
   - URLs keep the parentheses in vendor file names, such as ASRock's `...R4.0(3.40)ROM.zip`.
2. **Download** each sample into `ROOT/<project>-<issue>-<label>/dl/`. The project is a short lowercase tag
   (see the corpus's `meta/projects.json`), and the name gives every later
   step the sample's origin. A file saved without an extension is fine: archives are recognised by their first
   bytes. A download that is a folder goes in with `samples.py stage SOURCE... ROOT/<folder>`, which zips
   folders, because `unpack` skips folders in `dl/` (it says so for each).
3. **Unpack:** `samples.py unpack ROOT`. It runs innoextract, BIOSUtilities, 7zz and unar on installers, 7zz
   or unar on archives (and on archives inside them, found by name or first bytes, tar by its `ustar` at
   101h), 7zz on shell scripts with an archive appended (Dell's Linux `.BIN` packages), then BIOSUtilities
   over everything unpacked, which opens the flash tools' own self-extractors (Insyde iFdPacker, for one).
   It goes on level by level until nothing new unpacks, and decodes two vendor formats itself, ThinkPad
   `.FL1` and Dell `$RBUT` (see `references/corpus.md`). For a format nothing opens, unpack it by hand into
   `x/` and add an unpacker with a test. Folders in `dl/`, such as the one megadl leaves, are skipped.
4. **Collect:** `samples.py collect ROOT --out ROOT/candidates.txt --exclude <earlier lists>`. It keeps files
   of at least 64 KB that aren't executables, pictures, text or archives, and aren't already in the corpus or
   an earlier list.
5. **Check:** `samples.py check ROOT/candidates.txt`. Every candidate goes through the harness builds:
   - plain treecheck: parse status and violations;
   - sanitizer treecheck;
   - Qt model test;
   - the root item type.

   A `BAD` line is a parser bug to fix before anything is added (see the `uefitool-harness` skill). A `NOFW`
   line parsed, but the parser found nothing in it but padding, such as a second SPI chip's dump or an ME
   update image: don't pick it. Each line counts the image's messages, and the leaked-key messages follow it.
6. **Pick:** `samples.py pick ROOT/candidates.txt`. It copies the files to
   `~/UEFITool-corpus/downloads/projects-picked/` as `<project>-<issue>-<label>-<file>`, after its sample
   folder, and records where each came from in `meta/projects-picked-sources.json`.
   - Pick only the images: `collect` keeps ELF files (Qualcomm XBL images are ELF), so a Linux package's
     tools show up as candidates. Write the paths to keep into a list of their own.
   - A new project tag needs an entry in the corpus's `meta/projects.json`: `samples.py tag TAG DESCRIPTION`.
   - Save its issue list as `meta/projects/<tag>.json` (`samples.py issues`), so records carry issue titles.
7. **Curate:** `samples.py curate`. It rebuilds the manifest and `images/`, then checks every old name still
   holds the same file; otherwise it restores `images/` and stops. Then it records baselines for the new
   images on all five backends.
   - Stop before this step while a parser change is open: the new baselines would record the unfinished
     change. Curate when the working tree's parser is the committed one.
   - It prints each new name with its project. Names never change once recorded, so read them now; an origin
     that starts with a known tag but has no issue or topic number stops it before anything is named.
     Renaming images added by mistake is in `references/corpus.md`.
   - Only files with a strong firmware signature get in; weak-only matches stay out. The signatures are
     `HINTS` in `scripts/unpack.py`; capsule GUIDs count only at the start of a file.
   - Curate rebuilds only the projects manifest. After changing `HINTS`, run `samples.py rehint` to
     recompute the hints of every manifest, then `curate`, and check that no image was added or lost.
   - Finish with `harness.py check`; nothing old may change.

## The scripts' tests

`samples.py`, `unpack.py` and `curate.py` have unit tests in `tests/`; run them with the harness skill's
`harness.py selftest` after changing any of them, and add a test for the change. Corpus names must never
change, so a test pins down how each kind of file is named.
