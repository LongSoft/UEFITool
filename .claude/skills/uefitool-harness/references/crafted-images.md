# Crafted images

Read this before making an image for a rare branch, or a worst case.

Code that no real image reaches gets a crafted image from `scripts/make_crafted.py`: bugs hide in the info texts
and messages of rare branches. Such an image never stands in for a real sample of a new format (AGENTS.md, Real
samples first).

1. **Find the gaps:** `harness.py build --only cov`, then `harness.py coverage` lists the code no image of the sets
   reaches, by function (`gaps.txt` in its out dir). `--sets crafted --out DIR` confirms in a minute that new
   images reach the lines they were made for.
2. **Build an image** for each gap worth reaching: a function in `make_crafted.py`, added to `builders()`.
3. **Check and record:** `make_crafted.py --try NAME [--brute-force]` prints the snapshot of one image. If it is
   right, `--only NAME FILE` writes the image into `crafted/images/NAME` of the corpus. Record it by name on every
   crafted backend, `record --set crafted --backends B,B... NAME`, as `--from-check` takes only what a check ran
   on. An image for the builder also goes through the checks of `builder.md`.
   An image that turns out to be made wrong is corrected in the script, written again under its name, and recorded
   again.
4. **After the commit:** add the image's row to `crafted/README.md` in the corpus, with the hash of the commit
   whose behavior it pins down. A reword of the branch changes that hash.

- Images made from a corpus image find it through `crafted/base-images.json` of the corpus, and are made only when
  it is there. The repository holds neither its file name nor its hash.
- Don't build or run third-party build tools for an image: follow the rules in their source.
- A parser fix that reads a layout in another way also needs `check --sets crafted`. The script can have the same
  wrong reading as the old parser: compare a new error with the format, before you take the new output for right.
- Narrowing what a parser accepts can take a branch away from a crafted image: check the crafted coverage again.
- Data meant to stay unexplained goes where no parser probes: a section of an unknown type, a PE body, data that
  fails to decompress. The normal parse opens raw files, files of an unknown type and the free space of volumes.
- `large_ffs_file` makes an EFI_FFS_FILE_HEADER2, whose header is 32 bytes with its 64-bit ExtendedSize.
- Headers have the values that real images have (algorithms, versions, sizes), not any that pass today: a stricter
  reader refuses the others, and the image doesn't reach its code any more. A header with a length of its own gets
  one that ends inside each optional field.
- Two fields never hold the same value, and a list has at least two items of a kind. A mix-up shows only then.
- A part made by a helper may not be found alone: a partition of a BPDT needs its header (`splitBootPartition`, not
  `bpdtPartition`).
- The name of a file of coreboot has a zero behind it. A name that fills its room to the last byte is no file.
- Sums of 8 bits cancel out over two levels: a file whose own sum is right adds nothing to the one of the file
  around it. A test of checksums that follow a change below them needs a CRC32 in between.
- A hand-made PE image without a relocation table and with the flag that says so runs at its base only. As a new
  driver it silently doesn't run, so a boot test looks for a line of its own on the console.

**Worst cases:** `make_crafted.py --worst-case NAME OUT` writes an input at a parser's size limits, and
`harness.py worst-case` times them all. Look at the item counts too: they prove that the image reaches the loop it
is made for.

`harness.py coverage --only-in crafted` lists what only crafted images reach. Whether support without a real sample
stays is the user's decision: list such cases, and don't remove code.
