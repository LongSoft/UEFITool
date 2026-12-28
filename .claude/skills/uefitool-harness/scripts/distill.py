"""The quick set: corpus images that together reach what the whole corpus reaches, for checks while iterating.

An image's features are the branch directions it takes in the parser sources, in normal and in brute-force
parsing (each outcome of each condition, as coverage-guided fuzzers count edges), and the shapes of its trees
in the baselines: item types, messages, records, info keys, FIT entry types and security lines.
A greedy cover takes the image with the most features still uncovered per second of parsing, until every
feature of the corpus is covered. harness.py runs it (distill, distill --add, check --quick)."""
import heapq, json, os, re, subprocess, time
from concurrent.futures import ThreadPoolExecutor

import info_audit, snapread

QUICK_SET = os.path.join('meta', 'quick-set.json')
# Lines of parser sources changed since the distill after which the quick set may miss what a change touches
REDISTILL_LINES = 1000
# A run shorter than this counts as this long, so a tiny image doesn't win on a rounding error
MIN_SECONDS = 0.05
# The parser sources whose changes count toward distilling again. A `*` of a git pathspec crosses folders, so
# these reach the format and compression folders too, and their unit tests are left out
PARSER_PATHS = ('common/*.cpp', 'common/*.h', ':(exclude)*_tests.cpp')
# Digests and keys printed whole, which differ in every image
HEX_RUN = re.compile(r'\b[0-9A-Fa-f]{16,}\b')


def shape(text):
    return HEX_RUN.sub('<X>', info_audit.shape(text))


def tree_features(text, prefix=''):
    """The shapes of a snapshot: numbers and GUIDs reduced, and info lines by key only, since their values
    hold names and versions that would make every image look unique"""
    parts = snapread.sections(text)
    features = set()
    for line in parts.get('tree', []):
        m = snapread.ITEM.match(line)
        if m:
            fields = [f.strip() for f in m.group(2).split(' | ')]
            features.add('item:' + fields[0])
            # An entry of the FIT is named after what it leads to
            if fields[0].split(' /')[0] == 'FIT entry' and len(fields) > 1:
                features.add('fit:' + shape(fields[1]))
            continue
        s = line.strip()
        if s.startswith('record: '):
            features.add('record:' + shape(s[len('record: '):]))
        elif s.startswith('| ') and ':' in s:
            features.add('info:' + shape(s[2:].split(':', 1)[0].strip()))
    for line in parts.get('messages', []):
        m = snapread.ITEM.match(line)
        features.add('message:' + shape(m.group(2) if m else line))
    for line in parts.get('security', []):
        if line.strip():
            features.add('security:' + shape(line.strip()))
    return set(prefix + f for f in features)


def lcov_branches(text, repo, prefix=''):
    """The branch directions taken in llvm-cov's lcov export, as 'prefix' + 'path:line:block:branch' with
    repo-relative paths. A condition's two outcomes are two branches, so an image that only ever takes one
    direction differs from one that takes both, though both reach the same lines."""
    out, source = set(), None
    for line in text.splitlines():
        if line.startswith('SF:'):
            source = os.path.relpath(line[3:], repo)
        elif line.startswith('BRDA:') and source:
            number, block, branch, taken = line[5:].split(',')[:4]
            if taken not in ('-', '0'):
                out.add('%s%s:%s:%s:%s' % (prefix, source, number, block, branch))
    return out


class Features:
    """Feature strings numbered once, and each image's features as the bits of one int: the branch directions of
    the whole corpus as sets of strings would take gigabytes"""

    def __init__(self):
        self.ids, self.names = {}, []

    def mask(self, features):
        data = bytearray()
        for f in features:
            i = self.ids.get(f)
            if i is None:
                i = self.ids[f] = len(self.names)
                self.names.append(f)
            if i >> 3 >= len(data):
                data.extend(bytes((i >> 3) + 1 - len(data)))
            data[i >> 3] |= 1 << (i & 7)
        return int.from_bytes(bytes(data), 'little')

    def decode(self, mask, show=5):
        """The first features of a mask, sorted"""
        found = [self.names[i] for i, bit in enumerate(reversed(bin(mask)[2:])) if bit == '1']
        return sorted(found)[:show]


def count(mask):
    return bin(mask).count('1')


def cover(features, seconds):
    """The images to take, in order: each time the one with the most uncovered features per second, ties by
    name, until every feature of any image is covered. Features are sets or masks. Gains only shrink, so a
    stale gain at the top of the heap is computed again before it is trusted (the lazy greedy)."""
    table = Features()
    masks = {n: fs if isinstance(fs, int) else table.mask(fs) for n, fs in features.items()}
    uncovered = 0
    for m in masks.values():
        uncovered |= m
    heap = [(-count(m) / max(seconds.get(n, 0.0), MIN_SECONDS), n) for n, m in masks.items()]
    heapq.heapify(heap)
    chosen = []
    while uncovered and heap:
        _, name = heapq.heappop(heap)
        gain = count(masks[name] & uncovered) / max(seconds.get(name, 0.0), MIN_SECONDS)
        if gain == 0:
            continue
        if heap and gain < -heap[0][0]:
            heapq.heappush(heap, (-gain, name))
            continue
        chosen.append(name)
        uncovered &= ~masks[name]
    return chosen


