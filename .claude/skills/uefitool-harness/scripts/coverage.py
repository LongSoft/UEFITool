"""Source coverage of the parsers over snapshot sets: harness.py coverage runs it.

The cov build (harness.py build --only cov) is instrumented with -fprofile-instr-generate. Each image of a set
gets a profile of its own, each set one merged profile, and llvm-cov's line counts then show:
  - gaps: the code no image of the chosen sets reaches, by function. Lines that build info texts or messages
    are counted apart: they are what a crafted image should reach, and where bugs hid before;
  - only: the code one set reaches and the others don't, such as what only crafted images reach, which is
    where a real sample would be worth finding.
"""
import concurrent.futures
import os
import re
import shutil
import subprocess

LINE = re.compile(r'^\s*(\d+)\|\s*([0-9.]+[kMG]?|)\|(.*)$')
FUNC = re.compile(r'^[A-Za-z_][\w:<>,\s\*&]*?\b(\w+::\w+|\w+)\s*\([^;]*$')
TEXT = re.compile(r'usprintf|\binfo\w*\s*\+?=|msg\w*\(|UString\("')


def llvm_tool(build, name):
    """The LLVM tool that matches the compiler of the build: next to it, then xcrun, then PATH"""
    env = os.environ.get('LLVM_' + name.split('-')[1].upper())
    if env:
        return env
    with open(os.path.join(build, 'CMakeCache.txt'), errors='replace') as cache:
        compilers = [l.split('=', 1)[1].strip() for l in cache if l.startswith('CMAKE_CXX_COMPILER:')]
    for compiler in compilers:
        beside = os.path.join(os.path.dirname(compiler), name)
        if os.path.exists(beside):
            return beside
    if shutil.which('xcrun'):
        r = subprocess.run(['xcrun', '--find', name], capture_output=True, text=True)
        if r.returncode == 0:
            return r.stdout.strip()
    return shutil.which(name) or name


def profile_set(binary, images, prof_dir, jobs, timeout=900, options=()):
    """Runs binary with options on every image with a profile of its own; returns the images that timed out"""
    os.makedirs(prof_dir, exist_ok=True)
    for f in os.listdir(prof_dir):
        os.remove(os.path.join(prof_dir, f))

    def one(item):
        i, path = item
        env = dict(os.environ, LLVM_PROFILE_FILE=os.path.join(prof_dir, '%05d.profraw' % i))
        try:
            subprocess.run([binary] + list(options) + [path], env=env, stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, timeout=timeout)
        except subprocess.TimeoutExpired:
            return path

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        return [p for p in pool.map(one, enumerate(images)) if p]


def merge(profdata_tool, prof_dir, out):
    listing = out + '.list'
    with open(listing, 'w') as f:
        f.write(''.join(os.path.join(prof_dir, n) + '\n' for n in sorted(os.listdir(prof_dir))))
    subprocess.run([profdata_tool, 'merge', '-sparse', '-f', listing, '-o', out], check=True)


def line_counts(text):
    """llvm-cov show -show-line-counts output of one source -> {line: (reached, function, code)}; lines
    without a count (comments, declarations) are left out"""
    res, func = {}, '(file scope)'
    for raw in text.splitlines():
        m = LINE.match(raw)
        if not m:
            continue
        number, count, code = int(m.group(1)), m.group(2), m.group(3)
        if FUNC.match(code) and not code.startswith((' ', '\t')):
            func = FUNC.match(code).group(1)
        if count != '':
            res[number] = (count != '0', func, code)
    return res


def show(cov_tool, binary, profdata, source):
    return subprocess.run([cov_tool, 'show', binary, '-instr-profile=' + profdata, '-show-line-counts',
                           '-use-color=false', source], capture_output=True, text=True, check=True).stdout


def runs(lines, gap=3):
    """Line numbers grouped into runs of the same function, with at most gap-1 lines between neighbours"""
    groups = []
    for number, func, code in lines:
        if groups and groups[-1][-1][0] + gap >= number and groups[-1][-1][1] == func:
            groups[-1].append((number, func, code))
        else:
            groups.append([(number, func, code)])
    return groups


def gaps_report(source, counts):
    """The unreached lines of one source by function, the functions with most text lines first"""
    funcs = {}
    for number in sorted(counts):
        reached, func, code = counts[number]
        if not reached:
            f = funcs.setdefault(func, {'lines': [], 'text': 0})
            f['lines'].append((number, func, code))
            f['text'] += bool(TEXT.search(code))
    total = sum(len(f['lines']) for f in funcs.values())
    texts = sum(f['text'] for f in funcs.values())
    out = ['#### %s: %d unreached lines, %d of them build texts' % (source, total, texts)]
    for name, f in sorted(funcs.items(), key=lambda kv: (-kv[1]['text'], kv[0])):
        out.append('## %s: %d lines, %d text lines' % (name, len(f['lines']), f['text']))
        for g in runs(f['lines'], gap=1):
            out.append('  %d-%d: %s' % (g[0][0], g[-1][0], g[0][2].strip()[:110]))
    return out, total, texts


def only_report(source, counts, others):
    """The lines one set reaches and none of the others, in runs, with their code"""
    lines = [(n, counts[n][1], counts[n][2]) for n in sorted(counts)
             if counts[n][0] and not any(o.get(n, (False,))[0] for o in others)]
    out = ['#### %s: %d lines only this set reaches' % (source, len(lines))]
    for g in runs(lines):
        out.append('## %s %d-%d (%d lines)' % (g[0][1], g[0][0], g[-1][0], len(g)))
        out += ['   %5d %s' % (n, code.rstrip()[:130]) for n, _, code in g]
    return out, len(lines)
