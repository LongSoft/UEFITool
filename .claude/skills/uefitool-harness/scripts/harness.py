#!/usr/bin/env python3
"""UEFITool regression harness steps: build, check, review changes, record, run the suites, stage hunks.

Run with python3 -I from anywhere. The repo is the checkout this script is in; corpus ~/UEFITool-corpus,
builds ~/UEFITool-builds (UEFITOOL_CORPUS and UEFITOOL_BUILDS override them). CMake builds use Ninja when it
is on PATH, unless CMAKE_GENERATOR is set. Qt 5 is the first Qt 5 qmake among UEFITOOL_QMAKE5, qmake-qt5 and
qmake on PATH, and Homebrew's qt@5. The fuzz build uses CC and CXX, Homebrew's LLVM, or clang on PATH.
  build   [--only plain,qt,san,fuzz]       configure (first time) and build the test builds; also qt5 (tests
                                           with Qt 5), root (GUI and tools), gui-qt5 (GUI with qmake, Qt 5)
                                           and meson (the tools with Meson's extra warnings)
  check   [--sets corpus,crafted,fuzzregress] [--work DIR]   check every snapshot set against its baselines
  changes WORKDIR [--gold BACKEND]         summarise what changed in one check work dir (from check)
  record  --set SET --backends B,B [--from-work DIR | NAMES...]   record new baselines
  ctest   [--only plain,qt,san]            run the CTest suites
  stage   FILE HUNK [HUNK...]              stage only these hunks (1-based) of FILE's diff
  analyze [--jobs N]                       clang static analyzer on the project's own sources, with the compile
                                           commands of the root build (harness.py build --only root)
"""
import argparse, gzip, json, os, re, shlex, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HOME = os.path.expanduser('~')
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
CORPUS = os.environ.get('UEFITOOL_CORPUS', os.path.join(HOME, 'UEFITool-corpus'))
BUILDS = os.environ.get('UEFITOOL_BUILDS', os.path.join(HOME, 'UEFITool-builds'))
SNAPSHOTS_PY = os.path.join(REPO, 'tests', 'snapshot', 'snapshots.py')

# Build kind -> extra CMake options. Qt 6 is found the usual way, through CMAKE_PREFIX_PATH or PATH.
# The root build is the GUI and the command-line tools, built from the repo root for its compile commands.
BUILD_OPTIONS = {
    'root': ['-DCMAKE_EXPORT_COMPILE_COMMANDS=ON'],
    # Qt 5: its CTest checks the qt baselines, so Qt 5 and Qt 6 must parse the same
    'qt5': ['-DUEFITOOL_TESTS_USE_QT=ON', '-DUEFITOOL_TESTS_QT_MAJOR=5'],
    'plain': [],
    'qt': ['-DUEFITOOL_TESTS_USE_QT=ON'],
    'san': ['-DUEFITOOL_TESTS_SANITIZE=ON'],
    'fuzz': ['-DUEFITOOL_TESTS_FUZZ=ON', '-DUEFITOOL_TESTS_SANITIZE=ON'],
}
# Snapshot backend -> (build kind, tool)
BACKENDS = {
    'nonqt': ('plain', 'uefitool_snapshot'), 'qt': ('qt', 'uefitool_snapshot'),
    'treecheck-nonqt': ('plain', 'uefitool_treecheck'), 'treecheck-qt': ('qt', 'uefitool_treecheck'),
    'modeltest-qt': ('qt', 'uefitool_modeltest'),
}
# Snapshot set -> (corpus root, backends with baselines)
SETS = {
    'corpus': (CORPUS, ['nonqt', 'qt', 'treecheck-nonqt', 'treecheck-qt', 'modeltest-qt']),
    'crafted': (os.path.join(CORPUS, 'crafted'), ['nonqt', 'qt', 'modeltest-qt']),
    'fuzzregress': (os.path.join(CORPUS, 'fuzz-regressions'), ['treecheck-nonqt', 'treecheck-qt', 'modeltest-qt']),
}


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, errors='replace', **kw)


