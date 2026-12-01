#!/usr/bin/env python3
"""Firmware samples for the UEFITool corpus: issue links, unpacking, candidates, checks and adding to the corpus.

Run with python3 -I. UEFITOOL_CORPUS, UEFITOOL_BUILDS, UEFITOOL_CORPUS_SCRIPTS (unpack.py, curate.py) and
UEFITOOL_CORPUS_TOOLS (BIOSUtilities/ and its venv/) override the folders below. A sample directory is
ROOT/<project>-<issue>-<label>/ with the downloads in dl/; unpacking writes x/ (innoextract, BIOSUtilities,
7zz) and bu2/ (BIOSUtilities over what x/ holds).
  issues OWNER/REPO OUT.json           dump the issues and comments of a repo with gh (read only)
  links ISSUES.json...                 download links in issue texts, one per line: <file> #<issue> <url>
  unpack ROOT...                       unpack every sample directory that has dl/ and no x/ yet
  collect ROOT... --out LIST [--exclude LIST...]   images not yet in the corpus, one path per line
  check LIST                           parse each with the plain, sanitizer and Qt builds of the harness
  pick LIST                            copy into the corpus downloads as <project>-<issue>-<file>
  curate                               rebuild the corpus images, keep every old name, record new baselines
"""
import argparse, gzip, hashlib, json, os, re, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

HOME = os.path.expanduser('~')
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
CORPUS = os.environ.get('UEFITOOL_CORPUS', os.path.join(HOME, 'UEFITool-corpus'))
BUILDS = os.environ.get('UEFITOOL_BUILDS', os.path.join(HOME, 'UEFITool-builds'))
CORPUS_TOOLS = os.environ.get('UEFITOOL_CORPUS_SCRIPTS', os.path.join(HOME, 'UEFITool-corpus-tools', 'scripts'))
TOOLS = os.environ.get('UEFITOOL_CORPUS_TOOLS', os.path.join(HOME, 'UEFITool-corpus-tools'))
BU_DIR = os.path.join(TOOLS, 'BIOSUtilities')
BU_PYTHON = os.path.join(TOOLS, 'venv', 'bin', 'python')
HARNESS = os.path.join(REPO, '.claude', 'skills', 'uefitool-harness', 'scripts', 'harness.py')
ARCHIVES = ('.zip', '.rar', '.7z', '.gz', '.tgz', '.tar', '.cab', '.bz2', '.xz')
NOT_IMAGES = ('.txt', '.xml', '.pdf', '.htm', '.html', '.json', '.inf', '.cat', '.ini', '.log', '.md', '.sig',
              '.dll', '.sys', '.exe', '.efi', '.py', '.sh', '.bat', '.cmd', '.nsh', '.jcat') + ARCHIVES
LINK_EXT = re.compile(r'\.(zip|rom|bin|cap|fd|cab|7z|rar|tar\.gz|tgz|tar|img|exe|hdr|scap|efi|upd|wph)(\?|$)',
                      re.I)
LINK_SKIP = re.compile(r'github\.com/[^/]+/[^/]+/(blob|tree|pull|commit|compare|actions|wiki|releases/tag)'
                       r'|/issues/\d+#|notifications/unsubscribe'
                       r'|\.(png|jpg|jpeg|gif|svg|txt|log|md|py|html?)$', re.I)


def run(cmd, cwd=None, timeout=1800):
    try:
        return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, errors='replace', timeout=timeout,
                              stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        return None


def cmd_issues(a):
    """Issues with their comments, as one JSON list; gh only reads public data here"""
    r = run(['gh', 'issue', 'list', '-R', a.repo, '--state', 'all', '--limit', '5000',
             '--json', 'number,title,state,body,comments'], timeout=3600)
    if r is None or r.returncode:
        sys.exit('gh failed: ' + (r.stderr if r else 'timeout'))
    open(a.out, 'w').write(r.stdout)
    print(len(json.loads(r.stdout)), 'issues')


def cmd_links(a):
    out = set()
    for path in a.files:
        for issue in json.load(open(path)):
            comments = '\n'.join(c.get('body') or '' for c in issue.get('comments', []))
            text = (issue.get('body') or '') + '\n' + comments
            for url in re.findall(r'https?://[^\s)\]>"\'`]+', text):
                url = url.rstrip('.,;:')
                if LINK_SKIP.search(url):
                    continue
                if '/files/' in url or 'user-attachments/files' in url or LINK_EXT.search(url):
                    out.add((os.path.basename(path), issue['number'], url))
    for name, number, url in sorted(out):
        print('%s #%d %s' % (name, number, url))  # full URLs, never shortened: they are used to download
    print(len(out), 'links', file=sys.stderr)


