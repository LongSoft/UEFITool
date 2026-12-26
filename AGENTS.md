# AGENTS.md

Instructions for coding agents working on UEFITool (the `main` branch and branches off it).

## What this is

UEFITool parses UEFI firmware images into a tree. The same engine drives four programs:
- the Qt GUI (`UEFITool/`);
- UEFIExtract (`UEFIExtract/`), which dumps the tree and writes reports;
- UEFIFind (`UEFIFind/`), which searches the tree;
- UEFIBuilder (`UEFIBuilder/`), which changes images by a list of changes.

The engine is in `common/`. It builds with Qt types (`QByteArray`, `QString`) or with its own replacements
(`ubytearray.h`, `ustring.h`). Every change must work both ways.

- **Parser core:** free functions on a `ParserContext` (`parsercontext.*`), which holds the tree, the state of
  the image and the messages.
  - `ffsparser.*`: the class the programs use. It holds a context, opens an image, runs the passes over it, and
    hands out the messages, keys and security info.
  - `rawarea.*`: raw areas, the gaps between items, executables and images.
  - `addresses.*`: the second pass, which finds the image's addresses, and the records of where items lie.
  - `protectedranges.*`: the ranges Boot Guard and vendors protect, verified against the image.
  - `integritychecks.*`: the list of all hashes and signatures of the tree, for the Verification tab.
  - `resumemodules.*`: the PEI modules that drivers can run on the resume from S3.
  - `nvramparser.*`: the stores in NVRAM volumes; `bruteforce.*`: the brute-force search.
  - `utility.*`: helpers every part uses, such as GUID texts, 24-bit sizes, checksums and decompression.
- **Formats:** `common/formats/<vendor>/` has a folder for each vendor, with one set of files per format:
  - the parser (`.cpp`, `.h`), its tests (`_tests.cpp`) and a document of the format (`.md`);
  - a `README.md` in folders with several formats, which says how they belong together;
  - the tables in `common/formats/formats.cpp`, by which the searches in raw areas and NVRAM volumes find them;
  - `ParserContext`, through which they use the rest of the parser.

  A format has item types of its own. A subtype only tells variants apart that the parser decides between.
- **Compression:** `common/compression/` unpacks and packs EFI 1.1 and Tiano streams, with code of our own.
  `packing.*` packs data in any format the parser unpacks into the place of an old stream. Where the libraries'
  packers give too long streams, `tiano_tight.*` and `deflate_tight.*` make shorter ones, with the search in
  `cheapest_way.*`. LZ4 has a packer of its own, `lz4_pack.*`, and `zstandard_pack.*` calls the one of its library.
  The libraries in `common/third-party/` are copies:
  its `README.md` lists their versions and our changes to them.
- **Tree:** `treemodel.*` and `treeitem.*`.
  - An item's header, body and tail never change after it is created; there are deliberately no methods to
    update them.
  - Changes to the tree add new items and mark the old ones for removal (item actions), which keeps the tree's
    state easy to reason about and the builder simpler to write.
  - Parsers create items from the bytes they find; they never rewrite the bytes of one already in the tree.
- **Records:** the `*_RECORD` structures of `records.h`, added with `TreeModel::addRecord` and read with
  `record` and `records`.
  - They keep facts found while parsing an item, such as a volume's empty byte, FFS version, used space or the
    free space cut off its end, or a file's empty byte.
  - The image builder reads them from there instead of parsing items again.
  - Records are only added, never changed. A fact learned after an item's record was added, such as what a
    decompression found, is a record of its own, with a kind of its own in `RecordKinds`.
  - A record structure names its kind and has no padding (the size asserts in `records.h` guard that).
  - A fact an item has once, such as its volume or file record, is added where the item is made. Records an
    item may hold many of go through `ParserContext::addRecord`, which caps them per item, and placement facts
    through `addPin`, `addRecoveryPath`, `addIntegrity` and `addSignatureBlock`. Pins go only on items with fixed
    addresses, never in data decompressed at run time. `common/resolver` resolves references to the items they
    lead to.
- **Tree contract:** `parserinvariants.*` checks it on every parsed image:
  - items match their bytes in the image (base, offset and size);
  - children lie in their parent's body, in offset order, and cover it without gaps;
  - no two items overlap.
  - An item whose data goes on at another place of the image (`SPLIT_ITEM_RECORD`) is the one exception: its
    children lie in the whole of its data, and the rest is also an item of its own at its place.

  A violation is a parser bug.
