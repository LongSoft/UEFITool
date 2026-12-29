# Brute-force mode

Read this before touching `common/bruteforce.cpp`, a detector, or anything the search uses. After both passes, the
search looks at every offset of the leaves that no parser explained, and adds what it finds below them.

- **Finds change nothing above them.** Some parsers rename the items above: a UI section its file, NVRAM defaults
  theirs, AMD directories their parent. The search saves and restores the texts of the leaf and its ancestors, and
  other code that adds items below existing ones must do the same. In a diff, a slip shows in the item lines above
  a find.
- **The detector and the adder agree on a find's extent.** An adder that parses again uses the detector's origin,
  or takes its result: a run of files stepped from another start ends elsewhere and leaves a gap (R2).
- **A nested image parse saves the parser's state:** `parseNestedImage` does it (`amd-psp.md`, State of a parse).
- **Files** are taken only with a valid header and valid data. A test of other file states needs another way to the
  file parser.
- **A find can be shorter than its structure says,** as it ends where the leaf or the next find does. A hash over
  the whole structure is "not verified" then. Tally new results of each mode apart.
- **Executables in sections:** a change to the normal parse that shows them changes `startsWithOwnImage` and
  `isExecutable` with it. Check it with `compare HEAD --modes brute`. Unit tests of the search need a whole PE
  image (`peWithSection`).

## Work

Each detector may parse candidates over `BRUTE_FORCE_WORK_FACTOR` times the size of its leaf. Without that limit, a
fill of its signature makes it quadratic.

- **Charge what is read,** not the size that a header claims: with claimed sizes, the search gives up on most real
  images. Unit tests and crafted worst cases don't show that, so run `check --quick` right after each new limit.
- **Set the factor from real images,** with room to spare: `harness.py bf-work` shows the most each detector used.
- **A detector's first test** is inline and cheap, as it runs at every offset.
- **A walk that ends in a rejection** is charged too, or the search skips past the run. Otherwise every start
  inside the run walks the rest of it again, as in a chain of sections that ends in a broken one.
- After any change to a walk or an accept rule, run `harness.py worst-case bf-`.

## Review

Compare the work dir of `bruteforce-nonqt` with the normal baselines (`--against qt`). `changes --superset` must
leave nothing missing (items marked for removal count as kept), and `kinds` and `parents` show what was found
where. A "lost" file with a random GUID inside a new item's body is a false find that went away.