def biosutilities(source, out):
    os.makedirs(out, exist_ok=True)  # BIOSUtilities writes somewhere else when -o does not exist yet
    run([BU_PYTHON, os.path.join(BU_DIR, 'main.py'), '-e', '-o', out, source], cwd=BU_DIR)


def sevenzip(source, out):
    os.makedirs(out, exist_ok=True)
    run(['7zz', 'x', '-y', '-bso0', '-bsp0', '-o' + out, source])


def cmd_unpack(a):
    for root in a.roots:
        for sample in sorted(os.listdir(root)):
            dl, x = os.path.join(root, sample, 'dl'), os.path.join(root, sample, 'x')
            if not os.path.isdir(dl) or (os.path.isdir(x) and os.listdir(x)):
                continue
            os.makedirs(x, exist_ok=True)
            for name in os.listdir(dl):
                path, low = os.path.join(dl, name), name.lower()
                if low.endswith('.exe') or low.endswith('_decompress'):
                    # Vendor installers and packages: try every unpacker, each into a directory of its own
                    run(['innoextract', '-s', '-e', '-d', os.path.join(x, 'inno'), path])
                    biosutilities(path, os.path.join(x, 'bu'))
                    sevenzip(path, os.path.join(x, '7z'))
                elif low.endswith(ARCHIVES):
                    sevenzip(path, x)
                else:
                    os.link(path, os.path.join(x, name))
            for d, _, files in list(os.walk(x)):
                for f in files:
                    if f.lower().endswith(ARCHIVES):
                        sevenzip(os.path.join(d, f), os.path.join(d, f + '.x'))
            biosutilities(x, os.path.join(root, sample, 'bu2'))
            count = sum(len(f) for sub in ('x', 'bu2') for _, _, f in os.walk(os.path.join(root, sample, sub)))
            print('%-40s %5d files' % (sample[:40], count), flush=True)


def sha256(path):
    with open(path, 'rb') as f:
        return hashlib.sha256(f.read()).hexdigest()


def cmd_collect(a):
    known = {c['sha256'] for c in json.load(open(os.path.join(CORPUS, 'corpus.json')))}
    for lst in a.exclude:
        known |= {sha256(p) for p in open(lst).read().split('\n') if p and os.path.exists(p)}
    out, seen = [], set()
    for root in a.roots:
        for sample in sorted(os.listdir(root)):
            for sub in ('x', 'bu2'):
                for d, _, files in os.walk(os.path.join(root, sample, sub)):
                    for f in files:
                        p = os.path.join(d, f)
                        if f.lower().endswith(NOT_IMAGES) or os.path.islink(p):
                            continue
                        if not 0x10000 <= os.path.getsize(p) <= 0x4000000:
                            continue
                        with open(p, 'rb') as fh:
                            data = fh.read()
                        h = hashlib.sha256(data).hexdigest()
                        if data[:2] == b'MZ' or h in known or h in seen:
                            continue
                        seen.add(h)
                        out.append(p)
    open(a.out, 'w').write('\n'.join(out) + '\n')  # one per line: paths can contain spaces
    print(len(out), 'candidates')


def timed(cmd):
    t = time.time()
    r = run(cmd, timeout=900)
    return r, time.time() - t


def check_one(path):
    res = {}
    r, res['time'] = timed([os.path.join(BUILDS, 'plain', 'uefitool_treecheck'), path])
    m = re.search(r'parse=(\d+) violations=(\d+)', r.stdout if r else '')
    res['parse'], res['viol'] = (m.group(1), int(m.group(2))) if m else ('timeout' if r is None else 'crash', -1)
    r, _ = timed([os.path.join(BUILDS, 'san', 'uefitool_treecheck'), path])
    errors = [l.strip() for l in (r.stderr if r else '').splitlines() if 'ERROR' in l or 'runtime error' in l]
    res['asan'] = 'timeout' if r is None else ('ok' if r.returncode == 0 and not errors else (errors or ['rc'])[0])
    r, _ = timed([os.path.join(BUILDS, 'qt', 'uefitool_modeltest'), path])
    m = re.search(r'failures=(\d+)', r.stdout if r else '')
    res['qt'] = int(m.group(1)) if m else -1
    r, _ = timed([os.path.join(BUILDS, 'plain', 'uefitool_snapshot'), path])
    m = re.search(r'^\[0\] ([^|\n]+)', r.stdout if r else '', re.M)
    res['root'] = m.group(1).strip() if m else '-'
    return path, res