- **Builder:** `ffsbuilder.*` builds an image anew from the items of its tree, and `builderfields.*` calculates the
  sizes and checksums of volumes, files and sections with code of its own, so that builder and parser check each
  other. The console tool has all of its own code in `UEFIBuilder/`: the arguments, the console and the exit codes.
  What is allowed, refused or asked is decided in `common/`, for every program alike.
  - It replaces items by others of any size, inserts and removes files and sections, and corrects the fields over
    them. Packed data with a change in it is packed again, and its section gets the size of the new stream; where
    nothing around it has the room, the build fails and says how many bytes it lacks. `packedstream.*` tells
    which items hold packed data. AMD's compressed BIOS binary is one outside of sections, and takes room from the
    empty padding behind it.
  - `volumelayout.*` and `layout.*` give the files of a volume new places when sizes change, with pad files in
    the room between them. A volume in a file or section grows by whole blocks when it lacks room, but never one
    that ends at 4 GB, as its addresses count from there.
  - A build that lacks room for files takes the steps of `RoomSteps`, one after the other, until it fits, and only
    then: files that pass those that have to stay, drivers of packed volumes in another order, and as the last
    resort a larger LZMA window. The last two are questions. `fileorder.*` makes the orders, and `startorder.*`
    knows which files firmware starts by their order. The log names each volume with another order
    (`otherOrdersIn`), and anywhere else one is a fault.
  - `microcodelayout.*` gives the microcode updates in a file, volume or region new places when one of them gets
    another size. Only those move that entries of a FIT lead to.
  - `cbfslayout.*` does it for the files of coreboot's file system. Only packed ones move, into empty files.
  - `renewedhashes.*` tells which vendor hashes no signature covers, by the records of where they are stored
    (`ParserContext::addStoredHash`), and calculates them over a new image. New data from the user keep the hashes
    and checksums they come with. The hash of a flash descriptor is an exception, and so are the checksums of ACPI
    and Video BIOS tables in a new body.
  - `itemplaces.*` tells which items have to stay where they are, and why: the parser's pins, cores, code that
    can't be linked anew, items whose addresses others keep, and those a list of changes asks to keep.
    `rebaseimage.*` and `newcode.*` link code that moved or is new for the place it runs at. The other code of a
    volume tells what new code is linked for, and where that is linked in more than one way, the build fails.
  - Every build keeps a log of what it decided and why (`FfsBuilder::log`).
  - `buildeffects.*` compares the parsed result with the image as it was: the hashes and signatures that break,
    the checksums that only the info of an item calls wrong, the recovery paths that changed, and the messages and
    items that are new.
  - `treecomparison.*` compares both trees with the changes in hand: every item they don't touch has to be there
    with its bytes, and it tells which new item is which old or inserted one.
  - `buildoutcome.*` sorts what these find into refusals, questions only the user can decide (`RiskKinds`) and
    notes, in words for users. A build with a refusal isn't saved, and there is no way around one.
  - `buildreport.*` puts changes, outcomes and the build log into lines of text for users.
  - `buildsession.*` keeps the list of changes to an opened image and turns down those that don't fit it or each
    other. `tryChanges` builds, parses and judges in one call that changes nothing, so it can run in a thread.
  - `itemcopies.*` finds the other places that hold the same file, section or volume, packed or relinked.
  - The GUI's part is in `UEFITool/`. `imagechanger.*` has the session of the opened image, and tries changes in a
    thread while the window goes on. The view shows `changedtreemodel.*`: the engine's tree, which stays as it is,
    with marks and with lines for new items. So code of the window asks `currentItem()` for the selected item, and
    never the view. `builderpanel.*` is the Builder tab, and `uefitool_changes.cpp` has the actions, the questions
    and the saving.
  - `files.*` reads files, and writes them whole or not at all, for the console tool and the GUI.
  - `changelist.*` reads and writes lists of changes as text files. `changelist.md` is their format, for users.
    `listresolver.*` finds the items their lines mean in an image, and names the items of changes for a list.
    `listfiles.*` reads the files a list names, and saves a list with those it needs.

## Building

- **GUI and command-line tools:** `cmake -S . -B build && cmake --build build` (Qt 6), or qmake with
  `UEFITool/uefitool.pro` (Qt 5 or Qt 6).
- **UEFIExtract, UEFIFind and UEFIBuilder alone:** `cmake UEFIExtract`, or `meson`.
- **Tests:** a separate CMake project in `tests/`:
  - unit tests (doctest);
  - snapshot, treecheck and Qt model tests over a local firmware corpus;
  - libFuzzer targets;
  - options `UEFITOOL_TESTS_USE_QT`, `UEFITOOL_TESTS_SANITIZE`, `UEFITOOL_TESTS_SANITIZE_THREADS`,
    `UEFITOOL_TESTS_FUZZ` and `UEFITOOL_CORPUS`.
- **Corpus:** it holds vendor binaries, is not in this repository, and must never be committed or uploaded.

## Rules for code

- **C++11:** the code must keep building with MSVC v141_xp and Qt 5.6.3 for 32-bit Windows. Use no C++14
  library calls, and do size and offset arithmetic on values from the image in 64 bits, because `size_t` is 32
  bits there.
