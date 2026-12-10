"""Audits the info texts and messages in nonqt snapshot baselines, and in the brute-force ones, where text the
search appends to an item's info shows an info that ended in a line break as an empty line: harness.py audit
runs it.

Every info line of a tree item ("  | ..."), every message and the security and FIT sections are reduced to
shapes (numbers, GUIDs and hex dumps replaced), checked against style rules and spelled against the system
dictionary. It writes to the output directory:
  templates.txt  every distinct line shape, with count, image count and an example
  labels.txt     every distinct "Label:" with count
  words.txt      words not in the system dictionary, with count and example
  anomalies.txt  lines that break a rule, grouped by rule, with examples
A whole corpus takes seconds, because the baselines already hold every text.
"""
import collections
import gzip
import multiprocessing
import os
import re

GUID = re.compile(r'\b[0-9A-F]{8}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{12}\b')
HEXH = re.compile(r'\b[0-9A-F]+h\b')
DEC = re.compile(r'\b\d+\b')
HEXDUMP = re.compile(r'^(?:[0-9A-F]{2} )*[0-9A-F]{2}$')
HEX_DEC = re.compile(r'\b([0-9A-F]+)h \((-?\d+)\)')

RULES = [
    ("percent sign (format leftover)", re.compile(r'%')),
    ("hex value with stray letter", re.compile(r'\b[0-9A-Fa-f]*[0-9A-F][G-Zg-gi-z][0-9A-Fa-f]*h?\b(?<!\bh)')),
    ("hex with X inside", re.compile(r'\b[0-9A-F]+X[0-9A-F]*h\b')),
    ("sign-extended 64-bit value", re.compile(r'\bFFFFFFFF[0-9A-F]{8}h\b')),
    ("lowercase hex with h", re.compile(r'\b(?=[0-9a-f]*\d)(?=[0-9a-f]*[a-f])[0-9a-f]+h\b')),
    ("0x prefix", re.compile(r'\b0x[0-9A-Fa-f]')),
    ("bare hex without h", re.compile(r'(?<![-\w])(?=[0-9A-F]*\d)(?=[0-9A-F]*[A-F])[0-9A-F]{2,}(?![-\w])')),
    ("double space", re.compile(r'\S  +\S')),
    ("trailing space", re.compile(r' $')),
    ("space before colon or comma", re.compile(r'\S [:,](?!\S)')),
    ("no space after colon", re.compile(r'^[A-Za-z][^:]*:(?=[A-Za-z])')),
    ("empty value", re.compile(r'^[^:]+:\s*$')),
    ("empty or unbalanced parens", re.compile(r'\(\s*\)|\([^)]*$|^[^(]*\)')),
    ("doubled punctuation", re.compile(r'([,:;.])\s*\1')),
    ("repeated word", re.compile(r'\b(\w+) \1\b', re.I)),
    ("negative number", re.compile(r'(?<![\w-])-\d')),
    ("nonprintable", re.compile(r'[\x00-\x08\x0b-\x1f\x7f�]')),
]


def shape(line):
    s = GUID.sub('<GUID>', line)
    if HEXDUMP.match(s.strip()):
        return '<HEXDUMP>'
    s = HEXH.sub('<H>', s)
    s = DEC.sub('<D>', s)
    return s


