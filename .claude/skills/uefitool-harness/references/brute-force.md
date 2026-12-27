# Brute-force mode

Read this before touching `common/bruteforce.cpp`, a detector, or anything the search uses.

`common/bruteforce.cpp` searches the leaves no parser explained, after both passes, and adds what it finds
below them. Its detectors run at every offset of every leaf.

- **Finds are read-only for what is above them.** A UI section renames its file, raw sections under the apriori,
  NVRAM defaults and EVSA file GUIDs rename theirs, and AMD directories extend their parent's name. The search
  saves and restores the texts of the leaf and its ancestors; other code that adds items below existing ones
  must do the same. In a diff, the item lines above a find are where a slip shows.
- **The detector and the adder agree on a find's extent.** An adder that parses a find again uses the
  detector's origin, or takes its result: a run of files stepped from another start ends elsewhere, leaving
  an R2 gap.
- **A nested image parse saves the parser's state.** The image parsers set the image base, the address
  diff, the protected regions base, the AMD parser's state and the model's insertion point, which the parse
  around them goes on with; `parseNestedImage` saves and restores them (`references/amd-psp.md`).
- **Work:** each detector may parse candidates over `BRUTE_FORCE_WORK_FACTOR` times its leaf's size, which
  bounds a heuristic that would be quadratic on a fill of its signature.
  - `harness.py bf-work [--sets]` shows the most each detector used in one leaf, and in how many images it used
    half or all of its budget. Set the factor from what real images use, with room to spare.
  - A detector's first test is inline and cheap: a call into another file at every offset doubled one cost.
  - A probe that walks a run and then rejects it still pays for the walk, or skips past the run; otherwise
    every start inside the run walks the rest of it again.
  - A chain of sections that ends in a broken one is walked again from each of its sections, so the walk is paid
    for too. The crafted fill `damaged-sections` is made of such chains.
  - The `bf-*` worst cases come at 4 and 16 MB: run `harness.py worst-case bf-` after any change to a
    detector's walk or accept rule.
- **Review:** compare a `bruteforce-nonqt` work dir with the normal baselines (`--against qt`): `changes
  --superset` must leave nothing missing (items marked for removal count as kept), and
  `kinds` and `parents` show what was found where. A "lost" file with a random GUID inside a new item's body
  is a false find that went away.
- **What a find lacks:** an item found may be shorter than its structure says, as it ends where the leaf or the
  next find does. A hash over the whole structure is "not verified" then. Tally new results of each mode apart.
- **Files** are taken only with a valid header and valid data. A test of other file states needs another way to
  the file parser.
- **Executables in sections:** a change to the normal parse that shows an executable in a section changes
  `startsWithOwnImage` and `isExecutable` with it; check it with `compare HEAD --modes brute`. Unit tests of the
  search need a whole PE image (`peWithSection`).
