---
name: uefitool-fuzzing
description: Run, watch, triage and stop libFuzzer campaigns for UEFITool's parsers, and turn their findings into regression images. Use it whenever the user mentions fuzzing, a campaign, crash/oom/timeout/slow-unit artifacts, fuzzer coverage, adding a fuzz target, or asks how a fuzzing run is going, even without saying "libFuzzer", and for AFL++ builds of the targets.
---

# UEFITool fuzzing

Every step goes through `scripts/fuzz.py` (`python3 -I`, see `--help`). It starts targets in their own process
groups and remembers their PIDs. Use it rather than shell loops, `nohup` and `pkill` patterns, which matched
their own watchers and word-split paths.

## Targets and builds

- **Targets:** `tests/fuzz/`. Every target but `splitcode`, `pkcs7`, `deflate`, `lz4`, `zstd`, `jpeg`,
  `pictures` and `changelist` parses an image and aborts on the first invariant violation.
  - `treecheck_fuzzer`: whole images, called "image" in fuzz.py. Built with `FUZZ_BRUTE_FORCE` it is the
    `bruteforce` target, which parses them with the brute-force search on.
  - `wrapped_fuzzer.cpp`: puts its input where one parser looks for data (`fuzz_common.h`):
    - `nvram`: NVRAM volume or NVAR store body;
    - `me`: the ME region of a descriptor image;
    - `fit`: a FIT pointed to by the VTF;
    - `amd`: 20000h of a 256 KB image.
    - `splitcode`: a container of Intel's split code, which goes straight to the joiner. Packing it with LZMA on
      every run would spend the runs in the encoder, so the target packs it into an image only when
      `UEFITOOL_FUZZ_IMAGE` asks for one, and then parses and checks that image like the others. Its seeds
      are small containers built with the real opcode table; the containers in images are too large.
    - `pkcs7`: a PKCS#7 signature, verified against the text the unit tests' signatures sign. It goes into an FMP
      capsule only when `UEFITOOL_FUZZ_IMAGE` asks for an image. Seeds: the certificates of signed FMP capsules,
      and the unit tests' signatures, which reach a valid signature.
    - `deflate`: data for the image builder's tight Deflate packer, up to 64 KB behind a byte that picks the window
      and the empty blocks. It aborts when zlib unpacks other data or not all of the codes, and when they are
      longer than stored blocks. It has no image to save, so a finding becomes a unit test of the packer. Seeds:
      any data that is packed in images, such as drivers.
    - `lz4`: the same for the LZ4 packer, up to 8 KB behind a byte that says how often they are repeated and from
      how far away. It aborts when a block has a match too near to its end, too, which our own unpacker takes and
      others don't.
    - `zstd`: by the highest bit of its first byte, a Zstandard stream to unpack, or up to 8 KB of data to pack and
      unpack again. It aborts when the data come back changed, or the header of the frame states something else. A
      finding becomes a unit test. Seeds: frames with and without a size and a checksum, several in a row, and
      any data that is packed in images.
    - `jpeg`: the window's reader of JPEG pictures. It has no image to save, so a finding becomes a unit test of
      the reader. Seeds: JPEG pictures of up to 64 KB, some of them progressive, gray or with restarts.
    - `pictures`: the same for the readers of GIF, PCX, TGA and WebP pictures, which all get each input. Seeds:
      pictures of few pixels, as one that fills a screen takes far longer to read. Some GIFs should be animated or
      interlaced, and there should be PCX ones with a palette and with planes, TGA ones of each number of bits,
      packed and not, and WebP ones that are lossless, lossy, and lossy with opacity.
  - `changelist_fuzzer.cpp`: a list of changes for one small image, which is built with them when every line fits.
    Its input is a text, so a finding becomes a unit test of the list, the resolver or the builder, and never a
    regression image. Seeds: a list for each form of line in `common/changelist.md`.
  - The dictionaries are `tests/fuzz/*.dict`.
