"""Audits the info texts and messages in qt snapshot baselines, and in the brute-force ones, where text the
search appends to an item's info shows an info that ended in a line break as an empty line: harness.py audit
runs it.

Every info line of a tree item ("  | ..."), every message and the security and FIT sections are reduced to
shapes (numbers, GUIDs and hex dumps replaced), checked against style rules and spelled against the system
dictionary. It writes to the output directory:
  templates.txt  every distinct line shape, with count, image count and an example
  labels.txt     every distinct "Label:" with count
  words.txt      words not in the system dictionary, with count and example
  anomalies.txt  lines that break a rule, grouped by rule, with examples
The baselines already hold every text, so a whole corpus takes a few minutes and parses no image.
"""
import collections
import functools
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


# An info line's label. Names the rule below can't know keep their own spelling, and a word that is an acronym
# is one wherever it stands
LABEL = re.compile(r'^([A-Za-z][^:]{0,60}):')
# A line of the FIT and Security tabs can hold several, with commas between them and inside brackets
TAB_LABEL = re.compile(r'(?:^|, )([A-Za-z](?:[^:,(]|\([^)]*\)){0,80}):(?= |$)')
FIT_ROW = re.compile(r'^\[[0-9.-]*\] \| (?:[^|]*\| ){5}')
LABELS = 'label not written as words'
LABEL_NAMES = {'GbE', 'DevExp1', 'DevExp2', 'Qx', 'Qy', 'uSWID', 'xHCI',
               # Functions of Intel's firmware support package
               'FspInit', 'FspMemoryInit', 'FspMultiPhaseMemInit', 'FspMultiPhaseSiInit', 'FspSiliconInit',
               'NotifyPhase', 'TempRamExit', 'TempRamInit'}
ACRONYMS = {'ACM', 'API', 'BIOS', 'BPM', 'CPU', 'CRC', 'CRC32', 'DMA', 'FFS', 'GUID', 'IBB', 'ID', 'IV', 'KM',
            'NVRAM', 'OBB', 'OEM', 'PCI', 'PMDA', 'PSP', 'ROM', 'RSA', 'SHA', 'SHA256', 'SKU', 'SVN', 'TPM',
            'UEFI', 'UMA', 'VSCC', 'XMSS'}


# Info lines are short enough for the GUI's info pane. A hash, key or GUID alone on its line, a hex dump and a text
# read from the image, which the label names, can't be broken
MAX_INFO_LINE = 60
LONG = 'info line over %d characters' % MAX_INFO_LINE
ONE_HASH = re.compile(r'^ *[A-Za-z][^:]*: (?:[0-9A-Fa-f]{32,}|[0-9A-F]{8}(?:-[0-9A-F]{4}){3}-[0-9A-F]{12})$')
DUMP_LINE = re.compile(r'^ *(?:[A-Za-z][^:]*: )?(?:[0-9A-F]{2} )+[0-9A-F]{2}$')
IMAGE_TEXTS = {'Build', 'Build path', 'Compiler', 'Default text', 'Description', 'Firmware name', 'First message',
               'Image ID name', 'Issuer', 'Module name', 'Name', 'Package version name', 'Second message',
               'Signer', 'Signing script', 'Text', 'Value', 'Variable name', 'Version name', 'Version string',
               'Volume name'}


TITLES = [title for title, _ in RULES] + ['hex and decimal disagree', 'empty info line', LABELS, LONG]


def too_long(line):
    """Whether an info line is over the limit and could have been broken"""
    if len(line) <= MAX_INFO_LINE or ONE_HASH.match(line) or DUMP_LINE.match(line):
        return False
    label = line.split(':', 1)[0].strip()
    # PCD tokens and the strings of SMBIOS structures are named by the image, or numbered
    return label not in IMAGE_TEXTS and not re.fullmatch(r'Pcd[A-Za-z0-9]+|String [0-9]+', label)


