---
name: uefitool-fuzzing
description: Run, watch, triage and stop fuzzing campaigns (libFuzzer, AFL++) for UEFITool's parsers, and turn findings into regression images. Use it whenever the user mentions fuzzing, a campaign or how a run is going, crash/oom/timeout/slow-unit artifacts, fuzzer coverage, seeds, or adding a fuzz target, even without saying "libFuzzer".
---

# UEFITool fuzzing

Every step is a command of `scripts/fuzz.py` (`python3 -I`, see `--help`). It knows the processes it started; shell
loops, `nohup` and `pkill` patterns don't.

**Where to run:** a campaign takes nearly every core for hours. Run it on another computer than the one somebody
works on, if there is one, and take the sources, seeds and corpus of the target along.

## Targets

The sources and dictionaries are in `tests/fuzz/`.

| Target | Input | Seeds |
|---|---|---|
| `image` | a whole image | `uefitool_seeds`, `unit-seeds` |
| `bruteforce` | the same, with the brute-force search on | `unit-seeds` |
| `nvram` | the body of an NVRAM volume or NVAR store | `uefitool_seeds` |
| `me` | the ME region of a descriptor image | `uefitool_seeds` |
| `fit` | a FIT that the VTF points to | `uefitool_seeds`, `unit-seeds` |
| `amd` | the data at 20000h of a 256 KB image | `make_amd_seeds.py` |
| `splitcode` | a container of Intel's split code | small ones, built with the real opcode table |
| `pkcs7` | a signature of the text that the unit tests sign | those of the unit tests and of FMP capsules |
| `deflate` | a byte of options, then up to 64 KB to pack | data that images hold packed, such as drivers |
| `lz4` | a byte that repeats the data, then up to 8 KB to pack | the same |
| `zstd` | a stream to unpack, or up to 8 KB to pack | the same, frames with and without size and checksum |
| `jpeg` | a picture for the window's reader | up to 64 KB: progressive, gray, with restarts |
| `pictures` | a GIF, PCX, TGA or WebP picture | few pixels, every variant of each format |
| `changelist` | a list of changes for one small image | each form of line in `common/changelist.md` |

- **The first six** parse an image and abort on the first violation of the tree contract. Their findings become
  regression images.
- **`splitcode` and `pkcs7`** put their input into an image only when `UEFITOOL_FUZZ_IMAGE` asks for one, as
  `triage --images` does.
- **The others** have no image, so a finding becomes a unit test. Those that pack also abort when the data come
  back changed, or when the output breaks a rule of the format that our own unpacker forgives.

## Fuzz data

It is in `~/UEFITool-fuzz` (`UEFITOOL_FUZZ`). `corpus/` and `seeds/` belong to the image target,
`<target>/{corpus,seeds}` to the others. Campaign N writes `logs/runN-<target>.log` and folders named `artifactsN`.
`programs/` has the fuzzers of the last campaign: `start` copies them, so a new build disturbs no campaign.

A second campaign at the same time needs a folder of its own, where `corpus` and `seeds` can be links. Give both a
`--split`, as neither knows of the other's workers. A second worktree also needs its own `UEFITOOL_BUILDS`.

## Seeds

- **From images:** `uefitool_seeds -o DIR --target image|nvram|me|fit --per-type 12 --max-size 65536 IMAGE...`, a
  tool of the tests project, takes out items of every format. `scripts/make_amd_seeds.py CORPUS OUT` makes those
  for AMD.
- **From the unit tests:** `fuzz.py unit-seeds` takes the small valid images that the tests build, and adds those
  that reach new code. `--test 'NAME*'` picks tests, `--target` is `image`, `bruteforce` or `fit`.
- **Every kind of thing in a format needs a valid seed.** Chance hardly ever finds a format, and random changes
  don't come near a rule that no valid input uses.
- **Do the inputs reach the new code?** `fuzz.py reach TARGET --base REF` names the functions changed since REF
  that none reaches. Run it before a campaign for new code, as "no artifacts" says nothing about such a function.
  Write a unit test whose image gets there, and make the seed with `unit-seeds --test`. `--every N` takes a part of
  a large corpus.
- **A seed larger than the target's `-max_len` is cut without a message** (`TARGETS` in `fuzz.py`; 256 KB for
  `image`). An image loses its end that way, where the boot block is: build smaller ones in the unit tests.
- **A few large seeds, the rest small:** their size decides the speed. Before the first campaign of a target, time
  inputs of the largest size, and lower `-max_len` until it does some hundred in a second.

## New code and new targets

- **The reader of a new library** gets a target and some minutes before the program uses it.
- **An interpreter or a reader of small inputs** first gets random programs of awkward pieces, such as values at
  the edges of a range: 100,000 take less than a minute, without a target.
- **No commit builds the fuzz targets.** Run `harness.py build --only fuzz` after changing a function they call.

A new target has to reach every step, or one of them leaves it out silently:
1. `tests/CMakeLists.txt`: the executable, and for whole images a replay test (`fuzzreplay`).
2. `TARGETS` in `fuzz.py`. `harness.py selftest` checks these two steps.
3. The test of the default split in `tests/test_fuzz.py`, which lists every target's share.
4. For another mode of the parser, as in `bruteforce`: `verify_commands` and `REGRESSION_BACKENDS`. Without them,
   its images verify as "ok" on the old code and get no baseline in that mode.
5. A seed for every step of the code: print the step that each one reaches. A target that stops at its first check
   never crashes.