- **Fuzz data:** `~/UEFITool-fuzz` by default (`UEFITOOL_FUZZ`).
  - `programs/` has the fuzzers of the last campaign: `start` copies them from the harness's fuzz build, a clang
    with libFuzzer (Apple's has none) and sanitizers. Homebrew's clang has no `-fbounds-safety`, so unlike the
    Apple clang test builds it compiles the C decompressors and hashes without bounds checks; ASan still covers
    them.
  - `corpus/` and `seeds/` belong to the image target; `<target>/{corpus,seeds}` to the others.
  - Each campaign N writes `logs/runN-<target>.log` and `artifactsN` directories.
- **A campaign runs copies**, so `harness.py build --only fuzz` disturbs none. `start` takes only a build of the
  sources in the checkout (`--as-built` takes any), and refuses while another campaign runs in the same folder. A
  second campaign gets a folder of its own with `UEFITOOL_FUZZ`, where `corpus` and `seeds` can be links to the
  usual ones. A second worktree also needs a folder for its builds (`UEFITOOL_BUILDS`). The default split doesn't
  know of the other campaign: give both a `--split`, so that together they leave two cores free.
- **Seeds:**
  - the `uefitool_seeds` tool of the tests project extracts items of every format from corpus images.
    `--per-type 12 --max-size 65536` keeps the set small;
  - `scripts/make_amd_seeds.py <corpus> <out>` makes the AMD seeds;
  - `fuzz.py unit-seeds` takes the images that the unit tests build, which have small, valid ones of every format,
    and adds those that reach code no seed reaches yet. Run it before a campaign for new code: a format that
    no seed holds is hardly ever found by chance (`--test 'NAME*'` takes the images of some tests alone). It fills
    the image target, or `--target bruteforce` or `fit`; the other targets take pieces, not images;
  - the `fuzzreplay` and `fuzzreplay_bruteforce` CTests of the fuzz build replay `fuzz-regressions` and
    `crafted` through the image and brute-force targets.
- **A few large seeds, the rest small:** they decide the speed of a target. With seeds of 30 to 64 KB a packer ran
  5 times in a second, with seeds of up to 3 KB four times as often. Before the first campaign of a target, time
  single inputs of the largest size, and lower its `-max_len` until it does some hundred in a second.
- **Do the inputs reach the new code?** `fuzz.py reach TARGET --base REF` runs the inputs once and names the
  functions changed since REF that none of them reaches. Such a function needs a seed before the campaign, or "no
  artifacts" says nothing about it. `--every N` takes a part of a large corpus. Write a unit test whose image gets
  there, and `unit-seeds --test` makes the seed of it.
- **The reader of a new library** gets a target and some minutes before the program uses it.
- **An interpreter or a reader of small inputs** gets random programs first, put together from awkward pieces, such
  as values at the edges of a range: 100,000 take less than a minute, without a target.
- **A new target** has to reach every step, or it passes the others and is silently left out of one:
  1. `tests/CMakeLists.txt`: the executable, and for a target that takes whole images a replay test.
  2. `TARGETS` in `fuzz.py`, with its folder, dictionary and options; the default split then gives it a share.
  3. A target that parses in another mode (as `bruteforce` does) also needs it in `verify`, which must run
     its images through that target with the mode on, and its own backends in `REGRESSION_BACKENDS`, or its
     images verify as "ok on old" and get no baseline in that mode.
  4. The `DefaultSplit` test of `tests/test_fuzz.py`, which lists every target's share.
  5. A look at how far it gets: print the step that each seed reaches, and have one seed for every step. A target
     that stops at its first check never crashes.
  6. A fault of the logic that the program itself calls one, such as an outcome that must not happen: the target
     aborts on it. Otherwise it finds only broken memory.

  `harness.py selftest` checks the first two: every target is built, and every image target replayed.

## A campaign

1. **Start:** `harness.py build --only fuzz`, `fuzz.py reach` for new code (Seeds, above), then
   `fuzz.py start N --hours 8`. The workers of all targets together take every core but two: the same number for
   each target, but at least one, and the rest for the image target. As every target gets one, a computer with few
   cores has none left then: name the targets. `--split image=2,nvram=2,me=1,fit=2,amd=5` sets the workers per
   target, and a target it doesn't name doesn't start. Give a new or changed parser the largest share, and leave
   two cores free so builds stay fast (`start` warns otherwise). A laptop needs its power supply, or it sleeps:
   `pmset -g batt` tells on a Mac.
2. **Watch:** `fuzz.py status N` shows coverage, corpus size, runs, speed and artifacts by kind. Look at the speed
   in the first minutes: a target that runs once in a second finds nothing. In the background, `fuzz.py wait N`
   prints the status when the campaign ends. A target first reads its whole corpus, which takes ten minutes and
   more for the large ones and counts for the hours: a campaign of half an hour hardly fuzzes them. "No artifacts"
   says nothing without the number of runs. A target that works shows a growing corpus and more than a few runs in
   a second once it has read its corpus, and a coverage near the one of the campaign before.
3. **Triage early:** a new target usually finds its first bugs in minutes. Fix them, then restart, so the
   campaign doesn't spend hours re-finding the same bug.
4. **Restart after fixes:**
   1. `fuzz.py stop N`.
   2. Move the artifacts dirs aside, for example `artifactsN-pre-<fix>`, so the next triage only sees new code.
   3. `harness.py build --only fuzz`.
   4. Start again.

## AFL++

The same targets build with AFL++, a second engine with other mutations. `fuzz.py` drives libFuzzer only.
- **Build:** `CC=afl-clang-fast CXX=afl-clang-fast++ cmake -S tests -B ~/UEFITool-builds/afl
  -DUEFITOOL_TESTS_FUZZ=ON`, then `cmake --build`. Sanitizers are optional. The tests project leaves
  libFuzzer's instrumentation out for AFL++'s compilers: AFL++'s driver lacks its callbacks, and with it every
  target crashed in a sanitizer coverage constructor before reading any input.
- **Smoke run:** `afl-fuzz -V 45 -i SEEDS -o OUT -- ~/UEFITool-builds/afl/uefitool_treecheck_fuzzer` runs for 45
  seconds. On macOS it needs `AFL_SKIP_CPUFREQ=1 AFL_NO_AFFINITY=1`, `AFL_I_DONT_CARE_ABOUT_MISSING_CRASHES=1`
  instead of turning ReportCrash off, and `AFL_NO_UI=1` for a plain log.
- **Findings:** replay an input from `OUT/default/crashes` with the libFuzzer build's binary of the same target,
  then triage it as below.

## Triage

1. **Group:** `fuzz.py triage <artifact dirs> --build <fuzz build> --images <dir>`. It reproduces every
   artifact with its own target's fuzzer, groups them by signature (invariant rule, ASan kind and location,
   timeout; a "deadly signal", which every trap and abort is, by its first two project frames), and reports
   the slowest time and peak memory. With `--images`, it saves the image each input
   becomes (`UEFITOOL_FUZZ_IMAGE`).
   - `--build ~/UEFITool-builds/fuzz` shows what still fails with your fix.
   - Leave it out to reproduce the original failure with the programs of the last campaign.
   - `ok` is an input that ran to its end. `ended with N` is one that nobody looked at: the fuzzer didn't start,
     such as after an update of LLVM, or stopped on its own.
   - Before `start` puts new programs there, `verify` the images: it needs the old ones (Regression images).