def new_features(masks, quick_mask, table, show=5):
    """For each new image, the first features the quick set doesn't reach; empty for an image the quick set
    already covers, which stays in the full corpus only"""
    return {name: table.decode(mask & ~quick_mask, show) for name, mask in masks.items()}


def new_features_in_turn(masks, quick_mask, table, show=5):
    """new_features() for images added together: each is held against the set with the ones that joined before
    it, the one with the most to bring first. A family of images much alike would join as a whole otherwise"""
    decisions, left = dict.fromkeys(masks, []), dict(masks)
    while left:
        name = max(sorted(left), key=lambda n: count(left[n] & ~quick_mask))
        decisions.update(new_features({name: left[name]}, quick_mask, table, show))
        quick_mask |= left.pop(name)
    return decisions


def load(corpus):
    path = os.path.join(corpus, QUICK_SET)
    if not os.path.exists(path):
        return None
    with open(path) as f:
        return json.load(f)


def save(corpus, quick):
    path = os.path.join(corpus, QUICK_SET)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + '.tmp', 'w') as f:
        json.dump(quick, f, indent=1, sort_keys=True)
        f.write('\n')
    os.replace(path + '.tmp', path)


def quick_names(quick, names):
    """The corpus images a quick check takes: the quick set's, and every image added since the distill"""
    known, picked = set(quick['known']), set(quick['images'])
    return [n for n in names if n in picked or n not in known]


def changed_lines(repo, commit):
    """Lines of the parser sources added or removed since commit, working tree included"""
    r = subprocess.run(['git', '-C', repo, 'diff', '--numstat', commit, '--'] + list(PARSER_PATHS),
                       capture_output=True, text=True)
    total = 0
    for line in r.stdout.splitlines():
        added, removed = line.split('\t')[:2]
        if added.isdigit() and removed.isdigit():
            total += int(added) + int(removed)
    return total


def advice(quick, lines, threshold=REDISTILL_LINES):
    """Reasons to distill again from the full corpus: parser sources changed past the threshold, or kinds of
    change a full check made that no image of the quick set shows"""
    reasons = []
    if lines >= threshold:
        reasons.append('the parser sources changed by %d lines since the distill (at %s), %d or more move what '
                       'images reach' % (lines, quick['commit'][:7], threshold))
    if quick.get('missed'):
        reasons.append('a full check made changes no image of the quick set shows, such as: '
                       + '; '.join(quick['missed'][:3]))
    return reasons


def line_shape(line):
    """The shape of one snapshot line: an item or message line by what precedes its name, an info line by its
    key, anything else whole. Item names differ in every image, so they would make every change look new."""
    s = line.strip()
    m = snapread.ITEM.match(s)
    if m:
        return 'item:' + shape(m.group(2).split(' | ')[0].strip())
    if s.startswith('| ') and ':' in s:
        return 'info:' + shape(s[2:].split(':', 1)[0].strip())
    return shape(s)


def diff_shapes(diff):
    """The shapes of the lines a snapshot diff adds and removes"""
    out = set()
    for line in diff.splitlines():
        if line[:1] in ('+', '-') and not line.startswith(('+++', '---')):
            out.add(line[0] + line_shape(line[1:]))
    return out


def note_missed(quick, shapes_by_image, keep=20):
    """Remembers the kinds of change a full check made that no image of a quick check shows (the shapes of
    their diff lines); true when there were any. Images outside the quick set change with nearly every parser
    change, so their count alone says nothing."""
    names = set(quick_names(quick, list(shapes_by_image)))
    everywhere, in_quick = set(), set()
    for name, shapes in shapes_by_image.items():
        everywhere |= shapes
        if name in names:
            in_quick |= shapes
    missed = sorted(everywhere - in_quick)
    if missed:
        quick['missed'] = sorted(set(quick.get('missed', [])) | set(missed))[:keep]
    return bool(missed)


def profile(binary, images, prof_dir, jobs, options=(), timeout=900):
    """Parses every image with the coverage build, a profile of its own each; {image: (profile, seconds)}"""
    os.makedirs(prof_dir, exist_ok=True)
    for f in os.listdir(prof_dir):
        os.remove(os.path.join(prof_dir, f))

    def one(item):
        i, path = item
        raw = os.path.join(prof_dir, '%05d.profraw' % i)
        env = dict(os.environ, LLVM_PROFILE_FILE=raw)
        started = time.time()
        try:
            subprocess.run([binary] + list(options) + [path], env=env, stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, timeout=timeout)
        except subprocess.TimeoutExpired:
            pass
        return path, (raw, time.time() - started)

    with ThreadPoolExecutor(jobs) as pool:
        return dict(pool.map(one, enumerate(images)))


def profile_branches(profdata_tool, cov_tool, binary, raw, sources, repo, prefix=''):
    """The branch directions one profile takes in the sources, None for a profile that can't be read"""
    data = raw[:-len('.profraw')] + '.profdata'
    if not os.path.exists(raw):
        return None
    merged = subprocess.run([profdata_tool, 'merge', '-sparse', '-o', data, raw],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.remove(raw)
    if merged.returncode != 0:
        # A run that crashed or timed out can leave a damaged profile
        return None
    r = subprocess.run([cov_tool, 'export', '-format=lcov', '-skip-functions', '-instr-profile', data, binary]
                       + sources, capture_output=True, text=True)
    os.remove(data)
    return lcov_branches(r.stdout, repo, prefix) if r.returncode == 0 else None
