#!/usr/bin/env python3
"""libFuzzer campaigns for UEFITool: start, status, stop, wait, triage, verify and keep regressions.

Run with python3 -I. Layout: ~/UEFITool-fuzz/{programs,corpus,seeds,artifacts<N>,logs} by default
(UEFITOOL_FUZZ moves it), and <fuzz>/<target>/{corpus,seeds,artifacts<N>} for the wrapped targets.
  start N --hours H [--split image=4,nvram=2,me=2,fit=2,amd=2] [--as-built]   launch campaign N detached, with
                               copies of the fuzzers the harness built (build --only fuzz); without --split,
                               every core but two runs a worker, shared evenly, the rest to the image target
  status N                     elapsed time, coverage, speed and artifacts per target
  stop N                       stop every process of campaign N
  wait N                       block until campaign N ends, then print its status (run it in the background)
  triage DIR... [--build B | --fuzzer F] [--images DIR]   reproduce artifacts with each one's fuzzer from
                               build B (default: the campaign's) or with F, group them by signature (a
                               deadly signal by its first project frames), and
                               optionally save the images they become (UEFITOOL_FUZZ_IMAGE) for regressions
  verify IMAGE... [--old F] [--new T]          an image must fail on the old code and pass on the new one;
                               an image triage named bruteforce-* runs with the brute-force search on
  unit-seeds [--test NAME*]... [--target image|bruteforce|fit]   build the unit tests in a copy that saves each
                               image they parse, and add those to the seeds that reach code no seed reaches yet
  reach TARGET [--base REF] [--every N]   run the inputs of a target once, and name the functions and lines of
                               common/ changed since REF (default HEAD) that none of them reaches
  regress-add IMAGE...         copy images into fuzz-regressions and record their baselines on every backend
                               of the set, the brute-force ones included
"""
import argparse, hashlib, json, os, re, shutil, signal, subprocess, sys, tempfile, threading, time
from collections import OrderedDict

HOME = os.path.expanduser('~')
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
F = os.environ.get('UEFITOOL_FUZZ', os.path.join(HOME, 'UEFITool-fuzz'))
DICTS = os.path.join(REPO, 'tests', 'fuzz')
BUILDS = os.environ.get('UEFITOOL_BUILDS', os.path.join(HOME, 'UEFITool-builds'))
REGRESSIONS = os.path.join(os.environ.get('UEFITOOL_CORPUS', os.path.join(HOME, 'UEFITool-corpus')),
                           'fuzz-regressions')
HARNESS = os.path.join(REPO, '.claude', 'skills', 'uefitool-harness', 'scripts', 'harness.py')
sys.path.insert(0, os.path.dirname(HARNESS))
import buildstate, fitread, lint, steps  # noqa: E402
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import reach  # noqa: E402

# Where tests/fuzz/fuzz_common.h puts the input of the fit target
FIT_VOLUME_SIZE, FIT_INPUT_OFFSET = 0x80000, 0x60

PROGRAMS = os.path.join(F, 'programs')
PARSER = os.path.join('common', 'ffsparser.cpp')
PARSE = 'USTATUS FfsParser::parse(const UByteArray & buffer)\n{\n'  # Every image the parser reads comes in here
SAVE_SEED = '''#include <cstdio>
#include <cstdlib>

static void saveSeed(const UByteArray & buffer)
{
    static unsigned saved = 0;
    const char* const folder = getenv("UEFITOOL_SEEDS");
    if (folder == NULL)
        return;
    FILE* const file = fopen((std::string(folder) + "/" + std::to_string(saved)).c_str(), "wb");
    saved++;
    if (file == NULL)
        return;
    fwrite(buffer.constData(), 1, (size_t)buffer.size(), file);
    fclose(file);
}

'''
SAVE_CALL = '    saveSeed(buffer);\n'
SETTLE_SECONDS = 5  # A fuzzer that can't run has ended by then: an unknown option, a folder that isn't there
ENV = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')  # LeakSanitizer does not run on macOS arm64

