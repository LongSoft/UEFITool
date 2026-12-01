---
name: firmware-samples
description: Collect firmware images for the UEFITool test corpus from public issue trackers of firmware projects and vendor BIOS packages, unpack them, check them against the parser and add the new ones to ~/UEFITool-corpus. Use it whenever the user wants more samples, mentions a vendor update package (.exe, .cab), asks to look through another project's issues for images, or wants images added to the corpus.
---

# Firmware samples for the UEFITool corpus

Every step goes through `scripts/samples.py` (`python3 -I`, see `--help`). Paths can contain spaces, so lists
have one path per line.

## Ground rules

- **Stays local:** the images are vendor binaries. Never upload them or put them into the repo.
- **Read only:** reading public issues with `gh`, and downloading public files, is fine. Never comment, open
  issues or post anywhere.
- **Blocked downloads:** some vendor servers refuse scripts (dl.dell.com, Supermicro, freedesktop). Don't work
  around a refusal or a denied permission. Give the user a plain list of the full URLs (tables didn't render
  for them) and use the files they drop in `~/Downloads`.
- **Vendor packages are never skipped:** `.exe`, `.EXE`, self-extractors, OEM and AMI packages,
  `.cab`. The tools:
  - innoextract;
  - BIOSUtilities in `~/UEFITool-corpus-tools/BIOSUtilities`, run from its own folder with the venv in
    `~/UEFITool-corpus-tools/venv` (`UEFITOOL_CORPUS_TOOLS` moves both). Its `-o` folder must exist first,
    otherwise it writes elsewhere;
  - 7zz, which also opens `.cab`.

## Steps

1. **Issues:** `samples.py issues OWNER/REPO ROOT/issues/<project>.json` for each tracker, then
   `samples.py links ROOT/issues/*.json`. It lists the attachments and links with firmware extensions as
   `<file> #<issue> <url>`, never shortened, because the URLs are used to download.
2. **Download** each sample into `ROOT/<project>-<issue>-<label>/dl/`. The project is a short lowercase tag
   (see the corpus's `meta/projects.json`), and the name gives every later step the
   sample's origin.
3. **Unpack:** `samples.py unpack ROOT`. It runs innoextract, BIOSUtilities and 7zz on installers, 7zz on
   archives (and on archives inside them), then BIOSUtilities over everything unpacked.
4. **Collect:** `samples.py collect ROOT --out ROOT/candidates.txt --exclude <earlier lists>`. It keeps files
   of at least 64 KB that aren't executables, text or archives, and aren't already in the corpus or an earlier
   list.
5. **Check:** `samples.py check ROOT/candidates.txt`. Every candidate goes through the harness builds:
   - plain treecheck: parse status and violations;
   - sanitizer treecheck;
   - Qt model test;
   - the root item type.

   A `BAD` line is a parser bug to fix before anything is added (see the `uefitool-harness` skill).
6. **Pick:** `samples.py pick ROOT/candidates.txt`. It copies the files to
   `~/UEFITool-corpus/downloads/projects-picked/` as `<project>-<issue>-<file>`, and records where each came
   from in `meta/projects-picked-sources.json`.
   - A new project tag needs an entry in the corpus's `meta/projects.json`.
   - Save its issue list as `meta/projects/<tag>.json` (`samples.py issues`), so records carry issue titles.
7. **Curate:** `samples.py curate`. It rebuilds the manifest and `images/`, then checks every old name still
   holds the same file; otherwise it restores `images/` and stops. Then it records baselines for the new
   images on all five backends.
   - Only files with a strong firmware signature get in; weak-only matches stay out.
   - Finish with `harness.py check`; nothing old may change.