def scan(path):
    name = os.path.basename(path)[:-len('.snap.gz')]
    templates = collections.Counter()
    tmpl_ex = {}
    labels = collections.Counter()
    words = collections.Counter()
    word_ex = {}
    hits = collections.defaultdict(dict)
    section = None
    item = ''
    with gzip.open(path, 'rt', encoding='utf-8', errors='replace') as fh:
        for raw in fh:
            raw = raw.rstrip('\n')
            if raw.startswith('## '):
                section = raw[3:].strip()
                continue
            if section == 'tree':
                if raw.startswith('['):
                    item = raw
                    line = raw.split('] ', 1)[-1]
                    kind = 'item'
                elif raw.startswith('  | '):
                    line = raw[4:]
                    kind = 'info'
                else:
                    continue
            elif section == 'messages' and raw.startswith('['):
                line, kind = raw.split('] ', 1)[-1], 'message'
            elif section in ('security', 'fit'):
                line, kind = raw, section
            else:
                continue
            key = kind + '\t' + shape(line)
            templates[key] += 1
            tmpl_ex.setdefault(key, (name, item, line))
            m = re.match(r'^([A-Za-z][^:]{0,60}):', line)
            if m and kind != 'item':
                labels[m.group(1)] += 1
            for w in re.findall(r'\b[A-Za-z][a-z]{2,}\b', GUID.sub('', line)):
                words[w.lower()] += 1
                word_ex.setdefault(w.lower(), (name, line))
            for title, rx in RULES:
                if rx.search(line):
                    hits[title].setdefault(kind + '\t' + shape(line), (name, item, line))
            if kind == 'info' and not line.strip():
                hits['empty info line'].setdefault(kind + '\t' + item.split('] ', 1)[-1].split(' | ')[0],
                                                   (name, item, line))
            for h, d in HEX_DEC.findall(line):
                if int(h, 16) != int(d):
                    hits['hex and decimal disagree'].setdefault(kind + '\t' + shape(line), (name, item, line))
    return templates, tmpl_ex, labels, words, word_ex, hits


def audit(out, dirs, log=print):
    paths = sorted(os.path.join(d, f) for d in dirs for f in os.listdir(d) if f.endswith('.snap.gz'))
    templates = collections.Counter()
    tmpl_ex, word_ex = {}, {}
    labels, words = collections.Counter(), collections.Counter()
    hits = collections.defaultdict(dict)
    img_count = collections.Counter()
    with multiprocessing.Pool() as pool:
        for t, te, l, w, we, h in pool.imap_unordered(scan, paths, chunksize=4):
            templates.update(t)
            for k in t:
                img_count[k] += 1
            for k, v in te.items():
                tmpl_ex.setdefault(k, v)
            labels.update(l)
            words.update(w)
            for k, v in we.items():
                word_ex.setdefault(k, v)
            for title, d in h.items():
                for k, v in d.items():
                    hits[title].setdefault(k, v)
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, 'templates.txt'), 'w') as fh:
        for k, n in sorted(templates.items(), key=lambda kv: kv[0]):
            name, item, line = tmpl_ex[k]
            fh.write(f'{n:8} {img_count[k]:5}  {k}\n           e.g. {name}: {line}\n')
    with open(os.path.join(out, 'labels.txt'), 'w') as fh:
        for k, n in sorted(labels.items(), key=lambda kv: kv[0].lower()):
            fh.write(f'{n:8}  {k}\n')
    dictwords = set()
    if os.path.exists('/usr/share/dict/words'):
        with open('/usr/share/dict/words') as f:
            dictwords = {w.strip().lower() for w in f}
    with open(os.path.join(out, 'words.txt'), 'w') as fh:
        for w, n in sorted(words.items()):
            if w not in dictwords:
                name, line = word_ex[w]
                fh.write(f'{n:8}  {w:20}  e.g. {name}: {line[:150]}\n')
    with open(os.path.join(out, 'anomalies.txt'), 'w') as fh:
        for title, _ in RULES + [('hex and decimal disagree', None), ('empty info line', None)]:
            d = hits.get(title, {})
            fh.write(f'=== {title}: {len(d)} shapes\n')
            for k, (name, item, line) in sorted(d.items())[:400]:
                fh.write(f'  {k}\n      {name} {item[:90]}\n      {line[:200]}\n')
    log(f'{len(paths)} snapshots, {len(templates)} shapes, {len(labels)} labels, written to {out}')
    for title, _ in RULES + [('hex and decimal disagree', None), ('empty info line', None)]:
        log(f'{len(hits.get(title, {})):6}  {title}')
    return hits