# Target -> (fuzzer binary, working dir, dictionary, extra options). The image target lives in the root.
TARGETS = OrderedDict([
    ('image', ('uefitool_treecheck_fuzzer', F, 'uefi.dict', ['-max_len=262144', '-timeout=10'])),
    ('bruteforce', ('uefitool_bruteforce_fuzzer', os.path.join(F, 'bruteforce'), 'uefi.dict',
                    ['-max_len=262144', '-timeout=10'])),
    ('nvram', ('uefitool_nvram_fuzzer', os.path.join(F, 'nvram'), 'nvram.dict',
               ['-max_len=1048576', '-timeout=30'])),
    ('me', ('uefitool_me_fuzzer', os.path.join(F, 'me'), 'me.dict', ['-max_len=1048576', '-timeout=30'])),
    ('fit', ('uefitool_fit_fuzzer', os.path.join(F, 'fit'), 'fit.dict',
             ['-max_len=524096', '-timeout=30', '-use_value_profile=1'])),
    ('amd', ('uefitool_amd_fuzzer', os.path.join(F, 'amd'), 'amd.dict',
             ['-max_len=131072', '-timeout=30', '-use_value_profile=1'])),
    ('splitcode', ('uefitool_splitcode_fuzzer', os.path.join(F, 'splitcode'), 'splitcode.dict',
                   ['-max_len=65536', '-timeout=10', '-use_value_profile=1'])),
    ('pkcs7', ('uefitool_pkcs7_fuzzer', os.path.join(F, 'pkcs7'), 'pkcs7.dict',
               ['-max_len=16384', '-timeout=10', '-use_value_profile=1'])),
    ('deflate', ('uefitool_deflate_fuzzer', os.path.join(F, 'deflate'), 'deflate.dict',
                 ['-max_len=65537', '-timeout=30'])),
    ('lz4', ('uefitool_lz4_fuzzer', os.path.join(F, 'lz4'), 'deflate.dict', ['-max_len=8193', '-timeout=30'])),
    ('zstd', ('uefitool_zstd_fuzzer', os.path.join(F, 'zstd'), 'zstd.dict', ['-max_len=8193', '-timeout=30'])),
    ('jpeg', ('uefitool_jpeg_fuzzer', os.path.join(F, 'jpeg'), 'jpeg.dict',
              ['-max_len=65536', '-timeout=10', '-use_value_profile=1'])),
    ('pictures', ('uefitool_pictures_fuzzer', os.path.join(F, 'pictures'), 'pictures.dict',
                  ['-max_len=65536', '-timeout=10', '-use_value_profile=1'])),
    ('changelist', ('uefitool_changelist_fuzzer', os.path.join(F, 'changelist'), 'changelist.dict',
                    ['-max_len=4096', '-timeout=10'])),
])


def state_path(n):
    return os.path.join(F, 'campaign-%s.json' % n)


# Every backend the harness checks the regression set on, so a new image has a baseline in each
REGRESSION_BACKENDS = ('treecheck-nonqt', 'treecheck-qt', 'modeltest-qt', 'bruteforce-treecheck-nonqt',
                       'bruteforce-modeltest-qt')


def artifacts_dir(target, n):
    return os.path.join(TARGETS[target][1], 'artifacts%s' % n)


def parse_split(text):
    """image=2,nvram=2,... -> ordered {target: fork workers}; unknown targets are an error"""
    split = OrderedDict()
    for part in text.split(','):
        target, _, forks = part.partition('=')
        if target not in TARGETS or not forks.isdigit() or int(forks) < 1:
            raise ValueError('bad split entry %r, targets are %s' % (part, ', '.join(TARGETS)))
        split[target] = int(forks)
    return split