- **Untrusted input:** every size, count and offset comes from an untrusted image. Check it against the data
  before reading, and bound loops and recursion; nesting limits exist for this.
- **Reading image bytes:** read structures through `ByteReader` (`common/bytereader.h`), which checks the
  range, instead of casting pointers into the data. Structures read from images are packed, because image
  data has no alignment; `readUnaligned` is for plain integers.
- **Byte order:** images are little-endian, and the host may be big-endian. In a structure read from an
  image, a field of two bytes or more has an `LE_` type (`LE_UINT32`), and the bits of an integer are
  `LittleEndianBits` in a union (`common/littleendian.h`). An integer whose bytes are searched for, hashed
  or shown as text is an `LE_` variable too.
- **Casts:** write pointer casts as `reinterpret_cast` or `static_cast`, so a search finds them.
- **Line length:** new code at most 115 columns. Comments have at most 4 lines and explain why.
- **Layout:** `.clang-format` holds the style. Format the lines you change with `git clang-format` (the
  harness's `format` command), and leave older lines as they are.
- **Messages:** every message has a level, by the function that adds it (`common/messages.h`):
  - `msgInfo`: a fact, nothing is wrong. A fact about a single item goes into that item's info instead.
  - `msgWarning`: something unusual that still makes sense, or something the parser doesn't know or can't check.
  - `msgError`: data that contradicts itself or its format, such as a wrong checksum or a size that doesn't fit.
  - The text begins with a capital letter and says what it is about, without the name of the function.
  - Every place that adds a message has a number of its own, such as `PfrMessages::ContentHashInvalid`, because
    programs act on the numbers (`common/messages.md`). A new one is the next of its format, goes into the header
    of the format or `common/messages.h`, and into the table of messages in the `.md` file.
- **Issue numbers:** don't put them in code.
- **Readable code:** most of this is checked on changed lines by the harness's `lint`:
  - A ternary is one plain choice on one line, as the whole right side of an assignment or a `return`. Anything
    else is an `if`.
  - Numbers have names. A value of a format is a constant in the format's header, with a comment that says what
    it means. 0, 1, powers of two, the sizes of a structure and its fields, and an index inside an array whose
    length is a number need none. Test cases (`*_tests.cpp`) spell out the bytes they expect, so their numbers
    need none either; the helpers of the tests name theirs.
  - Info texts are built line by line with `ItemInfo` (`common/iteminfo.h`). It knows the words for results and
    keeps lines to 60 characters.
  - Leave early: what can't be parsed returns or continues at once, so the normal case isn't indented. Code goes
    at most 4 levels deep.
  - One function does one job, however long that job is. A part becomes a function of its own when it is a job of
    its own or is needed twice, never only to make a function shorter.
  - A condition has at most 4 parts; a longer one gets a `bool` above it, whose name says what it asks.
  - A function has at most 8 parameters. `TreeModel::addItem` is the one exception.
  - A statement does one thing: no `++` inside a call, an index or a condition, no assignment inside a condition,
    and one variable per declaration. There is no `goto`, and nothing is thrown or caught.
  - A commit that only moves code leaves its shape to the next one (`lint --no-shape`).
- **Image parsers:** Intel and AMD image parsers run on whole images and capsule bodies, never on the contents
  of FFS files or sections. Treat both vendors alike. The brute-force mode is the exception: after the normal
  parse, it parses raw file and section bodies as Intel and AMD images too. An image found follows the normal
  items of its body, which stay in the tree marked for removal.
  The normal parse makes one exception too: the file in HP's backup of the boot block that holds the end of an
  AMD flash is an AMD image.
- **Real samples first:** support for a new format, variant, compression or signature scheme lands only once a
  real image uses it, even when crafted images and test vectors could prove the code. Without a real image,
  what a specification leaves open is a guess, and a wrong guess reports genuine images as broken.
  - Crafted images still test what real ones don't reach, such as damaged input and rare branches.
  - Support that only crafted images reach today stays until real samples are found for it or it is dropped
    (`harness.py coverage --only-in crafted` lists that code).

## Workflow

The project skills in `.claude/skills/` hold the procedures, with Python scripts for every step:
- `uefitool-harness`: build, check snapshots, review differences, record baselines, run the suites, commit.
- `uefitool-fuzzing`: libFuzzer campaigns, triage, regression images.
- `firmware-samples`: unpacking packages, checking images and adding them to the corpus.

A parser change is done when:
- every snapshot difference it makes is intended and recorded;
- `harness.py lint` reports nothing;
- no corpus image loses a volume or file;
- the plain, Qt and sanitizer suites pass.

Commits:
- one per fix;
- an imperative title, then a prose body explaining the failure, the input that shows it, and the new
  behavior;
- no AI attribution lines;
- commit only when asked, and push or open pull requests only when asked.