def tool_path(backend):
    kind, tool = BACKENDS[backend]
    return os.path.join(BUILDS, kind, tool)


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
def build_gui_qt5(bdir, jobs):
    qmake = qt5_qmake()
    if not qmake:
        sys.exit('gui-qt5: no Qt 5 qmake found; put one on PATH or set UEFITOOL_QMAKE5')
    os.makedirs(bdir, exist_ok=True)
    r = run([qmake, os.path.join(REPO, 'UEFITool', 'uefitool.pro')], cwd=bdir)
    if r.returncode == 0:
        r = run(['make', '-j', str(jobs)], cwd=bdir)
    return r


# The command-line tools with Meson, which switches on more warnings than the CMake builds
def build_meson(bdir, jobs):
    if not os.path.exists(os.path.join(bdir, 'meson-private')):
        r = run(['meson', 'setup', bdir, REPO])
        if r.returncode:
            return r
    return run(['meson', 'compile', '-C', bdir, '-j', str(jobs)])


# Build kinds that aren't CMake builds -> their build function
OTHER_BUILDS = {'gui-qt5': build_gui_qt5, 'meson': build_meson}


def cmd_build(a):
    for kind in a.only.split(','):
        bdir = os.path.join(BUILDS, kind)
        if kind in OTHER_BUILDS:
            r = OTHER_BUILDS[kind](bdir, a.jobs)
            problems = sorted({l for l in (r.stdout + r.stderr).splitlines() if 'error' in l or 'warning:' in l})
            print('%-7s %s' % (kind, 'ok' if r.returncode == 0 else 'FAILED'))
            for l in problems[:10]:
                print('   ', l[:200])
            continue
        if not os.path.exists(os.path.join(bdir, 'CMakeCache.txt')):
            source = [REPO] if kind == 'root' else [os.path.join(REPO, 'tests'), '-DUEFITOOL_CORPUS=' + CORPUS]
            r = run(['cmake'] + generator() + ['-S'] + source + ['-B', bdir, '-DCMAKE_BUILD_TYPE=RelWithDebInfo']
                    + BUILD_OPTIONS[kind] + located_options(kind))
            if r.returncode:
                sys.exit('configure %s failed:\n%s' % (kind, r.stdout[-2000:] + r.stderr[-2000:]))
        r = run(['cmake', '--build', bdir, '-j', str(a.jobs)])
        problems = sorted({l for l in (r.stdout + r.stderr).splitlines() if 'error' in l or 'warning:' in l})
        print('%-7s %s' % (kind, 'ok' if r.returncode == 0 else 'FAILED'))
        for l in problems[:10]:
            print('   ', l[:200])


def check_one(set_name, backend, work, jobs):
    root = SETS[set_name][0]
    wdir = os.path.join(work, '%s-%s' % (set_name, backend))
    r = run([sys.executable, '-I', SNAPSHOTS_PY, 'check', '--tool', tool_path(backend), '--corpus', root,
             '--backend', backend, '--work', wdir, '--jobs', str(jobs), '--timeout', '600'])
    line = [l for l in (r.stdout + r.stderr).splitlines() if 'check:' in l]
    diffs = os.path.join(wdir, 'diffs')
    changed = sorted(f[:-5] for f in os.listdir(diffs) if f.endswith('.diff')) if os.path.isdir(diffs) else []
    result = line[-1].strip() if line else 'no result: ' + (r.stderr or r.stdout)[-300:]
    return set_name, backend, result, changed


def cmd_check(a):
    pairs = [(s, b) for s in a.sets.split(',') for b in SETS[s][1]]
    with ThreadPoolExecutor(a.parallel) as pool:
        results = list(pool.map(lambda p: check_one(p[0], p[1], a.work, a.jobs), pairs))
    for set_name, backend, line, changed in results:
        print('%-11s %-16s %s' % (set_name, backend, line))
        for n in changed[:a.show]:
            print('      changed:', n)
        if len(changed) > a.show:
            where = os.path.join(a.work, set_name + '-' + backend)
            print('      ... %d more, see %s' % (len(changed) - a.show, where))