def default_split(cores):
    """Fork workers for every core but two: the same number for each target, the rest to the image target,
    which reaches every parser. Give a new or changed parser a larger share with --split."""
    workers = max(len(TARGETS), (cores or 1) - 2)
    split = OrderedDict((t, workers // len(TARGETS)) for t in TARGETS)
    split['image'] += workers - sum(split.values())
    return split


def running_campaigns():
    """The names of the campaigns whose fuzzers still run"""
    names = []
    for name in sorted(os.listdir(F)) if os.path.isdir(F) else []:
        m = re.fullmatch(r'campaign-(.+)\.json', name)
        if m and any(map(alive, json.load(open(os.path.join(F, name)))['pids'].values())):
            names.append(m.group(1))
    return names


def take_programs(targets, as_built):
    """Copies the fuzzers of the harness's build to the campaign, so that a later build doesn't disturb it: every
    fork job starts its program anew. Stops before anything is copied when one of them is missing or old"""
    build = os.path.join(BUILDS, 'fuzz')
    missing = [TARGETS[t][0] for t in targets if not os.path.exists(os.path.join(build, TARGETS[t][0]))]
    if missing:
        sys.exit('%s has no %s: run harness.py build --only fuzz first' % (build, ', '.join(missing)))
    why = None if as_built else buildstate.problem(build, buildstate.source_hash(REPO))
    if why:
        sys.exit('%s: %s. Run harness.py build --only fuzz first (--as-built takes it as it is)' % (build, why))
    running = running_campaigns()
    if running:
        sys.exit('campaign %s still runs with the programs of %s: stop it first, or give the new one a folder of '
                 'its own with UEFITOOL_FUZZ' % (', '.join(running), PROGRAMS))
    shutil.rmtree(PROGRAMS, ignore_errors=True)
    os.makedirs(PROGRAMS)
    for name in [TARGETS[t][0] for t in targets] + [buildstate.STAMP]:
        if os.path.exists(os.path.join(build, name)):
            shutil.copy(os.path.join(build, name), PROGRAMS)


def end(pids):
    """Ends the fuzzers with their workers, and waits until they are gone"""
    for pid in pids:
        try:
            os.killpg(pid, signal.SIGTERM)
        except OSError:
            pass
    for _ in range(100):
        if not any(map(alive, pids)):
            return
        time.sleep(0.1)


def check_settled(n, pids):
    """Stops the campaign when one of its fuzzers has ended already, and says what that one printed"""
    time.sleep(SETTLE_SECONDS)
    ended = [t for t, pid in pids.items() if not alive(pid)]
    if not ended:
        return
    end(pids.values())
    said = []
    for target in ended:
        with open(os.path.join(F, 'logs', 'run%s-%s.log' % (n, target)), errors='replace') as f:
            said.append('%s ended at once:\n%s' % (target, ''.join(f.readlines()[-10:])))
    sys.exit('\n'.join(said) + 'nothing runs now')


def cmd_start(a):
    try:
        split = parse_split(a.split) if a.split else default_split(os.cpu_count())
    except ValueError as e:
        sys.exit(str(e))
    cores = os.cpu_count() or 1
    if sum(split.values()) > cores - 2:
        print('warning: %d workers on %d cores leave fewer than two free for builds'
              % (sum(split.values()), cores))
    take_programs(split, a.as_built)
    seconds = int(a.hours * 3600)
    os.makedirs(os.path.join(F, 'logs'), exist_ok=True)
    state = dict(name=a.n, started=time.time(), seconds=seconds, split=split, pids={})
    for target, forks in split.items():
        binary, wdir, dictionary, extra = TARGETS[target]
        os.makedirs(artifacts_dir(target, a.n), exist_ok=True)
        for folder in ('corpus', 'seeds'):  # libFuzzer stops when one isn't there
            os.makedirs(os.path.join(wdir, folder), exist_ok=True)
        cmd = [os.path.join(PROGRAMS, binary), '-ignore_crashes=1', '-ignore_timeouts=1', '-ignore_ooms=1',
               '-rss_limit_mb=4096', '-max_total_time=%d' % seconds, '-print_final_stats=1', '-fork=%d' % forks,
               '-dict=' + os.path.join(DICTS, dictionary), '-artifact_prefix=' + artifacts_dir(target, a.n) + '/',
               os.path.join(wdir, 'corpus'), os.path.join(wdir, 'seeds')] + extra
        log = open(os.path.join(F, 'logs', 'run%s-%s.log' % (a.n, target)), 'w')
        # A session of its own per target, so stop can end the fork workers with their parent
        p = subprocess.Popen(cmd, cwd=wdir, stdout=log, stderr=subprocess.STDOUT, env=ENV, start_new_session=True)
        state['pids'][target] = p.pid
    check_settled(a.n, state['pids'])
    json.dump(state, open(state_path(a.n), 'w'), indent=1)
    print('campaign %s started: %s, %.1f h' % (a.n, ', '.join('%s x%d' % kv for kv in split.items()), a.hours))


def alive(pid):
    try:
        os.waitpid(pid, os.WNOHANG)  # One this process started stays there until somebody asks how it ended
    except ChildProcessError:
        pass
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def cmd_status(a):
    if os.path.exists(state_path(a.n)):
        st = json.load(open(state_path(a.n)))
        running = [t for t, pid in st['pids'].items() if alive(pid)]
        print('campaign %s: %.1f of %.1f h, running: %s' % (a.n, (time.time() - st['started']) / 3600,
                                                          st['seconds'] / 3600, ', '.join(running) or 'none'))
        targets = list(st['pids'])
    else:
        # Started without this script, only its logs and artifacts are known
        targets = [t for t in TARGETS if os.path.exists(os.path.join(F, 'logs', 'run%s-%s.log' % (a.n, t)))]
        print('campaign %s: no state file, from its logs' % a.n)
    for target in targets:
        log = os.path.join(F, 'logs', 'run%s-%s.log' % (a.n, target))
        last = []
        if os.path.exists(log):
            with open(log, errors='replace') as f:
                last = [l for l in f if re.match(r'#\d+', l)]
        if not last:
            print('  %-6s still reading its corpus, nothing was run yet' % target)
            continue
        fields = dict(re.findall(r'(cov|ft|corp|exec/s): (\d+)', last[-1]))
        runs = re.match(r'#(\d+)', last[-1]).group(1)
        kinds = {}
        adir = artifacts_dir(target, a.n)
        for f in os.listdir(adir) if os.path.isdir(adir) else []:
            kind = re.sub(r'-[0-9a-f]{40}$', '', f)
            kinds[kind] = kinds.get(kind, 0) + 1
        print('  %-6s cov %-6s corpus %-6s runs %-8s exec/s %-4s artifacts %s' % (target, fields.get('cov', '-'),
              fields.get('corp', '-'), runs, fields.get('exec/s', '-'),
              ', '.join('%s %d' % kv for kv in sorted(kinds.items())) or 'none'))


def cmd_stop(a):
    st = json.load(open(state_path(a.n)))
    running = [t for t, pid in st['pids'].items() if alive(pid)]
    end(st['pids'].values())
    for target, pid in st['pids'].items():
        print('still running' if alive(pid) else 'stopped' if target in running else 'not running', target)


def cmd_wait(a):
    st = json.load(open(state_path(a.n)))
    while any(alive(pid) for pid in st['pids'].values()):
        time.sleep(60)
    cmd_status(a)


def run_measured(cmd, timeout, env=ENV):
    """Runs cmd, returns (output, seconds, peak RSS in MB, exit code) of that child alone"""
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    timer = threading.Timer(timeout, p.kill)
    start = time.time()
    timer.start()
    out = p.stdout.read().decode(errors='replace')
    _, status, usage = os.wait4(p.pid, 0)
    timer.cancel()
    p.returncode = os.waitstatus_to_exitcode(status)
    # ru_maxrss counts bytes on macOS and kilobytes on Linux
    peak = usage.ru_maxrss / (1 << 20 if sys.platform == 'darwin' else 1 << 10)
    return out, time.time() - start, peak, p.returncode


# Stack frames that say nothing about where a crash is: the signal handler, the sanitizers, libFuzzer, the
# system and libc++ (a libc++ hardening check traps inside libc++, called from the project's code)
OTHER_FRAME = re.compile(r'sanitizer|fuzzer::|LLVMFuzzer|_sigtramp|^_?abort|libsystem|std::__1::|__libcpp|'
                         r'__verbose|^_?start$|^main$')


def project_frames(out):
    """The function names of the project's frames in a stack trace, innermost first"""
    names = [re.sub(r'\(.*', '', n) for n in re.findall(r'#\d+ 0x[0-9a-f]+ in (\S+)', out)]
    return [n for n in names if not OTHER_FRAME.search(n)]


def signature(out, seconds, timeout, code=0):
    """What groups an artifact with others of the same cause. Every trap and abort is a libFuzzer "deadly
    signal", so that one is told apart by the first two project frames of its stack. Only an input that libFuzzer
    says it executed is ok: a program that doesn't start finds nothing either"""
    for pattern in (r'PARSER INVARIANT VIOLATED: (\S+)', r'SUMMARY: AddressSanitizer: (\S+ \S+)',
                    r'runtime error: (.{0,80})', r'ERROR: libFuzzer: (\S+)'):
        m = re.search(pattern, out)
        if m:
            sig = re.sub(r'0x[0-9a-f]+|[0-9A-F]+h\b', 'X', m.group(0))
            if sig.endswith('libFuzzer: deadly') and project_frames(out):
                sig += ' in ' + ' <- '.join(project_frames(out)[:2])
            return sig[:110]
    if seconds >= timeout:
        return 'timeout'
    if code == 0 and re.search(r'Executed .* in \d+ ms', out):
        return 'ok'
    last = (out.strip().splitlines() or ['no output'])[-1].strip()
    return ('ended with %d: %s' % (code, last))[:110]


def target_of(path):
    """The fuzzer an artifact came from, from the artifacts dir it is in"""
    parent = os.path.basename(os.path.dirname(os.path.dirname(os.path.abspath(path))))
    return parent if parent in TARGETS else 'image'


def cmd_triage(a):
    files = []
    for d in a.dirs:
        files += [os.path.join(d, f) for f in sorted(os.listdir(d))] if os.path.isdir(d) else [d]
    groups = OrderedDict()
    if a.images:
        os.makedirs(a.images, exist_ok=True)
    for path in files:
        target = target_of(path)
        fuzzer = a.fuzzer or os.path.join(a.build or PROGRAMS, TARGETS[target][0])
        env = dict(ENV)
        if a.images:
            prefix = '' if target == 'image' else target + '-'
            env['UEFITOOL_FUZZ_IMAGE'] = os.path.join(a.images, prefix + os.path.basename(path))
        out, seconds, rss, code = run_measured([fuzzer, '-timeout=%d' % a.timeout, '-rss_limit_mb=4096', path],
                                               a.timeout + 30, env)
        groups.setdefault(signature(out, seconds, a.timeout, code), []).append((os.path.basename(path), seconds,
                                                                                rss))
    for sig, items in groups.items():
        slowest = max(items, key=lambda i: i[1])
        print('%4d  %-110s slowest %.1f s, peak %d MB, e.g. %s' % (len(items), sig, slowest[1],
              max(i[2] for i in items), items[0][0]))


def verify_commands(image, old=None, new=None):
    """The old fuzzer's and the new treecheck's command lines for an image. Triage names the images of the
    bruteforce target after it, and those fail only with the search on, so both run them with it"""
    brute = os.path.basename(image).startswith('bruteforce-')
    old = old or os.path.join(PROGRAMS, TARGETS['bruteforce' if brute else 'image'][0])
    new = new or os.path.join(BUILDS, 'plain', 'uefitool_treecheck')
    return [old, '-timeout=120', image], [new] + (['--brute-force'] if brute else []) + [image]


def cmd_verify(a):
    for image in a.images:
        old_cmd, new_cmd = verify_commands(image, a.old, a.new)
        out, seconds, _, code = run_measured(old_cmd, 150)
        old_sig = signature(out, seconds, 120, code)
        if old_sig == 'ok':
            old_sig = 'ok in %.1f s' % seconds
        out, seconds, _, _ = run_measured(new_cmd, 150)
        status = re.search(r'parse=\d+ violations=\d+', out)
        print('%-24s old: %-60s new: %s in %.2f s' % (os.path.basename(image)[:24], old_sig,
              status.group(0) if status else 'NO RESULT', seconds))


def with_saved_images(text):
    """The source of the parser, changed so that it saves each image in the folder UEFITOOL_SEEDS"""
    if text.count(PARSE) != 1:
        sys.exit('%s has no place where images come in: change PARSE in fuzz.py' % PARSER)
    return text.replace(PARSE, SAVE_SEED + PARSE + SAVE_CALL)


def save_images_in(source):
    path = os.path.join(source, PARSER)
    with open(path) as f:
        text = f.read()
    with open(path, 'w') as f:
        f.write(with_saved_images(text))


def fit_input(image):
    """The input that puts an image with a FIT where the target reads its input: at the end of the last 512 KB
    below 4 GB, so that all addresses still hold, with the table at its start, where the target's pointer leads.
    None for an image without a FIT"""
    first = next((fit for fit in fitread.fits_of(image) if not fit.swap), None) if image else None
    if first is None:
        return None
    count = int.from_bytes(image[first.offset + 8:first.offset + 11], 'little')
    table = image[first.offset:first.offset + count * fitread.ENTRY_SIZE]
    volume = (b'\xFF' * FIT_VOLUME_SIZE + image[:first.top])[-FIT_VOLUME_SIZE:]
    data = volume[FIT_INPUT_OFFSET:-FIT_INPUT_OFFSET]
    return table + data[len(table):]


def cmd_unit_seeds(a):
    """The unit tests build small, valid images of every format, also of those that no other seed has"""
    binary, folder, _, options = TARGETS[a.target]
    fuzzer = os.path.join(BUILDS, 'fuzz', binary)
    if not os.path.exists(fuzzer):
        sys.exit('no %s: run harness.py build --only fuzz first' % fuzzer)
    source, build = os.path.join(BUILDS, 'unit-seeds-source'), os.path.join(BUILDS, 'unit-seeds')
    steps.copy_sources(REPO, source)
    save_images_in(source)
    for cmd in (['cmake', '-S', os.path.join(source, 'tests'), '-B', build, '-DCMAKE_BUILD_TYPE=RelWithDebInfo'],
                ['cmake', '--build', build, '--target', 'uefitool_unit_tests', '-j', str(os.cpu_count() or 4)]):
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if r.returncode:
            sys.exit('the unit tests don\'t build:\n' + r.stdout.decode('utf-8', 'replace')[-2000:])
    seeds = os.path.join(folder, 'seeds')
    os.makedirs(seeds, exist_ok=True)
    before = len(os.listdir(seeds))
    with tempfile.TemporaryDirectory() as saved, tempfile.TemporaryDirectory() as images:
        tests = ['-tc=' + ','.join(a.test)] if a.test else []
        r = subprocess.run([os.path.join(build, 'uefitool_unit_tests')] + tests, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, env=dict(os.environ, UEFITOOL_SEEDS=saved))
        if r.returncode:
            sys.exit('the unit tests fail:\n' + r.stdout.decode('utf-8', 'replace')[-2000:])
        for name in os.listdir(saved):
            with open(os.path.join(saved, name), 'rb') as f:
                data = f.read()
            data = fit_input(data) if a.target == 'fit' else data
            if data is not None:
                with open(os.path.join(images, hashlib.sha1(data).hexdigest()), 'wb') as f:
                    f.write(data)
        count = len(os.listdir(images))
        r = subprocess.run([fuzzer, '-merge=1'] + options + [seeds, images], stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, env=ENV)
        if r.returncode:
            sys.exit('the merge fails:\n' + r.stdout.decode('utf-8', 'replace')[-2000:])
    new = len(os.listdir(seeds)) - before
    print('%d images of the unit tests, %d of them new seeds in %s' % (count, new, seeds))


def changed_code(base):
    """The lines of the parsers added since base, by file"""
    added = {}
    for path, number, _ in lint.added_lines(REPO, base, ['common/*.cpp']):
        if not path.endswith('_tests.cpp'):
            added.setdefault(path, set()).add(number)
    return added


def cmd_reach(a):
    """A campaign says nothing about code that no input reaches, and it hardly finds the way there by itself"""
    binary, folder, _, options = TARGETS[a.target]
    build = os.path.join(BUILDS, 'fuzz')
    why = None if a.as_built else buildstate.problem(build, buildstate.source_hash(REPO))
    if why or not os.path.exists(os.path.join(build, binary)):
        sys.exit('fuzz build: %s: run harness.py build --only fuzz first' % (why or 'no ' + binary))
    added = changed_code(a.base)
    if not added:
        sys.exit('no source of the parsers changed since ' + a.base)
    folders = [os.path.join(folder, kind) for kind in ('corpus', 'seeds')]
    inputs = [os.path.join(place, name) for place in folders if os.path.isdir(place)
              for name in sorted(os.listdir(place)) if os.path.isfile(os.path.join(place, name))][::a.every]
    print('%d inputs of %s' % (len(inputs), a.target))
    try:
        parts = reach.replay(os.path.join(build, binary), inputs, options, a.jobs, ENV)
        found = reach.changed_functions(parts, added)
    except ValueError as e:
        sys.exit(str(e))
    for path, name, line, covered, missing in found:
        if not covered:
            print('not reached: %s (%s:%d)' % (name, path, line))
        elif missing:
            print('%s (%s:%d): never reached: %s' % (name, path, line, ' '.join(map(str, missing))))
    print('%d of %d changed functions reached' % (sum(f[3] for f in found), len(found)))


def cmd_regress_add(a):
    names = []
    for image in a.images:
        name = os.path.basename(image)
        shutil.copyfile(image, os.path.join(REGRESSIONS, 'images', name))
        names.append(name)
    subprocess.run([sys.executable, '-I', HARNESS, 'record', '--set', 'fuzzregress',
                    '--backends', ','.join(REGRESSION_BACKENDS)] + names)
    for name in names:
        lines = []
        for backend in REGRESSION_BACKENDS:
            p = os.path.join(REGRESSIONS, 'snapshots', backend, name + '.snap.gz')
            lines.append(subprocess.run(['gzip', '-dc', p], capture_output=True, text=True).stdout.split('\n')[1]
                         if os.path.exists(p) else 'missing')
        print('%-28s %s' % (name[:28], ' | '.join(lines)))
    print('fuzz-regressions now has %d images' % len(os.listdir(os.path.join(REGRESSIONS, 'images'))))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    s = sub.add_parser('start'); s.add_argument('n'); s.add_argument('--hours', type=float, default=8)
    s.add_argument('--split', help='fork workers per target, image=4,nvram=2,...; default: see default_split')
    s.add_argument('--as-built', action='store_true', help='also with fuzzers built from other sources')
    for name in ('status', 'stop', 'wait'):
        sub.add_parser(name).add_argument('n')
    s = sub.add_parser('triage'); s.add_argument('dirs', nargs='+'); s.add_argument('--fuzzer')
    s.add_argument('--build')
    s.add_argument('--images'); s.add_argument('--timeout', type=int, default=60)
    s = sub.add_parser('verify'); s.add_argument('images', nargs='+')
    s.add_argument('--old'); s.add_argument('--new')
    s = sub.add_parser('reach'); s.add_argument('target', choices=TARGETS)
    s.add_argument('--base', default='HEAD', help='what the changes are since; HEAD for uncommitted ones')
    s.add_argument('--every', type=int, default=1, help='take only each Nth input')
    s.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 4) // 2))
    s.add_argument('--as-built', action='store_true', help='also with a fuzzer built from other sources')
    s = sub.add_parser('unit-seeds')
    s.add_argument('--target', default='image', choices=('image', 'bruteforce', 'fit'))
    s.add_argument('--test', metavar='NAME*', action='append', default=[],
                   help='only the images of the unit tests with this name; can be given several times')
    s = sub.add_parser('regress-add'); s.add_argument('images', nargs='+')
    a = p.parse_args()
    globals()['cmd_' + a.cmd.replace('-', '_')](a)


if __name__ == '__main__':
    main()