2. **Look at an image:** run `~/UEFITool-builds/plain/uefitool_snapshot <image>` and
   `uefitool_treecheck <image>` on it.
3. **Backtrace of a crash:** `lldb --batch -k 'bt 12' -k quit -o run -- <binary> <input>`. Commands given with
   `-o` stop at the crash; `-k` ones run after it.
4. **Counting by script:** look for the text each tool prints. `uefitool_treecheck` names the rule
   (`R8-integrity`), the fuzzers print `PARSER INVARIANT VIOLATED`. Try such a script on a known bad file first.

Patterns seen before:
- **Short reads past a slice's end:** UByteArray keeps its bytes in a `std::vector`, so ASan sees a read even
  one byte past the end of a `mid()` slice. Keep it a vector: a string's spare capacity hides reads of up to 15
  bytes (Apple's libc++ doesn't annotate strings for ASan), which is exactly a short header read on a small
  item.
- **Traps in libc++** (`setg`, `seekoff` among the first frames): libc++ hardening caught undefined behavior
  in the code calling it, such as a seek past the end of a memory stream's buffer. The plain build traps on
  it too (exit 133, "crashed (signal 5)" in the harness).
- **Deep item paths** (`[0.0.0.0...]`) with R2 gaps: unbounded nesting. Parsers stop at 64 levels and leave
  gaps; AMD items stop at 16.