def cmd_check(a):
    paths = [p for p in open(a.list).read().split('\n') if p]
    bad = 0
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
    os.environ.update(env)
    with ThreadPoolExecutor(a.jobs) as pool:
        for path, r in pool.map(check_one, paths):
            failed = r['viol'] != 0 or r['asan'] != 'ok' or r['qt'] != 0 or r['time'] > 30
            bad += failed
            print('%s parse=%s viol=%d asan=%s qt=%d time=%.1f root=%-14s %s' % (
                'BAD' if failed else 'ok ', r['parse'], r['viol'], r['asan'][:60], r['qt'], r['time'],
                r['root'][:14], path), flush=True)
    print('%d checked, %d bad' % (len(paths), bad))


def cmd_pick(a):
    """The sample directory name gives the project tag and the issue, ROOT/<project>-<issue>-<label>/..."""
    dest = os.path.join(CORPUS, 'downloads', 'projects-picked')
    os.makedirs(dest, exist_ok=True)
    sources_path = os.path.join(CORPUS, 'meta', 'projects-picked-sources.json')
    sources = json.load(open(sources_path)) if os.path.exists(sources_path) else []
    names = {n for n, _ in sources}
    for path in [p for p in open(a.list).read().split('\n') if p]:
        sample = next(part for part in path.split(os.sep) if re.match(r'^[a-z]+-\d+-', part))
        tag, issue = re.match(r'^([a-z]+)-(\d+)-', sample).groups()
        base = re.sub(r'[^A-Za-z0-9._+-]+', '_', os.path.basename(path)).strip('_')
        name = ('%s-%s-%s' % (tag, issue, base))[:110]
        if name in names:
            name = ('%s-%s-%s-%s' % (tag, issue, sha256(path)[:8], base))[:110]
        shutil.copyfile(path, os.path.join(dest, name))
        names.add(name)
        sources.append([name, path])
    json.dump(sources, open(sources_path, 'w'), indent=1)
    print(len(sources), 'picked files in total; add new project tags to meta/projects.json')


def cmd_curate(a):
    old = {c['name']: c['sha256'] for c in json.load(open(os.path.join(CORPUS, 'corpus.json')))}
    r = run([sys.executable, '-I', os.path.join(CORPUS_TOOLS, 'unpack.py'), 'downloads/projects-picked',
             'extracted/projects-picked', 'meta/manifest_projects.json'], cwd=CORPUS, timeout=7200)
    print(r.stdout.strip().splitlines()[-1] if r and r.stdout.strip() else 'unpack.py failed')
    images, backup = os.path.join(CORPUS, 'images'), os.path.join(CORPUS, 'images.bak')
    os.rename(images, backup)
    manifests = sorted(os.path.join('meta', f) for f in os.listdir(os.path.join(CORPUS, 'meta'))
                       if f.startswith('manifest_') and f.endswith('.json'))
    r = run([sys.executable, '-I', os.path.join(CORPUS_TOOLS, 'curate.py'), CORPUS] + manifests, cwd=CORPUS)
    print((r.stdout if r else 'curate.py failed').strip().splitlines()[-1])
    new = {c['name']: c['sha256'] for c in json.load(open(os.path.join(CORPUS, 'corpus.json')))}
    changed = [n for n in old if new.get(n) != old[n]]
    if changed:
        # An old image lost its name or file: put the old images back and stop
        shutil.rmtree(images)
        os.rename(backup, images)
        sys.exit('old images renamed or changed, images/ restored (corpus.json is the new one): %s' % changed[:5])
    shutil.rmtree(backup)
    added = sorted(set(new) - set(old))
    print('%d images, %d new' % (len(new), len(added)))
    if added:
        subprocess.run([sys.executable, '-I', HARNESS, 'record', '--set', 'corpus', '--backends',
                        'nonqt,qt,treecheck-nonqt,treecheck-qt,modeltest-qt'] + added)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    s = sub.add_parser('issues'); s.add_argument('repo'); s.add_argument('out')
    s = sub.add_parser('links'); s.add_argument('files', nargs='+')
    s = sub.add_parser('unpack'); s.add_argument('roots', nargs='+')
    s = sub.add_parser('collect'); s.add_argument('roots', nargs='+'); s.add_argument('--out', required=True)
    s.add_argument('--exclude', nargs='*', default=[])
    s = sub.add_parser('check'); s.add_argument('list'); s.add_argument('--jobs', type=int, default=4)
    s = sub.add_parser('pick'); s.add_argument('list')
    sub.add_parser('curate')
    a = p.parse_args()
    globals()['cmd_' + a.cmd](a)


if __name__ == '__main__':
    main()
