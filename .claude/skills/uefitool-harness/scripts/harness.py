#!/usr/bin/env python3
"""UEFITool regression harness steps: build, check, review changes, record, run the suites, commit.

Run with python3 -I from anywhere. The repo is the checkout this script is in; corpus ~/UEFILab/corpus,
builds ~/UEFILab/builds (UEFITOOL_CORPUS and UEFITOOL_BUILDS override them). CMake builds use Ninja when it
is on PATH, unless CMAKE_GENERATOR is set. Qt 5 is the first Qt 5 qmake among UEFITOOL_QMAKE5, qmake-qt5 and
qmake on PATH, and Homebrew's qt@5. The fuzz build uses CC and CXX, Homebrew's LLVM, or clang on PATH.
  build   [--only plain,qt,san,fuzz|all] [--clean]   configure (first time) and build the test builds; also qt5
                                           (tests with Qt 5), root (GUI and tools), gui-qt5 (GUI with qmake,
                                           Qt 5), meson (the tools with Meson), lebytes (the
                                           integers as a big-endian host has them), cov
                                           (coverage) and tsan (data that threads share);
                                           fails when a build fails or warns
  check   [--sets S,S] [--backends B,B] [--work DIR] [--quick | --names N... | --filter RX] [--strict]
                                           check snapshot sets against their baselines;
                                           the corpus qt run checks the model test of the same parse too;
                                           --quick takes only the corpus's quick set (see distill), --names
                                           and --filter only some images; --strict fails when any image
                                           changed; fails on a label in new lines that isn't written as words.
                                           The quick rules of lint come before a check of the whole corpus
  copy-programs DIR [--only plain,qt,root]  copy the programs of these builds, and the window, into a new folder
                                           that serves as UEFITOOL_BUILDS, for a long run while the sources change
  rebuild-check [--every N] [--sets S,S] [--only KIND] [NAME...] [--filter RX]   build every image anew from its
                                           tree and compare what the builder changed with what the parser calls
                                           invalid;
                                           fails on a line that only one of them has
  replace-check [--every N] [--sets S,S] [--only KIND] [NAME...] [--filter RX]   change a byte in an item of each
                                           kind in every image and put it back; fails when other bytes change than
                                           that and the fields over it, the parser calls such a field wrong,
                                           or a hash breaks that the builder doesn't name
  layout-check [--steps N] [--every N] [--sets S,S] [--only KIND] [NAME...] [--filter RX]   grow, shrink, remove
                                           and double files and sections of every image, each in a build of its
                                           own; fails when anything else changes, code isn't linked for its new
                                           place, an item that has to stay moved, or the refusals and questions
                                           a user would get don't fit what the build did. These three take
                                           --keep-logs, for the logs of images without findings too
  extract-compare DIR [--every N] [--sets S,S] [NAME...] [--filter RX]   compare the reports and dumps that the
                                           root build's UEFIExtract writes with those of the one in a folder
                                           that copy-programs made
  utef-check [--every N] [--sets S,S] [NAME...] [--filter RX]   hold the trees that the root build's UEFIExtract
                                           writes in UTEF against its schema and the rules on their items
  layout-compare OLD NEW [--show N]        compare the logs that two runs of layout-check --keep-logs left:
                                           built now, fails now, fails for another reason, another image
  tasks-check [--tasks N | --task NAME --task NAME...] [--every N] [--sets S,S] [NAME...] [--filter RX]
                                           do what people change most in images with the root build's
                                           UEFIBuild, N of the tasks in each image (2 without it), or
                                           those named: a newer microcode update, a larger driver or option
                                           ROM, a driver more or less, a patch; fails when a change isn't in
                                           the new image, the tool ends in another way than it should, or no
                                           image has anything for a task named with --task
  verify-check [--every N] [--sets S,S] [NAME...] [--filter RX]   compare the hashes and signatures in the
                                           baselines with what a program of its own says, which knows them from
                                           the documents of the formats; fails when the two differ
  elf-check [PATH...] [--only KIND]        compare the ELF files of Qualcomm boards, their segments, hashes and
                                           signatures in these files and folders with what a reader of its own
                                           says; without a PATH in the images whose baselines have such files
  vendor-check [--every N] [--sets S,S] [--only KIND] [NAME...] [--filter RX]   remove a driver under a hash of AMI
                                           or Insyde with the root build's UEFIBuild, and let the module of
                                           the firmware that checks the hash judge the new image; fails when it
                                           rejects one. UEFIEMULATE names the folder of UEFIEmulate, which
                                           runs these modules
  boot-test [--only KIND]                  change items of the firmware that comes with QEMU and VMware Fusion
                                           with the root build's UEFIBuild, and boot it: an AArch64 and an
                                           x86-64 machine in QEMU and an AArch64 one in Fusion have to reach
                                           the shell. Skips a machine that isn't installed
                                           UEFITOOL_COREBOOT_IMAGE names an image of coreboot for QEMU whose
                                           payload gets a new driver, as none is installed with it
  changes WORKDIR [--moved] [--expect 'REGEX=>REPL']... [--added RX]... [--removed RX]... [--against B]
                                           summarise one check work dir; with --expect, check that every
                                           changed line pair is equal once the rules are applied to both lines;
                                           with --added or --removed, compare each diff's removed and added
                                           lines as multisets, those patterns' lines left out; --moved does so
                                           without the paths of the items, for an item more or less; with
                                           --against, compare with backend B's baselines instead of its own
                                           (a bruteforce backend's snapshots with the normal parse's)
  tally   WORKDIR REGEX [--removed] [--against B]   count what REGEX (its first group) matches on the added
                                           lines (removed lines) of a work dir's diffs
  itemdiff WORKDIR [--show N] [--against B]   compare the old and new trees of a work dir's changed images
                                           by item (kind, name, base, offset, size) instead of by path, so
                                           items an insertion renumbers don't count as changed
  review  FOLDER [--show N] [--marks]      of the differences in a check's work dir or a folder of compare, only
                                           the images where an item or message went away without a
                                           counterpart, or a message or parse status is new; --marks counts
                                           the coverage marks that changed instead, old and new, by item kind
  unrecorded [--sets S,S]                  the hashes and signatures whose result an item's info shows without
                                           an integrity record of what they cover
  record  --from-check [DIR]               record what the last check found changed or new, in every set
  record  --set SET --backends B,B [--from-work DIR | NAMES... | --all]   record baselines (changed and new
                                           images, or all of a new backend's)
  unit    [--only plain,qt,san | --all] [--suites 'NAME*,NAME*'] [--jobs N] [-- DOCTEST OPTIONS]
                                           build and run the unit tests, in ranges at the same time; reports
                                           of sanitizers count as failures. --suites is doctest's -ts.
                                           s390x and s390x-qt are the tests on a big-endian processor, on the
                                           machine that the config UEFITOOL_PLATFORMS names has for CI's s390x
                                           job
  ctest   [--only plain,qt,san] [--full]   run the CTest suites, leaving out the corpus tests the last check
                                           proved and the sanitizer corpus tests; --full runs them all.
                                           check, ctest and compare leave out what passed before on the same
                                           sources and baselines, unless told --again
  time    [--set S] [--backend B] [--runs N]   time one backend over a set, N runs (use a quiet machine)
  audit   [--sets corpus,crafted] [--out DIR]  check info texts and messages in the qt and brute-force baselines;
                                           fails on labels not written as words
  coverage [--sets S,S] [--only-in SET] [--out DIR] [SOURCE...]   parser coverage with the cov build
  distill [--add NAME...] [--jobs N]       pick the corpus's quick set (meta/quick-set.json): images that take
                                           every branch direction and show every tree shape the corpus does,
                                           cheapest first; --add puts new images in it only when they bring
                                           something it lacks
  analyze [--only clang,spell] [--jobs N]  clang static analyzer with the root build's compile commands
                                           (harness.py build --only root), and codespell
  snapshot-at REF|index [NAME...] [--set S] [--filter RX]
                                           build the snapshot tool from a git ref or the staged index in
                                           a scratch build and check it against the qt baselines
  time-compare [REF] [--filter RX] [--largest N] [--brute-force]
                                           the images whose time or memory grew the most since REF, or
                                           without it the slowest ones; on a quiet machine
  worst-case [REGEX] [--brute-force]       writes the worst cases of make_crafted.py, and times them
  bf-work [--sets S,S]                     how close each brute-force detector comes to its budget of work
  compare REF [--modes normal,brute] [--expect 'REGEX=>REPL']... [--set S] [--filter RX] [--holds RX]
                                           compare what the plain build and the parser at REF print of every
                                           image, for a commit that moves code
  commit  MESSAGE [FILE...] [--move]       one finished change as one commit: format, lint, builds and unit
                                           tests first, and nothing is committed when one fails. With FILEs,
                                           the other changes are kept aside meanwhile
  land    [--base REF] [--again]           everything a branch has to pass before it lands; moves no branch
  platforms [--only JOB,...] [--parallel N] [--tree] [--fingerprints]
                                           CI's build and test steps of every job, for HEAD or with --tree for
                                           the working tree, on the machines
                                           of the config UEFITOOL_PLATFORMS names (references/setup.md)
  mutate  FILE 'OLD=>NEW'... | --faults JSON [--test 'NAME*']... [--suites 'NAME*,NAME*'] [--jobs N]
                                           break new code in one place at a time, in copies of the sources; a
                                           unit test must notice, or a test of test_NAME.py for a script NAME.py
  kinds   WORKDIR                          the lines a change adds and removes, counted by their kind
  parents WORKDIR [TYPE_REGEX] [--offsets]   the items a change adds, counted by what they lie in
  tree    SNAP [--depth N] [--grep RX]     an image's items (SNAP: a snapshot file or a baseline's image name)
  item-at SNAP OFFSET...                   the items whose bytes hold each image offset (hex), outermost first
                                           (tree, item-at, messages and query read the qt baselines, or
                                           those of --backend B)
  messages REGEX [--sets S,S] [--group image|chain|FIELD]   count the baselines' messages REGEX matches by
                                           image, by the item chain above the item, or by the value of an
                                           info field (such as 'Machine type') in the item's subtree
  reach   REGEX... [--sets S,S] [--show N]   for each pattern, the images whose baselines have a line it
                                           matches, by set: where a change to that line shows, before a long
                                           check; check --holds and compare --holds then take only those
  query   EXPR [--sets S,S] [--show N]     the baselines' items a Python expression is true for, over the
                                           item's fields (type, subtype, name, base, offset, size, header,
                                           body, tail, records, pdata, info, messages, parent, image;
                                           snapread.py)
  survey  EXPR [--before N] [--after N]    the items a query selects, grouped by the image bytes around them
  body    IMAGE PATH -o OUT [--part header|body|whole] [--brute-force]
                                           an item's bytes by its tree path, also inside packed data
  find-bytes HEX... [--sets S,S] [--reversed]   the image offsets of byte patterns, also reversed, and the
                                           items holding them
  gui     [IMAGE...]                       starts the root build's GUI, apart from this terminal
  gui-probe IMAGE... [--do ACTION]... [--menus] [--native | --screen WxH] [--style NAME] [--out DIR]
                                           [--keep-settings]
                                           opens images in the GUI without a screen, the first as one of the
                                           command line: tabs, gray docks, cut and empty columns, shared
                                           shortcuts, what actions do, the menus of each item type, pictures
  gui-check [NAME...] [--jobs N] [--out DIR]
                                           drives the GUI through scenarios without a screen, as a user would,
                                           also in its dialogs, and compares what it shows (guicheck.py)
  gui-gallery [--only TYPE] [--jobs N] [--out DIR]
                                           shows one item of each kind of the baselines in the GUI, checks what it
                                           offers and extracts, and writes a page with pictures of all kinds to
                                           look through (gallery.py). It stays on this computer
  hunks   FILE                             list FILE's unstaged hunks, cut at every unchanged line (-U0)
  stage   FILE [N...] [--func RX] [--text RX] [--not-text RX] [--count N] [--from PATH]
                                           stage chosen -U0 hunks into the index (or PATH's content as FILE)
  compile-staged [--builds plain,qt] [SOURCE...]   compile the staged version of sources (default: the
                                           staged .cpp files) from an export of the index
  commit-plan PLAN [--first N] [--last N] [--dry-run | --simulate]
                                           stage, compile and commit each commit of a JSON plan in turn;
                                           --simulate stages and compiles all of them, commits none
  lint    [--base REF] [--all]             C-style pointer casts, reads through casts to unpacked types,
                                           lines over 115 columns and labels not written as words added
                                           since REF (default HEAD), and changed lines clang-format would
                                           change
  format  [--base REF] [--check]           clang-format the lines of the own sources changed since REF
                                           (default HEAD) and new files whole; --check only lists them
  rewrap  PAGE.md...                       wrap the paragraphs with a new line too long for lint
  same-code REF [--file PATH --as REPO_PATH]   check that the own sources differ from REF in layout only
                                           (line splices and whitespace), as a reformat must; or that PATH
                                           differs from REF's REPO_PATH in layout only
  cli     [--builds root,meson]            run UEFIExtract on cases where it must fail, and check that it
                                           says why on stderr; then dump by section type and Boot Guard
                                           keys, and search with every option; and run UEFIBuild for each
                                           of its exit codes, which may leave no file but a new image and
                                           its log
  selftest                                 run the tests of every skill's scripts
"""
import argparse, ast, base64, collections, contextlib, fcntl, gzip, hashlib, itertools, json, os, re, shlex
import shutil, subprocess, sys
import tempfile, time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor

# python3 -I leaves the script's folder off sys.path; the modules next to this script are the repo's own, and
# no bytecode cache is left in the skill's folder
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bigendian, boottest, buildertool, buildstate, commits, coverage, distill, elfread  # noqa: E402
import extractcompare, gallery, guicheck  # noqa: E402
import info_audit, layoutcheck, lint, passes, places, platforms, rebuildcheck, replacecheck  # noqa: E402
import rewrap  # noqa: E402
import shape, snapread, steps, taskscheck, unitruns, usagewords, utefschema, uteftree, vendorcheck  # noqa: E402
import verifier, verifycheck  # noqa: E402

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
CORPUS, BUILDS = places.corpus(), places.builds()
SNAPSHOTS_PY = os.path.join(REPO, 'tests', 'snapshot', 'snapshots.py')