def load_snapshot(path):
    if os.path.exists(path):
        return open(path, errors='replace').read()
    return gzip.open(path + '.gz', 'rt', errors='replace').read()


def tree_summary(text):
    tree = text.split('## messages', 1)[0]  # message lines start with an item path too
    items = re.findall(r'^\[([0-9.]+)\] ([^|\n]+)', tree, re.M)
    msgs = text.split('## messages', 1)[1].split('## fit', 1)[0] if '## messages' in text else ''
    second = text.split('\n')[1] if text.count('\n') else ''
    return dict(root=items[0][1].strip() if items else '-', items=len(items),
                volumes=sum(1 for _, t in items if t.startswith('Volume')),
                files=sum(1 for _, t in items if t.startswith('File')),
                skipped=msgs.count('skipped'), overlaps=msgs.count('overlaps'), truncated=msgs.count('truncated'),
                status=second.strip())


def cmd_changes(a):
    work = a.workdir.rstrip('/')
    set_name, backend = os.path.basename(work).split('-', 1)
    gold_dir = os.path.join(SETS[set_name][0], 'snapshots', backend)
    names = sorted(f[:-5] for f in os.listdir(os.path.join(work, 'diffs')) if f.endswith('.diff'))
    lost = []
    print('%-56s %-28s %-12s %-9s %-11s %s' % ('image', 'root (old > new)', 'items', 'volumes', 'files',
                                                 'skip/ovl/trunc'))
    for n in names:
        old = tree_summary(gzip.open(os.path.join(gold_dir, n + '.snap.gz'), 'rt', errors='replace').read())
        new = tree_summary(load_snapshot(os.path.join(work, 'new', n + '.snap')))
        if not backend.startswith(('nonqt', 'qt')):
            print('%-56s %s > %s' % (n[:56], old['status'], new['status']))
            continue
        root = '=' if old['root'] == new['root'] else '%s > %s' % (old['root'][:13], new['root'][:13])
        print('%-56s %-28s %-12s %-9s %-11s %d/%d/%d' % (n[:56], root, '%d>%d' % (old['items'], new['items']),
              '%d>%d' % (old['volumes'], new['volumes']), '%d>%d' % (old['files'], new['files']),
              new['skipped'], new['overlaps'], new['truncated']))
        if new['volumes'] < old['volumes'] or new['files'] < old['files']:
            lost.append(n)
    print('%d changed; lost volumes or files: %s' % (len(names), ', '.join(lost) or 'none'))


def cmd_record(a):
    root = SETS[a.set][0]
    names = list(a.names)
    if a.from_work:
        diffs = os.path.join(a.from_work, 'diffs')
        names += sorted(f[:-5] for f in os.listdir(diffs) if f.endswith('.diff'))
    if not names:
        sys.exit('no names to record')
    bad = []
    for backend in a.backends.split(','):
        r = run([sys.executable, '-I', SNAPSHOTS_PY, 'record', '--tool', tool_path(backend), '--corpus', root,
                 '--backend', backend, '--work', os.path.join(a.work, 'record-' + backend), '--jobs', '4',
                 '--timeout', '600'] + names)
        print('%-16s %s' % (backend, ((r.stdout + r.stderr).strip().splitlines() or ['no output'])[-1]))
        if backend.startswith(('treecheck', 'modeltest')):
            # A violation or model failure is a bug to fix, recording it would make every later check accept it
            for n in names:
                status = load_snapshot(os.path.join(root, 'snapshots', backend, n + '.snap')).split('\n')[1]
                if not status.endswith(('violations=0', 'failures=0')):
                    bad.append('%s %s: %s' % (backend, n, status))
    if bad:
        print('RECORDED WITH VIOLATIONS OR FAILURES, fix the parser and record again:')
        for line in bad:
            print('  ' + line)
        sys.exit(1)


