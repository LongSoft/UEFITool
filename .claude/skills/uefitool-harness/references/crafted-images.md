# Crafted images

Read this before making an image for a rare branch, or a worst case.

Code that no real image reaches gets a crafted image from `scripts/make_crafted.py`, and bugs hide there: the
info texts and messages of rare branches were where most of them were. Crafted images test damaged input and
rare branches of formats real images use; they never stand in for a real sample of a new format, variant,
compression or signature scheme, whose support waits for one (AGENTS.md, real samples first).

1. **Find the gaps:** `harness.py build --only cov`, then `harness.py coverage` lists the code no image of the
   sets reaches, by function, with the lines that build texts counted apart (`gaps.txt` in its out dir).
   `--brute-force` parses in brute-force mode and reports `bruteforce.cpp` too. Over every set it takes
   long; `--sets crafted --out DIR` confirms in a minute that new images reach the lines they were made for.
2. **Build an image** for each gap worth reaching: a function in `make_crafted.py`, added to `builders()`.
   Images that change a corpus image are made only when that image is there.
3. **Check and record:** `make_crafted.py --try NAME [--brute-force]` prints the snapshot of one image made in a
   temporary folder, and `--only NAME FILE` writes it, best right into `crafted/images/NAME` of the corpus. Look at
   the snapshot, and record it by name on every crafted backend: `record --set crafted --backends B,B... NAME`, as
   `--from-check` takes only what a check ran on. `harness.py ctest` lists the images without a baseline, with the
   record command for them. An image for the builder also goes through the checks of `builder.md`.
4. **After the commit:** add the image's row to `crafted/README.md` in the corpus, with the hash of the commit
   whose behavior it pins down: the fix, or an earlier commit when the image pins behavior added before it.
   The hash only exists once that commit is made, and a reword of the branch changes it.

- Images made from a corpus image find it through `crafted/base-images.json` of the corpus, which gives a SHA-256
  for each name the script uses. The repository holds neither the file name nor the hash of a corpus image.
- Follow format rules read from a build tool's source, and write the image in `make_crafted.py`; don't build or
  run third-party build tools for it. Name in a comment what each offset of a research table points at.
- A parser fix that reads a layout in another way also needs `check --sets crafted`. The script can have the same
  wrong reading as the old parser: compare a new error with the format, before you take the new output for right.
- Narrowing a parser's entry can take a branch away from a crafted image: check the crafted coverage again.
- Data meant to stay unexplained goes where no parser probes: a section of an unknown type, a PE body, data that
  fails to decompress. The normal parse opens raw files and files of an unknown type. Non-UEFI data in a volume's
  free space goes through the raw-area parser, which finds images and stores in it before any brute-force search.
- Helpers: `volume`, `ffs_file`, `section`, `large_ffs_file` (EFI_FFS_FILE_HEADER2, whose header is 32 bytes
  with its 64-bit ExtendedSize), `fit_volume`. `make_crafted.py --help` lists the options; it refuses any other.

`make_crafted.py --worst-case NAME OUT` writes an input at a parser's size limits, such as a microcode update
with 699,000 extended signatures, to time a loop's worst case by hand. Those inputs are slow by design and
never recorded.

`harness.py coverage --only-in crafted` lists what only crafted images reach. A real sample of those formats is
worth more than the crafted one; the `firmware-samples` skill adds them. Support on that list for a format
no real image has shown stays until a sample is found or the support is dropped; that is the user's decision,
so list such cases for them rather than removing code.

- A worst case proves that it reaches the loop it is made for: look at its item counts, not only at its time.
- When a test of an image fails, print its items before you guess why. A part made by a helper may not be found
  alone: a partition of a BPDT needs its header (`splitBootPartition`, not `bpdtPartition`).
- Headers have the values that real images have (algorithms, versions, sizes), not any that pass today. A stricter
  reader refuses the others, and the image doesn't reach its code any more.
- The name of a file of coreboot has a zero behind it. A name that fills its room to the last byte is no file.
- Two fields never hold the same value, and a list has at least two items of a kind. A mix-up shows only then.
- Sums of 8 bits cancel out over two levels: a file whose own sum is right adds nothing to the one of the file
  around it. A test of checksums that follow a change below them needs a CRC32 in between.
- A hand-made PE image without a relocation table and with the flag that says so runs at its base only. As a new
  driver it silently doesn't run, so a boot test looks for a line of its own on the console.
