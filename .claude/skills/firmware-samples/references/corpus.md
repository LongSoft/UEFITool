# The UEFITool corpus

Real firmware images, kept local because they are vendor binaries: never commit or upload any of it.

## Layout

```
~/UEFITool-corpus/            (UEFITOOL_CORPUS)
  images/          the images the tests read, each once: hardlinks into extracted/ and downloads/
  corpus.json      one record per image: name, sha256, size, class_, signature hints, origin, archive chain
  exclude.json     sha256 -> reason, for files that pass the filters but aren't firmware (flashing tools)
  meta/            projects.json (the source tags), manifests per source (manifest_*.json), the origin of
                   picked files (projects-picked-sources.json), quick-set.json (of harness.py distill)
  downloads/       original downloads, projects-picked/ for samples from other sources
  extracted/       unpacked archives, one fresh directory per archive (nothing is ever executed)
  snapshots/       baselines per backend
  crafted/         images/, snapshots/, README.md (which image pins down which fix) and base-images.json
                   (name -> sha256 of the images that crafted ones are made from)
  fuzz-regressions/  images/ and snapshots/ of former fuzzer findings
~/UEFITool-corpus-tools/      (UEFITOOL_CORPUS_TOOLS)
  BIOSUtilities/   a clone of platomav/BIOSUtilities
  venv/            a Python venv (3.10 or newer) with its requirements
```

## Names

Baselines are stored by name, so a name never changes once an image is in:
- `<issue>-<file>`: from a UEFITool issue, with three digits or more.
- `<source>-<number>-<label>-<file>`: from another source, by its tag. Older ones may have no label.
- `L-<path>`: from a local collection, the relative path with every run of other characters made one `_`.
- A name already taken gets the first 8 hex digits of the file's sha256 after its prefix.

**Renaming** is possible only for images just added, before anything refers to them:
1. Move their baselines aside, and drop their records from `corpus.json`.
2. Delete their copies in `downloads/projects-picked/`, with the lines in `meta/projects-picked-sources.json`.
3. Correct the sample folder or the tag, pick and curate again. The new baselines must equal the old ones.

**Removing an image,** only when the user asks for it: name its hash with the reason in `exclude.json`, take its
record out of `corpus.json`, move its baselines aside, and curate. The record goes first, because `curate` stops
when a name of `corpus.json` is gone. The file itself stays under `downloads/` or `extracted/`.

## Classes (`class_` in corpus.json)

- `firmware`: has a signature of UEFI, Intel, AMD, coreboot or NVRAM. A file that isn't from a UEFITool issue needs
  a strong one, a hint without `?`.
- `unknown`: no signature. Kept on purpose, to show what the parser makes of other data, such as EC firmware.
- `crash-regression`: fuzzer inputs from UEFITool issues. They must not crash or hang.

## Gotchas

- UEFIExtract resolves symlinks, and writes its output next to the target. Give tools copies, clones or hardlinks.
- Flashing tools and UEFITool itself contain `_FVH` and `$FPT`, so a signature alone doesn't make an image. Known
  tools go into `exclude.json`.
- A file that starts with FFh bytes must not count as text.
- An archive that `curate` lists as left out never becomes an image, even with signatures in its stored data. Open
  it with `samples.py unpack`. A stored cabinet puts 8 bytes into its data every 8000h bytes, so volumes in it look
  shifted.
- BIOSUtilities runs from its own folder with its venv, not with `-I`.
- Images of ICH8 to ICH10 have the descriptor signature at offset 0 (`intel_flash_descriptor.md`), and `$MAN`
  manifests of ME 2 to 5 in their ME regions.
- Manifests are read in byte order, as the first one that has a file names its image. A shell sorts by locale.

## Vendor formats samples.py unpacks itself

UEFITool parses capsules, but not packed containers of vendors. `unpack` takes the images out of these:
- **ThinkPad `$01xxxxx.FL1`** (older updates): a Phoenix `BCPVPD` header of 52h bytes, the whole flash image packed
  with Okumura's LZSS (4 KB ring, flag bit 1 for a literal), then settings of the flash tool. The image ends with
  the last region of its descriptor, and gets the BIOS ID of the header as its name. The `.FL2` next to it isn't an
  image.
- **Dell PowerEdge `$RBU`** (`.cap`): an FMP capsule, whose image is a header and an LZMA stream
  (`lzma.FORMAT_ALONE`).
  - The header begins with `$RBU`, and the next byte is its size: `T` for 54h, `l` for 6Ch.
  - The stream unpacks to the header again, the first flash image, 8 bytes of checksum, and records: a name of 16
    bytes, the size of the whole record, the data, and 0Ch more bytes. `Append:BlobRBio` is the flash image of
    another chip.
  - Images for AMD processors are cut out by the records, Intel ones by their descriptors. One whose regions run
    past the data is the first chip of two, and is cut at the largest power of 2 that fits.
- **Dell update packages for Linux** (`.BIN`): a shell script with a tar.gz behind it, which holds the `.cap`
  above.
- **HP's signed BIOS packages** (the `.bin` in a SoftPaq): 200h bytes with the number of parts (1 to FFh) and
  zeros, then the parts up to the end of the file. Each has a header of 120h bytes: type GUID, header length, 0,
  size with the header, version, RSA signature of 256 bytes.
  - They come out as `<package>-partNN-<GUID>.bin`. Part 0 is the BIOS: the BIOS region of an Intel image, or a
    whole AMD image.
  - Intel packages have the ME region as a part, often cut behind its last partition, and newer ones the GbE
    region. None has a descriptor, so they give no whole Intel image.
  - A package whose sizes don't add up is a broken download.
- **Surface capsules:** an FMP capsule whose image starts with `MSS1`. `surface_capsule.py` puts the BIOS together
  from its parts, and describes the layout. The capsule is still in the list of candidates: pick the image instead.
- **Flash images behind controller firmware:** an Intel image at a 4 KB boundary from 10000h to 100000h. It comes
  out as `<name>-flash.bin`: pick it instead of the file it came from.

**Intel's `.BIO` updates** hold no whole image: pick the update itself. Never pick an image that `intel_bio.py`
made of it (`intel-bio.md`), as no board ever held it.