def cmd_ctest(a):
    for kind in a.only.split(','):
        r = run(['ctest', '--test-dir', os.path.join(BUILDS, kind), '-j', '3', '--timeout', '3600'])
        lines = [l for l in r.stdout.splitlines() if 'tests passed' in l or 'Failed' in l or '***' in l]
        print('%-6s %s' % (kind, ' | '.join(lines) or r.stdout[-300:]))


def cmd_stage(a):
    """Stages chosen hunks of one file. Later hunks move by the line delta of the unstaged hunks before them."""
    diff = run(['git', '-C', REPO, 'diff', '--', a.file]).stdout
    head, hunks, cur = [], [], None
    for line in diff.split('\n'):
        if line.startswith('@@'):
            cur = [line]
            hunks.append(cur)
        elif cur is None:
            head.append(line)
        else:
            cur.append(line)
    chosen, out, shift = set(a.hunks), list(head), 0
    for i, h in enumerate(hunks, 1):
        m = re.match(r'@@ -(\d+),(\d+) \+(\d+),(\d+) @@(.*)', h[0])
        old_start, old_len, new_len = int(m.group(1)), int(m.group(2)), int(m.group(4))
        if i in chosen:
            h[0] = '@@ -%d,%d +%d,%d @@%s' % (old_start, old_len, old_start + shift, new_len, m.group(5))
            out += h
            shift += new_len - old_len
    patch = '\n'.join(out).rstrip('\n') + '\n'
    r = subprocess.run(['git', '-C', REPO, 'apply', '--cached', '-'], input=patch, text=True, capture_output=True)
    print('staged hunks %s of %d' % (sorted(chosen), len(hunks)) if r.returncode == 0 else 'failed: ' + r.stderr)


# Vendored and generated code is left out, the analyzer looks at the project's own sources only
VENDORED = re.compile(r'/common/(bstrlib|LZMA|Tiano|zlib|brotli|digest|kaitai|generated)/|/QHexView/|/autogen/|'
                      r'moc_|qrc_|ui_')


def analyze_one(job):
    directory, path, cmd = job
    r = run(cmd, cwd=directory)
    return [l for l in r.stderr.splitlines() if 'warning:' in l and not VENDORED.search(l)]


def cmd_analyze(a):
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
    warnings = []
    with ThreadPoolExecutor(a.jobs) as pool:
        for found in pool.map(analyze_one, jobs):
            warnings += [w.replace(REPO + '/', '') for w in found]
    for w in sorted(set(warnings)):
        print(w)
    print('analyzed %d files, %d warnings' % (len(jobs), len(set(warnings))))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    s = sub.add_parser('build'); s.add_argument('--only', default='plain,qt,san')
    s.add_argument('--jobs', default=8)
    s = sub.add_parser('check'); s.add_argument('--sets', default='corpus,crafted,fuzzregress')
    s.add_argument('--work', default=os.path.join(BUILDS, 'check-work')); s.add_argument('--jobs', default=4)
    s.add_argument('--parallel', type=int, default=3); s.add_argument('--show', type=int, default=10)
    s = sub.add_parser('changes'); s.add_argument('workdir')
    s = sub.add_parser('record'); s.add_argument('--set', default='corpus', choices=sorted(SETS))
    s.add_argument('--backends', required=True); s.add_argument('--from-work')
    s.add_argument('--work', default=os.path.join(BUILDS, 'record-work')); s.add_argument('names', nargs='*')
    s = sub.add_parser('ctest'); s.add_argument('--only', default='plain,qt,san')
    s = sub.add_parser('stage'); s.add_argument('file'); s.add_argument('hunks', nargs='+', type=int)
    s = sub.add_parser('analyze'); s.add_argument('--jobs', type=int, default=2)
    a = p.parse_args()
    globals()['cmd_' + a.cmd](a)


if __name__ == '__main__':
    main()