def label_fault(label):
    """The first word of a label that isn't written the way the others are, or None. Labels are words with one
    capital letter at the start, and acronyms in capitals: "Number of entries", "Region ID". Every part of a name
    joined with underscores starts with a capital letter: "Platform_ID". The tokens of PCD databases have the names
    that EDK2 gives them."""
    for i, word in enumerate(re.findall(r"[A-Za-z0-9_']+", label)):
        if word in LABEL_NAMES or re.fullmatch(r'[0-9A-F]+h|Pcd[A-Za-z0-9]+', word):
            continue
        for part in word.split('_'):
            part = re.sub(r"'s?$", '', part)
            if not part or re.fullmatch(r'[A-Z0-9]+|[A-Z0-9]{2,}s', part):
                continue
            starts = i == 0 or '_' in word
            if not re.fullmatch(r'[A-Z][a-z]+[0-9]*' if starts else r'[a-z]+[0-9]*', part) \
                    or part.upper() in ACRONYMS:
                return word
    return None


def labels_of(line):
    """The labels of a snapshot line: of an item's info, a row of the FIT tab or a line of the Security tab"""
    if line.startswith('  | '):
        m = LABEL.match(line[4:])
        return [m.group(1)] if m else []
    if line.startswith('| '):
        return TAB_LABEL.findall(line[2:])
    row = FIT_ROW.match(line)
    return TAB_LABEL.findall(line[row.end():]) if row else []


def wrong_labels(path):
    """{label: word at fault} of the info lines a check's diff adds, or of all info lines of a new snapshot"""
    mark = '+' if path.endswith('.diff') else ''
    wrong = {}
    with open(path, encoding='utf-8', errors='replace') as fh:
        for line in fh:
            for label in labels_of(line[len(mark):].rstrip('\n')) if line.startswith(mark) else []:
                if label not in wrong:
                    wrong[label] = label_fault(label)
    return {label: word for label, word in wrong.items() if word}


def long_lines(path):
    """{label: line} of the lines over the limit that a check's diff adds, or of a new snapshot: one per label"""
    mark = '+  | ' if path.endswith('.diff') else '  | '
    found = {}
    with open(path, encoding='utf-8', errors='replace') as fh:
        for line in fh:
            text = line[len(mark):].rstrip()
            if line.startswith(mark) and too_long(text):
                found.setdefault(text.split(':', 1)[0].strip(), text)
    return found


def shape(line):
    s = GUID.sub('<GUID>', line)
    if HEXDUMP.match(s.strip()):
        return '<HEXDUMP>'
    s = HEXH.sub('<H>', s)
    s = DEC.sub('<D>', s)
    return s


@functools.lru_cache(maxsize=1 << 18)
def line_facts(kind, line, raw):
    """What the audit notes about a line: its shape, its labels, its words, and (rule, shape) for each rule it
    breaks. Most lines of a snapshot are in many others too, so every line is looked at once per process"""
    key = kind + '\t' + shape(line)
    named = LABEL.findall(line) if kind == 'message' else []
    found = []
    for label in labels_of(raw):
        named.append(label)
        if label_fault(label):
            found.append((LABELS, kind + '\t' + shape(label)))
    spelled = [w.lower() for w in re.findall(r'\b[A-Za-z][a-z]{2,}\b', GUID.sub('', line))]
    found += [(title, key) for title, rx in RULES if rx.search(line)]
    if kind == 'info' and too_long(line):
        found.append((LONG, kind + '\t' + line.split(':', 1)[0]))
    if any(int(h, 16) != int(d) for h, d in HEX_DEC.findall(line)):
        found.append(('hex and decimal disagree', key))
    return key, named, spelled, found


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
            elif section == 'security':
                line, kind = raw, section
            else:
                continue
            key, named, spelled, found = line_facts(kind, line, raw)
            templates[key] += 1
            tmpl_ex.setdefault(key, (name, item, line))
            labels.update(named)
            for w in spelled:
                words[w] += 1
                word_ex.setdefault(w, (name, line))
            for title, found_shape in found:
                hits[title].setdefault(found_shape, (name, item, line))
            if kind == 'info' and not line.strip():
                hits['empty info line'].setdefault(kind + '\t' + item.split('] ', 1)[-1].split(' | ')[0],
                                                   (name, item, line))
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
        for title in TITLES:
            d = hits.get(title, {})
            fh.write(f'=== {title}: {len(d)} shapes\n')
            for k, (name, item, line) in sorted(d.items())[:400]:
                fh.write(f'  {k}\n      {name} {item[:90]}\n      {line[:200]}\n')
    log(f'{len(paths)} snapshots, {len(templates)} shapes, {len(labels)} labels, written to {out}')
    for title in TITLES:
        log(f'{len(hits.get(title, {})):6}  {title}')
    return hits