# Build kind -> extra CMake options. Qt 6 is found the usual way, through CMAKE_PREFIX_PATH or PATH.
# The root build is the GUI and the command-line tools, built from the repo root for its compile commands.
BUILD_OPTIONS = {
    'root': ['-DCMAKE_EXPORT_COMPILE_COMMANDS=ON'],
    # Qt 5: its CTest checks the qt baselines, so Qt 5 and Qt 6 must parse the same
    'qt5': ['-DUEFITOOL_TESTS_USE_QT=ON', '-DUEFITOOL_TESTS_QT_MAJOR=5'],
    # These three and root give lint the compile commands of every source: the tests with and without Qt, and
    # the fuzzers
    'plain': ['-DCMAKE_EXPORT_COMPILE_COMMANDS=ON'],
    'qt': ['-DUEFITOOL_TESTS_USE_QT=ON', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON'],
    'san': ['-DUEFITOOL_TESTS_SANITIZE=ON'],
    # Reports data that two threads use at the same time. Only the GUI has threads, so only the unit tests of the
    # Qt builds have something to find
    'tsan': ['-DUEFITOOL_TESTS_USE_QT=ON', '-DUEFITOOL_TESTS_SANITIZE_THREADS=ON'],
    # The integers of image structures as the classes a big-endian host has: its suites check the nonqt
    # baselines, so a field read as the host's own integer fails here too
    'lebytes': ['-DCMAKE_CXX_FLAGS=-DU_LITTLE_ENDIAN_AS_BYTES'],
    'fuzz': ['-DUEFITOOL_TESTS_FUZZ=ON', '-DUEFITOOL_TESTS_SANITIZE=ON', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON'],
    # Source coverage, unoptimized so that line counts follow the source
    'cov': ['-DCMAKE_C_FLAGS=-fprofile-instr-generate -fcoverage-mapping',
            '-DCMAKE_CXX_FLAGS=-fprofile-instr-generate -fcoverage-mapping'],
}
BUILD_TYPES = {'cov': 'Debug'}
# Image names for the console tools: spaces, letters outside of ASCII, characters that a shell or a text reads
AWKWARD_NAMES = ("two  spaces and 'quotes'.bin", 'B\u00edos \u6f22\u5b57.bin', '100% {0} $HOME;.bin', '.hidden')
FIRST_CRASH_CODE = 128  # Of a program that a signal ended, as a shell gives it. Python has numbers below 0
LAYOUT_STEPS = 24  # So many different changes the snapshot tool knows for --layout-log
# All but the programs themselves, and WebAssembly, which has a build of its own
UNIT_BUILDS = [kind for kind in BUILD_OPTIONS if kind != 'root'] + ['wasm'] + list(bigendian.KINDS)
# Those whose tests can fail alone: the fuzzers' build and the one for coverage show nothing that these don't. The
# tests on a big-endian processor need a machine for them
ALL_UNIT_BUILDS = 'plain,qt,san,qt5,lebytes,tsan'
SHOWN_PROBLEMS = 20  # Of each build
# Snapshot backend -> (build kind, tool, tool options); the bruteforce ones parse in brute-force mode
BACKENDS = {
    'nonqt': ('plain', 'uefitool_snapshot', []), 'qt': ('qt', 'uefitool_snapshot', []),
    'treecheck-nonqt': ('plain', 'uefitool_treecheck', []), 'treecheck-qt': ('qt', 'uefitool_treecheck', []),
    'modeltest-qt': ('qt', 'uefitool_modeltest', []),
    # What isn't as it was when the image is built anew from its tree
    'buildlog-nonqt': ('plain', 'uefitool_snapshot', ['--rebuild']),
    'buildlog-qt': ('qt', 'uefitool_snapshot', ['--rebuild']),
    'bruteforce-nonqt': ('plain', 'uefitool_snapshot', ['--brute-force']),
    'bruteforce-treecheck-nonqt': ('plain', 'uefitool_treecheck', ['--brute-force']),
    'bruteforce-modeltest-qt': ('qt', 'uefitool_modeltest', ['--brute-force']),
}
# Snapshot set -> (corpus root, backends with baselines)
SETS = {
    # The parser checks the tree contract itself and reports violations in every snapshot, and a brute-force
    # tree holds the normal one, so the corpus needs no treecheck runs and no normal snapshots of the plain build
    'corpus': (CORPUS, ['qt', 'modeltest-qt', 'buildlog-qt', 'bruteforce-nonqt']),
    'crafted': (os.path.join(CORPUS, 'crafted'), ['nonqt', 'buildlog-nonqt', 'qt', 'buildlog-qt', 'modeltest-qt',
                                                  'bruteforce-nonqt', 'bruteforce-modeltest-qt']),
    'fuzzregress': (os.path.join(CORPUS, 'fuzz-regressions'), ['treecheck-nonqt', 'treecheck-qt', 'modeltest-qt',
                                                               'bruteforce-treecheck-nonqt',
                                                               'bruteforce-modeltest-qt']),
}

# (Set, backend) -> the backends whose output the same run writes too, by the snapshot tool's --modeltest and
# --build-log, so each image is parsed once; each keeps its own baselines and work dir
ALONG = {('corpus', 'qt'): ('modeltest-qt', 'buildlog-qt'), ('crafted', 'qt'): ('buildlog-qt',),
         ('crafted', 'nonqt'): ('buildlog-nonqt',)}
# The suites' corpus tests and the backends whose check proves them
CORPUS_TESTS = {'snapshot_qt': ('qt', 'modeltest-qt', 'buildlog-qt'), 'bruteforce_nonqt': ('bruteforce-nonqt',)}

def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, errors='replace', **kw)


def fingerprint(path):
    """Size and modification time of a built tool: a rebuild that relinks it changes them"""
    try:
        st = os.stat(path)
    except OSError:
        return None
    return [st.st_size, st.st_mtime_ns]


def tool_path(backend):
    kind, tool, _ = BACKENDS[backend]
    return os.path.join(BUILDS, kind, tool)


def tool_options(backend):
    """snapshots.py options that pass the backend's tool options on to the tool"""
    return ['--tool-arg=' + o for o in BACKENDS[backend][2]]


def full_snapshots(backend):
    """Whether the backend writes whole trees and messages, rather than a status and its violations or failures,
    or a build log"""
    return BACKENDS[backend][1] == 'uefitool_snapshot' and '--rebuild' not in BACKENDS[backend][2]


def counts_failures(backend):
    """Whether the second line of the backend's output counts violations or failures, which are bugs"""
    return BACKENDS[backend][1] != 'uefitool_snapshot'


# Homebrew's prefix of a formula, for the keg-only ones (qt@5, llvm) that aren't on PATH
def brew_prefix(formula):
    if not shutil.which('brew'):
        return None
    r = run(['brew', '--prefix', formula])
    path = r.stdout.strip()
    return path if r.returncode == 0 and os.path.isdir(path) else None


def qt5_qmake():
    candidates = [os.environ.get('UEFITOOL_QMAKE5'), shutil.which('qmake-qt5'), shutil.which('qmake')]
    prefix = brew_prefix('qt@5')
    if prefix:
        candidates.append(os.path.join(prefix, 'bin', 'qmake'))
    for qmake in candidates:
        if qmake and os.path.exists(qmake) and run([qmake, '-query', 'QT_VERSION']).stdout.startswith('5.'):
            return qmake
    return None


# Options for what CMake doesn't find by itself: a Qt 5 next to Qt 6, and a clang with libFuzzer, which
# Apple's clang isn't. CC and CXX from the environment are left to CMake.
def located_options(kind):
    if kind == 'qt5':
        qmake = qt5_qmake()
        if not qmake:
            return []
        return ['-DCMAKE_PREFIX_PATH=' + run([qmake, '-query', 'QT_INSTALL_PREFIX']).stdout.strip()]
    if kind == 'fuzz' and not (os.environ.get('CC') and os.environ.get('CXX')):
        prefix = brew_prefix('llvm')
        cc = os.path.join(prefix, 'bin', 'clang') if prefix else shutil.which('clang')
        cxx = os.path.join(prefix, 'bin', 'clang++') if prefix else shutil.which('clang++')
        return ['-DCMAKE_C_COMPILER=' + cc, '-DCMAKE_CXX_COMPILER=' + cxx] if cc and cxx else []
    return []


# Ninja when it is there; CMake's default generator otherwise, or the one CMAKE_GENERATOR names
def generator():
    return ['-G', 'Ninja'] if shutil.which('ninja') and not os.environ.get('CMAKE_GENERATOR') else []


# The GUI with qmake and Qt 5, the way the 32-bit Windows release is built
def build_gui_qt5(bdir, jobs, clean):
    qmake = qt5_qmake()
    if not qmake:
        sys.exit('gui-qt5: no Qt 5 qmake found; put one on PATH or set UEFITOOL_QMAKE5')
    os.makedirs(bdir, exist_ok=True)
    r = run([qmake, os.path.join(REPO, 'UEFITool', 'uefitool.pro')], cwd=bdir)
    if r.returncode == 0 and clean:
        r = run(['make', 'clean'], cwd=bdir)
    if r.returncode == 0:
        r = run(['make', '-j', str(jobs)], cwd=bdir)
    return r


# The command-line tools with Meson, their second build system next to CMake
def build_meson(bdir, jobs, clean):
    if not os.path.exists(os.path.join(bdir, 'meson-private')):
        r = run(['meson', 'setup', bdir, REPO])
        if r.returncode:
            return r
    elif clean:
        r = run(['meson', 'compile', '-C', bdir, '--clean'])
        if r.returncode:
            return r
    return run(['meson', 'compile', '-C', bdir, '-j', str(jobs)])


# The unit tests as WebAssembly, whose size_t is 32 bits as in the Windows release, so a size cut to 32 bits is a
# warning and a wrong calculation a failed test. "unit --only wasm" runs them with node
def build_wasm(bdir, jobs, clean):
    if not shutil.which('emcmake'):
        sys.exit('wasm: no emcmake found; install Emscripten and put it on PATH')
    env = wasm_environment()
    if not os.path.exists(os.path.join(bdir, 'CMakeCache.txt')):
        link = ('-fexceptions -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=8MB -sNODERAWFS=1 '
                '-sEXIT_RUNTIME=1')
        r = run(['emcmake', 'cmake'] + generator()
                + ['-S', os.path.join(REPO, 'tests'), '-B', bdir, '-DCMAKE_BUILD_TYPE=Release',
                   '-DUEFITOOL_CORPUS=', '-DCMAKE_C_FLAGS=-fexceptions',
                   '-DCMAKE_CXX_FLAGS=-fexceptions -Wshorten-64-to-32',
                   '-DCMAKE_EXE_LINKER_FLAGS=' + link], env=env)
        if r.returncode:
            return r
    return run(['cmake', '--build', bdir, '--target', 'uefitool_unit_tests', '-j', str(jobs)]
               + (['--clean-first'] if clean else []), env=env)


def wasm_environment():
    """Emscripten builds its system libraries on first use, into a folder that an installed one may not write"""
    return dict(os.environ, EM_CACHE=os.environ.get('EM_CACHE', os.path.join(BUILDS, 'wasm-cache')))


# Build kinds that aren't CMake builds -> their build function
OTHER_BUILDS = {'gui-qt5': build_gui_qt5, 'meson': build_meson, 'wasm': build_wasm}
# Without wasm, as not everybody has Emscripten, and without tsan, as only the unit tests need it
ALL_BUILDS = 'plain,qt,san,qt5,lebytes,fuzz,cov,gui-qt5,root,meson'


# As compilers, linkers and CMake write it, MSVC with a number behind it. A file can have the word in its name
ERROR = re.compile(r'\berror( [A-Z]+[0-9]+)?: |\bCMake Error\b', re.I)


def build_problems(output):
    """A build's errors and warnings, each line once: a header's warning comes once per source including it"""
    lines = set(output.splitlines())
    warnings = sorted(l for l in lines if 'warning:' in l.lower())
    errors = sorted(l for l in lines if ERROR.search(l) and 'warning:' not in l.lower())
    return errors, warnings


# Every build is kept free of warnings, so any warning is new and the build counts as failed. Only what a build
# compiles shows its warnings: --clean compiles everything again.
def report_build(kind, r, only_bad=False):
    errors, warnings = build_problems(r.stdout + r.stderr)
    state = 'ok' if r.returncode == 0 else 'FAILED'
    if only_bad and r.returncode == 0 and not warnings:
        return True
    print('%-7s %s%s' % (kind, state, ', %d warnings' % len(warnings) if warnings else ''))
    for l in errors[:10] + warnings:
        print('   ', l[:300])
    return r.returncode == 0 and not warnings


def stamp_build(bdir, sources, good):
    """Notes what a finished build was made from. A build that failed, or whose sources changed while it ran, can
    hold files of two versions, so it gets no stamp and the steps that ask for one refuse it"""
    if not good or not os.path.isdir(bdir):
        return
    if buildstate.source_hash(REPO) != sources:
        print('        the sources changed during this build: build again before trusting it')
        return
    buildstate.write(bdir, sources, buildstate.head(REPO))


def require_current(backends, as_built=False, kinds=()):
    """Stops when a build these backends run was made from other sources than those in the checkout"""
    if as_built:
        return
    sources = buildstate.source_hash(REPO)
    wanted = sorted(set(BACKENDS[b][0] for b in backends) | set(kinds))
    stale = [(k, buildstate.problem(os.path.join(BUILDS, k), sources)) for k in wanted]
    stale = [(k, why) for k, why in stale if why]
    for kind, why in stale:
        print('%s build: %s' % (kind, why))
    if stale:
        sys.exit('run harness.py build --only %s first (--as-built takes the builds as they are)'
                 % ','.join(k for k, _ in stale))


def step_state(kinds, sets, *rest):
    """What the result of a step depends on: the sources of the builds it runs, the images and baselines of the
    sets, and the rest. None when it isn't known which sources a build was made from"""
    sources = buildstate.common_sources(BUILDS, kinds)
    if not sources:
        return None
    folders = [os.path.join(SETS[s][0], sub) for s in sorted(sets) for sub in ('images', 'snapshots')]
    return passes.key(sources, passes.folder_state(folders), *rest)


def passed_before(step, state, a):
    """Why a step needn't run again, or None"""
    when = None if state is None or getattr(a, 'again', False) else passes.when(BUILDS, step, state)
    return when and 'passed before, %s, with the same sources and baselines (--again runs it)' % when


def note_passed(step, state, state_now):
    """A build or a baseline that changed while the step ran leaves unknown what it saw, so nothing is noted"""
    if state is not None and state == state_now:
        passes.note(BUILDS, step, state)


def missing_options(cache, options):
    """The -DNAME=VALUE options that a build's CMakeCache.txt doesn't hold with that value"""
    held = dict(re.findall(r'^([^#/\n:]+):[A-Z]+=(.*)$', cache, re.M))
    return [o for o in options if held.get(o[2:].partition('=')[0]) != o.partition('=')[2]]


def other_checkout(cache, source):
    """The sources that the build of this CMake cache is made from, if they aren't these. None if they are"""
    home = re.search(r'^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$', cache, re.M)
    if not home or os.path.realpath(home.group(1)) == os.path.realpath(source):
        return None
    return home.group(1)


def moved_from(cache, bdir):
    """Where the build folder of this CMake cache was made, if it was moved since. None if it wasn't"""
    made = re.search(r'^CMAKE_CACHEFILE_DIR:INTERNAL=(.*)$', cache, re.M)
    if not made or os.path.abspath(made.group(1)) == os.path.abspath(bdir):
        return None
    return made.group(1)


def console_tool(build, name):
    """A program of the console in a build: CMake gives it a name in lower case, and Meson the one it has"""
    return os.path.join(BUILDS, build, name, name if build == 'meson' else name.lower())


def configure(kind, bdir):
    """Makes the build folder of a kind ready, or stops the harness"""
    home = REPO if kind == 'root' else os.path.join(REPO, 'tests')
    if not os.path.exists(os.path.join(bdir, 'CMakeCache.txt')):
        source = [home] + (['-DUEFITOOL_CORPUS=' + CORPUS] if kind != 'root' else [])
        build_type = '-DCMAKE_BUILD_TYPE=' + BUILD_TYPES.get(kind, 'RelWithDebInfo')
        r = run(['cmake'] + generator() + ['-S'] + source + ['-B', bdir, build_type]
                + BUILD_OPTIONS[kind] + located_options(kind))
        if r.returncode:
            sys.exit('configure %s failed:\n%s' % (kind, r.stdout[-2000:] + r.stderr[-2000:]))
        return
    # A build made before one of its kind's options was added gets it now
    with open(os.path.join(bdir, 'CMakeCache.txt'), errors='replace') as f:
        cache = f.read()
    other = other_checkout(cache, home)
    if other:
        sys.exit('%s builds the sources in %s: give this checkout a folder of its own with UEFITOOL_BUILDS'
                 % (bdir, other))
    old = moved_from(cache, bdir)
    if old:
        sys.exit('%s was made as %s, and a build does not survive a move: delete the folder and build again'
                 % (bdir, old))
    missing = missing_options(cache, BUILD_OPTIONS.get(kind, []))
    if missing:
        r = run(['cmake'] + missing + [bdir])
        if r.returncode:
            sys.exit('configure %s failed:\n%s' % (kind, r.stdout[-2000:] + r.stderr[-2000:]))


def build_kind(kind, jobs, clean=False, only_bad=False):
    """Builds everything of a kind and notes what it was made from. Whether it passed; with only_bad, nothing is
    printed when it did"""
    bdir = os.path.join(BUILDS, kind)
    sources = buildstate.source_hash(REPO)
    buildstate.forget(bdir)
    if kind in OTHER_BUILDS:
        r = OTHER_BUILDS[kind](bdir, jobs, clean)
    else:
        configure(kind, bdir)
        r = run(['cmake', '--build', bdir, '-j', str(jobs)] + (['--clean-first'] if clean else []))
    good = report_build(kind, r, only_bad)
    stamp_build(bdir, sources, good)
    return good


def cmd_build(a):
    kinds = (ALL_BUILDS if a.only == 'all' else a.only).split(',')
    if not all([build_kind(kind, a.jobs, a.clean) for kind in kinds]):
        sys.exit(1)


def work_names(wdir, statuses=('changed', 'new')):
    """Images of a check work dir with these statuses, from results.json (diffs/ for older work dirs)"""
    results = os.path.join(wdir, 'results.json')
    if os.path.exists(results):
        with open(results) as f:
            return sorted(r['name'] for r in json.load(f) if r['status'] in statuses)
    diffs = os.path.join(wdir, 'diffs')
    if 'changed' not in statuses:
        return []
    return sorted(f[:-5] for f in os.listdir(diffs) if f.endswith('.diff')) if os.path.isdir(diffs) else []


def write_stamp(wdir, backend, started):
    """What a check of a work dir ran and when, for ctest to tell whether it proves a corpus test"""
    os.makedirs(wdir, exist_ok=True)
    with open(os.path.join(wdir, 'stamp.json'), 'w') as f:
        json.dump(dict(tool=fingerprint(tool_path(backend)), options=BACKENDS[backend][2], started=started), f)


def run_backend(set_name, backend):
    """The backend whose run checks this one in a set: another one, for an output it takes along"""
    for (other_set, runs), along in ALONG.items():
        if other_set == set_name and backend in along:
            return runs
    return backend


def check_one(set_name, backend, work, jobs, names=None):
    root = SETS[set_name][0]
    wdir = os.path.join(work, '%s-%s' % (set_name, backend))
    along = [(b, os.path.join(work, '%s-%s' % (set_name, b))) for b in ALONG.get((set_name, backend), ())]
    along_options = []
    for other, folder in along:
        along_options += ['--modeltest-work' if other.startswith('modeltest') else '--buildlog-work', folder]
    started = time.time()
    r = run([sys.executable, '-I', SNAPSHOTS_PY, 'check', '--tool', tool_path(backend), '--corpus', root,
             '--backend', backend, '--work', wdir, '--jobs', str(jobs), '--timeout', '600']
            + along_options + tool_options(backend) + list(names or []))
    line = [l for l in (r.stdout + r.stderr).splitlines() if l.startswith('check:')]
    result = line[-1].strip() if line else 'no result: ' + (r.stderr or r.stdout)[-300:]
    stray = [l for l in r.stderr.splitlines() if l.startswith('not in corpus.json')]
    write_stamp(wdir, backend, started)
    for _, folder in along:
        write_stamp(folder, backend, started)
    return (set_name, backend, result + ''.join('\n      ' + l for l in stray[:1]), work_names(wdir, ('changed',)),
            work_names(wdir, ('new',)))


def along_result(set_name, backend, work):
    """The result of a backend that another one's run took along, from its work dir"""
    wdir, runs = os.path.join(work, '%s-%s' % (set_name, backend)), run_backend(set_name, backend)
    try:
        with open(os.path.join(wdir, 'results.json')) as f:
            counts = collections.Counter(r['status'] for r in json.load(f))
        line = 'check: %d images with the %s run: %s' % (
            sum(counts.values()), runs, ', '.join('%s %d' % (k, v) for k, v in sorted(counts.items())))
    except (OSError, ValueError):
        line = 'no result: the %s run wrote none' % runs
    return set_name, backend, line, work_names(wdir, ('changed',)), work_names(wdir, ('new',))


def without_result(results, work):
    """The sets and backends of a check whose tool gave no result, or failed on an image"""
    return ['%s %s' % r[:2] for r in results
            if 'no result' in r[2] or work_names(os.path.join(work, '%s-%s' % tuple(r[:2])), ('failed',))]


def check_pairs(sets, backends=None):
    """The sets with their backends, or with those of these that each one has. One that no set has is an error, as
    a check of nothing would pass"""
    sets, wanted = sets.split(','), backends.split(',') if backends else None
    absent = [s for s in sets if s not in SETS]
    if absent:
        sys.exit('no such set: %s; there are %s' % (', '.join(absent), ', '.join(SETS)))
    known = [b for s in sets for b in SETS[s][1]]
    absent = [b for b in wanted or () if b not in known]
    if absent:
        sys.exit('no such backend in %s: %s; there are %s'
                 % (', '.join(sets), ', '.join(absent), ', '.join(sorted(set(known)))))
    return [(s, b) for s in sets for b in SETS[s][1] if not wanted or b in wanted]


def quick_check_names():
    """The corpus images of a quick check, after saying how many and whether to distill again"""
    quick = distill.load(CORPUS)
    if quick is None:
        sys.exit('no quick set in %s: run harness.py distill first' % os.path.join(CORPUS, distill.QUICK_SET))
    corpus_names = [os.path.basename(p) for p in set_images('corpus')]
    names = distill.quick_names(quick, corpus_names)
    print('quick set: %d of %d corpus images, made at %s' % (len(names), len(corpus_names), quick['commit'][:7]))
    for reason in distill.advice(quick, distill.changed_lines(REPO, quick['commit'])):
        print('  distill again: ' + reason)
    return names


def note_quick_misses(work, pairs):
    """After a check of the whole corpus, remembers the changes no image of the quick set shows"""
    quick = distill.load(CORPUS)
    if quick is None:
        return
    shapes = collections.defaultdict(set)
    for set_name, backend in pairs:
        if set_name != 'corpus' or not full_snapshots(backend):
            continue
        wdir = os.path.join(work, 'corpus-' + backend)
        for name in work_names(wdir, ('changed',)):
            diff = os.path.join(wdir, 'diffs', name + '.diff')
            if os.path.exists(diff):
                with open(diff, errors='replace') as f:
                    shapes[name] |= distill.diff_shapes(f.read())
    if distill.note_missed(quick, shapes):
        distill.save(CORPUS, quick)
        for reason in distill.advice(quick, 0):
            print('distill again: ' + reason)


def info_findings(work, results):
    """One line per label the brute-force runs show for the first time that isn't written as words, or whose line
    is over the limit. Those runs show every item of the normal parse and more. Labels and values can come from
    the image, so a look at the sources alone would miss some"""
    found = {}
    for set_name, backend, _, changed, new in results:
        if not backend.startswith('bruteforce') or not full_snapshots(backend):
            continue
        wdir = os.path.join(work, set_name + '-' + backend)
        paths = [(n, os.path.join(wdir, 'diffs', n + '.diff')) for n in changed]
        paths += [(n, os.path.join(wdir, 'new', n + '.snap')) for n in new]
        for name, path in paths:
            for label, word in (info_audit.wrong_labels(path) if os.path.exists(path) else {}).items():
                found.setdefault(label, 'label "%s" of %s/%s is not written as words: %s'
                                 % (label, set_name, name, word))
            for label, line in (info_audit.long_lines(path) if os.path.exists(path) else {}).items():
                found.setdefault(label + ':', 'info line of %s/%s is over %d characters: %s'
                                 % (set_name, name, info_audit.MAX_INFO_LINE, line))
    return [line for _, line in sorted(found.items())]


def baselines_holding(set_name, names, pattern, backends=('qt',)):
    """Those of the named images of a set with a line the pattern matches in a baseline of one of the backends"""
    rx, out = re.compile(pattern, re.M), []
    for n in names:
        paths = [os.path.join(SETS[set_name][0], 'snapshots', b, n + '.snap.gz') for b in backends]
        if any(os.path.exists(path) and rx.search(snapread.read(path)) for path in paths):
            out.append(n)
    return out


def chosen_names(sets, names, regex, holds=None, backends=('qt',)):
    """The images of each set that a check is narrowed to, by name or by pattern, and by what their baselines of
    these backends hold; a set without one is left out"""
    wanted, out = set(names or ()), {}
    for set_name in sets.split(','):
        found = [os.path.basename(i) for i in set_images(set_name)]
        if names or regex:
            found = [n for n in found if n in wanted or (regex and re.search(regex, n))]
        if holds:
            found = baselines_holding(set_name, found, holds, backends)
        if found:
            out[set_name] = found
    missing = wanted - set(n for found in out.values() for n in found)
    if missing and not holds:
        sys.exit('in none of the sets %s: %s' % (sets, ', '.join(sorted(missing))))
    if not out:
        sys.exit('no image of the sets %s matches' % sets)
    return out


def cmd_check(a):
    chosen = None
    if a.names or a.filter or a.holds:
        # An item that only the brute-force search finds stands in the baselines of that mode alone
        ran = {run_backend(s, b) for s, b in check_pairs(a.sets, a.backends)}
        chosen = chosen_names(a.sets, a.names, a.filter, a.holds, sorted(filter(full_snapshots, ran)))
    pairs = check_pairs(','.join(s for s in a.sets.split(',') if chosen is None or s in chosen), a.backends)
    left_out = sorted(set('%s %s' % p for p in check_pairs(a.sets)) - set('%s %s' % p for p in pairs))
    require_current([run_backend(s, b) for s, b in pairs], a.as_built)
    # Only a check of whole sets counts as one, and only it can be left out
    sets = sorted(a.sets.split(','))
    step, whole = 'check ' + ','.join(sets), chosen is None and not a.quick and not a.backends
    state_now = lambda: step_state({BACKENDS[run_backend(s, b)][0] for s, b in pairs}, sets) if whole else None
    state = state_now()
    why = passed_before(step, state, a)
    if why:
        print('%s: %s' % (step, why))
        return
    if whole and 'corpus' in sets and not a.as_built:
        found = lint.text_findings(REPO, 'HEAD')
        if found:
            sys.exit('\n'.join(found) + '\n%d findings of lint, so the long check would be for sources that '
                     'change again (--as-built runs it all the same)' % len(found))
    quick = quick_check_names() if a.quick and 'corpus' in a.sets.split(',') and chosen is None else None
    corpus_names = lambda set_name: chosen[set_name] if chosen else quick if set_name == 'corpus' else None
    # What another run of its set takes along doesn't run on its own
    runs = [p for p in pairs if run_backend(p[0], p[1]) == p[1] or (p[0], run_backend(p[0], p[1])) not in pairs]
    with ThreadPoolExecutor(a.parallel) as pool:
        done = list(pool.map(lambda p: check_one(p[0], p[1], a.work, a.jobs, corpus_names(p[0])), runs))
    for set_name, backend in runs:
        for along in ALONG.get((set_name, backend), ()):
            done.append(along_result(set_name, along, a.work))
            if (set_name, along) not in pairs:
                pairs.append((set_name, along))
    order = {p: i for i, p in enumerate(pairs)}
    results = sorted(done, key=lambda r: order[(r[0], r[1])])
    for set_name, backend, line, changed, new in results:
        print('%-11s %-26s %s' % (set_name, backend, line))
        for kind, names in (('changed', changed), ('new', new)):
            for n in names[:a.show]:
                print('      %s: %s' % (kind, n))
            if len(names) > a.show:
                print('      ... %d more %s' % (len(names) - a.show, kind))
        if changed or new:
            print('      their diffs and snapshots are in ' + os.path.join(a.work, set_name + '-' + backend))
    if a.backends and left_out:
        print('not checked: ' + ', '.join(left_out))
    if quick is None and chosen is None and not a.quick and not a.backends and 'corpus' in a.sets.split(','):
        note_quick_misses(a.work, pairs)
    wrong = info_findings(a.work, results)
    for line in wrong:
        print(line)
    failed = without_result(results, a.work)
    if failed:
        print('NO RESULT, or images the tool failed on: ' + ', '.join(failed))
    differs = [r for r in results if work_names(os.path.join(a.work, '%s-%s' % (r[0], r[1])))]
    if not wrong and not failed and not differs:
        note_passed(step, state, state_now())
    if wrong or failed or (a.strict and differs):
        sys.exit(1)


def part_of_images(a, set_name, names):
    """The images of a set with these names. With --every, only some of a corpus, whose images are much alike. Each
    of the small sets has only one image for many cases, so they stay whole"""
    images = [i for i in set_images(set_name) if os.path.basename(i) in set(names)]
    return images[::a.every] if set_name == 'corpus' else images


def left_out_text(a, count):
    """What the last line of a check adds for the images that --every left out"""
    return ', --every %d left out %d of the corpus' % (a.every, count) if count else ''


def explain_one(tool, work, image, option, unexplained, noted, keep_logs):
    """The lines of a log the tool writes about an image that the snapshot of the same parse doesn't explain, and
    those that are worth a note"""
    base = os.path.join(work, os.path.basename(image))
    r = run([tool, '-o', base + '.snap'] + option + [base + '.log', image], timeout=1800)
    if r.returncode:
        return ['tool exit %d: %s' % (r.returncode, r.stderr.strip()[-300:])], []
    log = read_text(base + '.log')
    found = unexplained(read_text(base + '.snap'), log)
    if found:
        print('finding in ' + os.path.basename(image), flush=True)
    # What has nothing to explain isn't kept, as the snapshots of all images take many gigabytes
    if not found:
        os.remove(base + '.snap')
    if not found and not keep_logs:
        os.remove(base + '.log')
    return found, noted(log)


def explain_logs(a, option, unexplained, noted=lambda log: [], note='', end=lambda: ''):
    """Writes a log of every image, or every few, with an option of the snapshot tool. Prints what nothing
    explains, and how many images have lines that are worth a note. The last line ends with what end() gives"""
    require_current([], a.as_built, [a.only])
    tool = os.path.join(BUILDS, a.only, 'uefitool_snapshot')
    chosen = chosen_names(a.sets, a.names, a.filter)
    failed = count = others = 0
    for set_name, names in chosen.items():
        work = os.path.join(a.work, '%s-%s' % (set_name, a.only))
        shutil.rmtree(work, ignore_errors=True)
        os.makedirs(work)
        images = part_of_images(a, set_name, names)
        others += len(names) - len(images)
        with ThreadPoolExecutor(a.jobs) as pool:
            found = list(pool.map(lambda image: explain_one(tool, work, image, option, unexplained, noted,
                                                            a.keep_logs), images))
        wrong = [(os.path.basename(i), lines) for i, (lines, _) in zip(images, found) if lines]
        notes = [(os.path.basename(i), lines) for i, (_, lines) in zip(images, found) if lines]
        failed += len(wrong)
        count += len(images)
        print('%-11s %d images, %d with lines that nothing explains' % (set_name, len(images), len(wrong)))
        for name, lines in wrong[:a.show]:
            print('  %s: %d' % (name, len(lines)))
            for line in lines[:a.show]:
                print('    ' + line)
        if wrong:
            print('  their snapshots and logs are in ' + work)
        if notes:
            print('  %d images %s' % (len(notes), note))
        for name, lines in notes[:a.show]:
            print('  %s: %s' % (name, '; '.join(lines)))
    # Said once more at the end, as that is what is read of a long output
    print('findings in %d of %d images' % (failed, count) + left_out_text(a, others) + end())
    if failed or not count:
        sys.exit(1)


def cmd_rebuild_check(a):
    """Builds every image anew from its tree, and compares what the builder changed with what the parser calls
    invalid. A line that only one of them has is a bug of the parser or of the builder"""
    explain_logs(a, ['--build-log'], rebuildcheck.unexplained)


def cmd_replace_check(a):
    """Changes one byte in an item of each kind in every image, and puts it back. Only the fields over a change may
    follow it, the parser has to find them right, and every hash that breaks has to be one the builder names. The
    same in packed data, which is packed again into its old place"""
    explain_logs(a, ['--replace-log'], replacecheck.unexplained, replacecheck.too_large,
                 'have packed data without room for the change')


def cmd_layout_check(a):
    """Grows, shrinks, removes and doubles files and sections of every image, each in a build of its own. The
    parser has to find everything else as it was, with its code linked for where it lies, and what has to stay in
    place"""
    builds = []

    def noted(log):
        builds.extend(map(layoutcheck.is_built, layoutcheck.steps_of(log)))
        return layoutcheck.not_built(log)
    explain_logs(a, ['--layout-log', str(a.steps)], layoutcheck.unexplained, noted,
                 'have changes that can\'t be made',
                 lambda: ', with %d of %d changes in each: %d of %d builds made'
                 % (a.steps, LAYOUT_STEPS, sum(builds), len(builds)))
    if not any(builds):
        sys.exit('no image was built, so nothing was checked')


def cmd_layout_compare(a):
    """Compares the logs that two runs of the layout check kept, change by change. Neither another image nor a
    refusal that got worse is a finding of the check itself, so they have to be read here"""
    folders = [{os.path.relpath(os.path.join(place, name), folder) for place, _, names in os.walk(folder)
                for name in names if name.endswith('.log')} for folder in (a.old, a.new)]
    names = sorted(folders[0] & folders[1])
    if not names:
        sys.exit('no image has a log in both folders. layout-check keeps them all with --keep-logs')
    counts, shown = collections.Counter(), collections.defaultdict(list)
    for name in names:
        old, new = (read_text(os.path.join(folder, name)) for folder in (a.old, a.new))
        for verdict, step, line in layoutcheck.compared(old, new):
            counts[verdict] += 1
            if verdict != 'the same':
                shown[verdict].append('%s: %s: %s' % (name[:-len('.log')], step, line))
    print('%d images in both folders, %d only in one' % (len(names), len(folders[0] ^ folders[1])))
    for verdict, count in sorted(counts.items()):
        print('%7d %s' % (count, verdict))
        for line in shown[verdict][:a.show]:
            print('        ' + line)


def programs_of(build):
    """The programs of a build, relative to its folder: those of the tests, and the console tools"""
    found = []
    for folder in ('', 'UEFIExtract', 'UEFIBuild'):
        place = os.path.join(build, folder)
        for name in sorted(os.listdir(place)) if os.path.isdir(place) else []:
            path = os.path.join(place, name)
            if name.lower().startswith('uefi') and os.path.isfile(path) and os.access(path, os.X_OK):
                found.append(os.path.join(folder, name))
    return found


def copy_window(build, dest):
    """Copies the window of a build, on macOS with its bundle. Returns whether there is one"""
    for name in ('UEFITool.app', 'UEFITool'):
        place = os.path.join(build, 'UEFITool', name)
        if os.path.exists(place):
            os.makedirs(os.path.join(dest, 'UEFITool'), exist_ok=True)
            target = os.path.join(dest, 'UEFITool', name)
            if os.path.isdir(place):
                shutil.copytree(place, target, symlinks=True)
            else:
                shutil.copy(place, target)
            return True
    return False


def cmd_copy_programs(a):
    """Copies the programs of these builds, with what they were made from, into a new folder that serves as
    UEFITOOL_BUILDS. A long run with them goes on undisturbed while the sources are changed and built"""
    if os.path.exists(a.dir):
        sys.exit(a.dir + ' is there already')
    kinds = a.only.split(',')
    missing = [kind for kind in kinds if not os.path.isdir(os.path.join(BUILDS, kind))]
    if missing:
        sys.exit('not built: ' + ', '.join(missing))
    for kind in kinds:
        build = os.path.join(BUILDS, kind)
        names = programs_of(build)
        for name in names + [n for n in [buildstate.STAMP] if os.path.exists(os.path.join(build, n))]:
            os.makedirs(os.path.dirname(os.path.join(a.dir, kind, name)), exist_ok=True)
            shutil.copy(os.path.join(build, name), os.path.join(a.dir, kind, name))
        window = ' and the window' if copy_window(build, os.path.join(a.dir, kind)) else ''
        print('%-7s %d programs%s, %s' % (kind, len(names), window,
                                          buildstate.problem(build, buildstate.source_hash(REPO))
                                          or 'built from the sources in the checkout'))
    print('run them with UEFITOOL_BUILDS=%s and --as-built' % os.path.abspath(a.dir))


def builder_tools(kind):
    return boottest.Tools(os.path.join(BUILDS, kind, 'uefitool_snapshot'),
                          console_tool('root', 'UEFIBuild'))


def cmd_extract_compare(a):
    """Compares all that UEFIExtract of a copy-programs folder writes about each image with what the root build's
    writes. A difference is no fault by itself, but the command fails for it, so that nothing is overlooked"""
    require_current([], a.as_built, ['root'])
    new = console_tool('root', 'UEFIExtract')
    old = os.path.join(a.dir, os.path.relpath(new, BUILDS))
    if not os.path.exists(old):
        sys.exit('no %s (harness.py copy-programs DIR --only root)' % old)
    chosen = chosen_names(a.sets, a.names, a.filter)
    differ = count = others = 0
    for set_name, names in chosen.items():
        images = part_of_images(a, set_name, names)
        others += len(names) - len(images)
        count += len(images)
        with ThreadPoolExecutor(a.jobs) as pool:
            for image, found in zip(images, pool.map(lambda i: extractcompare.compared(old, new, i), images)):
                differ += bool(found)
                for line in found and ['%s: %d differences' % (os.path.basename(image), len(found))] + [
                        '  ' + line for line in found[:a.show]]:
                    print(line)
    print('extract-compare: %d of %d images differ' % (differ, count) + left_out_text(a, others))
    if differ:
        sys.exit(1)


def cmd_utef_check(a):
    """Holds the trees that UEFIExtract writes for other programs against the schema and the rules of the format"""
    require_current([], a.as_built, ['root'])
    program, schema = console_tool('root', 'UEFIExtract'), utefschema.load(REPO)
    wrong = count = others = total = 0
    for set_name, names in chosen_names(a.sets, a.names, a.filter).items():
        images = part_of_images(a, set_name, names)
        others += len(names) - len(images)
        count += len(images)
        with ProcessPoolExecutor(a.jobs) as pool:
            results = pool.map(uteftree.check_image, [(program, image, schema) for image in images], chunksize=2)
            for image, (items, found) in zip(images, results):
                total += items
                wrong += bool(found)
                for line in found and ['%s: %d faults' % (os.path.basename(image), len(found))] + [
                        '  ' + line for line in found[:a.show]]:
                    print(line)
    print('utef-check: %d of %d images with faults, %d items' % (wrong, count, total) + left_out_text(a, others))
    if wrong or not total:
        sys.exit(1)


def cmd_tasks_check(a):
    """Does what people change most in images with UEFIBuild, and looks for the change in what it saved"""
    require_current([], a.as_built, [a.only, 'root'])
    shutil.rmtree(a.work, ignore_errors=True)
    failed, others, everywhere = 0, 0, []
    for set_name, names in chosen_names(a.sets, a.names, a.filter).items():
        images = part_of_images(a, set_name, names)
        others += len(names) - len(images)
        jobs = [(builder_tools(a.only), image, os.path.join(a.work, set_name),
                 a.task or taskscheck.in_turn(n, a.tasks)) for n, image in enumerate(images)]
        results = []
        for image, tasks in zip(map(os.path.basename, images), taskscheck.check_images(jobs, a.jobs)):
            results.append((image, tasks))
            for name in [task for task, _, wrong, _ in tasks if wrong]:
                print('finding in %s, %s' % (image, name), flush=True)
        everywhere += results
        lines, wrong = taskscheck.summary(results)
        failed += wrong
        print('%-11s %d images, %d tasks with findings' % (set_name, len(images), wrong))
        for line in lines:
            print('  ' + line)
    if failed:
        print('their lists, files and output are in ' + a.work)
    print('%d tasks with findings in %d images' % (failed, len(everywhere)) + left_out_text(a, others))
    unmet = taskscheck.without_images(a.task or taskscheck.TASKS, everywhere)
    if unmet and not a.task:
        print('not done in any image: ' + ', '.join(unmet))
    for name in unmet if a.task else []:
        print('%s: no image has what it changes, so nothing was checked' % name)
    if failed or (unmet and a.task):
        sys.exit(1)


def cmd_verify_check(a):
    """Compares the parser's hashes and signatures with those of the verifier. Damaged images only show whether it
    comes to its end, with the checks of a compiler for memory errors"""
    failed = 0
    for set_name, names in chosen_names(a.sets, a.names, a.filter).items():
        with tempfile.TemporaryDirectory() as folder:
            program = verifier.program(folder, sanitized=set_name != 'corpus')
            if not program:
                sys.exit('no C compiler in the PATH')
            images = part_of_images(a, set_name, names)
            baselines = os.path.join(SETS[set_name][0], 'snapshots', 'qt') if 'qt' in SETS[set_name][1] else None
            jobs = [(program, i, baselines and os.path.join(baselines, os.path.basename(i) + '.snap.gz'))
                    for i in images]
            results = list(verifycheck.check_images(jobs, a.jobs))
        wrong = [r for r in results if r.findings]
        failed += len(wrong)
        print('%-11s findings in %d of %d images' % (set_name, len(wrong), len(images)))
        for line in verifycheck.summary(results):
            print('  ' + line)
        for result in wrong[:a.show]:
            print('  ' + result.name)
            for line in result.findings:
                print('    ' + line)
    if failed:
        sys.exit(1)


def elf_check_paths(paths):
    """The files to look at: these and those in these folders, or the images whose baselines have such files"""
    if not paths:
        chosen = chosen_names('corpus,crafted', None, None, r'^\[[0-9.]+\] Qualcomm image / ')
        return [i for set_name, names in chosen.items() for i in set_images(set_name)
                if os.path.basename(i) in set(names)]
    found = []
    for path in map(os.path.expanduser, paths):
        if not os.path.exists(path):
            sys.exit('there is no ' + path)
        inside = [os.path.join(folder, name) for folder, _, names in os.walk(path) for name in names]
        found += [p for p in sorted(inside) if os.path.isfile(p)] if os.path.isdir(path) else [path]
    return found


def cmd_elf_check(a):
    """Compares the ELF files that the parser finds, and what it says of their hashes and signatures, with those of
    a reader that shares no code with it"""
    require_current([], a.as_built, [a.only])
    tool = os.path.join(BUILDS, a.only, 'uefitool_snapshot')
    paths, counts = elf_check_paths(a.paths), collections.Counter()
    with ProcessPoolExecutor(a.jobs) as pool:
        results = list(pool.map(elfread.check, [([tool], path) for path in paths]))
    for result in results:
        counts.update(result.counts)
    print(', '.join('%d %s' % (counts[key], key) for key in sorted(counts)) or 'no such file')
    wrong = [r for r in results if r.findings]
    for result in wrong[:a.show]:
        print('  ' + result.path)
        for line in result.findings[:a.show]:
            print('    ' + line)
    print('findings in %d of %d images' % (len(wrong), len(results)))
    if wrong or not counts['files']:
        sys.exit(1)


def cmd_vendor_check(a):
    """Lets the vendors' own modules judge images that UEFIBuild saved"""
    if not vendorcheck.emulator():
        sys.exit("nothing was checked: UEFIEMULATE doesn't name the folder of UEFIEmulate")
    require_current([], a.as_built, [a.only, 'root'])
    results = []
    for set_name, names in chosen_names(a.sets, a.names, a.filter).items():
        if 'qt' not in SETS[set_name][1]:
            continue
        baselines = os.path.join(SETS[set_name][0], 'snapshots', 'qt')
        images = part_of_images(a, set_name, names)
        jobs = [(builder_tools(a.only), i, os.path.join(baselines, os.path.basename(i) + '.snap.gz'))
                for i in images]
        with_baseline = [job for job in jobs if os.path.exists(job[2])]
        if len(with_baseline) < len(jobs):
            print('%s: %d images left out, without a qt baseline' % (set_name, len(jobs) - len(with_baseline)))
        results += vendorcheck.check_images(with_baseline, a.jobs)
    for line in vendorcheck.summary(results):
        print(line)
    wrong = [r for r in results if r.word == 'finding']
    for result in wrong[:a.show]:
        print('  %s: %s' % (result.name, result.reason))
    empty = vendorcheck.without_right(results)
    for vendor in empty:
        print('%s: no image came out right, so nothing was checked' % vendor)
    if not results:
        print('no image has such a module, so nothing was checked')
    if wrong or empty or not results:
        sys.exit(1)


def cmd_boot_test(a):
    """Boots firmware images UEFIBuild saved, as only a machine shows that they still work"""
    require_current([], a.as_built, [a.only, 'root'])
    if not boottest.run(builder_tools(a.only)):
        sys.exit(1)


@contextlib.contextmanager
def only_one(folder):
    """Holds a folder of results against a second run, which would take the results away from under the first"""
    os.makedirs(os.path.dirname(folder), exist_ok=True)
    with open(folder + '.lock', 'w') as f:
        try:
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            sys.exit('another run writes to %s: give this one a folder of its own with --work' % folder)
        yield


@contextlib.contextmanager
def own_copy(program):
    """The path of a copy that nobody builds anew while this run uses it"""
    with tempfile.TemporaryDirectory() as folder:
        yield shutil.copy(program, folder)


@contextlib.contextmanager
def tool_of(ref, jobs):
    """The snapshot tool at a git ref, as a copy. Two runs build theirs in the same place, one after the other"""
    os.makedirs(BUILDS, exist_ok=True)
    with open(os.path.join(BUILDS, 'at.lock'), 'w') as f, contextlib.ExitStack() as stack:
        fcntl.flock(f, fcntl.LOCK_EX)
        own = stack.enter_context(own_copy(snapshot_tool_at(ref, jobs)))
        fcntl.flock(f, fcntl.LOCK_UN)
        yield own


def snapshot_tool_at(source, jobs):
    """The snapshot tool built from a git ref or the staged index ('index'), in a scratch build beside the
    others (seconds when little changed)"""
    export, bdir = os.path.join(BUILDS, 'at-source'), os.path.join(BUILDS, 'at')
    commits.export_tree(REPO, source, export)
    if not os.path.exists(os.path.join(bdir, 'CMakeCache.txt')):
        r = run(['cmake'] + generator() + ['-S', os.path.join(export, 'tests'), '-B', bdir,
                 '-DCMAKE_BUILD_TYPE=RelWithDebInfo', '-DUEFITOOL_CORPUS=' + CORPUS])
        if r.returncode:
            sys.exit('configure failed:\n' + (r.stdout + r.stderr)[-2000:])
    r = run(['cmake', '--build', bdir, '--target', 'uefitool_snapshot', '-j', str(jobs)])
    if r.returncode:
        sys.exit('build at %s failed:\n%s' % (source, (r.stdout + r.stderr)[-2000:]))
    return os.path.join(bdir, 'uefitool_snapshot')


def cmd_snapshot_at(a):
    """The snapshot tool built from a git ref or the staged index, checked against the qt baselines: what
    an intermediate commit or an older parser makes of the images. The build is a scratch one beside the others."""
    wdir = os.path.join(a.work, '%s-at' % a.set)
    with only_one(wdir), tool_of(a.source, a.jobs) as tool:
        r = run([sys.executable, '-I', SNAPSHOTS_PY, 'check', '--tool', tool,
                 '--corpus', SETS[a.set][0], '--backend', 'qt', '--work', wdir, '--jobs', str(a.jobs),
                 '--timeout', '600'] + (['--filter', a.filter] if a.filter else []) + a.names)
    line = [l for l in (r.stdout + r.stderr).splitlines() if 'check:' in l]
    if not line:
        sys.exit('%s at %s: no result: %s' % (a.set, a.source, (r.stdout + r.stderr)[-500:]))
    print('%s at %s: %s' % (a.set, a.source, line[-1].strip()))
    changed, failed = work_names(wdir, ('changed',)), work_names(wdir, ('failed',))
    for n in changed[:a.show]:
        print('      changed: ' + n)
    if changed:
        print('review with: harness.py changes ' + wdir)
    if failed:
        sys.exit('the tool failed on: ' + ', '.join(failed))


def unified_diff(old, new):
    """The differences of two texts with two lines around each, made by git: difflib takes minutes for a large
    tree with many new items, and makes all threads wait for each other"""
    with tempfile.TemporaryDirectory() as folder:
        for name, lines in (('old', old), ('new', new)):
            with open(os.path.join(folder, name), 'w', newline='') as f:
                f.write('\n'.join(lines) + '\n')
        r = subprocess.run(['git', 'diff', '--no-index', '--no-color', '--no-ext-diff', '--no-textconv', '--text',
                            '-U2', 'old', 'new'], cwd=folder, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode != 1:
        raise RuntimeError('git diff failed: ' + r.stderr.decode('utf-8', 'replace'))
    out = r.stdout.decode('utf-8', 'replace')
    # The files' names go, and so does the line git shows as the title of a hunk
    return '--- old\n+++ new\n' + re.sub(r'^(@@ [^@]* @@).*$', r'\1', out[out.index('\n@@ ') + 1:], flags=re.M)


def compared_output(job):
    """The differences of what two snapshot tools print of an image once the rules rewrote both, or None"""
    image, old, new, options, rules = job
    texts = []
    for tool in (old, new):
        r = subprocess.run([tool] + options + [image], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        lines = r.stdout.decode('utf-8', 'replace').splitlines()
        texts.append([normalized(l, rules) for l in lines] + (['exit code %d' % r.returncode] if r.returncode
                                                              else []))
    if texts[0] == texts[1]:
        return None
    return unified_diff(texts[0], texts[1])


# The parse modes of the snapshot tool
COMPARE_MODES = {'normal': [], 'brute': ['--brute-force']}


def cmd_compare(a):
    """Compares what the plain build and the parser at REF make of a set's images, mode by mode. This proves a
    commit that only moves or reshapes code: every image is compared, not only those showing what moved, because
    a shared function changed on the way shows up elsewhere"""
    require_current(['nonqt'], a.as_built)
    absent = [mode for mode in a.modes.split(',') if mode not in COMPARE_MODES]
    if absent:
        sys.exit('no such mode: %s; there are %s' % (', '.join(absent), ', '.join(COMPARE_MODES)))
    built_from = buildstate.common_sources(BUILDS, ['plain'])
    ref_sources = buildstate.source_hash_at(REPO, a.ref) if built_from else None
    if built_from and built_from == ref_sources:
        print('%s has the same sources as the plain build, nothing to compare' % a.ref)
        return
    whole = ref_sources and not a.filter and not getattr(a, 'holds', None)
    state_now = lambda: step_state(['plain'], [a.set], ref_sources, list(a.expect)) if whole else None
    state, step = state_now(), 'compare %s in modes %s' % (a.set, a.modes)
    why = passed_before(step, state, a)
    if why:
        print('%s with %s: %s' % (step, a.ref, why))
        return
    images = [i for i in set_images(a.set) if not a.filter or re.search(a.filter, os.path.basename(i))]
    if getattr(a, 'holds', None):
        backends = ['qt'] + (['bruteforce-nonqt'] if 'brute' in a.modes.split(',') else [])
        holding = set(baselines_holding(a.set, [os.path.basename(i) for i in images], a.holds, backends))
        images = [i for i in images if os.path.basename(i) in holding]
    if not images:
        sys.exit('no image of the set %s matches, so nothing was compared' % a.set)
    rules, differs = parse_rules(a.expect), False
    folders = {mode: os.path.join(a.work, '%s-compare-%s' % (a.set, mode)) for mode in a.modes.split(',')}
    with contextlib.ExitStack() as stack:
        for wdir in folders.values():
            stack.enter_context(only_one(wdir))
        old = stack.enter_context(tool_of(a.ref, a.jobs))
        for mode, wdir in folders.items():
            changed = compare_mode(images, old, wdir, a.jobs, COMPARE_MODES[mode], rules)
            print('%s in %s mode against %s: %d images, %d changed' % (a.set, mode, a.ref, len(images),
                                                                       len(changed)))
            for n in changed[:a.show]:
                print('      changed: ' + n)
            if changed:
                print('the differences are in ' + wdir)
                differs = True
    if differs:
        sys.exit(1)
    note_passed(step, state, state_now())


def compare_mode(images, old, wdir, jobs, options, rules):
    """Writes the differences of the old and the plain build's tool in one mode, and names the images with some"""
    new, changed = os.path.join(BUILDS, 'plain', 'uefitool_snapshot'), []
    shutil.rmtree(wdir, ignore_errors=True)
    os.makedirs(wdir)
    with ThreadPoolExecutor(jobs) as pool:
        pairs = [(i, old, new, options, rules) for i in images]
        for image, diff in zip(images, pool.map(compared_output, pairs)):
            if diff is None:
                continue
            changed.append(os.path.basename(image))
            with open(os.path.join(wdir, changed[-1] + '.diff'), 'w') as f:
                f.write(diff)
    return changed


def stopped_message(func, *args, **kw):
    """Runs a step of steps.py, and ends with its reason when it stops"""
    try:
        return func(*args, **kw)
    except (steps.Stopped, ValueError, RuntimeError) as e:
        sys.exit('stopped: %s' % e)


def cmd_commit(a):
    stopped_message(steps.commit, REPO, os.path.abspath(__file__), os.path.abspath(a.message), a.files, a.move)


def cmd_land(a):
    os.makedirs(BUILDS, exist_ok=True)
    stopped_message(steps.land, REPO, os.path.abspath(__file__), a.base, os.path.join(BUILDS, 'land.log'),
                    not a.no_wasm, a.again)


def cmd_mutate(a):
    """Breaks new code in one place at a time, in copies of the sources with builds of their own: a fault the unit
    tests don't notice is a missing test. A script is tried with its own tests and needs no build"""
    if bool(a.faults) == bool(a.variants):
        sys.exit('mutate takes FILE and OLD=>NEW..., or --faults with a file of them')
    faults = stopped_message(steps.read_faults, a.faults) if a.faults else \
        stopped_message(steps.parse_faults, a.file, a.variants)
    needs_build = not all(steps.is_script(fault.path) for fault in faults)
    names = None if needs_build else buildstate.all_files(REPO)
    places = []
    for n in range(1, min(a.jobs, len(faults)) + 1):
        kind = ('mutate' if needs_build else 'mutate-scripts') + ('-%d' % n if n > 1 else '')
        source, build = os.path.join(BUILDS, kind + '-source'), os.path.join(BUILDS, kind)
        steps.copy_sources(REPO, source, names)
        if needs_build and not os.path.exists(os.path.join(build, 'CMakeCache.txt')):
            r = run(['cmake'] + generator() + ['-S', os.path.join(source, 'tests'), '-B', build,
                                               '-DCMAKE_BUILD_TYPE=RelWithDebInfo'])
            if r.returncode:
                sys.exit('configure failed:\n' + (r.stdout + r.stderr)[-2000:])
        places.append((source, build))
    suites = a.suites.split(',') if a.suites else ()
    missed = stopped_message(steps.mutate, places, faults, a.test, os.cpu_count() or 4, suites=suites)
    print('%d of %d faults noticed' % (len(faults) - len(missed), len(faults)))
    if missed:
        sys.exit(1)


def measure(cmd):
    """(seconds, peak memory in MB, exit code) of one run of cmd, its output dropped. The child's own resource
    usage comes from wait4, so runs in parallel don't mix"""
    start = time.perf_counter()
    p = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    _, status, usage = os.wait4(p.pid, 0)
    p.returncode = os.waitstatus_to_exitcode(status)
    # ru_maxrss counts bytes on macOS and kilobytes on Linux
    return time.perf_counter() - start, usage.ru_maxrss / (1 << 20 if sys.platform == 'darwin' else 1 << 10), \
        p.returncode


def timed(image, tools, options, count):
    """The shortest time, the largest memory and the exit code of each (label, tool) over a number of runs"""
    row = {}
    for label, tool in tools:
        runs = [measure([tool] + options + ['-o', os.devnull, image]) for _ in range(count)]
        row[label] = (min(r[0] for r in runs), max(r[1] for r in runs), runs[-1][2])
    return row


def cmd_time_compare(a):
    """Times the snapshot tool built at REF and the plain build's one image by image, one run after another
    on a quiet machine, and lists the images whose time or peak memory grew the most: a total can't show a
    detector that costs 20% on a few images. Without REF, times the plain build alone and lists the slowest"""
    images = [i for i in set_images(a.set) if not a.filter or re.search(a.filter, os.path.basename(i))]
    if a.largest:
        images = sorted(images, key=os.path.getsize, reverse=True)[:a.largest]
    options = ['--brute-force'] if a.brute_force else []
    tools = [('new', os.path.join(BUILDS, 'plain', 'uefitool_snapshot'))]
    with contextlib.ExitStack() as stack:
        if a.ref:
            tools.insert(0, ('old', stack.enter_context(tool_of(a.ref, a.jobs))))
        rows = [(os.path.basename(image), timed(image, tools, options, a.runs)) for image in images]
    for label, _ in tools:
        failed = [n for n, row in rows if row[label][2]]
        print('%s: %d images, %.1f s, peak %.0f MB%s' % (label, len(rows), sum(r[label][0] for _, r in rows),
              max([r[label][1] for _, r in rows] or [0]), ', failed: ' + ', '.join(failed[:5]) if failed else ''))
    if len(tools) == 1:
        for n, row in sorted(rows, key=lambda r: -r[1]['new'][0])[:a.show]:
            print('%8.2f s %7.0f MB  %s' % (row['new'][0], row['new'][1], n))
        return
    growth = (('time', lambda r: r['new'][0] - r['old'][0]), ('memory', lambda r: r['new'][1] - r['old'][1]))
    for title, key in growth:
        print('largest %s growth:' % title)
        for n, row in sorted(rows, key=lambda r: -key(r[1]))[:a.show]:
            print('  %7.2f > %7.2f s  %6.0f > %6.0f MB  %s' % (row['old'][0], row['new'][0], row['old'][1],
                                                            row['new'][1], n))


def counted_items(path):
    """The items of a snapshot and its violations of the tree contract, read line by line as it can be huge; the
    file is removed. A case with few items never reached the loop it is meant to time"""
    items = faults = 0
    if not os.path.exists(path):
        return items, faults
    with open(path, errors='replace') as f:
        for line in f:
            items += bool(re.match(r'\[[0-9.]+\] [^|]* / ', line))
            faults += ' IMG-004: ' in line
    os.remove(path)
    return items, faults


def cmd_worst_case(a):
    """Writes each worst case of make_crafted.py whose name matches, times it with the plain build's snapshot
    tool and reports its peak memory; a case made at two sizes (NAME-4m, NAME-16m) gets the ratios, which must
    stay near the size ratio for time and memory alike"""
    import make_crafted
    names = [n for n in make_crafted.WORST_CASES if re.search(a.regex or '', n)]
    tool = os.path.join(BUILDS, 'plain', 'uefitool_snapshot')
    results = {}
    with tempfile.TemporaryDirectory() as tmp:
        for name in names:
            path = os.path.join(tmp, name)
            with open(path, 'wb') as f:
                f.write(make_crafted.WORST_CASES[name]())
            size = os.path.getsize(path)
            brute_force = a.brute_force or name.startswith('bf-')
            snap = path + '.snap'
            seconds, peak, code = measure([tool] + (['--brute-force'] if brute_force else []) + ['-o', snap, path])
            items, faults = counted_items(snap)
            os.remove(path)
            results[name] = (size, seconds, peak)
            print('%-34s %6.1f MB %8.2f s %7.0f MB peak %8d items%s%s%s' % (
                name, size / (1 << 20), seconds, peak, items, ', brute-force' if brute_force else '',
                ', exit %d' % code if code else '', ', TREE CONTRACT VIOLATED' if faults else ''))
    groups = collections.defaultdict(list)
    for name, result in results.items():
        m = re.match(r'^(.*)-(\d+)m$', name)
        if m:
            groups[m.group(1)].append(result)
    for kind, sizes in sorted(groups.items()):
        if len(sizes) == 2:
            (s1, t1, m1), (s2, t2, m2) = sorted(sizes)
            print('%-34s size x%.1f: time x%.1f, memory x%.1f' % (kind, s2 / s1, t2 / max(t1, 0.001), m2 / m1))


def cmd_time(a):
    """The same backend twice or more over one set: the first run warms the file cache, the last one counts"""
    for i in range(a.runs):
        _, _, line, _, _ = check_one(a.set, a.backend, a.work, a.jobs)
        print('run %d: %s' % (i + 1, line))


def read_text(path):
    with open(path, errors='replace') as f:
        return f.read()


def read_bytes(path):
    with open(path, 'rb') as f:
        return f.read()


def load_snapshot(path):
    if os.path.exists(path):
        return read_text(path)
    with gzip.open(path + '.gz', 'rt', errors='replace') as f:
        return f.read()


def tree_summary(text):
    tree = text.split('## messages', 1)[0]  # message lines start with an item path too
    items = re.findall(r'^\[([0-9.]+)\] ([^|\n]+)', tree, re.M)
    msgs = text.split('## messages', 1)[1].split('\n## ', 1)[0] if '## messages' in text else ''
    second = text.split('\n')[1] if text.count('\n') else ''
    return dict(root=items[0][1].strip() if items else '-', items=len(items),
                volumes=sum(1 for _, t in items if t.startswith('Volume')),
                files=sum(1 for _, t in items if t.startswith('File')),
                skipped=msgs.count('skipped'), overlaps=msgs.count('overlaps'), truncated=msgs.count('truncated'),
                status=second.strip())


def changed_pairs(diff):
    """The line pairs of a unified diff: each run of removed lines with the run of added lines after it.
    A run without a partner of the same length comes back as one pair with None on the short side."""
    pairs, minus, plus = [], [], []

    def flush():
        if len(minus) == len(plus):
            pairs.extend(zip(minus, plus))
        else:
            pairs.append(('\n'.join(minus) or None, '\n'.join(plus) or None))
        del minus[:], plus[:]

    for line in diff.split('\n'):
        if line.startswith(('---', '+++')):
            continue
        if line.startswith('-'):
            if plus:
                flush()
            minus.append(line[1:])
        elif line.startswith('+'):
            plus.append(line[1:])
        elif minus or plus:
            flush()
    if minus or plus:
        flush()
    return pairs


def parse_rules(texts):
    rules = []
    for t in texts:
        if '=>' not in t:
            sys.exit('--expect takes REGEX=>REPLACEMENT, got %r' % t)
        rx, repl = t.split('=>', 1)
        rules.append((re.compile(rx), repl))
    return rules


def normalized(line, rules):
    for rx, repl in rules:
        line = rx.sub(repl, line)
    return line


def unexpected_pairs(diff, rules):
    """Changed line pairs that still differ once every rule is applied to both lines, so a rule can rewrite
    the old text into the new one, or blank out a field (an entry name) the change may touch"""
    return [(old, new) for old, new in changed_pairs(diff)
            if old is None or new is None or normalized(old, rules) != normalized(new, rules)]


def unexplained_lines(diff, rules, added=(), removed=()):
    """The lines of a diff the patterns and rules don't account for, compared as multisets instead of pairs:
    added lines matching an `added` pattern and removed lines matching a `removed` one are left out, the
    rules are applied to the rest, and what is left on either side comes back as ('-' or '+', line). A change
    that adds or moves lines makes changed_pairs pair unrelated lines, which this doesn't."""
    minus, plus = collections.Counter(), collections.Counter()
    for line in diff.split('\n'):
        if line.startswith(('---', '+++')):
            continue
        if line.startswith('-') and not any(rx.search(line[1:]) for rx in removed):
            minus[normalized(line[1:], rules)] += 1
        elif line.startswith('+') and not any(rx.search(line[1:]) for rx in added):
            plus[normalized(line[1:], rules)] += 1
    return ([('-', l) for l in sorted((minus - plus).elements())]
            + [('+', l) for l in sorted((plus - minus).elements())])


def compared(workdir, against=None):
    """(backend, changed names, baseline dir, diff dir) of a check work dir. With against, its new and changed
    snapshots are compared with that backend's baselines instead of its own, such as a brute-force backend with
    the normal parse, and the diffs go to against-BACKEND/ in the work dir. A comparison that can't be made ends
    the command, so that it never reads as one that found no difference"""
    work = workdir.rstrip('/')
    set_name, backend = os.path.basename(work).split('-', 1)
    if set_name not in SETS:
        sys.exit('%s is no work dir of a set (%s)' % (work, ', '.join(sorted(SETS))))
    if backend.startswith('compare-'):
        # compare writes one diff of two builds' output per image, flat in its folder, and no snapshots
        if against:
            sys.exit('%s holds differences of two builds, which --against can\'t compare with baselines' % work)
        names = sorted(f[:-5] for f in os.listdir(work) if f.endswith('.diff')) if os.path.isdir(work) else []
        return backend, names, None, work
    if backend == 'at':
        backend = 'qt'  # snapshot-at checks against the qt baselines
    elif backend not in SETS[set_name][1]:
        sys.exit('the %s set has no %s backend any more, so %s is left from an older check: its backends are %s'
                 % (set_name, backend, work, ', '.join(SETS[set_name][1])))
    if not against:
        return (backend, work_names(work, ('changed',)), os.path.join(SETS[set_name][0], 'snapshots', backend),
                os.path.join(work, 'diffs'))
    if against not in SETS[set_name][1]:
        sys.exit('the %s set has no %s baselines, compare --against one of: %s'
                 % (set_name, against, ', '.join(SETS[set_name][1])))
    gold_dir = os.path.join(SETS[set_name][0], 'snapshots', against)
    diff_dir = os.path.join(work, 'against-' + against)
    shutil.rmtree(diff_dir, ignore_errors=True)
    os.makedirs(diff_dir)
    checked = work_names(work)
    if not checked:
        print('nothing to compare: the last check in %s marked no image as changed or new' % work)
        sys.exit()
    names, skipped = [], []
    with tempfile.TemporaryDirectory() as tmp:
        # diff gets the baseline as a file: in an agent's sandbox it can't read its standard input
        baseline = os.path.join(tmp, 'baseline.snap')
        for name in checked:
            new, old = os.path.join(work, 'new', name + '.snap'), os.path.join(gold_dir, name + '.snap.gz')
            if not (os.path.exists(new) and os.path.exists(old)):
                skipped.append(name)
                continue
            with gzip.open(old, 'rb') as f, open(baseline, 'wb') as plain:
                shutil.copyfileobj(f, plain)
            r = subprocess.run(['diff', '-u', '--label', against + '/' + name, '--label', 'new/' + name, baseline,
                                new], capture_output=True)
            if r.returncode not in (0, 1):
                sys.exit('diff failed on %s: %s' % (name, r.stderr.decode(errors='replace').strip()))
            if r.returncode == 1:
                with open(os.path.join(diff_dir, name + '.diff'), 'wb') as f:
                    f.write(r.stdout)
                names.append(name)
    if skipped:
        note = ('%d of %d images not compared, they lack a %s baseline or a new snapshot: %s'
                % (len(skipped), len(checked), against, ', '.join(skipped[:5] + ['...'] * (len(skipped) > 5))))
        if len(skipped) == len(checked):
            sys.exit(note)
        print(note)
    return against, names, gold_dir, diff_dir


# What an item more or less changes in the lines of all items behind it: their paths and the numbers of records
MOVED = [r'^\[[0-9.]+\] (.*)$=>[] \1', r'\bgroup=[0-9]+=>group=N']


def cmd_changes(a):
    work = a.workdir.rstrip('/')
    backend, names, gold_dir, diff_dir = compared(work, getattr(a, 'against', None))
    new_images = [] if getattr(a, 'against', None) else work_names(work, ('new',))
    moved = getattr(a, 'moved', False)
    rules = parse_rules(a.expect + (MOVED if moved else []))
    added = [re.compile(x) for x in getattr(a, 'added', [])]
    removed = [re.compile(x) for x in getattr(a, 'removed', [])]
    multiset = bool(added or removed or moved)
    lost, unexpected, confirmed, unexplained = [], [], 0, []
    two_builds = gold_dir is None
    if getattr(a, 'superset', False) or getattr(a, 'section', None):
        if two_builds:
            sys.exit('--superset and --section read snapshots, which a compare folder lacks')
        return changes_kept(a, names, gold_dir, work)
    if not two_builds:
        print('%-56s %-28s %-12s %-9s %-11s %s' % ('image', 'root (old > new)', 'items', 'volumes', 'files',
                                                     'skipped/overlaps/truncated messages'))
    for n in names:
        if multiset:
            left = unexplained_lines(read_text(os.path.join(diff_dir, n + '.diff')), rules, added, removed)
            if left:
                unexplained.append((n, left))
        elif rules:
            diff = read_text(os.path.join(diff_dir, n + '.diff'))
            bad = unexpected_pairs(diff, rules)
            unexpected += [(n, old, new) for old, new in bad]
            confirmed += len(changed_pairs(diff)) - len(bad)
        if two_builds:
            print('%-56s differs' % n[:56])
            continue
        old = tree_summary(load_snapshot(os.path.join(gold_dir, n + '.snap')))
        new = tree_summary(load_snapshot(os.path.join(work, 'new', n + '.snap')))
        if not full_snapshots(backend):
            print('%-56s %s > %s' % (n[:56], old['status'], new['status']))
            continue
        root = '=' if old['root'] == new['root'] else '%s > %s' % (old['root'][:13], new['root'][:13])
        print('%-56s %-28s %-12s %-9s %-11s %s' % (n[:56], root, '%d>%d' % (old['items'], new['items']),
              '%d>%d' % (old['volumes'], new['volumes']), '%d>%d' % (old['files'], new['files']),
              '/'.join('%d>%d' % (old[k], new[k]) for k in ('skipped', 'overlaps', 'truncated'))))
        if new['volumes'] < old['volumes'] or new['files'] < old['files']:
            lost.append(n)
            for item in lost_items(load_snapshot(os.path.join(gold_dir, n + '.snap')),
                                   load_snapshot(os.path.join(work, 'new', n + '.snap')))[:a.show]:
                print('      lost %s' % item)
    for n in new_images:
        print('%-56s new image, no baseline yet' % n[:56])
    if two_builds:
        print('%d images differ between the two builds' % len(names))
    else:
        print('%d changed, %d new; lost volumes or files: %s'
              % (len(names), len(new_images), ', '.join(lost) or 'none'))
    if multiset:
        print('%d changed images hold only what the patterns and rules allow, %d hold more'
              % (len(names) - len(unexplained), len(unexplained)))
        for n, left in unexplained[:a.show]:
            print('  %s' % n)
            for side, line in left[:5]:
                print('    %s %s' % (side, line[:200]))
    elif rules:
        print('%d changed line pairs match the rules, %d do not' % (confirmed, len(unexpected)))
        for n, old, new in unexpected[:a.show]:
            print('  %s\n    - %s\n    + %s' % (n, (old or '(nothing)')[:200], (new or '(nothing)')[:200]))


def lost_items(old_text, new_text):
    """The volumes and files of the old snapshot that the new one lacks, by type and name, as a multiset"""
    def keys(text):
        return collections.Counter((snapread.kind(i), i['name']) for i in snapread.parse(text)
                                   if i['type'] in ('Volume', 'File'))
    return ['%s %s' % key for key in sorted((keys(old_text) - keys(new_text)).elements())]


def superset_view(text):
    """A brute-force snapshot keeps the normal items of a body it parses again as an image, marked for removal,
    so their lines count as kept without the action the normal snapshot lacks"""
    return re.sub(r' action=Remove$', '', text, flags=re.M)


def changes_kept(a, names, gold_dir, work):
    """--superset: each baseline line must still be in the new snapshot, for a change that only adds lines.
    --section NAME: every section but NAME must be unchanged, for a change that adds or rewrites one section"""
    bad, section = 0, getattr(a, 'section', None)
    if not names:
        print('nothing to check: no image differs from its baseline')
        return
    for n in names:
        old = load_snapshot(os.path.join(gold_dir, n + '.snap'))
        new = load_snapshot(os.path.join(work, 'new', n + '.snap'))
        if section:
            olds, news = snapread.sections(old), snapread.sections(new)
            others = sorted(k for k in set(olds) | set(news) if k != section and olds.get(k) != news.get(k))
            note = ', other sections changed: ' + ', '.join(others) if others else ''
            print('%-56s %s: %d > %d lines%s' % (n[:56], section, len(olds.get(section, [])),
                                                 len(news.get(section, [])), note))
            bad += bool(others)
            continue
        missing = collections.Counter(old.split('\n')) - collections.Counter(superset_view(new).split('\n'))
        if missing:
            bad += 1
            print('%s: %d baseline lines missing' % (n, sum(missing.values())))
            for line in list(missing.elements())[:5]:
                print('    - %s' % line[:200])
    print('%d of %d changed images %s' % (len(names) - bad, len(names), 'leave the other sections unchanged'
                                           if section else 'keep every baseline line'))


def cmd_kinds(a):
    """Counts the lines a change adds and removes by kind (snapread.line_kind), with an image for each, so a
    review can tell that a change made only the kinds of change it meant to"""
    counts, examples = collections.Counter(), {}
    _, names, _, diff_dir = compared(a.workdir, getattr(a, 'against', None))
    for n in names:
        for line in read_text(os.path.join(diff_dir, n + '.diff')).split('\n'):
            if not line.startswith(('+', '-')) or line.startswith(('+++', '---')):
                continue
            key = (line[0], snapread.line_kind(line[1:]))
            counts[key] += 1
            examples.setdefault(key, n)
    print('%d lines added or removed, %d kinds, over %d images' % (sum(counts.values()), len(counts), len(names)))
    for (side, kind), count in sorted(counts.items(), key=lambda kv: (-kv[1], kv[0]))[:a.show]:
        print('%s %8d  %-70s e.g. %s' % (side, count, kind[:70], examples[(side, kind)]))


def cmd_review(a):
    """Names the images a change took something from, or gave a new message or parse status: what is left to read
    of thousands of differences once everything that only moved or was added is out of the way"""
    if a.marks:
        return review_marks(a)
    folder = os.path.join(a.folder, 'diffs')
    folder = folder if os.path.isdir(folder) else a.folder
    names = sorted(f[:-5] for f in os.listdir(folder) if f.endswith('.diff'))
    found = [(n, snapread.unpaired(read_text(os.path.join(folder, n + '.diff')))) for n in names]
    found = [(n, sides) for n, sides in found if any(sides)]
    print('%d changed images, %d to look at' % (len(names), len(found)))
    for name, sides in found:
        for mark, counts in zip('-+', sides):
            for key, count in sorted(counts.items(), key=lambda kv: (-kv[1], kv[0]))[:a.show]:
                print('%-50s %s %s%s' % (name[:50], mark, key[:120], ' x%d' % count if count > 1 else ''))


def review_marks(a):
    """The items that got another coverage mark, by kind, old and new mark: a change to what hashes cover turns
    marks of items that no message names"""
    _, names, gold_dir, _ = compared(a.folder.rstrip('/'))
    if gold_dir is None:
        sys.exit('--marks reads snapshots, which a compare folder lacks')
    counts, images = collections.Counter(), collections.Counter()
    for n in names:
        found = snapread.changed_marks(load_snapshot(os.path.join(gold_dir, n + '.snap')),
                                       load_snapshot(os.path.join(a.folder, 'new', n + '.snap')))
        counts.update(found)
        images.update(found.keys())
    for key, count in sorted(counts.items(), key=lambda kv: (-kv[1], kv[0])):
        print('%7d in %5d images  %-40s %s => %s' % ((count, images[key]) + key))
    print('%d changed images, %d items with another mark' % (len(names), sum(counts.values())))


def cmd_unrecorded(a):
    """Hashes and signatures whose result the info shows without a record of what they cover: their items show no
    mark, and nothing counts as protected by them"""
    paths = baseline_files(a.sets, a.backend)
    counts, images, example = collections.Counter(), collections.Counter(), {}
    for path, found in zip(paths, snapread.scan(paths, snapread._unrecorded_one, (), a.jobs)):
        counts.update(found)
        images.update(found.keys())
        for key in found:
            example.setdefault(key, os.path.basename(path)[:-8])
    for key, count in sorted(counts.items()):
        print('%7d in %5d images  %s | %s: %s, such as %s' % ((count, images[key]) + key + (example[key],)))
    print('%d snapshots, %d kinds of results without a record' % (len(paths), len(counts)))


def cmd_parents(a):
    """The items a change adds, counted by their type, their parent's type and their offset in the parent, with
    an image for each: where the new items sit, such as finds of a new probe"""
    rx = re.compile(a.type) if a.type else None
    counts, examples = collections.Counter(), {}
    work = a.workdir.rstrip('/')
    _, names, gold_dir, _ = compared(work, getattr(a, 'against', None))
    for n in names:
        old = snapread.parse(load_snapshot(os.path.join(gold_dir, n + '.snap')))
        new = snapread.parse(load_snapshot(os.path.join(work, 'new', n + '.snap')))
        by_path = dict((i['path'], i) for i in new)
        for item in snapread.item_diff(old, new)[1]:
            if rx and not rx.search(snapread.kind(item)):
                continue
            parent = by_path.get(item['path'].rsplit('.', 1)[0]) if '.' in item['path'] else None
            key = (snapread.kind(item), snapread.kind(parent) if parent else '-',
                   '%Xh' % item['offset'] if a.offsets else '')
            counts[key] += 1
            examples.setdefault(key, '%s [%s]' % (n, item['path']))
    print('%d items added, %d kinds' % (sum(counts.values()), len(counts)))
    for (kind, parent, offset), count in counts.most_common(a.show):
        print('%8d  %-32s in %-32s %-8s e.g. %s' % (count, kind[:32], parent[:32], offset, examples[(kind, parent,
                                                                                                    offset)]))


def cmd_tally(a):
    """Counts what a pattern matches on the added (or removed) lines of a work dir's diffs, its first group if
    it has one, with an image for each value: what a new probe found over the corpus, to read the rare hits"""
    rx, side = re.compile(a.regex), '-' if a.removed else '+'
    counts, examples = collections.Counter(), {}
    _, names, _, diff_dir = compared(a.workdir, getattr(a, 'against', None))
    for n in names:
        for line in read_text(os.path.join(diff_dir, n + '.diff')).split('\n'):
            if not line.startswith(side) or line.startswith(side * 3):
                continue
            m = rx.search(line[1:])
            if m:
                value = m.group(1) if rx.groups else m.group(0)
                counts[value] += 1
                examples.setdefault(value, n)
    print('%d matches, %d values' % (sum(counts.values()), len(counts)))
    for value, count in counts.most_common(a.show):
        print('%8d  %-40s e.g. %s' % (count, value[:40], examples[value]))


def snapshot_file(arg, backend='qt'):
    """A snapshot file given as a path, or the baseline of an image name (or image path) in any set"""
    if os.path.isfile(arg) and '.snap' in arg:
        return arg
    name = os.path.basename(arg)
    for root, _ in SETS.values():
        path = os.path.join(root, 'snapshots', backend, name + '.snap.gz')
        if os.path.exists(path):
            return path
    sys.exit('no snapshot %s, and no %s baseline of an image of that name' % (arg, backend))


def baseline_files(sets, backend='qt'):
    out = []
    for s in sets.split(','):
        d = os.path.join(SETS[s][0], 'snapshots', backend)
        out += [os.path.join(d, f) for f in sorted(os.listdir(d)) if f.endswith('.snap.gz') and f[0] != '.']
    return out


def cmd_tree(a):
    items = snapread.parse(snapread.read(snapshot_file(a.snap, a.backend)))
    rx = re.compile(a.grep, re.I) if a.grep else None
    for i in items:
        if a.depth is not None and i['depth'] > a.depth:
            continue
        if rx and not rx.search(snapread.describe(i) + '\n' + '\n'.join(i['info'])):
            continue
        print('  ' * i['depth'] + snapread.describe(i))


def parse_offset(text):
    text = text.lower()
    return int(text[:-1] if text.endswith('h') else text, 16)


def cmd_item_at(a):
    items = snapread.parse(snapread.read(snapshot_file(a.snap, a.backend)))
    for offset in a.offsets:
        print('%Xh:' % parse_offset(offset))
        for i in snapread.covering(items, parse_offset(offset)) or [None]:
            print('  ' + (snapread.describe(i) if i else 'no item holds it'))


def cmd_messages(a):
    results = snapread.scan(baseline_files(a.sets, a.backend), snapread._messages_one, (a.regex, a.group),
                            a.jobs)
    groups, images, examples = collections.Counter(), collections.defaultdict(set), {}
    for image, found in results:
        for key, line in found:
            groups[key] += 1
            images[key].add(image)
            examples.setdefault(key, (image, line))
    print('%d messages in %d images, %d groups' % (sum(groups.values()), len(set().union(*images.values()))
                                                    if images else 0, len(groups)))
    for key, count in groups.most_common(a.show):
        image, line = examples[key]
        print('%6d in %4d images  %s\n        e.g. %s: %s' % (count, len(images[key]), key[:150], image,
                                                            line[:150]))


def cmd_reach(a):
    """For each pattern, the images of each set whose baselines have a line it matches: where a change to that
    line will show, and whether crafted and fuzzregress images reach it at all"""
    for pattern in a.patterns:
        re.compile(pattern)
    for set_name in a.sets.split(','):
        folder = os.path.join(SETS[set_name][0], 'snapshots', a.backend)
        names = [n for n in (os.path.basename(i) for i in set_images(set_name))
                 if os.path.exists(os.path.join(folder, n + '.snap.gz'))]
        found = snapread.scan([os.path.join(folder, n + '.snap.gz') for n in names], snapread._holding_one,
                              (a.patterns,), a.jobs)
        for index, pattern in enumerate(a.patterns):
            holding = [n for n, hits in zip(names, found) if index in hits]
            print('%-11s %5d of %5d images  %s' % (set_name, len(holding), len(names), pattern))
            for n in holding[:a.show]:
                print('      ' + n)


def require_query(expr):
    mistake = snapread.query_mistake(expr)
    if mistake:
        sys.exit(mistake)


def cmd_query(a):
    require_query(a.expr)
    if a.group:
        return query_groups(a)
    results = snapread.scan(baseline_files(a.sets, a.backend), snapread._query_one, (a.expr,), a.jobs)
    total, shown = 0, 0
    for image, found in results:
        total += len(found)
        for line in found:
            if shown < a.show:
                print('%s: %s' % (image, line))
                shown += 1
    print('%d items in %d images' % (total, sum(1 for _, found in results if found)))


def query_groups(a):
    """The values some fields take over the items a query selects, with numbers folded: all names, subtypes and
    texts of an item type at one look show where they are mixed up"""
    results = snapread.scan(baseline_files(a.sets, a.backend), snapread._group_one, (a.expr, a.group), a.jobs)
    counts, images, examples = collections.Counter(), collections.Counter(), {}
    for image, found in results:
        for key, (count, path) in found.items():
            counts[key] += count
            images[key] += 1
            examples.setdefault(key, '%s [%s]' % (image, path))
    print('%d items in %d groups' % (sum(counts.values()), len(counts)))
    for key, count in counts.most_common(a.show):
        print('%7d in %4d images  %s\n        e.g. %s' % (count, images[key], ' | '.join(key), examples[key]))


def bf_work_of(image):
    """{detector: the most work it did in one leaf of image, in hundredths of the leaf's size}"""
    r = run([os.path.join(BUILDS, 'plain', 'uefitool_snapshot'), '--brute-force', '--bf-work', '-o', os.devnull,
             image])
    work = {}
    for line in r.stderr.splitlines():
        m = re.match(r'^bf-work (.+): (\d+)$', line)
        if m:
            work[m.group(1)] = int(m.group(2))
    return os.path.basename(image), work


def cmd_bf_work(a):
    """How close each brute-force detector came to its work budget over the images of the sets: the largest
    share in one leaf, the image it was in, and the images where it used half its budget or all of it. A change
    to a detector or to the budget factor is tuned by these, before real finds get cut off"""
    images = [i for s in a.sets.split(',') for i in set_images(s)]
    largest, half, full = {}, collections.Counter(), collections.defaultdict(list)
    with ThreadPoolExecutor(a.jobs) as pool:
        for name, work in pool.map(bf_work_of, images):
            for detector, used in work.items():
                if used > largest.get(detector, (-1, ''))[0]:
                    largest[detector] = (used, name)
                half[detector] += used * 2 >= a.factor * 100
                if used >= a.factor * 100:
                    full[detector].append(name)
    print('%d images; work in times the leaf size, the budget is %d times' % (len(images), a.factor))
    for detector, (used, name) in sorted(largest.items(), key=lambda kv: -kv[1][0]):
        print('%-24s largest %6.2f in %s; half the budget in %d images, all of it in %d%s'
              % (detector, used / 100.0, name, half[detector], len(full[detector]),
                 ': ' + ', '.join(full[detector][:3]) if full[detector] else ''))


def cmd_survey(a):
    """Groups the items a query selects by the image bytes around their base: what precedes and starts a
    structure across the corpus, such as the bytes before every FPT, in one step"""
    require_query(a.expr)
    groups, examples = collections.Counter(), {}
    for s in a.sets.split(','):
        images_dir = os.path.join(SETS[s][0], 'images')
        results = snapread.scan(baseline_files(s, a.backend), snapread._survey_one,
                                (a.expr, images_dir, a.before, a.after), a.jobs)
        for image, found in results:
            for pattern, item in found:
                groups[pattern] += 1
                examples.setdefault(pattern, '%s %s' % (image, item))
    print('%d items, %d patterns' % (sum(groups.values()), len(groups)))
    for pattern, count in groups.most_common(a.show):
        print('%6d  %s\n        e.g. %s' % (count, pattern, examples[pattern][:150]))


def unpacked_hits(image, patterns, brute_force):
    """Hit lines for patterns in image, its bytes and the uncompressed data of its items, from one parse with
    the plain snapshot tool, whose tree maps each hit to the innermost item holding it"""
    out = []
    with tempfile.TemporaryDirectory() as tmp:
        unpacked = os.path.join(tmp, 'unpacked')
        os.mkdir(unpacked)
        snap = os.path.join(tmp, 'image.snap')
        r = run([os.path.join(BUILDS, 'plain', 'uefitool_snapshot'), '--unpacked', unpacked, '-o', snap, image]
                + (['--brute-force'] if brute_force else []))
        if r.returncode:
            return ['%s: the snapshot tool failed: %s' % (os.path.basename(image), r.stderr.strip()[:100])]
        items = snapread.parse(snapread.read(snap))
        by_path = dict((i['path'], i) for i in items)
        data = read_bytes(image)
        for label, raw in patterns:
            for offset in snapread.find_all(data, raw):
                chain = snapread.covering(items, offset)
                out.append('%s %Xh %s: %s' % (os.path.basename(image), offset, label,
                                              snapread.describe(chain[-1]) if chain else 'no item'))
        for name in sorted(os.listdir(unpacked)):
            parent = by_path[name[:-len('.bin')]]
            data = read_bytes(os.path.join(unpacked, name))
            for label, raw in patterns:
                for position in snapread.find_all(data, raw):
                    chain = snapread.covering_unpacked(items, parent, position)
                    out.append('%s [%s] uncompressed +%Xh %s: %s'
                               % (os.path.basename(image), parent['path'], position, label,
                                  snapread.describe((chain or [parent])[-1])))
    return out


def cmd_body(a):
    """Writes an item's body (or header, or all of it) by its tree path, from one parse with the plain build:
    an item inside compressed data, such as a brute-force find, has no place in the image to read it from"""
    with tempfile.TemporaryDirectory() as tmp:
        unpacked = os.path.join(tmp, 'unpacked')
        os.mkdir(unpacked)
        snap = os.path.join(tmp, 'image.snap')
        r = run([os.path.join(BUILDS, 'plain', 'uefitool_snapshot'), '--unpacked', unpacked, '-o', snap, a.image]
                + (['--brute-force'] if a.brute_force else []))
        if r.returncode:
            sys.exit('the snapshot tool failed: ' + r.stderr.strip())
        items = snapread.parse(snapread.read(snap))
        item = [i for i in items if i['path'] == a.path]
        if not item:
            sys.exit('no item %s in %s' % (a.path, a.image))
        data = snapread.item_bytes(items, item[0], read_bytes(a.image), lambda p: read_bytes(
            os.path.join(unpacked, p + '.bin')), a.part)
    with open(a.out, 'wb') as f:
        f.write(data)
    print('%s: %s, %d bytes of its %s written to %s' % (a.path, snapread.describe(item[0]), len(data), a.part,
                                                         a.out))


def cmd_find_bytes(a):
    patterns = []
    for h in a.patterns:
        raw = bytes.fromhex(h)
        patterns.append((h, raw))
        if a.reversed and raw[::-1] != raw:
            patterns.append((h + ' reversed', raw[::-1]))
    hits = 0
    for s in a.sets.split(','):
        if a.decompressed:
            # One parse per image, in threads, as each is a process of its own
            with ThreadPoolExecutor(a.jobs) as pool:
                for lines in pool.map(lambda i: unpacked_hits(i, patterns, a.brute_force), set_images(s)):
                    for line in lines:
                        print(line)
                    hits += sum(1 for line in lines if ': the snapshot tool failed: ' not in line)
            continue
        for image in set_images(s):
            data, items = read_bytes(image), None
            for label, raw in patterns:
                for offset in snapread.find_all(data, raw):
                    if items is None:
                        snap = os.path.join(SETS[s][0], 'snapshots', 'qt', os.path.basename(image) + '.snap.gz')
                        items = snapread.parse(snapread.read(snap)) if os.path.exists(snap) else []
                    chain = snapread.covering(items, offset)
                    print('%s %Xh %s: %s' % (os.path.basename(image), offset, label,
                                             snapread.describe(chain[-1]) if chain else 'no item'))
                    hits += 1
    print('%d hits' % hits)


def cmd_itemdiff(a):
    work = a.workdir.rstrip('/')
    _, names, gold_dir, _ = compared(work, getattr(a, 'against', None))
    for n in names:
        old = snapread.parse(load_snapshot(os.path.join(gold_dir, n + '.snap')))
        new = snapread.parse(load_snapshot(os.path.join(work, 'new', n + '.snap')))
        removed, added, changed = snapread.item_diff(old, new)
        gained, lost, moved = snapread.address_changes(old, new)
        print('%s: %d removed, %d added, %d changed, %d items before, %d after; addresses: %d gained, %d lost, '
              '%d changed' % (n, len(removed), len(added), len(changed), len(old), len(new), len(gained),
                              len(lost), len(moved)))
        for label, group in (('-', removed), ('+', added), ('~', changed)):
            for i in group[:a.show]:
                print('  %s %s' % (label, snapread.describe(i)))
        for label, group in (('address gained', gained), ('address lost', lost), ('address changed', moved)):
            for i in group[:a.show if getattr(a, 'addresses', False) else 0]:
                print('  %s %s' % (label, snapread.describe(i)))


def same_tool(wdir, backends):
    """Whether the tools that record are the very ones the check of this work dir ran, whatever the sources say"""
    try:
        with open(os.path.join(wdir, 'stamp.json')) as f:
            tool = json.load(f).get('tool')
    except (OSError, ValueError):
        return False
    return tool is not None and all(fingerprint(tool_path(b)) == tool for b in backends)


def check_folders(work):
    """The folders of a check's work dir, one for each set and backend"""
    known = {'%s-%s' % (set_name, backend) for set_name, (_, backends) in SETS.items() for backend in backends}
    return sorted(known.intersection(os.listdir(work))) if os.path.isdir(work) else []


def changed_by_check(work):
    """(set, backend, folder) of every folder of a check in which images changed or are new"""
    out = []
    for set_name, (_, backends) in sorted(SETS.items()):
        for backend in sorted(backends):
            folder = os.path.join(work, set_name + '-' + backend)
            if os.path.isdir(folder) and work_names(folder):
                out.append((set_name, backend, folder))
    return out


def cmd_record(a):
    if a.from_check:
        if not check_folders(a.from_check):
            sys.exit('no check in ' + a.from_check)
        found = changed_by_check(a.from_check)
        if not found:
            sys.exit('no image changed in the check of ' + a.from_check)
        for set_name, backend, folder in found:
            cmd_record(argparse.Namespace(**dict(vars(a), from_check=None, set=set_name, backends=backend,
                                                 from_work=folder)))
        return
    if not a.backends:
        sys.exit('give --backends, or --from-check')
    root = SETS[a.set][0]
    names = list(a.names)
    if a.from_work and check_folders(a.from_work):
        sys.exit('%s is a whole check: take --from-check %s, or one of %s in it'
                 % (a.from_work, a.from_work, ', '.join(check_folders(a.from_work))))
    if a.from_work:
        names += work_names(a.from_work)  # changed images and new ones, which have no baseline yet
    if not names and not a.all:
        sys.exit('no names to record, give names, --from-work or --all')
    # What was reviewed is what the check's own build printed, so that build may record after the sources moved on
    reviewed = a.from_work and same_tool(a.from_work, a.backends.split(','))
    if not reviewed:
        require_current(a.backends.split(','), a.as_built)
    kept = ['--snapshots', os.path.join(a.from_work, 'new')] if reviewed else []
    bad, failed = [], []
    for backend in a.backends.split(','):
        r = run([sys.executable, '-I', SNAPSHOTS_PY, 'record', '--tool', tool_path(backend), '--corpus', root,
                 '--backend', backend, '--work', os.path.join(a.work, 'record-' + backend), '--jobs', '4',
                 '--timeout', '600'] + kept + tool_options(backend) + names)
        print('%-26s %s' % (backend, ((r.stdout + r.stderr).strip().splitlines() or ['no output'])[-1]))
        if r.returncode:
            failed.append(backend)
        elif counts_failures(backend):
            # A violation or model failure is a bug to fix, recording it would make every later check accept it
            for n in names or [os.path.basename(i) for i in set_images(a.set)]:
                status = load_snapshot(os.path.join(root, 'snapshots', backend, n + '.snap')).split('\n')[1]
                if not status.endswith(('violations=0', 'failures=0')):
                    bad.append('%s %s: %s' % (backend, n, status))
    if bad:
        print('RECORDED WITH VIOLATIONS OR FAILURES, fix the parser and record again:')
        for line in bad:
            print('  ' + line)
    if failed:
        sys.exit('not recorded: %s. The tool failed on an image or did not run, and the older baselines stay'
                 % ', '.join(failed))
    if bad:
        sys.exit(1)


def missing_baselines():
    """(set, backend, image names) of the images of each set without a baseline on a backend: a new crafted
    image fails every suite until it is recorded"""
    out = []
    for set_name, (root, backends) in sorted(SETS.items()):
        if not os.path.isdir(os.path.join(root, 'images')):
            continue
        for backend in backends:
            folder = os.path.join(root, 'snapshots', backend)
            names = [os.path.basename(i) for i in set_images(set_name)
                     if not os.path.exists(os.path.join(folder, os.path.basename(i) + '.snap.gz'))]
            if names:
                out.append((set_name, backend, names))
    return out


def covered_by_check(wdir, gold_dir, names, tool):
    """Why a corpus test needn't run again: the last check of the same tool matched every baseline, or the
    baselines were recorded from it since; None when it must run"""
    try:
        with open(os.path.join(wdir, 'stamp.json')) as f:
            stamp = json.load(f)
    except (OSError, ValueError):
        return None
    if stamp.get('tool') != fingerprint(tool) or stamp['tool'] is None:
        return None

    def touched(name):
        path = os.path.join(gold_dir, name + '.snap.gz')
        return not os.path.exists(path) or os.path.getmtime(path) > stamp['started']
    try:
        with open(os.path.join(wdir, 'results.json')) as f:
            status = {r['name']: r['status'] for r in json.load(f)}
    except (OSError, ValueError):
        return None
    for name in names:
        if status.get(name) == 'same' and not touched(name):
            continue
        # A changed or new image counts once its baseline was recorded from this check
        gold, new = os.path.join(gold_dir, name + '.snap.gz'), os.path.join(wdir, 'new', name + '.snap')
        if status.get(name) not in ('changed', 'new') or not os.path.exists(new) or not os.path.exists(gold):
            return None
        if snapread.read(new) != snapread.read(gold):
            return None
    return 'checked by the last check'


def cmd_ctest(a):
    """Runs the suites, leaving out the corpus tests a check of the same build proved: those parse the whole
    corpus again for nothing. The sanitizer build's corpus tests run with --full, before a branch lands"""
    full, work = getattr(a, 'full', False), getattr(a, 'work', os.path.join(BUILDS, 'check-work'))
    # A suite runs what is built, so a test fixed since the last build would still fail in the builds not rebuilt
    if not a.no_build:
        cmd_build(argparse.Namespace(only=a.only, jobs=os.cpu_count() or 4, clean=False))
    for set_name, backend, names in missing_baselines():
        print('no %s baseline in %s: %s\n  record: harness.py record --set %s --backends %s %s'
              % (backend, set_name, ', '.join(names), set_name, backend, ' '.join(names)))
    names = None
    good = True
    for kind in a.only.split(','):
        step, state = 'ctest ' + kind, step_state([kind], SETS)
        why = passed_before(step + ' --full', state, a) or (not full and passed_before(step, state, a))
        if why:
            print('%-6s %s' % (kind, why))
            continue
        skip = {}
        for test, backends in sorted(CORPUS_TESTS.items()) if not full else []:
            build = BACKENDS[backends[0]][0]
            if kind == 'san' and build == 'plain':
                skip[test] = 'the sanitizer corpus run, with --full before a branch lands'
            elif kind == build and os.path.isdir(os.path.join(CORPUS, 'images')):
                if names is None:
                    names = [os.path.basename(i) for i in set_images('corpus')]
                # A test that checks several backends from one run is proved when the check proved them all
                whys = [covered_by_check(os.path.join(work, 'corpus-' + b), os.path.join(CORPUS, 'snapshots', b),
                                         names, tool_path(run_backend('corpus', b))) for b in backends]
                if all(whys):
                    skip[test] = whys[0]
        cmd = ['ctest', '--test-dir', os.path.join(BUILDS, kind), '-j', '3', '--timeout', '3600']
        r = run(cmd + (['-E', '^(%s)$' % '|'.join(sorted(skip))] if skip else []))
        lines = [l for l in r.stdout.splitlines() if 'tests passed' in l or 'Failed' in l or '***' in l]
        print('%-6s %s' % (kind, ' | '.join(lines) or r.stdout[-300:]))
        good = good and r.returncode == 0
        if r.returncode == 0:
            note_passed(step + (' --full' if full else ''), state, step_state([kind], SETS))
        for test, why in sorted(skip.items()):
            print('       left out %s: %s' % (test, why))
    # The other suites run all the same, but a script that only reads the exit code has to see the failure
    if not good:
        sys.exit(1)


def unit_far(kinds, arguments):
    """The unit tests on the big-endian machine: prints a line for each build and returns the problems"""
    config, path = platforms_config()
    if config is None:
        sys.exit('unit: UEFITOOL_PLATFORMS names no config with a machine for %s: references/setup.md says how to '
                 'write one' % ', '.join(kinds))
    try:
        counts, problems, log = bigendian.run(REPO, config, kinds, arguments, os.path.join(BUILDS, 's390x'))
    except platforms.ConfigError as error:
        sys.exit('unit: %s: %s' % (path, error))
    for kind, total, checks in counts:
        print('%-7s %d test cases, %d checks' % (kind, total, checks))
    print('%s: %d problems%s' % (', '.join(kinds), len(problems), ' (log: %s)' % log if problems and log else ''))
    return problems


def unit_program(kind):
    """Where a build has its unit tests"""
    return os.path.join(BUILDS, kind, 'uefitool_unit_tests' + ('.js' if kind == 'wasm' else ''))


def cmd_unit(a):
    """Builds the unit test binary of each build and runs it, in ranges at the same time: seconds, where the suites
    take many minutes, so a new test is run right after it is written"""
    kinds = (ALL_UNIT_BUILDS if a.all else a.only).split(',')
    without = [kind for kind in kinds if kind not in UNIT_BUILDS]
    if without:
        sys.exit('no unit tests in %s; there are some in %s' % (', '.join(without), ', '.join(UNIT_BUILDS)))
    arguments = a.args + (['-ts=' + ','.join(name.strip() for name in a.suites.split(','))] if a.suites else [])
    env = dict(os.environ)
    env.setdefault('QT_QPA_PLATFORM', 'offscreen')
    far = [kind for kind in kinds if kind in bigendian.KINDS]
    near = [kind for kind in kinds if kind not in far]
    absent = [kind for kind in near if a.as_built and not os.path.exists(unit_program(kind))]
    if absent:
        sys.exit('no unit tests are built in %s' % ', '.join(absent))
    problems = unit_far(far, arguments) if far else []
    for kind in near:
        bdir = os.path.join(BUILDS, kind)
        # The whole build, so that an image tried next shows the code just tested, and a check takes the build
        if not a.as_built and not build_kind(kind, os.cpu_count() or 4, only_bad=True):
            problems.append(kind + ': build')
            continue
        tests = ['node', unit_program(kind)] if kind == 'wasm' else [unit_program(kind)]
        result = unitruns.run(tests, arguments, os.path.join(bdir, 'unit-work'), a.jobs, env)
        print('%-7s %d test cases, %d checks, %d problems' % (kind, result.total, result.assertions,
                                                              len(result.problems)))
        left_out = len(result.problems) - SHOWN_PROBLEMS
        problems += ['%s: %s' % (kind, problem) for problem in result.problems[:SHOWN_PROBLEMS]]
        problems += ['%s: %d more' % (kind, left_out)] if left_out > 0 else []
    # Last, as whoever reads only the end of the output has to see them
    for problem in problems:
        print('failed: ' + problem)
    if problems:
        sys.exit(1)


def gui_binary():
    app = os.path.join(BUILDS, 'root', 'UEFITool', 'UEFITool.app', 'Contents', 'MacOS', 'UEFITool')
    return app if os.path.exists(app) else os.path.join(BUILDS, 'root', 'UEFITool', 'UEFITool')


def cmd_gui(a):
    """Starts the root build's GUI on an image, detached, with its output in a log. In the agent sandbox the GUI
    gets no window server and `open` is refused, so this runs with the sandbox off"""
    binary = gui_binary()
    if not os.path.exists(binary):
        sys.exit('no %s, run harness.py build --only root first' % binary)
    log = a.log or os.path.join(BUILDS, 'gui.log')
    with open(log, 'w') as f:
        p = subprocess.Popen([binary] + [os.path.abspath(i) for i in a.images], stdout=f, stderr=subprocess.STDOUT,
                             stdin=subprocess.DEVNULL, start_new_session=True)
    print('UEFITool started, process %d, log %s' % (p.pid, log))


MAIN_SOURCE = 'uefitool_main.cpp'


def probe_commands(compile_command, link_command, source, target):
    """The commands that compile and link the root build's GUI with the probe in place of its main source, from
    the commands of that build. Its objects are taken as they are, so it can't mix two states of the sources"""
    built = [target + '.o' if w.endswith(MAIN_SOURCE + '.o') else source if w.endswith('/' + MAIN_SOURCE) else w
             for w in shlex.split(compile_command)]
    # Ninja wraps the command in others that do nothing: ": && c++ ... && :"
    link = next((part for part in link_command.split(' && ') if MAIN_SOURCE + '.o' in part), None)
    if not link:
        sys.exit('the root build links no %s; build it with Ninja' % MAIN_SOURCE)
    words = shlex.split(link)
    linked = [target + '.o' if w.endswith(MAIN_SOURCE + '.o') else w for w in words]
    linked[words.index('-o') + 1] = target
    return built, linked


def probe_faults(output, code, style=None):
    """What is wrong in the window by the probe's own lines. No filter on its output may hide that it crashed, and
    Qt takes another style without an error when it lacks the one asked for"""
    lines = [l[6:].strip() for l in output.splitlines() if l.startswith('PROBE ')]
    faults = [l for l in lines if 'is shared: ' in l or ('too narrow: ' in l and 'too narrow: none' not in l)]
    drawn = next((re.match(r'look: style ([^,]*),', l).group(1) for l in lines if l.startswith('look: ')), '')
    if style and drawn.lower() != style.lower():
        faults.append('it was drawn in the style %s, as there is no %s here' % (drawn, style))
    if code:
        faults.append('it ended with exit code %d' % code)
    elif lines[-1:] != ['done']:
        faults.append('it ended before it was done')
    return faults


def probe_run(target, out, images, options, native, style, screen=None):
    """The command and the environment that open images in the probe. The look of the system needs its own
    platform, where the probe keeps its windows off the screen by itself"""
    env = dict(os.environ)
    env.pop('QT_QPA_PLATFORM', None)
    if native and screen:
        sys.exit('--screen needs the platform without a system, so it doesn\'t go with --native')
    if not native:
        config = ':configfile=' + guicheck.screen_file(out, screen) if screen else ''
        env['QT_QPA_PLATFORM'] = 'offscreen' + config
    else:
        # macOS brings a program that isn't in a bundle to the front when it starts, away from what the user is at
        env['QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM'] = '1'
    look = ['-style', style] if style else []
    return [target] + look + [out] + options + [os.path.abspath(i) for i in images], env


def build_probe():
    """Links the probe with the objects of the root build, and returns its path"""
    root = os.path.join(BUILDS, 'root')
    with open(os.path.join(root, 'compile_commands.json')) as f:
        commands = [c['command'] for c in json.load(f) if c['file'].endswith('/UEFITool/' + MAIN_SOURCE)]
    links = run(['ninja', '-C', root, '-t', 'commands', 'UEFITool']).stdout.strip().splitlines()
    target = os.path.join(BUILDS, 'gui-probe')
    source = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'gui_probe.cpp')
    for command in probe_commands((commands or [''])[0], (links or [''])[-1], source, target):
        r = run(command, cwd=root)
        if r.returncode:
            sys.exit('the probe doesn\'t build:\n' + (r.stdout + r.stderr)[-3000:])
    return target


def cmd_gui_probe(a):
    """Opens images in the window without a screen: the tabs, the gray docks, the widths of the tables, what
    actions and menus do, and pictures of it all. No setting of the user's own UEFITool is read or changed"""
    require_current([], a.as_built, ['root'])
    out = os.path.abspath(a.out)
    target = build_probe()
    if not a.keep_settings:
        shutil.rmtree(os.path.join(out, 'settings'), ignore_errors=True)
    os.makedirs(out, exist_ok=True)
    options = (['--menus'] if a.menus else []) + [x for name in a.do for x in ('--do', name)]
    command, env = probe_run(target, out, a.images, options, a.native, a.style, a.screen)
    try:
        r = run(command, env=env, timeout=a.timeout)
    except subprocess.TimeoutExpired:
        sys.exit('the probe was still running after %d seconds: a dialog may be open' % a.timeout)
    print('\n'.join(l[6:] for l in r.stderr.splitlines() if l.startswith('PROBE ')))
    faults = probe_faults(r.stderr, r.returncode, a.style)
    if not os.path.isdir(os.path.join(out, 'settings')):
        faults.append('the window left no settings, so the next run can\'t start with them')
    for fault in faults:
        print('look at: ' + fault)
    print('pictures in %s: look at them, cut texts and empty boxes show only there' % out)
    if faults:
        sys.exit(1)


def cmd_gui_gallery(a):
    """Shows an item of each kind in the window, judges it with the baseline, and writes the page of all kinds. It
    prints kinds and findings only, as names and texts of an image can tell whose it is"""
    require_current([], a.as_built, ['root'])
    probe = build_probe()
    with ProcessPoolExecutor(os.cpu_count()) as pool:
        found = [list(pool.map(gallery.kinds_in, baseline_files('corpus', backend), chunksize=16))
                 for backend in ('qt', 'bruteforce-nonqt')]
    all_stops = [(name, is_brute, [stop for stop in stops if a.only in (None, stop[0][0])])
                 for name, is_brute, stops in gallery.stops(*found)]
    all_stops = [image_stops for image_stops in all_stops if image_stops[2]]
    if not all_stops:
        sys.exit('no item has the type ' + a.only)
    work = os.path.join(BUILDS, 'gui-gallery-work')
    command, env = probe_run(probe, work, [], [], a.native, None)

    def visit(job):
        number, (name, is_brute, stops) = job
        backend = 'bruteforce-nonqt' if is_brute else 'qt'
        baseline = snapread.read(os.path.join(CORPUS, 'snapshots', backend, name + '.snap.gz'))
        return gallery.visit(command[:1], os.path.join(CORPUS, 'images', name), (name, is_brute, stops), baseline,
                             os.path.join(work, str(number)), env, a.timeout)

    stops_of_a_window = 25
    with ThreadPoolExecutor(a.jobs) as pool:
        jobs = enumerate(gallery.shares(all_stops, stops_of_a_window))
        cards = [card for told in pool.map(visit, jobs) for card in told]
    shown = gallery.write_page(os.path.abspath(a.out), [card for card in cards if card['has_card']])
    shutil.rmtree(work)
    for card in cards:
        for finding in card['findings']:
            print('%s / %s: %s' % (card['type'], card['subtype'], finding))
    for column, count in sorted(gallery.cut_columns(cards).items()):
        print('texts of %d kinds don\'t fit into the column %s as wide as it starts' % (count, column))
    states = collections.Counter(card['state'] for card in shown)
    print('%d kinds in %d images, %d with findings; %d cards (%s) in %s' % (
        len(cards), len(all_stops), sum(1 for card in cards if card['findings']), len(shown),
        ', '.join('%d %s' % (states[state], state) for state in gallery.STATES if states[state]),
        os.path.join(os.path.abspath(a.out), 'index.html')))
    if any(card['findings'] for card in cards):
        sys.exit(1)


def cmd_gui_check(a):
    """Drives the window through the scenarios of guicheck.py, each in a process and a folder of its own"""
    names = a.names or list(guicheck.SCENARIOS)
    unknown = [name for name in names if name not in guicheck.SCENARIOS]
    if unknown:
        sys.exit('no such scenario: %s. There are: %s' % (', '.join(unknown), ', '.join(guicheck.SCENARIOS)))
    require_current([], a.as_built, ['root'])
    bad, outputs = 0, []
    tools = {'UEFIBUILD': console_tool('root', 'UEFIBuild'), 'UEFIEXTRACT': console_tool('root', 'UEFIExtract')}
    for name, found, output in guicheck.check(build_probe(), tools, names, os.path.abspath(a.out), a.jobs,
                                              a.timeout):
        outputs.append(output)
        reason = guicheck.left_out(output)
        result = 'not checked, ' + reason if reason else 'ok'
        print('%s: %s' % (name, result if not found else '%d findings' % len(found)))
        print(''.join('  %s\n' % line for line in found), end='')
        bad += bool(found)
    if not a.names:
        with open(os.path.join(REPO, 'common', 'buildsession.h')) as session, \
                open(os.path.join(REPO, 'common', 'buildoutcome.h')) as outcome:
            changes, judged = session.read(), outcome.read()
        unused = guicheck.unused(outputs, guicheck.kinds_in(changes, 'ChangeKinds'),
                                 guicheck.kinds_in(judged, 'RiskKinds'),
                                 guicheck.kinds_in(judged, 'RefusalKinds'))
        print(''.join(line + '\n' for line in unused), end='')
        bad += bool(unused)
    print('%d scenarios, %d with findings; their files, output and pictures are in %s' % (len(names), bad, a.out))
    if bad:
        sys.exit(1)


def cmd_hunks(a):
    for i, h in enumerate(commits.file_hunks(REPO, a.file), 1):
        print('%3d  %s' % (i, commits.describe(h)))


def cmd_stage(a):
    try:
        staged, total = commits.stage(REPO, a.file, set(a.numbers), a.func, a.text, a.not_text, a.count,
                                      a.source)
    except (ValueError, RuntimeError) as e:
        sys.exit(str(e))
    print('staged %d of %d hunks of %s' % (staged, total, a.file))
    problems = commits.whitespace_errors(REPO)
    if problems:
        print('whitespace errors in staged lines, fix them before committing:\n' + problems)


def build_dirs(names):
    return [os.path.join(BUILDS, n) for n in names.split(',')]


def cmd_compile_staged(a):
    sources = a.sources or commits.staged_sources(REPO)
    if not a.sources:
        for path in commits.staged_removals(REPO):
            print('%s is removed by the commit, so it is not compiled' % path)
    results = commits.compile_staged(REPO, os.path.join(BUILDS, 'staged-export'), build_dirs(a.builds), sources)
    for build, src, ok, errors in results:
        print('%-6s %s: %s' % (build, src, 'ok' if ok else 'FAILED'))
        for l in errors:
            print('    ' + l[:200])
    untried = commits.not_compiled(sources, results, build_dirs(a.builds))
    for line in untried:
        print(line)
    if not results:
        print('none of %s is in the builds %s' % (', '.join(sources) or 'no sources', a.builds))
    is_nothing_tried = bool(sources) and not results
    sys.exit(1 if untried or is_nothing_tried or not all(ok for _, _, ok, _ in results) else 0)


def cmd_commit_plan(a):
    try:
        commits.run_plan(REPO, commits.load_plan(a.plan), build_dirs(a.builds),
                         os.path.join(BUILDS, 'staged-export'), a.first, a.dry_run, a.simulate, last=a.last)
    except (ValueError, RuntimeError) as e:
        sys.exit('stopped: %s' % e)


def set_images(set_name):
    """The images of a set. A set with a manifest (corpus.json) takes only the images it lists, as snapshots.py
    does, so a stray file in the folder, such as a tool's output written there by mistake, is named and left out"""
    root = SETS[set_name][0]
    d = os.path.join(root, 'images')
    names = [f for f in sorted(os.listdir(d)) if not f.startswith('.')]
    manifest = os.path.join(root, 'corpus.json')
    if os.path.exists(manifest):
        with open(manifest) as f:
            listed = set(entry['name'] for entry in json.load(f))
        stray = [n for n in names if n not in listed]
        if stray:
            print('not in corpus.json, left out: %s' % ', '.join(stray), file=sys.stderr)
        names = [n for n in names if n in listed]
    return [os.path.join(d, f) for f in names]


def cmd_audit(a):
    dirs = [os.path.join(SETS[s][0], 'snapshots', b) for s in a.sets.split(',') for b in a.backends.split(',')]
    dirs = [d for d in dirs if os.path.isdir(d)]
    if not any(name.endswith('.snap.gz') for d in dirs for name in os.listdir(d)):
        sys.exit('no baselines of %s in the sets %s, so nothing was audited' % (a.backends, a.sets))
    hits = info_audit.audit(a.out, dirs)
    wrong = [(title, name, line) for title in (info_audit.LABELS, info_audit.LONG)
             for _, (name, _, line) in sorted(hits.get(title, {}).items())]
    for title, name, line in wrong:
        print('%s, in %s: %s' % (title, name, line[:100]))
    sys.exit(1 if wrong else 0)


def new_long_lines(path):
    """The numbers of the lines of a page that lint finds too long, or None for a page outside of the repository"""
    name = os.path.relpath(os.path.realpath(path), os.path.realpath(REPO))
    return None if name.startswith('..') else {number for _, number, _ in lint.long_lines(REPO, 'HEAD', [name])}


def cmd_rewrap(a):
    """Wraps the paragraphs of Markdown pages that have a new line too long for lint, and no others"""
    others = [path for path in a.files if not path.endswith('.md')]
    if others:
        sys.exit('rewrap takes Markdown pages only: ' + ', '.join(others))
    for path in a.files:
        old = read_text(path)
        new = rewrap.rewrapped(old, lint.LIMIT, new_long_lines(path))
        if new != old:
            with open(path, 'w', encoding='utf-8') as f:
                f.write(new)
            print('wrapped ' + os.path.basename(path))


def cmd_format(a):
    tools = lint.clang_format_tools()
    if not tools:
        sys.exit('clang-format not found: install LLVM or set UEFITOOL_CLANG_FORMAT')
    major = lint.clang_format_major(tools[1])
    if major != lint.CLANG_FORMAT_MAJOR:
        print('warning: clang-format %s, but .clang-format was written against %d; some breaks may differ'
              % (major, lint.CLANG_FORMAT_MAJOR))
    files = lint.format_changed(REPO, a.base, check=a.check)
    for path in files:
        print(('would format ' if a.check else 'formatted ') + path)
    print('format: %d files' % len(files))
    unstable = lint.unstable_layout(tools[1], REPO, lint.changed_sources(REPO, a.base))
    for path in unstable:
        print('unstable layout in %s: a second pass changes it again; move an overlong trailing comment above '
              'its declaration' % path)
    sys.exit(1 if (a.check and files) or unstable else 0)


def code_tokens(text):
    """Source text without line splices and whitespace, so two texts that differ in layout only are equal.
    Spaces inside string literals go too, which clang-format never changes (BreakStringLiterals is off)."""
    return re.sub(r'\s+', '', text.replace('\\\n', ''))


def cmd_same_code(a):
    """Checks that the own sources changed since REF differ from it in layout only, as a reformat must. With
    --file, compares that file (an in-between version kept outside the tree) with REF's version of --as."""
    if a.file:
        old = subprocess.run(['git', 'show', '%s:%s' % (a.ref, a.as_path)], cwd=REPO, capture_output=True,
                             text=True, errors='surrogateescape')
        if old.returncode:
            sys.exit('no %s at %s' % (a.as_path, a.ref))
        same = code_tokens(old.stdout) == code_tokens(read_text(a.file))
        verdict = 'does not differ from' if same else 'differs from'
        print('same-code: %s %s %s:%s in more than layout' % (a.file, verdict, a.ref, a.as_path))
        sys.exit(0 if same else 1)
    # Asked of git and not of the folders, which don't show what was deleted
    names = subprocess.run(['git', 'diff', '--name-only', '--no-renames', '-z', a.ref], cwd=REPO,
                           capture_output=True, text=True, check=True).stdout.split('\0')
    changed = [name for name in names if lint.is_own_source(name)]
    differ = []
    for p in changed:
        old = subprocess.run(['git', 'show', '%s:%s' % (a.ref, p)], cwd=REPO, capture_output=True, text=True,
                             errors='surrogateescape')
        full = os.path.join(REPO, p)
        if old.returncode or not os.path.exists(full):
            differ.append(p + ' (added or removed)')
        elif code_tokens(old.stdout) != code_tokens(read_text(full)):
            differ.append(p)
    for p in differ:
        print('differs: ' + p)
    print('same-code: %d files changed since %s, %d differ in more than layout' % (len(changed), a.ref,
                                                                                 len(differ)))
    sys.exit(1 if differ else 0)


def dump_by_type_image():
    """A volume image section and an LZMA GUIDed section, in a firmware volume file and a freeform file, for
    dumps by section type, a volume in a raw file for the search, and behind the volume, packed data that has no
    items below it. Returns the image and the files each dump must write."""
    import make_crafted as mc
    fv_guid, lzma_file_guid = '33333333-0000-0000-0000-000000000001', '33333333-0000-0000-0000-000000000002'
    fv_image = mc.volume([mc.ffs_file('33333333-0000-0000-0000-000000000003', 0x01, b'inner raw file')],
                         size=0x1000)
    packed = mc.raw_section(b'packed data')
    compressed = mc.lzma_alone(packed)
    settings = bytes(8) + b'$_IFLASH_INI_IMG' + b'flash settings' * 4
    # The settings with EFI 1.1 compression
    packed_settings = bytes.fromhex('310000005000000000214B7290C947E02D41808511B20A2B1B14012228F761ED80EF5200'
                                    '3F78D21F27562450113863964D312EABBEE53FD000')
    fv_file = mc.ffs_file(fv_guid, 0x0B, mc.section(0x17, fv_image))
    image = mc.volume([fv_file,
                       mc.ffs_file(lzma_file_guid, 0x02,
                                   mc.guided('EE4E5898-3914-4259-9D6E-DC7BD79403CF', 0x01, b'', compressed)),
                       mc.ffs_file('33333333-0000-0000-0000-000000000004', 0x01,
                                   mc.volume([mc.ffs_file('33333333-0000-0000-0000-000000000005', 0x01,
                                                          b'file in a raw file')], size=0x1000)),
                       mc.ffs_file('33333333-0000-0000-0000-000000000006', 0x01,
                                   'Wide Name'.encode('utf-16-le') + b'braces{1}')],
                      size=0x4000) + mc.fujitsu_packed(packed_settings)
    # The freeform file has type 02h too, and children, so it must not be dumped with the GUIDed section.
    # Without a type, unc_data mode dumps the items with uncompressed data, with and without children.
    # A pattern picks an item that holds it anywhere inside, here in a volume image and in decompressed data,
    # with . for any digit
    packed_pattern = 'packed data'.encode().hex().upper()
    packed_pattern = packed_pattern[:3] + '...' + packed_pattern[6:]
    dumps = [('dump: volume image body', fv_guid, 'body', '17', {'body.bin': fv_image}, None),
             ('dump: unc_data by type', lzma_file_guid, 'unc_data', '2', {'unc_data.bin': packed}, None),
             ('dump: unc_data, no type', lzma_file_guid, 'unc_data', None, {'unc_data.bin': packed}, None),
             ('dump: body by type', lzma_file_guid, 'body', '02', {'body.bin': compressed, 'body_1.bin': None},
              None),
             ('dump: by type with a prefix', lzma_file_guid, 'body', '0x02', {'body.bin': compressed}, None),
             ('dump: by item name', 'Raw section', 'body', None, {'body.bin': b'packed data'}, None),
             ('dump: pattern in a volume', fv_guid, 'body', '17', {'body.bin': fv_image},
              b'inner raw file'.hex()),
             ('dump: pattern in unc_data', lzma_file_guid, 'unc_data', None, {'unc_data.bin': packed},
              packed_pattern),
             ('dump: text as the pattern', lzma_file_guid, 'unc_data', None, {'unc_data.bin': packed},
              'text:PACKED data'),
             ('dump: wide text', '33333333-0000-0000-0000-000000000006', 'body', None,
              {'body.bin': 'Wide Name'.encode('utf-16-le') + b'braces{1}'}, 'text:wide nAME'),
             ('dump: file with files in it', fv_guid, 'file', None, {'file.ffs': fv_file, 'file_1.ffs': None},
              None),
             ('dump: unc_data of a leaf', 'Fujitsu packed data', 'unc_data', None,
              {'unc_data.bin': settings}, None)]
    return image, dumps


def long_name_cases(extract, work, data):
    """All that reads and writes files, in a folder whose path has more letters than the 260 Windows takes by
    itself: cases of cmd_cli. Each kind of dump has an image of its own, as all make the same folder"""
    import make_crafted as mc
    folder = os.path.join(work, *['long' * 25] * 3)
    os.makedirs(folder)
    guid, scope, pattern = '33333333-0000-0000-0000-000000000001', 'body', b'inner raw file'.hex()

    def case(title, arguments, files, stdout=None, image=data):
        path = os.path.join(folder, title.replace(' ', '-') + '.bin')
        with open(path, 'wb') as f:
            f.write(image)
        words = [word.replace('FOLDER', folder) for word in arguments]
        return ('long name: ' + title, [extract, path] + words, True,
                dict((path + name if name.startswith('.') else os.path.join(folder, name), wanted)
                     for name, wanted in files.items()), stdout)

    def is_filled(found):
        return bool(found)
    volume = '.dump/0 8C8CE578-8A3D-4F1C-9935-896185C32DD3/'
    patterns = os.path.join(folder, 'patterns.txt')
    with open(patterns, 'w') as f:
        f.write('body count %s\n' % pattern)
    return [case('report', ['report'], {'.report.txt': is_filled}),
            case('guids', ['guids'], {'.guids.csv': lambda found: found.split() == [b'%s,Named' % guid.encode()]},
                 image=mc.volume([mc.ffs_file(guid, 0x02, mc.section(0x15, 'Named\0'.encode('utf-16-le')))])),
            case('all', ['all'], {'.report.txt': is_filled, volume + 'header.bin': is_filled}),
            case('unpack', ['unpack'], {'.dump/Image_UEFI_UEFI_image_info.txt': is_filled}),
            case('output folder', [guid, '-m', 'info', '-o', 'FOLDER/out'], {'out/info.txt': is_filled}),
            case('found items', ['find', scope, pattern, '--dump'], {volume + 'info.txt': None}),
            case('patterns', ['find', 'file', patterns], {}, 'body count %s\n1\n\n' % pattern)]


def utef_faults(printed, code, image=None, data_path=None, has_info=False, result=None):
    """What is wrong about a stream of UTEF, or an empty text. Without an image it has to say why there is none.
    result is the word that its end has to have then, if only one is right"""
    if b'\r' in printed or not printed.endswith(b'\n'):
        return 'wrong line ends'
    try:
        lines = [json.loads(line) for line in utefschema.lines_of(printed.decode('utf-8'))]
    except ValueError as e:
        return 'not all lines are JSON: %s' % e
    kinds, start, end = [line['kind'] for line in lines], lines[0], lines[-1]
    if kinds[0] != 'start' or kinds[-1] != 'end' or start['format'] != 'utef' or end['exit_code'] != code:
        return 'wrong start or end'
    if image is None:
        if kinds != ['start', 'problem', 'end'] or end['exit'] == 'done':
            return 'not only a problem'
        return '' if result in (None, end['exit']) else 'ends with %s' % end['exit']

    unfit = utefschema.stream_faults(printed.decode('utf-8'), utefschema.load(REPO))
    if unfit:
        return 'against the schema: ' + unfit[0]
    unfit = uteftree.tree_faults(lines)
    if unfit:
        return 'against the rules: ' + unfit[0]

    def file_of(data):
        return {'sha256': hashlib.sha256(data).hexdigest(), 'size': len(data)}
    items = [line for line in lines if line['kind'] == 'item']
    if end['exit'] != 'done' or start['image'] != file_of(image) or not items:
        return 'wrong image or no items'
    if any(('info' in item) != has_info for item in items):
        return 'info of the items'
    if data_path is None:
        return 'names a data file' if 'data' in start else ''
    data = read_bytes(data_path)
    return '' if data.startswith(image) and start.get('data') == file_of(data) else 'wrong data file'


def utef_cases(extract, work, path, image):
    """The tree for other programs: cases of cmd_cli"""
    out, missing = os.path.join(work, 'tree.data'), os.path.join(work, 'missing')

    def prints(title, words, **wanted):
        return ('utef: ' + title, [extract, path, 'utef'] + words, True, {},
                lambda printed, code: utef_faults(printed, code, image, **wanted))

    def refuses(title, words, why, name=path):
        return ('utef: ' + title, [extract, name, 'utef'] + words, why, {}, utef_faults)
    return [prints('tree', []),
            prints('tree with info', ['--info'], has_info=True),
            prints('tree with a data file', ['--data', out], data_path=out),
            prints('all of it', ['--info', '--data', out + '2'], data_path=out + '2', has_info=True),
            refuses('unknown option', ['--what'], 'unknown argument "--what"'),
            refuses('no name of a data file', ['--data'], 'needs the name of one file'),
            refuses('two data files', ['--data', out, '--data', out], 'needs the name of one file'),
            refuses('data file in no folder', ['--data', os.path.join(missing, 'tree.data')], 'cannot write'),
            ('utef: data file over the image', [extract, path, 'utef', '--data', './' + os.path.basename(path)],
             'stays as it is', {path: image},
             lambda printed, code: utef_faults(printed, code, result='wrong-file')),
            refuses('missing image', [], 'cannot read', missing + '.bin')]


def many_names_case(extract, work):
    """unpack numbers the items of one name, however many there are: a case of cmd_cli"""
    import make_crafted as mc
    guid, count = '55555555-0000-0000-0000-000000000000', 1005
    path = os.path.join(work, 'many.bin')
    with open(path, 'wb') as f:
        f.write(mc.volume([mc.ffs_file(guid, 0x01, b'%08d' % n) for n in range(count)], size=0x10000))
    name = os.path.join(path + '.dump', 'File_Raw_%s' % guid)
    return ('unpack: many of one name', [extract, path, 'unpack'], True,
            {name + '_body.bin': b'%08d' % 0, name + '_001_body.bin': b'%08d' % 1,
             '%s_%d_body.bin' % (name, count - 1): b'%08d' % (count - 1)}, None)


def volume_dump_cases(extract, work):
    """Dumps of several items without output folders, and of volumes by their GUID: cases of cmd_cli. The GUID
    database of the working directory names one of the files, which its GUID must still select."""
    import make_crafted as mc
    guids = ['44444444-0000-0000-0000-00000000000%d' % n for n in range(6)]
    name, first, second, holder, inner, other = guids
    files = [mc.ffs_file(guid, 0x01, body) for guid, body in ((first, b'first file'), (second, b'second file'),
                                                              (inner, b'inner file'), (other, b'other file'))]
    plain = mc.volume([files[2]], size=0x1000)
    image = (mc.named_volume(name, [files[0], mc.ffs_file(holder, 0x0B, mc.section(0x17, plain)), files[1]],
                             size=0x2000) + mc.volume([files[3]], size=0x1000))
    with open(os.path.join(work, 'guids.csv'), 'w') as f:
        f.write('%s,NamedFile\n' % second)

    def case(title, arguments, succeeds, expected, folder='.dump'):
        path = os.path.join(work, title.replace(' ', '-') + '.bin')
        with open(path, 'wb') as f:
            f.write(image)
        if folder != '.dump':
            arguments = arguments + ['-o', path + folder]
        return ('dump: ' + title, [extract, path] + arguments, succeeds,
                dict((path + folder + '/' + f, data) for f, data in expected.items()), None)
    exists = case('several, folder exists', [first, second], False, {'1 ' + first: None})
    os.mkdir(exists[1][1] + '.dump')
    with open(exists[1][1] + '.dump/kept', 'w') as f:
        f.write('of the user')
    file_mode, two = ['-m', 'file'], ['-m', 'file', 'file']
    top, below = '0 %s/' % name, '0 %s/1 %s/0 Volume image section/' % (name, holder)
    ffs2 = '8C8CE578-8A3D-4F1C-9935-896185C32DD3'
    return [case('several items', [first, second] + two, True,
                 {'1 %s/file.ffs' % first: files[0], '2 %s/file.ffs' % second: files[1]}),
            case('an item twice', [first, first, '-m', 'body', 'file'], True,
                 {'1 %s/body.bin' % first: b'first file', '2 %s/file.ffs' % first: files[0]}),
            case('one of two is missing', [ffs2[::-1], second] + two, False,
                 {'2 %s/file.ffs' % second: files[1]}),
            case('both are missing', [name[::-1], ffs2[::-1]], False, {'1 ' + name[::-1]: None}),
            exists,
            case('one item', [first] + file_mode, True, {'file.ffs': files[0]}),
            case('header', [first, '-m', 'header'], True, {'header.bin': files[0][:24], 'body.bin': None}),
            case('all parts', [first, '-m', 'all'], True,
                 {top + '0 %s/header.bin' % first: files[0][:24], top + '0 %s/body.bin' % first: b'first file',
                  top + '0 %s/info.txt' % first: lambda info: b'Type: 01h' in info}),
            case('one mode for all', [first, second] + file_mode, True,
                 {'1 %s/file.ffs' % first: files[0], '2 %s/file.ffs' % second: files[1]}),
            case('one pattern for all', [first, second, '-m', 'body', '-p', b'second'.hex()], False,
                 {'1 %s/body.bin' % first: None, '2 %s/body.bin' % second: b'second file'}),
            case('one type for all', [holder, holder, '-t', '17', '-m', 'body'], True,
                 {'1 %s/body.bin' % holder: plain, '2 %s/body.bin' % holder: plain}),
            case('two modes for three', [first, second, inner] + two, False, {'1 ' + first: None}),
            case('GUID in small letters', [ffs2.lower()] + file_mode, True,
                 {'1 %s/0 %s.ffs' % (ffs2, other): files[3]}, '.out'),
            case('files of a volume', [name] + file_mode, True,
                 {top + '0 %s.ffs' % first: files[0], top + '2 NamedFile.ffs': files[1],
                  below + '0 %s/0 %s.ffs' % (ffs2, inner): None, '1 %s/0 %s.ffs' % (ffs2, other): None}, '.out'),
            case('files of two volumes', [ffs2] + file_mode, True,
                 {below + '0 %s/0 %s.ffs' % (ffs2, inner): files[2], '1 %s/0 %s.ffs' % (ffs2, other): files[3],
                  top + '0 %s.ffs' % first: None}, '.out'),
            case('all of a volume', [name], True,
                 {top + '0 %s/body.bin' % first: b'first file',
                  below + '0 %s/0 %s/body.bin' % (ffs2, inner): b'inner file',
                  '1 %s/0 %s/body.bin' % (ffs2, other): None}, '.out'),
            case('pattern in a volume', [ffs2, '-p', b'other file'.hex()] + file_mode, True,
                 {'1 %s/0 %s.ffs' % (ffs2, other): files[3], below + '0 %s/0 %s.ffs' % (ffs2, inner): None},
                 '.out'),
            case('by a name of the database', ['NamedFile', '-m', 'body'], True, {'body.bin': b'second file'})]


def pem_key_ending(curve, tail):
    """A check of a PEM public key file: its DER holds the curve's OID, or for RSA the rsaEncryption one, and
    ends with the key's bytes as DER puts them. The OIDs are written out here, apart from the engine's."""
    oids = {'rsa': '06092a864886f70d010101', 'p256': '06082a8648ce3d030107', 'sm2': '06082a811ccf5501822d'}

    def check(data):
        lines = data.decode('ascii', 'replace').strip().split('\n')
        if lines[0] != '-----BEGIN PUBLIC KEY-----' or lines[-1] != '-----END PUBLIC KEY-----':
            return False
        der = base64.b64decode(''.join(lines[1:-1]))
        return bytes.fromhex(oids[curve]) in der and der.endswith(tail)
    return check


def boot_guard_keys_image():
    """The crafted image with an RSA ACM, an ECDSA P-256 key manifest and an SM2 boot policy, and the checks of
    the key files a dump of it must write, named after the keys' kinds."""
    import make_crafted as mc
    keys = {'ACM': pem_key_ending('rsa', b'\x02\x82\x01\x00' + b'\x11' * 256 + b'\x02\x03\x01\x00\x01'),
            'Key Manifest': pem_key_ending('p256', b'\x04' + b'\x55' * 32 + b'\x66' * 32),
            'Boot Policy': pem_key_ending('sm2', b'\x04' + bytes(range(32, 0, -1)) + bytes(range(64, 32, -1)))}
    return mc.boot_guard_ecc_manifests(), dict((kind + ' public key.pem', check) for kind, check in keys.items())


def freeform_sections_image():
    """Two freeform sections with a GUID, the second with the header of large sections. Returns the image, and the
    GUID and the text of each with what a search lists for the text"""
    import make_crafted as mc
    file_guid = '33333333-0000-0000-0000-000000000007'
    guids = ['33333333-0000-0000-0000-00000000000%d' % n for n in (8, 9)]
    texts = [b'short header', b'large header']
    sections = [make(0x18, mc.guid_bytes(guid) + text)
                for make, guid, text in zip((mc.section, mc.ext_section), guids, texts)]
    image = mc.volume([mc.ffs_file(file_guid, 0x02, mc.sections(*sections))], fs_guid=mc.FFS3_GUID)
    return image, [(guid, text, '%s %s\n' % (file_guid, guid)) for text, guid in zip(texts, guids)]


def search_image():
    """An image for the search of UEFIExtract. Returns it, the GUIDs of its files, and a pattern that begins in one
    section of decompressed data and ends in the next. The GUID database of the working directory names two of the
    files, whose GUID the search must still print, and another file has the name "find"."""
    import make_crafted as mc
    guids = ['55555555-0000-0000-0000-000000000000', '55555555-0000-0000-0000-000000000001',
             '44444444-0000-0000-0000-000000000002']
    packed = mc.sections(mc.raw_section(b'end of the first'), mc.raw_section(b'start of the second'))
    crossing = packed[packed.index(b'the first'):packed.index(b' of the second')]
    called_find = mc.sections(mc.section(0x15, 'find\0'.encode('utf-16-le')), mc.raw_section(b'called find'))
    image = mc.volume([mc.ffs_file(guids[0], 0x02, mc.guided(mc.LZMA_GUID, 0x01, b'', mc.lzma_alone(packed))),
                       mc.ffs_file(guids[1], 0x02, called_find),
                       mc.ffs_file(guids[2], 0x01, b'named by the database'),
                       mc.ffs_file(guids[2], 0x01, b'NAMED BY THE DATABASE')])
    return image, guids, crossing.hex().upper()


def section_searches():
    """Searches in the image of dump_by_type_image: their names, scopes and patterns, and what each prints with the
    types of sections, which is the innermost section that holds the pattern, or FF for none"""
    guid, outside = '33333333-0000-0000-0000-00000000000%d ', '00000000-0000-0000-0000-000000000000 '
    return [('in a raw file', 'body', b'inner raw file'.hex().upper(), guid % 3 + 'FF\n'),
            ('in a raw section', 'body', b'packed data'.hex().upper(), guid % 2 + '19\n'),
            ('in unpacked data', 'body', b'flash settings'.hex().upper(), outside + 'FF\n'),
            ('volume in a raw file', 'all', b'file in a raw file'.hex().upper(), guid % 5 + 'FF\n'),
            # A text is found in both encodings and in any case, which only letters have
            ('text', 'body', 'text:PACKED data', guid % 2 + '19\n'),
            ('wide text', 'all', 'text:wide nAME', guid % 6 + 'FF\n'),
            ('text with braces', 'all', 'text:Braces{', guid % 6 + 'FF\n')]


class SearchCases:
    """Makes the cases of cmd_cli that search with UEFIExtract"""
    def __init__(self, extract, work):
        self.extract, self.work = extract, work

    def write(self, name, data):
        path = os.path.join(self.work, name)
        with open(path, 'wb') as f:
            f.write(data)
        return path

    def finds(self, title, path, arguments, stdout, files=None):
        return ('find: ' + title, [self.extract, path, 'find'] + arguments, True, files or {}, stdout)

    def refuses(self, title, path, arguments, why, stdout=''):
        return ('find: ' + title, [self.extract, path, 'find'] + arguments, why, {}, stdout)

    def dumps(self, title, image, arguments, stdout, files):
        """A search that dumps what its lines name, each in the folder that it has in a dump of everything"""
        path = self.write(title.replace(' ', '-') + '.bin', image)
        return self.finds(title, path, arguments + ['--dump'], stdout,
                          dict((path + '.dump/' + name, data) for name, data in files.items()))


def pattern_file_cases(make, typed):
    """Files of patterns. They mix all kinds, and each line gets the result it gets alone. The search goes on
    behind a line that can't be read, and fails at the end"""
    searches = section_searches()
    lines = ['%s sections %s' % (scope, pattern) for _, scope, pattern, _ in searches]
    found = ''.join('%s\n%s\n' % (line, search[3]) for line, search in zip(lines, searches))
    others = [('all list text:braces[', 'nothing found\n'), ('all list ZZ', 'skipped, invalid pattern\n'),
              ('deep list AA', 'skipped, invalid search mode\n'),
              ('all lists AA', 'skipped, invalid result type\n'),
              ('all list', 'skipped, too few arguments\n'),
              ('body count text:fi\0le', 'skipped, invalid pattern\n'), ('body count text:file', '2\n'),
              ('body count %s a remark' % b'packed data'.hex(), '1\n')]
    lines += ['# a comment', ''] + [line for line, _ in others]
    found += ''.join('%s\n%s\n' % other for other in others)
    patterns = make.write('patterns.txt', '\n'.join(lines).encode())
    windows_patterns = make.write('windows-patterns.txt', '\r\n'.join(lines).encode())
    marked_patterns = make.write('marked-patterns.txt', b'\xEF\xBB\xBF' + '\n'.join(lines).encode())
    unknown = make.write('unknown-patterns.txt', b'all list text:braces[\n')
    whole = make.write('whole-patterns.txt', b'all list text:braces[\nbody count text:file\n')
    skipped = 'lines skipped: %d' % sum(result.startswith('skipped') for _, result in others)
    return [make.finds('patterns of a file', typed, ['file', whole],
                       'all list text:braces[\nnothing found\n\nbody count text:file\n2\n\n'),
            make.refuses('patterns with mistakes', typed, ['file', patterns], skipped, found),
            make.refuses('patterns of a file from Windows', typed, ['file', windows_patterns], skipped, found),
            make.refuses('patterns of a file with a mark of UTF-8', typed, ['file', marked_patterns], skipped,
                         found),
            make.refuses('no pattern of a file', typed, ['file', unknown], 'Item not found',
                         'all list text:braces[\nnothing found\n\n'),
            make.refuses('missing pattern file', typed, ['file', os.path.join(make.work, 'none.txt')],
                         'cannot read'),
            make.refuses('option for a file', typed, ['file', patterns, '--count'], 'takes no options'),
            make.refuses('file without a name', typed, ['file'], 'find needs')]


def search_dump_cases(make, typed_image):
    """Searches with --dump"""
    import make_crafted as mc
    image, guids, _ = search_image()
    volume = '0 8C8CE578-8A3D-4F1C-9935-896185C32DD3/'
    packed, called = volume + '0 %s/' % guids[0], volume + '1 find/'
    named = volume + '%d NamedFile/body.bin'
    section = packed + '0 %s/' % mc.LZMA_GUID

    def is_file_header(data):
        return len(data) == 24
    exists = make.refuses('dump, folder exists', make.write('dump-exists.bin', image),
                          ['body', 'text:called', '--dump'], 'already exists')
    os.mkdir(exists[1][1] + '.dump')
    with open(exists[1][1] + '.dump/kept', 'w') as f:
        f.write('of the user')
    return [exists,
            make.dumps('dump the files', image, ['body', 'text:named'], (guids[2] + '\n') * 2,
                       {named % 2: b'named by the database', named % 3: b'NAMED BY THE DATABASE',
                        called + 'header.bin': None, 'header.bin': None}),
            make.dumps('dump a file for its section', image, ['body', 'text:end of the first'], guids[0] + '\n',
                       {packed + 'header.bin': is_file_header, called + 'header.bin': None,
                        section + '0 Raw section/body.bin': b'end of the first'}),
            make.dumps('dump the section', image, ['body', 'text:end of the first', '--sections'],
                       guids[0] + ' 19\n', {section + '0 Raw section/body.bin': b'end of the first',
                                            section + '1 Raw section/body.bin': None, section + 'header.bin': None,
                                            packed + 'header.bin': None}),
            make.dumps('dump with a count', image, ['body', 'text:called', '--count'], '1\n',
                       {called + 'header.bin': is_file_header}),
            make.dumps('dump outside of files', typed_image, ['body', 'text:flash settings'],
                       '00000000-0000-0000-0000-000000000000\n',
                       {'1 Fujitsu packed data/0 Padding/body.bin': lambda data: b'flash settings' in data,
                        volume + 'header.bin': None})]


def refused_search_cases(make, typed):
    """Searches that find nothing, and arguments that make no search"""
    return [make.refuses(title, typed, arguments, why) for title, arguments, why in (
        ('nothing found', ['all', 'text:braces['], 'text:braces[: Item not found'),
        ('nothing to count', ['all', 'text:braces[', '--count'], 'Item not found'),
        ('nothing to dump', ['all', 'text:braces[', '--dump'], 'Item not found'),
        ('unknown scope', ['nowhere', 'AABB'], 'unknown search scope "nowhere"'),
        ('nothing to look for', [], 'find needs'),
        ('no pattern', ['body'], 'find needs'),
        ('two patterns', ['body', 'text:flash', 'settings'], '"settings"'),
        ('unknown option', ['body', 'AA', '--list'], 'unknown option "--list"'),
        ('two kinds of result', ['body', 'AA', '--count', '--sections'], '--count or --sections'),
        ('bad digit', ['body', 'ZZ'], 'invalid pattern "ZZ"'),
        ('odd length', ['body', 'ABC'], 'invalid pattern "ABC"'),
        ('empty text', ['body', 'text:'], 'invalid pattern "text:"'),
        ('text with a tab', ['body', 'text:a\tb'], 'invalid pattern'),
        ('text with odd letters', ['body', 'text:caf\u00e9'], 'invalid pattern'))] + [
        make.refuses('missing image', os.path.join(make.work, 'missing.bin'), ['body', 'AA'], 'cannot read')]


def search_cases(extract, work, typed):
    """Searches with UEFIExtract: cases of cmd_cli. The image of dump_by_type_image is in the file typed"""
    import make_crafted as mc
    make = SearchCases(extract, work)
    cases = [make.finds(name, typed, [scope, pattern, '--sections'], found)
             for name, scope, pattern, found in section_searches()]

    image, freeform_sections = freeform_sections_image()
    freeform = make.write('freeform.bin', image)
    for n, (guid, text, listed) in enumerate(freeform_sections, 1):
        out = os.path.join(work, 'freeform-%d' % n)
        cases += [make.finds('freeform section %d' % n, freeform, ['body', text.hex()], listed),
                  ('dump: freeform section %d' % n, [extract, freeform, guid, '-o', out, '-m', 'body'], True,
                   {os.path.join(out, 'body.bin'): text}, None)]

    image, guids, crossing = search_image()
    searched, called_find = make.write('searched.bin', image), os.path.join(work, 'called-find')
    in_header = mc.guid_bytes(guids[1]).hex()
    # The last byte of a file's header, in front of its body
    over_header = 'F8' + b'named'.hex()
    cases += [make.finds('list', searched, ['body', b'called'.hex()], guids[1] + '\n'),
              make.finds('any digit', searched, ['body', b'cal'.hex() + '6.' + b'ed'.hex()], guids[1] + '\n'),
              make.finds('GUID, not its name', searched, ['body', b'named'.hex()], guids[2] + '\n'),
              make.finds('count', searched, ['body', 'text:named', '--count'], '2\n'),
              make.finds('option in front', searched, ['--count', 'body', 'text:named'], '2\n'),
              make.finds('in a header', searched, ['header', in_header, '--sections'], guids[1] + ' FF\n'),
              make.refuses('header, not body', searched, ['body', in_header], 'Item not found'),
              make.refuses('body, not header', searched, ['header', b'called'.hex()], 'Item not found'),
              make.finds('header into body', searched, ['all', over_header], guids[2] + '\n'),
              make.refuses('header into body, body', searched, ['body', over_header], 'Item not found'),
              make.finds('across two sections', searched, ['body', crossing, '--sections'], guids[0] + ' 02\n'),
              make.finds('across two files', searched, ['body', b'BASE'.hex() + 'FF' * 8, '--sections'],
                         '00000000-0000-0000-0000-000000000000 FF\n'),
              # In the packed bytes of a section with children: the header of LZMA data
              make.finds('in packed data', searched, ['body', '5D0000', '--sections'], guids[0] + ' 02\n'),
              ('dump: item named find',
               [extract, searched, '-i', 'find', '-m', 'body', '-t', '19', '-o', called_find], True,
               {os.path.join(called_find, 'body.bin'): b'called find'}, None)]

    # A header that isn't one of UEFI PI is data of its file, here that of an ACPI table. The file is in no
    # section, only the volume around it
    table = mc.acpi_table(b'SSDT', b'FindTest', b'the data of the table')
    holder = '55555555-0000-0000-0000-000000000003'
    inner_volume = mc.volume([mc.ffs_file(holder, 0x01, table)], size=0x1000)
    tables = make.write('tables.bin', mc.volume([mc.ffs_file(guids[0], 0x0B, mc.section(0x17, inner_volume))]))
    in_header, over_header, found = b'FindTest'.hex(), table[32:40].hex(), holder + ' FF\n'
    cases += [make.finds('header that is data', tables, ['body', in_header, '--sections'], found),
              make.refuses('data, not header', tables, ['header', in_header], 'Item not found'),
              make.finds('from it into its data', tables, ['body', over_header, '--sections'], found)]

    # The search goes into what only the brute-force search finds, as the dump does
    hidden = make.write('hidden.bin', mc.bf_volume_in_unknown_section())
    inner = ['body', 'text:inner volume 2', '--sections']
    cases += [make.finds('no brute-force search', hidden, inner, '44444444-0000-0000-0000-000000000011 30\n'),
              make.finds('brute-force search', hidden, inner + ['--brute-force'],
                         '44444444-0000-0000-0000-000000000002 19\n')]
    return (cases + pattern_file_cases(make, typed) + search_dump_cases(make, read_bytes(typed))
            + refused_search_cases(make, typed))


def usage_cases(extract, image):
    """What UEFIExtract says about itself, and the call with nothing but an image: cases of cmd_cli"""
    def prints(pattern):
        return lambda printed, code: '' if re.match(pattern, printed) else 'printed %r' % printed[:40]
    # Only leaves of the tree have their data in the folder then
    volume = image + '.dump/0 8C8CE578-8A3D-4F1C-9935-896185C32DD3/'
    return ([('usage: ' + word, [extract, word], True, {}, prints(pattern))
             for word, pattern in (('-h', rb'UEFIExtract .*\s+Usage: '), ('--help', rb'UEFIExtract .*\s+Usage: '),
                                   ('-v', rb'\d+\.\d+\.\d+ '), ('--version', rb'\d+\.\d+\.\d+ '))]
            + [('usage: only an image', [extract, image], True,
                {image + '.report.txt': bool, volume + 'body.bin': None,
                 volume + '3 33333333-0000-0000-0000-000000000006/body.bin': bool}, None)])


def untried_words(usages, cases, builder_cases):
    """What the usage texts of UEFIExtract and UEFIBuild name and no case of cmd_cli does. A run that is refused
    says nothing about its words, only its exit code counts"""
    extract_tried, build_tried = set(), set()
    for _, command, succeeds, _, _ in cases:
        if succeeds is True:
            extract_tried |= usagewords.tried_extract(command[1:])
    for case in builder_cases:
        build_tried |= {pair for pair in usagewords.tried_build(case.words, case.code)
                        if not case.code or pair[0] == 'exit code'}
    # Nothing makes the memory run out without harm to the computer
    missing = {'UEFIExtract': usagewords.untried(usagewords.of_extract(usages[0]), extract_tried),
               'UEFIBuild': usagewords.untried(usagewords.of_build(usages[1]), build_tried, {('exit code', '7')})}
    return ['%s: %s' % (tool, word) for tool, words in missing.items() for word in words]


def cli_builds(chosen):
    """The builds whose tools are tried: the chosen ones, which have to be there, or those of root and meson that
    are"""
    names = (chosen or 'root,meson').split(',')
    absent = [name for name in names if not all(os.path.exists(console_tool(name, tool)) for tool in
                                                ('UEFIExtract', 'UEFIBuild'))]
    if absent and (chosen or absent == names):
        sys.exit('not built: %s (harness.py build --only %s)' % (', '.join(absent), ','.join(absent)))
    for name in absent:
        print('%s is not built, so its tools are not tried (harness.py build --only %s)' % (name, name))
    return [name for name in names if name not in absent]


def ended_well(code, message, succeeds):
    """Whether a run ended as its case wants it: with 0, or refused with a reason on stderr, which can have to hold
    a text. A signal or an exception that nobody caught is no refusal, though it prints something too"""
    if succeeds is True:
        return code == 0
    why = succeeds if isinstance(succeeds, str) else ''
    return 0 < code < FIRST_CRASH_CODE and bool(message) and why in message


def cmd_cli(a):
    """Runs UEFIExtract of each build where it must fail, and checks that each run fails with a message on stderr,
    so an error is never only an exit code. The input is an empty volume. Then dumps by section type must succeed
    and write the expected files, and searches must print what they found and nothing else. A dump of an image with
    Boot Guard keys must write them as PEM files. UEFIBuild has cases of its own."""
    import make_crafted
    ok, guid, usage_shown = True, '11111111-0000-0000-0000-000000000000', False
    dump_image, dumps = dump_by_type_image()
    keys_image, key_files = boot_guard_keys_image()
    for build in cli_builds(a.builds):
        extract, builder = [console_tool(build, name) for name in ('UEFIExtract', 'UEFIBuild')]
        work = os.path.join(BUILDS, 'cli-work', build)
        for protected in (os.path.join(work, 'ro'), os.path.join(work, 'builder', 'protected')):
            if os.path.isdir(protected):
                os.chmod(protected, 0o700)
        shutil.rmtree(work, ignore_errors=True)
        os.makedirs(os.path.join(work, 'ro'))
        image, ro_image = os.path.join(work, 'volume.bin'), os.path.join(work, 'ro', 'volume.bin')
        for path in (image, ro_image):
            with open(path, 'wb') as f:
                f.write(make_crafted.volume([]))
        os.chmod(os.path.join(work, 'ro'), 0o500)
        for name, data in (('unpacked.bin', make_crafted.volume([])), ('text.bin', b'text'), ('empty.bin', b'')):
            with open(os.path.join(work, name), 'wb') as f:
                f.write(data)
        os.mkdir(os.path.join(work, 'unpacked.bin.dump'))
        with open(os.path.join(work, 'unpacked.bin.dump', 'older.txt'), 'wb') as f:
            f.write(b'older')
        typed = os.path.join(work, 'typed.bin')
        with open(typed, 'wb') as f:
            f.write(dump_image)
        # A name is only text to the tools, whatever its letters are
        named = [os.path.join(work, name) for name in AWKWARD_NAMES]
        for path in named:
            shutil.copyfile(typed, path)
        cases = [('report', [extract, image, 'report'], True),
                 ('missing input', [extract, os.path.join(work, 'missing.bin')], False),
                 ('unknown mode', [extract, image, guid, '-m', 'foo'], False),
                 ('bad section type', [extract, image, guid, '-t', 'zz'], False),
                 ('section type of three digits', [extract, image, guid, '-t', '110'], 'invalid section type'),
                 ('section type with a letter behind', [extract, image, guid, '-t', '10h'],
                  'invalid section type'),
                 ('section type with a sign', [extract, image, guid, '-t', '-10'], 'invalid section type'),
                 ('mode as the section type', [extract, image, guid, '-t', 'body'], 'invalid section type'),
                 ('unpack: folder is there', [extract, os.path.join(work, 'unpacked.bin'), 'unpack'],
                  'already exists'),
                 ('unpack: no firmware', [extract, os.path.join(work, 'text.bin'), 'unpack'],
                  'No known firmware found'),
                 ('empty image', [extract, os.path.join(work, 'empty.bin'), 'report'], 'is empty'),
                 ('unpack: empty image', [extract, os.path.join(work, 'empty.bin'), 'unpack'], 'is empty'),
                 ('GUID not found', [extract, image, guid], False),
                 ('pattern not in item', [extract, typed, '33333333-0000-0000-0000-000000000001', '-p',
                                          b'packed data'.hex()], False),
                 ('pattern with bad digit', [extract, typed, '33333333-0000-0000-0000-000000000001', '-p', 'ZZ'],
                  False),
                 ('pattern of odd length', [extract, typed, '33333333-0000-0000-0000-000000000001', '-p', 'ABC'],
                  False),
                 ('pattern without item', [extract, typed, '33333333-0000-0000-0000-000000000001', '-p', 'AA',
                                           'BB'], False),
                 ('pattern without text', [extract, typed, '33333333-0000-0000-0000-000000000001', '-p', 'text:'],
                  False)]
        if os.name != 'nt':  # The mode of a folder protects nothing there
            cases.append(('read-only folder', [extract, ro_image, 'dump'], False))
            # What a closed output does, a full disk does too
            closed = ['sh', '-c', 'exec "$0" "$@" >&-', extract, typed, 'find']
            patterns = os.path.join(work, 'closed-patterns.txt')
            with open(patterns, 'w') as f:
                f.write('body list text:file\n')
            cases += [('find: closed output', closed + ['body', 'text:file'], 'cannot write all results'),
                      ('find: closed output, patterns', closed + ['file', patterns], 'cannot write all results')]
        cases = [c + ({}, None) for c in cases]
        for n, path in enumerate(named, 1):
            is_report = {path + '.report.txt': lambda data: b'33333333-0000-0000-0000-000000000002' in data}
            _, scope, pattern, expected = section_searches()[0]
            cases += [('report: awkward name %d' % n, [extract, path, 'report'], True, is_report, None),
                      ('find: awkward name %d' % n, [extract, path, 'find', scope, pattern, '--sections'], True,
                       {}, expected)]
        for n, (name, item, mode, stype, files, pattern) in enumerate(dumps):
            out = os.path.join(work, 'typed-%d' % n)
            cases.append((name, [extract, typed, item, '-o', out, '-m', mode] + (['-t', stype] if stype else [])
                          + (['-p', pattern] if pattern else []),
                          True, dict((os.path.join(out, f), data) for f, data in files.items()), None))
        # A relative output folder is relative to the working directory, which the cases run in
        name, item, mode, stype, files, _ = dumps[0]
        relative = dict((os.path.join(work, 'typed-relative', f), data) for f, data in files.items())
        cases.append(('dump: relative -o', [extract, typed, item, '-o', 'typed-relative', '-m', mode, '-t', stype],
                      True, relative, None))
        keyed = os.path.join(work, 'keys.bin')
        with open(keyed, 'wb') as f:
            f.write(keys_image)
        cases.append(('dump: Boot Guard keys', [extract, keyed, 'dump'], True,
                      dict((os.path.join(keyed + '.dump', f), check) for f, check in key_files.items()), None))
        shutil.copyfile(typed, os.path.join(work, 'only an image.bin'))
        cases += (usage_cases(extract, os.path.join(work, 'only an image.bin'))
                  + volume_dump_cases(extract, work) + search_cases(extract, work, typed)
                  + long_name_cases(extract, work, dump_image) + utef_cases(extract, work, typed, dump_image)
                  + [many_names_case(extract, work)])
        try:
            for name, cmd, succeeds, files, stdout in cases:
                r = subprocess.run(cmd, cwd=work, capture_output=True, timeout=120)
                printed, reason = (b.decode(errors='replace').replace('\r\n', '\n') for b in (r.stdout, r.stderr))
                message = reason.strip().split('\n')[-1] if reason.strip() else ''
                good = ended_well(r.returncode, message, succeeds)
                wrong = []
                for path, data in sorted(files.items()):
                    found = read_bytes(path) if os.path.exists(path) else None
                    if (found != data) if not callable(data) else (found is None or not data(found)):
                        wrong.append('%s %s' % (os.path.basename(path), 'missing' if found is None else
                                                'unexpected' if data is None else 'differs'))
                if wrong:
                    good, message = False, ', '.join(wrong)
                # What other programs read is checked as it is, with its line ends
                wrong = stdout(r.stdout, r.returncode) if callable(stdout) else (
                    'printed %r' % printed if stdout is not None and printed != stdout else '')
                if wrong:
                    good, message = False, wrong
                ok = ok and good
                print('%-6s %-26s %-6s exit %-3d %s' % (build, name, 'ok' if good else 'FAILED', r.returncode,
                                                         message[:80]))
            # A dump of chosen items must not leave the folders of items it skipped
            empty = [os.path.relpath(root, work) for root, dirs, files in os.walk(work) if not dirs and not files]
            ok = ok and not empty
            print('%-6s %-26s %-6s %s' % (build, 'no empty dump folders', 'FAILED' if empty else 'ok',
                                         ', '.join(empty)[:80]))
        finally:
            os.chmod(os.path.join(work, 'ro'), 0o700)
        runs = itertools.chain(buildertool.check(builder, extract, os.path.join(work, 'builder')),
                               buildertool.check_examples(builder, os.path.join(work, 'examples')))
        for name, code, wrong in runs:
            ok = ok and not wrong
            print('%-6s %-26s %-6s exit %-3d %s' % (build, 'build: ' + name, 'FAILED' if wrong else 'ok', code,
                                                     ', '.join(wrong)[:80]))
        if not usage_shown:
            # What the tools accept and return, to read whenever a change touches either
            usages = []
            for words in ([extract], [builder, '--help']):
                r = subprocess.run(words, capture_output=True, text=True, errors='replace', timeout=60)
                usages.append(r.stdout + r.stderr)
                print('\n' + usages[-1].strip() + '\n')
            usage_shown = True
            untried = untried_words(usages, cases, buildertool.cases(work))
            ok = ok and not untried
            print('%-6s %-26s %-6s %s' % (build, 'all words of the usage', 'FAILED' if untried else 'ok',
                                         ', '.join(untried)))
    sys.exit(0 if ok else 1)


def cmd_lint(a):
    found, hints = lint.text_findings(REPO, a.base, a.shape), []
    if found:
        print('\n'.join(found))
        if not a.all:
            print('lint: %d findings. Fix them and run lint again: clang-format and clang-tidy come after them '
                  '(or now, with --all)' % len(found))
            sys.exit(1)
    quick, found = len(found), lint.layout_findings(REPO, a.base)
    added = lint.added_numbers(REPO, a.base)
    if a.shape and added:
        builds = [os.path.join(BUILDS, name) for name in shape.BUILD_NAMES.split(',')]
        tidy, hints = shape.tidy_findings(REPO, builds, added)
        found += tidy
    for line in hints + found:
        print(line)
    print('lint: %d findings' % (quick + len(found)))
    sys.exit(1 if quick or found else 0)


def platforms_config():
    """(the config that UEFITOOL_PLATFORMS names, its path), or (None, None) without one"""
    path = os.environ.get('UEFITOOL_PLATFORMS')
    if not path:
        return None, None
    try:
        return platforms.load_config(path, platforms.JOBS), path
    except (OSError, ValueError, platforms.ConfigError) as error:
        sys.exit('platforms: %s: %s' % (path, error))


def cmd_platforms(a):
    """Runs CI's jobs on the machines of the config that UEFITOOL_PLATFORMS names, for HEAD or the working tree"""
    workflow = os.path.join(REPO, '.github', 'workflows', 'main.yml')
    if a.fingerprints or a.tree:
        # A job's copy is brought up to date in the commit that changes the job, so before there is one
        text = read_text(workflow) if os.path.exists(workflow) else None
    else:
        shown = run(['git', '-C', REPO, 'show', 'HEAD:.github/workflows/main.yml'])
        text = None if shown.returncode else shown.stdout
    if text is None:
        sys.exit('platforms: there is no .github/workflows/main.yml')
    blocks = platforms.job_blocks(text)
    if a.fingerprints:
        for key, block in blocks.items():
            print(key, platforms.fingerprint(block))
        return
    keys = a.only.split(',') if a.only else None
    unknown = [key for key in keys or [] if key not in platforms.JOBS and key not in blocks]
    if unknown:
        sys.exit('platforms: no such job: ' + ', '.join(unknown))
    config, path = platforms_config()
    head = run(['git', '-C', REPO, 'log', '-1', '--format=%h %s']).stdout.strip()
    dirty = run(['git', '-C', REPO, 'status', '--porcelain']).stdout.strip()
    what = ' (uncommitted changes left out)' if dirty else ''
    if a.tree:
        what = ' with the changes of the working tree'
    print('platforms at %s%s' % (head, what))
    if config is None:
        print('UEFITOOL_PLATFORMS names no config, so every job is skipped: references/setup.md says how to '
              'write one')
    out = os.path.join(BUILDS, 'platforms', head.split()[0] + ('-tree' if a.tree else ''))
    try:
        with platforms.only_run(path):
            results = platforms.run_jobs(REPO, keys, config, out, platforms.JOBS, text,
                                         lambda r: print(platforms.result_line(r), flush=True), a.parallel,
                                         platforms.working_tree(REPO) if a.tree else None)
    except platforms.ConfigError as error:
        sys.exit('platforms: %s: %s' % (path, error))
    print('platforms: ' + platforms.summary(results))
    if all(r.status == 'skipped' for r in results):
        print('no job ran, so nothing was checked')
        sys.exit(1)
    sys.exit(platforms.exit_status(results))


def folder_sources(repo, folder):
    """The sources of a folder of common/ and of the folders in it, their tests left out"""
    out = []
    for path, _, files in os.walk(os.path.join(repo, 'common', folder)):
        out += [os.path.relpath(os.path.join(path, f), repo) for f in files
                if f.endswith('.cpp') and not f.endswith('_tests.cpp')]
    return sorted(out)


def format_sources():
    """The parsers of the formats with folders of their own, their tests left out"""
    return folder_sources(REPO, 'formats')


# The parser's own sources in common/, besides the format folders. The brute-force search is apart, as only
# brute-force mode runs it
PARSER_SOURCES = ('addresses.cpp', 'ffsparser.cpp', 'nvramparser.cpp', 'parsercontext.cpp', 'protectedranges.cpp',
                  'rawarea.cpp')
BRUTE_FORCE_SOURCE = 'common/bruteforce.cpp'


def parser_sources(repo=REPO):
    """The sources that parse: the parser's own in common/, the brute-force search and the format folders. A listed
    file that is gone stops it, as it would drop out of every report without a word"""
    own = [os.path.join('common', f) for f in PARSER_SOURCES] + [BRUTE_FORCE_SOURCE]
    missing = [f for f in own if not os.path.exists(os.path.join(repo, f))]
    if missing:
        sys.exit('parser sources not found, update PARSER_SOURCES: ' + ', '.join(missing))
    return sorted(own) + folder_sources(repo, 'formats')


def cmd_coverage(a):
    bdir = os.path.join(BUILDS, 'cov')
    binary = os.path.join(bdir, 'uefitool_snapshot')
    if not os.path.exists(binary):
        sys.exit('no %s, run harness.py build --only cov first' % binary)
    profdata, cov = coverage.llvm_tool(bdir, 'llvm-profdata'), coverage.llvm_tool(bdir, 'llvm-cov')
    sets = a.sets.split(',')
    if a.only_in and a.only_in not in sets:
        sets.append(a.only_in)
    merged = {}
    for s in sets:
        slow = coverage.profile_set(binary, set_images(s), os.path.join(a.out, s), a.jobs,
                                    options=['--brute-force'] if a.brute_force else [])
        merged[s] = os.path.join(a.out, s + '.profdata')
        coverage.merge(profdata, os.path.join(a.out, s), merged[s])
        print('%-11s profiled%s' % (s, ', timed out: ' + ', '.join(slow) if slow else ''))
    sources = a.sources or [s for s in parser_sources() if a.brute_force or s != BRUTE_FORCE_SOURCE]
    report = []
    for src in sources:
        path = os.path.join(REPO, src)
        if a.only_in:
            counts = coverage.line_counts(coverage.show(cov, binary, merged[a.only_in], path))
            others = [coverage.line_counts(coverage.show(cov, binary, merged[s], path))
                      for s in sets if s != a.only_in]
            lines, n = coverage.only_report(src, counts, others)
            print('%-28s %5d lines only %s reaches' % (src, n, a.only_in))
        else:
            # One merged profile of every set: a line counts as reached when any image reaches it
            both = os.path.join(a.out, 'all.profdata')
            subprocess.run([profdata, 'merge', '-sparse', '-o', both] + [merged[s] for s in sets], check=True)
            counts = coverage.line_counts(coverage.show(cov, binary, both, path))
            lines, total, texts = coverage.gaps_report(src, counts)
            print('%-28s %5d unreached lines, %4d build texts' % (src, total, texts))
        report += lines
    name = 'only-%s.txt' % a.only_in if a.only_in else 'gaps.txt'
    with open(os.path.join(a.out, name), 'w') as f:
        f.write('\n'.join(report) + '\n')
    print('report: ' + os.path.join(a.out, name))


def distill_sources(repo):
    """The sources whose branches count: the parsers and the rest of common/, the formats and our own
    compression code"""
    out = [os.path.join(repo, 'common', n) for n in sorted(os.listdir(os.path.join(repo, 'common')))]
    own = folder_sources(repo, 'formats') + folder_sources(repo, 'compression')
    return [p for p in out if p.endswith('.cpp')] + [os.path.join(repo, s) for s in own]


def distill_features(names, paths, a, table):
    """Each image's features as a mask of table: the branch directions it takes in normal and in brute-force
    parsing, and the tree shapes of its two baselines; and the seconds its profiled runs took"""
    bdir = os.path.join(BUILDS, 'cov')
    binary = os.path.join(bdir, 'uefitool_snapshot')
    if not os.path.exists(binary):
        sys.exit('no %s, run harness.py build --only cov first' % binary)
    profdata, cov = coverage.llvm_tool(bdir, 'llvm-profdata'), coverage.llvm_tool(bdir, 'llvm-cov')
    sources = distill_sources(REPO)
    masks, seconds = dict.fromkeys(names, 0), dict.fromkeys(names, 0.0)
    for prefix, options, backend in (('', [], 'qt'), ('bf:', ['--brute-force'], 'bruteforce-nonqt')):
        missing = [n for n in names if not os.path.exists(os.path.join(CORPUS, 'snapshots', backend,
                                                                       n + '.snap.gz'))]
        if missing:
            sys.exit('no %s baseline for %s: record it first' % (backend, ', '.join(missing[:5])))
        started = time.time()
        runs = distill.profile(binary, [paths[n] for n in names], os.path.join(a.work, prefix or 'normal'),
                               a.jobs, options)

        unread = []

        def one(name):
            raw, took = runs[paths[name]]
            branches = distill.profile_branches(profdata, cov, binary, raw, sources, REPO, prefix)
            if branches is None:
                unread.append(name)
                branches = set()
            tree = distill.tree_features(snapread.read(os.path.join(CORPUS, 'snapshots', backend,
                                                                    name + '.snap.gz')), prefix)
            return name, took, branches | tree

        with ThreadPoolExecutor(a.jobs) as pool:
            for name, took, features in pool.map(one, names):
                masks[name] |= table.mask(features)
                seconds[name] += took
        print('%-12s %d images in %.0f s' % (prefix or 'normal', len(names), time.time() - started), flush=True)
        if unread:
            print('%-12s %d images without a profile that can be read: %s'
                  % (prefix or 'normal', len(unread), ', '.join(sorted(unread))))
        if unread and len(unread) == len(names):
            sys.exit('no profile can be read. After an update of LLVM: harness.py build --only cov --clean')
    return masks, seconds


def check_seconds(names):
    """Each image's parse time, added up over the corpus backends that a check left results of, which can be
    different checks. None without any, or when one of them didn't take the whole corpus"""
    totals, complete = dict.fromkeys(names, 0.0), False
    for backend in SETS['corpus'][1]:
        results = os.path.join(BUILDS, 'check-work', 'corpus-' + backend, 'results.json')
        if not os.path.exists(results):
            continue
        with open(results) as f:
            times = {r['name']: r.get('seconds', 0.0) for r in json.load(f)}
        if not all(n in times for n in names):
            return None
        for n in names:
            totals[n] += times[n]
        complete = True
    return totals if complete else None


def cmd_distill(a):
    require_current((), a.as_built, kinds=('cov',))
    paths = {os.path.basename(p): p for p in set_images('corpus')}
    table = distill.Features()
    quick = distill.load(CORPUS)
    if a.add:
        if quick is None:
            sys.exit('no quick set yet: run harness.py distill without --add first')
        unknown = [n for n in a.add if n not in paths]
        if unknown:
            sys.exit('not in the corpus: ' + ', '.join(unknown))
        picked = [n for n in quick['images'] if n in paths and n not in a.add]
        masks, _ = distill_features(picked + list(a.add), paths, a, table)
        quick_mask = 0
        for n in picked:
            quick_mask |= masks[n]
        decisions = distill.new_features_in_turn({n: masks[n] for n in a.add}, quick_mask, table)
        for n in a.add:
            if decisions[n]:
                quick['images'] = sorted(set(quick['images']) | {n})
                print('quick set: %s, it reaches what the set doesn\'t, such as %s' % (n, '; '.join(decisions[n])))
            else:
                print('full corpus only: %s, the quick set reaches everything it does' % n)
        quick['known'] = sorted(set(quick['known']) | set(a.add))
        distill.save(CORPUS, quick)
        return
    names = sorted(paths)
    # Asked before the hours of profiling, in which the checkout can move on
    head = run(['git', '-C', REPO, 'rev-parse', 'HEAD']).stdout.strip()
    masks, profiled = distill_features(names, paths, a, table)
    weights = check_seconds(names)
    weight_name = 'the last check\'s parse times'
    if weights is None:
        weights, weight_name = profiled, 'profiled parse times'
    chosen = distill.cover(masks, weights)
    total = sum(weights.values()) or 1.0
    share = sum(weights[n] for n in chosen) / total
    distill.save(CORPUS, {'commit': head, 'made': time.strftime('%Y-%m-%d'), 'images': sorted(chosen),
                          'known': names, 'features': len(table.names), 'share': round(share, 4)})
    print('quick set: %d of %d images, %d features, %.1f%% of the corpus time by %s; written to %s'
          % (len(chosen), len(names), len(table.names), 100 * share, weight_name,
             os.path.join(CORPUS, distill.QUICK_SET)))


def test_classes(text):
    """The names of a test file's classes that have tests, their own or those of a class they are made from. None
    when running the file with a name of a class would run nothing"""
    try:
        tree = ast.parse(text)
    except SyntaxError:
        return None
    found = []
    for node in tree.body:
        if not isinstance(node, ast.ClassDef):
            continue
        own = any(isinstance(part, ast.FunctionDef) and part.name.startswith('test') for part in node.body)
        if own or any(isinstance(base, ast.Name) and base.id in found for base in node.bases):
            found.append(node.name)
    return found if 'unittest.main()' in text and found else None


# Lines that unittest prints with -v, which alone names the reason of a skipped test
SKIPPED_TEST = re.compile(r"""\bskipped ('.*'|".*")$""", re.M)
PASSED_TEST = re.compile(r'^.* \.\.\. ok\n', re.M)


def run_tests(folder, jobs):
    """Runs the test classes of a folder, so many at the same time. (how many tests ran, (class, output) of each
    that failed, how many were skipped by the reason). A file without a class to run fails too, so that no test is
    left out unseen"""
    work, failed, count, skipped = [], [], 0, collections.Counter()
    for name in sorted(f for f in os.listdir(folder) if re.match(r'test_.*\.py$', f)):
        classes = test_classes(read_text(os.path.join(folder, name)))
        if classes is None:
            failed.append((name, 'no class with tests in it can be run by its name\n'))
        work += [(name, one) for one in classes or []]
    with ThreadPoolExecutor(jobs) as pool:
        runs = pool.map(lambda job: run([sys.executable, '-I', '-B', os.path.join(folder, job[0]), '-v', job[1]]),
                        work)
        for job, r in zip(work, runs):
            ran = re.search(r'^Ran (\d+) test', r.stderr, re.M)
            count += int(ran.group(1)) if ran else 0
            skipped.update(ast.literal_eval(reason) for reason in SKIPPED_TEST.findall(r.stderr))
            if r.returncode or not ran:
                failed.append((' '.join(job), PASSED_TEST.sub('', r.stderr)))
    return count, failed, skipped


def cmd_selftest(a):
    skills, bad = os.path.join(REPO, '.claude', 'skills'), 0
    for skill in sorted(os.listdir(skills)):
        tests = os.path.join(skills, skill, 'tests')
        if not os.path.isdir(tests):
            continue
        count, failed, skipped = run_tests(tests, a.jobs)
        left_out = ', %d skipped: %s' % (sum(skipped.values()), ', '.join(sorted(skipped))) if skipped else ''
        print('%-18s Ran %d tests %s%s' % (skill, count, 'FAILED' if failed else 'OK', left_out), flush=True)
        for name, output in failed:
            print('== %s\n%s' % (name, output))
        bad += bool(failed)
    sys.exit(1 if bad else 0)


# Vendored code and what Qt generates are left out, the analyzer looks at the project's own sources only
VENDORED = re.compile(r'/common/third-party/|/QHexView/|/autogen/|'
                      r'moc_|qrc_|ui_')


def analyze_one(job):
    """The warnings for a file, and the file itself if the compiler fails on it"""
    directory, path, cmd = job
    r = run(cmd, cwd=directory)
    warnings = [l for l in r.stderr.splitlines() if 'warning:' in l and not VENDORED.search(l)]
    return warnings, path if r.returncode else None


# codespell over the project's own files. The ignored words are names, not typos: TE images, the FPT, SEH,
# AMD's ABL, C's inout, and Qt's indexIn
SPELL_SKIP = ('./.git,./common/third-party,./UEFITool/QHexView,'
              './tests/third_party,*.ui,*.csv,*.ts,*.qrc,*.icns,*.ico,*.png,*.bin')
SPELL_IGNORE = 'te,fpt,seh,abl,inout,indexin'


def spell_check():
    if not shutil.which('codespell'):
        print('codespell is not installed, spelling not checked')
        return
    r = run(['codespell', '-q', '3', '--skip', SPELL_SKIP, '-L', SPELL_IGNORE, '.'], cwd=REPO)
    found = r.stdout.strip().splitlines()
    for line in found:
        print(line)
    print('codespell: %d possible typos' % len(found))


def cmd_analyze(a):
    if 'spell' in a.only.split(','):
        spell_check()
    if 'clang' not in a.only.split(','):
        return
    db_path = os.path.join(BUILDS, 'root', 'compile_commands.json')
    if not os.path.exists(db_path):
        sys.exit('no %s, run harness.py build --only root first' % db_path)
    jobs, seen = [], set()
    for e in json.load(open(db_path)):
        path = os.path.abspath(os.path.join(e['directory'], e['file']))
        if VENDORED.search(path) or path in seen or not path.endswith('.cpp'):
            continue
        seen.add(path)
        args = shlex.split(e['command']) if 'command' in e else e['arguments']
        # The compiler with the includes, defines and standard of the build, analyzing instead of compiling
        keep, i = [], 1
        while i < len(args):
            if args[i] in ('-isystem', '-iframework', '-F') and i + 1 < len(args):
                keep += args[i:i + 2]
                i += 1
            elif args[i].startswith(('-I', '-D', '-std', '-F', '-isystem', '-iframework')):
                keep.append(args[i])
            i += 1
        jobs.append((e['directory'], path, [args[0], '--analyze', '-Xanalyzer', '-analyzer-output=text']
                     + keep + [path, '-o', os.devnull]))
    warnings, failed = [], []
    with ThreadPoolExecutor(a.jobs) as pool:
        for found, path in pool.map(analyze_one, jobs):
            warnings += [w.replace(REPO + '/', '') for w in found]
            failed += [os.path.relpath(path, REPO)] if path else []
    for w in sorted(set(warnings)):
        print(w)
    print('analyzed %d files, %d warnings' % (len(jobs) - len(failed), len(set(warnings))))
    if failed:
        sys.exit('the compiler failed on %d files: %s' % (len(failed), ', '.join(sorted(failed)[:5])))


def repeated_options(parser, arguments):
    """The options given more than once although only the last one counts, which argparse takes without a word"""
    commands = next(a for a in parser._actions if isinstance(a, argparse._SubParsersAction)).choices
    command = commands[arguments[0]]
    single = {name for action in command._actions if isinstance(action, argparse._StoreAction)
              for name in action.option_strings}
    own = arguments[:arguments.index('--')] if '--' in arguments else arguments
    counts = collections.Counter(word.split('=', 1)[0] for word in own)
    return sorted(name for name in single if counts[name] > 1)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    again_help = 'run also what passed before on the same sources and baselines'
    s = sub.add_parser('build'); s.add_argument('--only', default='plain,qt,san', help='builds, or all')
    s.add_argument('--jobs', default=os.cpu_count() or 4)
    s.add_argument('--clean', action='store_true', help='compile everything again, to see all warnings')
    s = sub.add_parser('check'); s.add_argument('--sets', default='corpus,crafted,fuzzregress')
    s.add_argument('--backends', help='only these backends of each set')
    s.add_argument('--work', default=os.path.join(BUILDS, 'check-work'))
    s.add_argument('--jobs', default=max(1, (os.cpu_count() or 4) // 3), help='per set and backend')
    s.add_argument('--parallel', type=int, default=3); s.add_argument('--show', type=int, default=10)
    s.add_argument('--quick', action='store_true', help='take only the quick set of the corpus (distill)')
    s.add_argument('--names', nargs='+', metavar='NAME', help='only these images, of whatever set')
    s.add_argument('--filter', metavar='REGEX', help='only the images whose names match')
    s.add_argument('--holds', metavar='REGEX',
                   help='only the images with such a line in a baseline of these backends')
    s.add_argument('--strict', action='store_true', help='fail when any image changed, is new or failed')
    s.add_argument('--again', action='store_true', help=again_help)
    s.add_argument('--as-built', action='store_true', help='also with a build of other sources, and without lint')
    for command in ('rebuild-check', 'replace-check', 'tasks-check', 'layout-check'):
        s = sub.add_parser(command); s.add_argument('names', nargs='*')
        s.add_argument('--sets', default='corpus,crafted,fuzzregress'); s.add_argument('--filter', metavar='REGEX')
        s.add_argument('--only', default='plain', choices=('plain', 'qt', 'san', 'lebytes'),
                       help='the build to run')
        s.add_argument('--work', default=os.path.join(BUILDS, command.replace('check', 'work')))
        s.add_argument('--jobs', type=int, default=6); s.add_argument('--show', type=int, default=20)
        s.add_argument('--as-built', action='store_true')
        s.add_argument('--every', type=int, default=1, help='take only each Nth image of the corpus')
        if command != 'tasks-check':
            s.add_argument('--keep-logs', action='store_true', help='also those of images without findings')
        if command == 'tasks-check':
            s.set_defaults(sets='corpus')
            s.add_argument('--tasks', type=int, default=2,
                           help='how many tasks to do in each image, up to %d' % len(taskscheck.TASKS))
            s.add_argument('--task', action='append', choices=list(taskscheck.TASKS),
                           help='only this one, in each image it fits; can be given several times')
    s.add_argument('--steps', type=int, default=4,
                   help='how many changes to try in each image, up to %d' % LAYOUT_STEPS)
    s = sub.add_parser('extract-compare'); s.add_argument('dir', help='a folder that copy-programs made')
    s.add_argument('names', nargs='*'); s.add_argument('--filter', metavar='REGEX')
    s.add_argument('--sets', default='corpus,crafted,fuzzregress')
    s.add_argument('--every', type=int, default=40, help='take only each Nth image of the corpus')
    s.add_argument('--jobs', type=int, default=6); s.add_argument('--show', type=int, default=10)
    s.add_argument('--as-built', action='store_true')
    s = sub.add_parser('utef-check')
    s.add_argument('names', nargs='*'); s.add_argument('--filter', metavar='REGEX')
    s.add_argument('--sets', default='corpus,crafted,fuzzregress')
    s.add_argument('--every', type=int, default=40, help='take only each Nth image of the corpus')
    s.add_argument('--jobs', type=int, default=6); s.add_argument('--show', type=int, default=10)
    s.add_argument('--as-built', action='store_true')
    s = sub.add_parser('layout-compare'); s.add_argument('old'); s.add_argument('new')
    s.add_argument('--show', type=int, default=20)
    s = sub.add_parser('verify-check'); s.add_argument('names', nargs='*')
    s.add_argument('--sets', default='corpus,crafted,fuzzregress'); s.add_argument('--filter', metavar='REGEX')
    s.add_argument('--every', type=int, default=1, help='take only each Nth image of the corpus')
    s.add_argument('--jobs', type=int, default=8); s.add_argument('--show', type=int, default=20)
    s = sub.add_parser('elf-check'); s.add_argument('paths', nargs='*')
    s.add_argument('--only', default='plain', choices=('plain', 'qt', 'san', 'lebytes'), help='the build to run')
    s.add_argument('--as-built', action='store_true')
    s.add_argument('--jobs', type=int, default=8); s.add_argument('--show', type=int, default=20)
    s = sub.add_parser('vendor-check'); s.add_argument('names', nargs='*')
    s.add_argument('--sets', default='corpus'); s.add_argument('--filter', metavar='REGEX')
    s.add_argument('--every', type=int, default=1, help='take only each Nth image of the corpus')
    s.add_argument('--only', default='plain', choices=('plain', 'qt', 'san', 'lebytes'), help='the build to run')
    s.add_argument('--as-built', action='store_true')
    s.add_argument('--jobs', type=int, default=8); s.add_argument('--show', type=int, default=20)
    s = sub.add_parser('boot-test')
    s.add_argument('--only', default='plain', choices=('plain', 'qt', 'san', 'lebytes'), help='the build to run')
    s.add_argument('--as-built', action='store_true')
    s = sub.add_parser('snapshot-at'); s.add_argument('source'); s.add_argument('names', nargs='*')
    s.add_argument('--set', default='corpus', choices=sorted(SETS)); s.add_argument('--filter')
    s.add_argument('--work', default=os.path.join(BUILDS, 'check-work'))
    s.add_argument('--jobs', type=int, default=os.cpu_count()); s.add_argument('--show', type=int, default=10)
    s = sub.add_parser('compare'); s.add_argument('ref')
    s.add_argument('--modes', default='normal,brute', help='parse modes: normal, brute')
    s.add_argument('--expect', action='append', default=[], metavar="'REGEX=>REPLACEMENT'")
    s.add_argument('--set', default='corpus', choices=sorted(SETS)); s.add_argument('--filter')
    s.add_argument('--holds', metavar='REGEX',
                   help='only the images with a line REGEX matches in a baseline of these modes')
    s.add_argument('--again', action='store_true', help=again_help)
    s.add_argument('--work', default=os.path.join(BUILDS, 'check-work'))
    s.add_argument('--jobs', type=int, default=os.cpu_count()); s.add_argument('--show', type=int, default=10)
    s.add_argument('--as-built', action='store_true', help='also with a build of other sources')
    s = sub.add_parser('commit'); s.add_argument('message', help='file with the commit message')
    s.add_argument('files', nargs='*', help='only these changed files (default: all)')
    s.add_argument('--move', action='store_true', help='a commit that only moves code: lint --no-shape')
    s = sub.add_parser('land'); s.add_argument('--base', default='main', help='what the branch grew from')
    s.add_argument('--no-wasm', action='store_true', help='leave out the WebAssembly unit tests')
    s.add_argument('--again', action='store_true', help=again_help)
    s = sub.add_parser('mutate'); s.add_argument('file', nargs='?')
    s.add_argument('variants', nargs='*', metavar='OLD=>NEW')
    s.add_argument('--faults', metavar='JSON', help='a list of {"file", "old", "new", "name"} instead')
    s.add_argument('--test', metavar='NAME*', action='append', default=[],
                   help='only the unit tests with this whole name, where * stands for anything; can be given '
                   'several times')
    s.add_argument('--suites', metavar='NAME,NAME', help='only the tests of these suites, as for unit')
    s.add_argument('--jobs', type=int, default=1,
                   help='how many faults to try at once, each in a copy and a build of its own that are kept')
    s = sub.add_parser('time-compare'); s.add_argument('ref', nargs='?', help='git ref, or index')
    s.add_argument('--set', default='corpus', choices=sorted(SETS)); s.add_argument('--filter')
    s.add_argument('--largest', type=int, help='only the N largest images')
    s.add_argument('--runs', type=int, default=2)
    s.add_argument('--brute-force', action='store_true'); s.add_argument('--show', type=int, default=10)
    s.add_argument('--jobs', type=int, default=os.cpu_count())
    s = sub.add_parser('worst-case'); s.add_argument('regex', nargs='?')
    s.add_argument('--brute-force', action='store_true', help='every case in brute-force mode, not only bf-*')
    s = sub.add_parser('time'); s.add_argument('--set', default='corpus', choices=sorted(SETS))
    s.add_argument('--backend', default='qt'); s.add_argument('--runs', type=int, default=2)
    s.add_argument('--work', default=os.path.join(BUILDS, 'time-work')); s.add_argument('--jobs', default=4)
    s = sub.add_parser('changes'); s.add_argument('workdir')
    s.add_argument('--expect', action='append', default=[], metavar="'REGEX=>REPLACEMENT'")
    s.add_argument('--added', action='append', default=[], metavar='REGEX')
    s.add_argument('--removed', action='append', default=[], metavar='REGEX')
    s.add_argument('--moved', action='store_true',
                   help='leave out the lines of items that only have another path, and show what is left')
    s.add_argument('--show', type=int, default=20); s.add_argument('--against', choices=sorted(BACKENDS))
    s.add_argument('--superset', action='store_true', help='list the baseline lines each new snapshot lacks')
    s.add_argument('--section', help='list the snapshots whose other sections changed')
    s = sub.add_parser('kinds'); s.add_argument('workdir'); s.add_argument('--show', type=int, default=60)
    s.add_argument('--against', choices=sorted(BACKENDS))
    s = sub.add_parser('review'); s.add_argument('folder'); s.add_argument('--show', type=int, default=6)
    s.add_argument('--marks', action='store_true', help='coverage marks that changed, by kind of item')
    s = sub.add_parser('unrecorded'); s.add_argument('--sets', default='corpus')
    s.add_argument('--backend', default='qt'); s.add_argument('--jobs', type=int, default=os.cpu_count())
    s = sub.add_parser('parents'); s.add_argument('workdir')
    s.add_argument('type', nargs='?', metavar='TYPE_REGEX')
    s.add_argument('--offsets', action='store_true', help='count by the offset in the parent too')
    s.add_argument('--show', type=int, default=60); s.add_argument('--against', choices=sorted(BACKENDS))
    s = sub.add_parser('tally'); s.add_argument('workdir'); s.add_argument('regex')
    s.add_argument('--removed', action='store_true'); s.add_argument('--show', type=int, default=60)
    s.add_argument('--against', choices=sorted(BACKENDS))
    s = sub.add_parser('itemdiff'); s.add_argument('workdir'); s.add_argument('--show', type=int, default=10)
    s.add_argument('--addresses', action='store_true', help='list the items whose address lines changed')
    s.add_argument('--against', choices=sorted(BACKENDS))
    s = sub.add_parser('tree'); s.add_argument('snap'); s.add_argument('--depth', type=int)
    s.add_argument('--grep'); s.add_argument('--backend', default='qt', choices=sorted(BACKENDS))
    s = sub.add_parser('item-at'); s.add_argument('snap'); s.add_argument('offsets', nargs='+')
    s.add_argument('--backend', default='qt', choices=sorted(BACKENDS))
    s = sub.add_parser('messages'); s.add_argument('regex'); s.add_argument('--sets', default='corpus')
    s.add_argument('--group', default='image'); s.add_argument('--show', type=int, default=30)
    s.add_argument('--jobs', type=int, default=os.cpu_count())
    s.add_argument('--backend', default='qt', choices=sorted(BACKENDS))
    s = sub.add_parser('reach'); s.add_argument('patterns', nargs='+', metavar='REGEX')
    s.add_argument('--sets', default='corpus,crafted,fuzzregress'); s.add_argument('--show', type=int, default=5)
    s.add_argument('--jobs', type=int, default=os.cpu_count())
    s.add_argument('--backend', default='qt', choices=sorted(BACKENDS))
    s = sub.add_parser('query'); s.add_argument('expr'); s.add_argument('--sets', default='corpus')
    s.add_argument('--show', type=int, default=50); s.add_argument('--jobs', type=int, default=os.cpu_count())
    s.add_argument('--backend', default='qt', choices=sorted(BACKENDS))
    s.add_argument('--group', metavar='FIELD,FIELD', help='count the values of these fields instead')
    s = sub.add_parser('bf-work'); s.add_argument('--sets', default='corpus,crafted')
    s.add_argument('--factor', type=int, default=64, help="BRUTE_FORCE_WORK_FACTOR in bruteforce.cpp")
    s.add_argument('--jobs', type=int, default=os.cpu_count())
    s = sub.add_parser('survey'); s.add_argument('expr', help='a query expression, as for query')
    s.add_argument('--before', type=int, default=16); s.add_argument('--after', type=int, default=16)
    s.add_argument('--sets', default='corpus'); s.add_argument('--backend', default='qt')
    s.add_argument('--show', type=int, default=20); s.add_argument('--jobs', type=int, default=os.cpu_count())
    s = sub.add_parser('body'); s.add_argument('image'); s.add_argument('path', help='tree path, as 0.2.11')
    s.add_argument('-o', dest='out', required=True); s.add_argument('--brute-force', action='store_true')
    s.add_argument('--part', default='body', choices=('header', 'body', 'whole'))
    s = sub.add_parser('find-bytes'); s.add_argument('patterns', nargs='+', metavar='HEX')
    s.add_argument('--sets', default='corpus'); s.add_argument('--reversed', action='store_true')
    s.add_argument('--decompressed', action='store_true', help='also search the uncompressed data of every item, '
                   'parsing each image with the plain build instead of reading its baseline')
    s.add_argument('--brute-force', action='store_true', help='with --decompressed, parse in brute-force mode')
    s.add_argument('--jobs', type=int, default=os.cpu_count())
    s = sub.add_parser('record'); s.add_argument('--set', default='corpus', choices=sorted(SETS))
    s.add_argument('--backends'); s.add_argument('--from-work')
    s.add_argument('--from-check', nargs='?', const=os.path.join(BUILDS, 'check-work'), metavar='DIR',
                   help='every set and backend in which the last check changed images, each from its own folder')
    s.add_argument('--all', action='store_true', help='every image of the set, for a new backend')
    s.add_argument('--work', default=os.path.join(BUILDS, 'record-work')); s.add_argument('names', nargs='*')
    s.add_argument('--as-built', action='store_true', help='also with a build of other sources')
    s = sub.add_parser('copy-programs'); s.add_argument('dir', help='a new folder')
    s.add_argument('--only', default='plain,qt,root')
    s = sub.add_parser('ctest'); s.add_argument('--only', default='plain,qt,san')
    s.add_argument('--no-build', action='store_true', help='run the suites as built, without building first')
    s.add_argument('--full', action='store_true', help='every corpus test too, the sanitizer ones included: '
                   'before a branch lands')
    s.add_argument('--work', default=os.path.join(BUILDS, 'check-work'), help="the check's work dirs")
    s.add_argument('--again', action='store_true', help=again_help)
    s = sub.add_parser('unit'); s.add_argument('--only', default='plain')
    s.add_argument('--all', action='store_true', help='in all builds: ' + ALL_UNIT_BUILDS)
    s.add_argument('--as-built', action='store_true', help='run the tests as built, without building first')
    s.add_argument('--suites', metavar='NAME,NAME', help='only the tests of these suites; * stands for anything')
    s.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 4) // 2),
                   help='how many ranges of the tests to run at once')
    s.add_argument('args', nargs='*', help='doctest options, such as -tc="name*"')
    s = sub.add_parser('gui'); s.add_argument('images', nargs='*'); s.add_argument('--log')
    s = sub.add_parser('gui-probe'); s.add_argument('images', nargs='+')
    s.add_argument('--do', action='append', default=[], metavar='ACTION', help='trigger it, by object name')
    s.add_argument('--menus', action='store_true', help='the entries of the menus for an item of each type')
    s.add_argument('--out', default=os.path.join(BUILDS, 'gui-probe-out'), help='folder for pictures and settings')
    s.add_argument('--keep-settings', action='store_true', help='start with the settings of the last run')
    s.add_argument('--native', action='store_true',
                   help='in the look of this system. Its windows can blink on the screen')
    s.add_argument('--style', metavar='NAME', help='in this style of Qt, such as fusion or windows')
    s.add_argument('--screen', metavar='WIDTHxHEIGHT', help='on a screen of this size')
    s.add_argument('--timeout', type=int, default=300)
    s.add_argument('--as-built', action='store_true', help='also with a build of other sources')
    s = sub.add_parser('gui-check'); s.add_argument('names', nargs='*', help='scenarios, all by default')
    s.add_argument('--out', default=os.path.join(BUILDS, 'gui-check-out'), help='folder for what they leave')
    s.add_argument('--jobs', type=int, default=4)
    s.add_argument('--timeout', type=int, default=120, help='seconds for each scenario')
    s.add_argument('--as-built', action='store_true', help='also with a build of other sources')
    s = sub.add_parser('gui-gallery')
    s.add_argument('--only', metavar='TYPE', help='only the kinds of this type, such as Section')
    s.add_argument('--out', default=os.path.join(BUILDS, 'gui-gallery'), help='folder for the page')
    s.add_argument('--native', action='store_true',
                   help='in the look of this system. Hundreds of windows can blink on the screen, so ask the user')
    s.add_argument('--jobs', type=int, default=6)
    s.add_argument('--timeout', type=int, default=300, help='seconds for each image')
    s.add_argument('--as-built', action='store_true', help='also with a build of other sources')
    s = sub.add_parser('hunks'); s.add_argument('file')
    s = sub.add_parser('stage'); s.add_argument('file'); s.add_argument('numbers', nargs='*', type=int)
    s.add_argument('--func'); s.add_argument('--text'); s.add_argument('--not-text')
    s.add_argument('--count', type=int); s.add_argument('--from', dest='source')
    s = sub.add_parser('compile-staged'); s.add_argument('sources', nargs='*')
    s.add_argument('--builds', default='plain,qt')
    s = sub.add_parser('commit-plan'); s.add_argument('plan'); s.add_argument('--first', type=int, default=1)
    s.add_argument('--last', type=int)
    s.add_argument('--dry-run', action='store_true'); s.add_argument('--simulate', action='store_true')
    s.add_argument('--builds', default='plain,qt')
    s = sub.add_parser('audit'); s.add_argument('--sets', default='corpus,crafted')
    s.add_argument('--backends', default='qt,bruteforce-nonqt')
    s.add_argument('--out', default=os.path.join(BUILDS, 'audit'))
    s = sub.add_parser('lint'); s.add_argument('--base', default='HEAD')
    s.add_argument('--no-shape', dest='shape', action='store_false',
                   help='for a commit that only moves code: leave the rules for readable code out')
    s.add_argument('--all', action='store_true',
                   help='run clang-format and clang-tidy also when the quick rules find something')
    s = sub.add_parser('rewrap'); s.add_argument('files', nargs='+')
    s = sub.add_parser('format'); s.add_argument('--base', default='HEAD')
    s.add_argument('--check', action='store_true')
    s = sub.add_parser('same-code'); s.add_argument('ref'); s.add_argument('--file')
    s.add_argument('--as', dest='as_path', help='the repository path --file stands for')
    s = sub.add_parser('cli')
    s.add_argument('--builds', help='builds that have to be there; without it, those of root and meson that are')
    s = sub.add_parser('coverage'); s.add_argument('sources', nargs='*')
    s.add_argument('--sets', default='corpus,crafted,fuzzregress')
    s.add_argument('--only-in', choices=sorted(SETS), help='report what only this set reaches')
    s.add_argument('--out', default=os.path.join(BUILDS, 'cov-work'))
    s.add_argument('--jobs', type=int, default=os.cpu_count())
    s.add_argument('--brute-force', action='store_true', help='parse with the brute-force search on, and '
                   'report on its source too')
    s = sub.add_parser('distill'); s.add_argument('--add', nargs='+', metavar='NAME', help='new corpus images')
    s.add_argument('--work', default=os.path.join(BUILDS, 'distill'))
    s.add_argument('--as-built', action='store_true', help='also with a build of other sources')
    s.add_argument('--jobs', type=int, default=os.cpu_count())
    s = sub.add_parser('selftest')
    s.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 4) // 2),
                   help='how many classes of tests to run at once')
    s = sub.add_parser('platforms', help="run CI's jobs on local machines for HEAD")
    s.add_argument('--only', help='jobs, by their keys in main.yml')
    s.add_argument('--fingerprints', action='store_true',
                   help="print each CI job's fingerprint, for its copy in platforms.py")
    s.add_argument('--parallel', type=int, metavar='N',
                   help='so many machines at the same time, in place of one of each host')
    s.add_argument('--tree', action='store_true', help='the working tree as it is, in place of HEAD')
    s = sub.add_parser('analyze'); s.add_argument('--jobs', type=int, default=2)
    s.add_argument('--only', default='clang,spell')
    a = p.parse_args()
    repeated = repeated_options(p, sys.argv[1:])
    if repeated:
        sys.exit('given twice, and only the last one would count: ' + ', '.join(repeated))
    globals()['cmd_' + a.cmd.replace('-', '_')](a)


if __name__ == '__main__':
    main()
