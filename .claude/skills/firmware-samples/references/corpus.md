# The UEFITool corpus

Real firmware images, kept local because they are vendor binaries: never commit or upload any of it.

## Layout

```
~/UEFITool-corpus/            (UEFITOOL_CORPUS)
  images/          flat, deduplicated corpus: hardlinks into extracted/ and downloads/; the input of the tests
  corpus.json      one record per image: name, sha256, size, class_, signature hints, the issue it came from
                   and its title, the archive chain
  exclude.json     sha256 -> reason, for files that pass the filters but aren't firmware (flashing tools)
  meta/            issue dumps, titles by source (projects/<tag>.json), per-source manifests
                   (manifest_*.json), projects-picked-sources.json, quick-set.json (harness.py distill: the
                   images of quick checks, the commit it was made at, and every image it has seen)
  downloads/       original downloads, projects-picked/ for samples from other sources
  extracted/       unpacked archives, one fresh directory per archive (nothing is ever executed)
  snapshots/       baselines per backend
  crafted/         images/, snapshots/, README.md (which image pins down which fix) and base-images.json
                   (name -> sha256 of the images that crafted ones are made from)
  fuzz-regressions/  images/ and snapshots/ of former fuzzer findings
~/UEFITool-corpus-tools/      (UEFITOOL_CORPUS_TOOLS)
  BIOSUtilities/   a clone of platomav/BIOSUtilities
  venv/            a Python venv with its requirements
```

## Names

Names never change once an image is in: baselines are stored by name.
- `<issue>-<file>`: from a UEFITool issue, the issue number in three digits or more.
- `<source>-<number>-<label>-<file>`: from another source; its tag is in the corpus's
  `meta/projects.json`. Older picks may have no label.
- `L-<path>`: from a local collection, the relative path with every run of other characters made one `_`.
- A name already taken gets the first 8 hex digits of the file's sha256 after its prefix.

Images just added under a wrong name, before anything refers to them, can still be renamed: move their baselines
aside, and drop their records from `corpus.json`. Their copies in `downloads/projects-picked/` have the wrong name
too: delete those with their lines in `meta/projects-picked-sources.json`. Then fix what named them (the sample
folder or the tag), pick and curate again, and compare the new baselines with the old ones, which must differ in
nothing.

**Removing an image,** only when the user asks for it: name its hash with the reason in `exclude.json`, take its
record out of `corpus.json`, move its baselines aside, and curate. `curate` stops when a name of `corpus.json` is
gone, so the record goes first. The file itself stays under `downloads/` or `extracted/`.

## Classes (`class_` in corpus.json)

- `firmware`: at least one UEFI, Intel, AMD, coreboot or NVRAM signature. A file that isn't from a UEFITool issue
  needs a strong one, a hint without `?`.
- `unknown`: no signature, kept on purpose as negative samples, such as EC firmware or a descriptor-only image.
- `crash-regression`: fuzzer inputs from UEFITool issues, malformed on purpose. They must not crash or hang.

## Gotchas

- UEFIExtract resolves symlinks, and writes its output next to the target. Tools work on copies, clones or
  hardlinks, never symlinks.
- UEFITool's own binaries, AFU and vendor flashers contain `_FVH` and `$FPT`, so a signature alone can't tell a
  tool from an image. Mach-O, BOM and text files are always left out, and `collect` and `pick` leave out Windows
  programs (`MZ`) as well: an image that comes wrapped in one is taken out of it. ELF files stay, as Qualcomm XBL
  is one. Known tools go into `exclude.json`.
- A file that starts with FFh bytes must not count as text.
- An archive the manifest kept as a leaf (a cabinet, bzip2, xz, or anything nested too deep) never becomes an
  image, even with firmware signatures in its stored data: curate lists it, and `samples.py unpack` opens it.
  A stored cabinet puts an 8-byte header into its data every 8000h bytes, so its volumes look shifted.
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
- **Dell PowerEdge `$RBU`** (the `.cap` in a server BIOS package): an FMP capsule (6DCBD5ED-...) whose image, after
  the 28h-byte FMP image header, is a header ("Copyright ... Dell Inc.") and an LZMA stream (`lzma.FORMAT_ALONE`).
  The header begins with `$RBU`, and the byte behind that is its size: `T` for 54h or `l` for 6Ch. The stream
  unpacks to the header again, the first flash image, 8 bytes of checksum, and records: a name of 16 bytes
  (`Append:BlobRBio` is the flash image of another chip), the size of the whole record, the data, and 0Ch more
  bytes. `unpack` cuts out images for AMD processors by the records, and Intel images by their descriptors: each
  starts 10h before its descriptor's signature and ends with its last region. One whose regions run past the data
  is the first chip of two, and is cut at the largest power of 2 that fits.
- **Dell Linux update packages** (`.BIN`): a shell script with a tar.gz appended, holding the `.cap` above.
- **HP signed BIOS packages** (the `.bin` in a SoftPaq): a 200h-byte preamble holding only the part count (1 to
  FFh) and zeros, then the parts back to back up to the end of the file. Each part is a 120h-byte header (type
  GUID, header length 120h, 0, part size with the header, version, 256-byte RSA signature) and its payload,
  written as `<package>-partNN-<GUID>.bin`, so a part keeps the package's platform code and release. Part 0
  is the BIOS: the BIOS region of an Intel image, or a whole AMD image. Intel packages carry the ME region
  (16 FFh bytes, then `$FPT` at 10h, often cut right after its last partition) and in newer ones the GbE NVM
  as parts of their own, but no descriptor, so no whole Intel image can be made from them. A package whose
  part sizes don't add up to the file is a broken download: it is reported and nothing is written.
- **Surface capsules** (Microsoft): an FMP capsule whose image starts with `MSS1`. `surface_capsule.py`
  assembles the BIOS from its parts, which aren't in flash order and stand in the flash twice, and describes
  the layout. An ME image comes out as it is, and capsules of other devices stay packed. The capsule itself is
  still a candidate: pick the assembled image instead of it.
- **Flash images behind controller firmware:** a BIOS update file that starts with the firmware of the
  embedded controller, followed by a complete Intel flash image at a 4 KB boundary from 10000h to 100000h. The
  image comes out as `<name>-flash.bin`; pick it instead of the file it came from.
- **Intel `.BIO` updates** aren't unpacked by `samples.py`, because they don't hold a whole image: pick the
  update itself. `scripts/intel_bio.py` makes an image from it and a dump of the same board, see `intel-bio.md`.
  Don't pick such an image: no board ever held it.

## Intel descriptors before the 5 series

ICH8 to ICH10 images have the descriptor signature at offset 0, without the 16 reserved bytes in front of it
that later chipsets have. They parse as Intel images with their regions. Their ME regions hold the `$MAN`
manifests of ME 2 to 5.
