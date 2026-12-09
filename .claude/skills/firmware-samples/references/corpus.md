# The UEFITool corpus

Real firmware images, kept local because they are vendor binaries: never commit or upload any of it.

## Layout

```
~/UEFITool-corpus/            (UEFITOOL_CORPUS)
  images/          flat, deduplicated corpus: hardlinks into extracted/ and downloads/; the input of the tests
  corpus.json      one record per image: name, sha256, size, class, signature hints, the issue it came from
                   and its title, the archive chain
  exclude.json     sha256 -> reason, for files that pass the filters but aren't firmware (flashing tools)
  meta/            issue dumps, project issue lists (projects/<tag>.json), per-source manifests
                   (manifest_*.json), projects-picked-sources.json
  downloads/       original downloads, projects-picked/ for samples from other projects' trackers
  extracted/       unpacked archives, one fresh directory per archive (nothing is ever executed)
  snapshots/       baselines per backend
  crafted/         images/, snapshots/ and README.md (which image pins down which fix)
  fuzz-regressions/  images/ and snapshots/ of former fuzzer findings
~/UEFITool-corpus-tools/      (UEFITOOL_CORPUS_TOOLS)
  BIOSUtilities/   a clone of platomav/BIOSUtilities
  venv/            a Python venv with its requirements
```

## Names

Names never change once an image is in: baselines are stored by name.
- `<issue>-<file>`: from a UEFITool issue, the issue number in three digits or more.
- `<project>-<issue>-<label>-<file>`: from another project's tracker; the tag is in the corpus's
  `meta/projects.json`. Older picks may have no label.
- `L-<path>`: from a local collection, the relative path with every run of other characters made one `_`.
- A name already taken gets the first 8 hex digits of the file's sha256 after its prefix.

Images just added under a wrong name, before anything refers to them, can still be renamed: move their
baselines aside, drop their records from `corpus.json`, fix what named them (the sample folder or the tag),
curate again, and compare the new baselines with the old ones, which must differ in nothing.

## Classes in corpus.json

- `firmware`: at least one strong UEFI, Intel, AMD or NVRAM signature (hints without `?`).
- `unknown`: no signature, kept on purpose as negative samples, such as EC firmware or a descriptor-only image.
- `crash-regression`: fuzzer inputs from UEFITool issues, malformed on purpose. They must not crash or hang.

## Gotchas

- UEFIExtract resolves symlinks, and writes its output next to the target. Tools work on copies, clones or
  hardlinks, never symlinks.
- UEFITool's own binaries, AFU and vendor flashers contain `_FVH` and `$FPT`, so a signature alone can't tell a
  tool from an image. Mach-O, BOM and text files are always left out; MZ and ELF files stay, because some
  images come wrapped in an executable and Qualcomm XBL is an ELF. Known tools go into `exclude.json`.
- A file that starts with FFh bytes must not count as text.
- BIOSUtilities needs Python 3.10 or newer and runs from its own folder with its venv, not with `-I`.
- Manifests are read in byte order: a shell sorts globs by locale, and the first manifest that has a file
  names its image.

## Vendor formats samples.py unpacks itself

UEFITool parses capsules, which follow the UEFI spec more or less and add a header, but not packed vendor
containers: those are unpacked here, and the images they hold go into the corpus.
- **ThinkPad `$01xxxxx.FL1`** (older BIOS updates): a 52h-byte Phoenix `BCPVPD` header, then the
  whole flash image packed with Okumura's LZSS (4 KB ring, flag bit 1 for a literal), then the flash tool's
  settings. The image ends where its descriptor's last region does, and is named after the BIOS ID in the
  header (`ABCD12WW.bin`). The `.FL2` next to it is flash tool data, not an image.
- **Dell PowerEdge `$RBUT`** (the `.cap` in a server BIOS package): an FMP capsule (6DCBD5ED-...) whose image,
  after the 28h-byte FMP image header, is a 54h-byte `$RBUT` header ("Copyright ... Dell Inc.") and an LZMA
  stream (`lzma.FORMAT_ALONE`). It unpacks to the header again, then the flash images one after another, the
  later ones after a record naming them (`Append:BlobRBio`). Each image starts 10h before its descriptor
  signature and ends with its last region; one whose regions run past the data is the first chip of two, and
  is cut at the largest power of 2 that fits.
- **Dell Linux update packages** (`.BIN`): a shell script with a tar.gz appended, holding the `.cap` above.

## Intel descriptors before the 5 series

ICH8 to ICH10 images have the descriptor signature at offset 0, without the 16 reserved bytes in front of it
that later chipsets have. UEFITool doesn't take them as Intel images, so their descriptor, ME (`$MAN`
manifests of ME 2 to 5) and GbE regions show as padding of a UEFI image.