- **Stack overflow** in two functions calling each other: a reference cycle. A probe that adds nothing to the
  tree has nothing that stops it.
- **Timeouts while the computer slept:** compare the time of the artifact with `pmset -g log`, and measure the
  processor time of the input, before you look for a loop.
- **Slow units** of about 30 s: usually a quadratic loop. Two kinds seen:
  - data copied again for every byte or entry;
  - a check repeated for every table entry over data the entries share, such as microcode extended
    signatures summing the whole update per entry (54 s for one 16 MB update), or FIT entries pointing at one
    manifest. Time the worst case the size limits allow, not only what the fuzzer found: build it with
    `make_crafted.py --worst-case` (the harness skill), or by hand and then add it there.

  A slow unit of the brute-force target is often a small input whose compressed section expands to
  megabytes, which the search reads at about 27 MB/s. That is linear: time it against the size it
  decompresses to (`harness.py body` writes the data) before calling it quadratic.
- **An R2 gap right after a brute-force find:** the detector and the code that adds the find disagree on its
  extent. Seen when the adder parsed a run of files again from the first file, so steps aligned to the leaf's
  start fell elsewhere. A find whose children end before its size shows it; the adder must use the
  detector's origin, or take its result.
- **Blind spots:** a misaligned copy of a whole structure isn't reported by UBSan, so campaigns can't find
  misaligned reads. Structures read from images are packed for that reason (Image bytes in the harness
  skill's `references/code.md`).
- **OOM artifacts** that use little memory on their own: memory piling up across a fork job, not the input.
  Confirm with the peak memory triage reports. LeakSanitizer doesn't run on macOS arm64, so check for leaks
  with `leaks --atExit -- <plain tool> <image>`. ASan keeps freed memory in quarantine, so repeated large
  copies look like a big peak.

## Regression images

1. **Verify before the next campaign:** while `programs/` still has the old code, run
   `fuzz.py verify <images>`. Each image must fail on the old binary (violation, ASan report or a long run)
   and pass on the plain build.
2. **Add:** `fuzz.py regress-add <images>`. It copies them into `~/UEFITool-corpus/fuzz-regressions/images` and
   records their treecheck and modeltest baselines through the harness. Every baseline must show 0 violations
   and 0 failures.
3. **Name and choose:** whole-image findings keep their artifact name; wrapped ones get the target as prefix
   (`fit-crash-<sha>`, `amd-crash-<sha>`). One or two images per cause is enough.

Then commit the fix through the `uefitool-harness` workflow. Findings and campaign notes don't go into the
repository.

## The scripts' tests

`fuzz.py` and `make_amd_seeds.py` have unit tests in `tests/`; run them with the harness skill's
`harness.py selftest` after changing either, and add a test for the change.
