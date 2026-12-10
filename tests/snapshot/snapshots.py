#!/usr/bin/env python3
"""Record golden parser snapshots for a firmware corpus, or check the current parser against them.
'check' writes a unified diff per changed image and exits non-zero on any change, crash or timeout."""
import argparse, collections, gzip, json, os, re, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

def parse_args():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('command', choices=('record', 'check'))
    p.add_argument('names', nargs='*', help='only these images')
    p.add_argument('--tool', required=True, help='path to uefitool_snapshot')
    p.add_argument('--tool-arg', dest='tool_args', action='append', default=[],
                   help='an option for the tool, put before the image, as in --tool-arg=--brute-force; '
                        'repeatable')
    p.add_argument('--corpus', default=os.environ.get('UEFITOOL_CORPUS'),
                   help='corpus root with images/ and corpus.json (default: $UEFITOOL_CORPUS)')
    p.add_argument('--golden', default=os.environ.get('UEFITOOL_SNAPSHOTS'),
                   help='golden directory (default: $UEFITOOL_SNAPSHOTS or <corpus>/snapshots/<backend>)')
    p.add_argument('--backend', default='nonqt', help='nonqt or qt, picks the default golden directory')
    p.add_argument('--work', default='snapshot-work', help='scratch directory for new snapshots and diffs')
    p.add_argument('--class', dest='classes', action='append',
                   help='only this corpus.json class (firmware, unknown, crash-regression); repeatable')
    p.add_argument('--filter', help='only image names matching this regular expression')
    p.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    p.add_argument('--timeout', type=int, default=300, help='per-image timeout in seconds')
    a = p.parse_args()
    if not a.corpus:
        p.error('no corpus: pass --corpus or set UEFITOOL_CORPUS')
    if not (os.path.isfile(a.tool) and os.access(a.tool, os.X_OK)):
        p.error(f'tool not found or not executable: {a.tool}')
    a.golden = a.golden or os.path.join(a.corpus, 'snapshots', a.backend)
    return a

def select_images(a):
    images_dir = os.path.join(a.corpus, 'images')
    names = sorted(n for n in os.listdir(images_dir) if not n.startswith('.'))
    # A corpus with a manifest takes only the images it lists, so a stray file in the folder, such as a tool's
    # output written there by mistake, is named and left out instead of checked as a new image
    manifest = os.path.join(a.corpus, 'corpus.json')
    if os.path.exists(manifest):
        listed = set(c['name'] for c in json.load(open(manifest)))
        stray = [n for n in names if n not in listed]
        if stray:
            print('not in corpus.json, left out: ' + ', '.join(stray), file=sys.stderr)
        names = [n for n in names if n in listed]
    if a.classes:
        cls = {c['name']: c['class_'] for c in json.load(open(os.path.join(a.corpus, 'corpus.json')))}
        names = [n for n in names if cls.get(n) in a.classes]
    if a.filter:
        names = [n for n in names if re.search(a.filter, n)]
    if a.names:
        missing = set(a.names) - set(names)
        if missing:
            sys.exit('not in corpus: ' + ', '.join(sorted(missing)))
        names = [n for n in names if n in set(a.names)]
    return images_dir, names

def run_tool(a, image, out):
    t = time.time()
    try:
        p = subprocess.run([a.tool, '-o', out] + a.tool_args + [image], capture_output=True, timeout=a.timeout)
        rc, err = p.returncode, p.stderr.decode('utf-8', 'replace').strip()
    except subprocess.TimeoutExpired:
        rc, err = 'timeout', ''
    if rc == 'timeout':
        why = 'timeout'
    elif rc < 0:
        why = f'crashed (signal {-rc})'
    else:
        why = f'tool exit {rc}'
    return rc, (why + (': ' + err[-300:] if err else '')), time.time() - t

def diff_stats(diff_path):
    plus = minus = 0
    with open(diff_path, 'rb') as f:
        for line in f:
            if line.startswith(b'+') and not line.startswith(b'+++'):
                plus += 1
            elif line.startswith(b'-') and not line.startswith(b'---'):
                minus += 1
    return f'+{plus} -{minus} lines'

def process(a, images_dir, new_dir, diff_dir, name):
    out = os.path.join(new_dir, name + '.snap')
    rc, why, dt = run_tool(a, os.path.join(images_dir, name), out)
    if rc != 0 or not os.path.exists(out):
        return dict(name=name, status='failed', detail=why, seconds=dt)
    golden = os.path.join(a.golden, name + '.snap.gz')
    if a.command == 'record':
        with open(out, 'rb') as src, gzip.open(golden + '.tmp', 'wb', compresslevel=6) as dst:
            shutil.copyfileobj(src, dst)
        os.replace(golden + '.tmp', golden)
        os.remove(out)
        return dict(name=name, status='recorded', seconds=dt)
    if not os.path.exists(golden):
        return dict(name=name, status='new', seconds=dt)
    with gzip.open(golden, 'rb') as g:
        old = g.read()
    with open(out, 'rb') as f:
        if f.read() == old:
            os.remove(out)
            return dict(name=name, status='same', seconds=dt)
    old_path = os.path.join(new_dir, name + '.golden.snap')
    with open(old_path, 'wb') as f:
        f.write(old)
    diff_path = os.path.join(diff_dir, name + '.diff')
    with open(diff_path, 'wb') as f:
        labels = ['--label', 'golden/' + name, '--label', 'new/' + name]
        subprocess.run(['diff', '-u'] + labels + [old_path, out], stdout=f)
    os.remove(old_path)
    return dict(name=name, status='changed', detail=diff_stats(diff_path), seconds=dt, diff=diff_path)

def main():
    a = parse_args()
    images_dir, names = select_images(a)
    new_dir, diff_dir = os.path.join(a.work, 'new'), os.path.join(a.work, 'diffs')
    for d in (new_dir, diff_dir):
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
    if a.command == 'record':
        os.makedirs(a.golden, exist_ok=True)

    t0 = time.time()
    with ThreadPoolExecutor(a.jobs) as ex:
        results = list(ex.map(lambda n: process(a, images_dir, new_dir, diff_dir, n), names))
    counts = collections.Counter(r['status'] for r in results)
    summary = ', '.join(f'{k} {v}' for k, v in sorted(counts.items()))
    print(f'{a.command}: {len(results)} images in {time.time() - t0:.1f}s: {summary}')
    for status in ('failed', 'changed', 'new'):
        rows = [r for r in results if r['status'] == status]
        if rows:
            print(f'{status}:')
            for r in rows[:50]:
                print(f"  {r['name']}  {r.get('detail', '')}")
            if len(rows) > 50:
                print(f'  ... and {len(rows) - 50} more')
    if counts['changed']:
        print(f'diffs: {os.path.abspath(diff_dir)}')
    json.dump(results, open(os.path.join(a.work, 'results.json'), 'w'), indent=1)
    ok = 'recorded' if a.command == 'record' else 'same'
    sys.exit(0 if all(r['status'] == ok for r in results) else 1)

if __name__ == '__main__':
    main()