6. An abort on each fault of the logic, such as an outcome that must not happen. Without one it finds only broken
   memory.

## A campaign

1. **Start:** `harness.py build --only fuzz`, `fuzz.py reach` for new code, then `fuzz.py start N --hours 8`.
   - Every target gets a worker, which leaves no core free on a small computer. `--split image=2,fit=2,amd=5`
     starts only the targets it names. Give new code the largest share, and leave two cores free.
   - A laptop without its power supply goes to sleep.
2. **Watch:** `fuzz.py status N` in the first minutes, and `fuzz.py wait N` in the background.
   - A target first reads its whole corpus. That can take ten minutes and more, and counts for the hours: a
     campaign of half an hour hardly fuzzes.
   - Then a target that works has a growing corpus, more than a few runs in a second, and a coverage near the one
     of the campaign before. "No artifacts" says nothing without the number of runs.
3. **Triage early:** a new target usually finds its first bugs in minutes, and then spends its hours on them.
4. **Restart after a fix:** `verify` the images first, as `start` replaces the old programs. Then `fuzz.py stop N`,
   move the artifact folders aside (`artifactsN-pre-<fix>`), build, and start.

## AFL++

The same targets build with AFL++, which changes inputs in other ways. `fuzz.py` drives libFuzzer only.
- **Build:** `CC=afl-clang-fast CXX=afl-clang-fast++ cmake -S tests -B ~/UEFITool-builds/afl
  -DUEFITOOL_TESTS_FUZZ=ON`, then `cmake --build`.
- **Run for 45 seconds:** `afl-fuzz -V 45 -i SEEDS -o OUT -- ~/UEFITool-builds/afl/uefitool_treecheck_fuzzer`.
  macOS needs `AFL_SKIP_CPUFREQ=1 AFL_NO_AFFINITY=1 AFL_I_DONT_CARE_ABOUT_MISSING_CRASHES=1`; `AFL_NO_UI=1` gives a
  plain log.
- **Findings:** triage `OUT/default/crashes` with the libFuzzer build of the same target (`--fuzzer`).

## Triage

1. **Group:** `fuzz.py triage DIR... --build ~/UEFITool-builds/fuzz --images OUT` runs every artifact again, groups
   them by cause, and saves the image each one becomes. With `--build` it shows what still fails with your fix;
   without it, the programs of the last campaign show the original failure. `ended with N` is an input that nobody
   looked at: the fuzzer didn't start, such as after an update of LLVM, or stopped on its own.
2. **Look at an image:** `uefitool_snapshot` and `uefitool_treecheck` of the plain build.
3. **Backtrace:** `lldb --batch -k 'bt 12' -k quit -o run -- PROGRAM INPUT`. Only `-k` commands run after a crash.
4. **Count by script:** `uefitool_treecheck` names the rule (`R8-integrity`), the fuzzers print `PARSER INVARIANT
   VIOLATED`. Try the script on a known bad file first.

What a finding often means:
- **A read just behind a slice:** ASan sees it because `UByteArray` keeps its bytes in a `std::vector`. Keep it
  one: the spare room of a string hides reads of up to 15 bytes.
- **Traps in libc++** (`setg`, `seekoff`): undefined behavior in the code that calls it, such as a seek behind the
  end of a stream. The plain build traps too (exit code 133).
- **Deep item paths** (`[0.0.0.0...]`) with R2 gaps: nesting without a limit. Parsers stop at 64 levels, AMD items
  at 16.
- **Stack overflow** in two functions that call each other: a cycle of references. A probe that adds nothing to the
  tree has nothing that stops it.
- **Timeout:** first see whether the computer slept (`pmset -g log`), and measure the processor time of the input.
- **Slow unit:** usually a quadratic loop, which copies data for every entry, or repeats a check over data that the
  entries share. Time the worst case that the size limits allow, not only the finding, and add it to
  `make_crafted.py --worst-case` (the harness skill). With `bruteforce` it is often a small input that unpacks to
  megabytes, searched at about 27 MB/s. That is linear: compare the time with the unpacked size
  (`harness.py body`).
- **An R2 gap right after a brute-force find:** the detector and the code that adds the find disagree on its
  extent. The adder must use the detector's origin, or take its result.
- **OOM** by an input that uses little memory alone (`triage` reports the peak): memory that piled up over a fork
  job. ASan also keeps freed memory. LeakSanitizer doesn't run on macOS arm64: use
  `leaks --atExit -- PROGRAM IMAGE` with a plain tool.

**What no campaign finds:** UBSan doesn't report a misaligned copy of a whole structure. That is why structures
read from images are packed.

## Regression images

1. **Verify before the next campaign,** while `programs/` has the old code: `fuzz.py verify IMAGE...`. Each image
   must fail on the old program (violation, ASan report or a long run) and pass on the plain build.
2. **Choose and name:** one or two images per cause. Those of `image` keep the name of the artifact, the others get
   the target in front (`fit-crash-<sha>`). `verify` turns the brute-force search on for names with `bruteforce-`.
3. **Add:** `fuzz.py regress-add IMAGE...` copies them into the corpus's `fuzz-regressions/images` and records
   their baselines. Every baseline must show 0 violations and 0 failures.

Then commit the fix with the `uefitool-harness` skill. Findings and notes of campaigns stay out of the repository.

## The scripts' tests

After a change of `fuzz.py` or `make_amd_seeds.py`, add a test in `tests/` and run `harness.py selftest`.
