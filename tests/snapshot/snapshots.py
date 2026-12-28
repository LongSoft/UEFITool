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
    p.add_argument('--modeltest-work',
                   help='also check the Qt model test of the same parse (the tool\'s --modeltest output) '
                        'against the modeltest-qt baselines, with this scratch directory')
    p.add_argument('--buildlog-work',
                   help='also check the log of the image built anew from the same parse (the tool\'s --build-log '
                        'output) against the buildlog-<backend> baselines, with this scratch directory')
    p.add_argument('--snapshots',
                   help='record: take the snapshots that a check left in this directory, and parse only the '
                        'images it has none of')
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
    # Each output of a run: the tool option that writes it (none for the snapshot), its baselines and work dir
    a.outputs = [(None, a.golden, a.work, a.backend)]
    if a.modeltest_work:
        a.outputs.append(('--modeltest', os.path.join(a.corpus, 'snapshots', 'modeltest-qt'), a.modeltest_work,
                          'modeltest-qt'))
    if a.buildlog_work:
        backend = 'buildlog-' + a.backend
        a.outputs.append(('--build-log', os.path.join(a.corpus, 'snapshots', backend), a.buildlog_work, backend))
    return a

def select_images(a):
    """(the folder of the images, those to take, those of corpus.json that the folder lacks)"""
    images_dir = os.path.join(a.corpus, 'images')
    names = sorted(n for n in os.listdir(images_dir) if not n.startswith('.'))
    lost = set()
    # A corpus with a manifest takes only the images it lists, so a stray file in the folder, such as a tool's
    # output written there by mistake, is named and left out instead of checked as a new image
    manifest = os.path.join(a.corpus, 'corpus.json')
    if os.path.exists(manifest):
        listed = set(c['name'] for c in json.load(open(manifest)))
        stray = [n for n in names if n not in listed]
        if stray:
            print('not in corpus.json, left out: ' + ', '.join(stray), file=sys.stderr)
        lost = listed - set(names)
        names = sorted(listed)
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
    if not names:
        sys.exit('no image to ' + a.command)
    return images_dir, names, lost

def run_tool(a, image, outs):
    t = time.time()
    options = ['-o', outs[0]]
    for (option, _, _, _), out in zip(a.outputs[1:], outs[1:]):
        options += [option, out]
    try:
        p = subprocess.run([a.tool] + options + a.tool_args + [image], capture_output=True, timeout=a.timeout)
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

def process(a, images_dir, name, is_lost):
    """One run of the tool on an image, and a result for each of its outputs"""
    if is_lost:
        why = 'listed in corpus.json, but not in images/'
        return [dict(name=name, status='failed', detail=why, seconds=0) for _ in a.outputs]
    outs = [os.path.join(work, 'new', name + '.snap') for _, _, work, _ in a.outputs]
    kept = os.path.join(a.snapshots, name + '.snap') if a.snapshots and a.command == 'record' else None
    if kept and len(outs) == 1 and os.path.exists(kept):
        shutil.copyfile(kept, outs[0])
        return [compare(a, name, outs[0], a.golden, None, 0)]
    rc, why, dt = run_tool(a, os.path.join(images_dir, name), outs)
    if rc != 0 or not all(os.path.exists(out) for out in outs):
        return [dict(name=name, status='failed', detail=why, seconds=dt) for _ in outs]
    return [compare(a, name, out, golden_dir, os.path.join(work, 'diffs'), dt)
            for out, (_, golden_dir, work, _) in zip(outs, a.outputs)]

def compare(a, name, out, golden_dir, diff_dir, dt):
    new_dir = os.path.dirname(out)
    golden = os.path.join(golden_dir, name + '.snap.gz')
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

def report(a, results, work, label, seconds):
    """Prints the summary of one output and writes its results.json"""
    counts = collections.Counter(r['status'] for r in results)
    summary = ', '.join(f'{k} {v}' for k, v in sorted(counts.items()))
    print(f'{label}{a.command}: {len(results)} images in {seconds:.1f}s: {summary}')
    for status in ('failed', 'changed', 'new'):
        rows = [r for r in results if r['status'] == status]
        if rows:
            print(f'{status}:')
            for r in rows[:50]:
                print(f"  {r['name']}  {r.get('detail', '')}")
            if len(rows) > 50:
                print(f'  ... and {len(rows) - 50} more')
    if counts['changed']:
        print(f"diffs: {os.path.abspath(os.path.join(work, 'diffs'))}")
    json.dump(results, open(os.path.join(work, 'results.json'), 'w'), indent=1)

def main():
    a = parse_args()
    images_dir, names, lost = select_images(a)
    for _, golden_dir, work, _ in a.outputs:
        for d in (os.path.join(work, 'new'), os.path.join(work, 'diffs')):
            shutil.rmtree(d, ignore_errors=True)
            os.makedirs(d)
        if a.command == 'record':
            os.makedirs(golden_dir, exist_ok=True)

    t0 = time.time()
    with ThreadPoolExecutor(a.jobs) as ex:
        per_image = list(ex.map(lambda n: process(a, images_dir, n, n in lost), names))
    seconds = time.time() - t0
    ok = 'recorded' if a.command == 'record' else 'same'
    passed = True
    # The snapshot's summary comes last, so a caller reading the last summary line reads the snapshot's
    for i in reversed(range(len(a.outputs))):
        results = [rows[i] for rows in per_image]
        report(a, results, a.outputs[i][2], (a.outputs[i][3] + ' ') if i else '', seconds)
        passed = passed and all(r['status'] == ok for r in results)
    sys.exit(0 if passed else 1)

if __name__ == '__main__':
    main()
