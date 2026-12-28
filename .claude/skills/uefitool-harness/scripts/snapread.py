"""Reading uefitool_snapshot output: the items of a snapshot with their fields, the item that covers an image
offset, and searches over every baseline of a set. harness.py calls these.

An item is a dict: path ('0.2.11'), depth, type, subtype, name (the rest of its tree line), offset, base
(None inside compressed data), header, body, tail and uncompressed sizes, align, compressed, coverage
('full:valid', None for an item no hash or signature covers), records (the texts of its record lines), pdata
(those joined with '; ', or the parsing-data line of a snapshot older than the record lines), info (its info
lines), messages (the texts of its messages) and holder (the type and subtype of the item around it, if any).
"""
import ast
import collections
import gzip
import os
import re
import sys
from concurrent.futures import ProcessPoolExecutor

ITEM = re.compile(r'^\[([0-9.]+)\] ?(.*)$')


def read(path):
    """The text of a snapshot, gzipped (.snap.gz, as baselines are) or not (.snap, as check writes them)"""
    opener = gzip.open if path.endswith('.gz') else open
    with opener(path, 'rt', errors='replace') as f:
        return f.read()


def sections(text):
    """{'tree': [lines], 'messages': [...], 'security': ..., 'addresses': ..., 'result': ...}"""
    out, name = {}, None
    for line in text.split('\n'):
        if line.startswith('## '):
            name = line[3:].strip()
            out[name] = []
        elif name is not None:
            out[name].append(line)
    return out


def value(text):
    """A field value: hex with an h suffix, a CRC after a colon dropped, '-' as None, decimal otherwise"""
    text = text.split(':', 1)[0]
    if text == '-':
        return None
    if re.match(r'^[0-9A-F]+h$', text):
        return int(text[:-1], 16)
    return int(text) if text.isdigit() else text


def parse(text):
    """The items of a snapshot in tree order, each with its messages"""
    parts = sections(text)
    items, by_path, item = [], {}, None
    for line in parts.get('tree', []):
        m = ITEM.match(line)
        if m:
            fields = m.group(2).split(' | ')
            kind = fields[0].split(' / ', 1)
            around = by_path.get(m.group(1).rpartition('.')[0])
            item = dict(path=m.group(1), depth=m.group(1).count('.'), type=kind[0].strip(),
                        subtype=kind[1].strip() if len(kind) > 1 else '', name=' | '.join(fields[1:]).strip(),
                        offset=0, base=None, header=0, body=0, tail=0, uncompressed=None, align=None,
                        compressed=0, coverage=None, records=[], pdata='', info=[], messages=[],
                        holder=(around['type'], around['subtype']) if around else None)
            items.append(item)
            by_path[item['path']] = item
            continue
        if item is None:
            continue
        stripped = line.strip()
        if stripped.startswith('|'):
            item['info'].append(stripped[2:])
        elif stripped.startswith('record: '):
            item['records'].append(stripped[8:])
            item['pdata'] = '; '.join(item['records'])
        elif stripped.startswith('pdata: '):
            item['pdata'] = stripped[7:]
        elif stripped.startswith(('offset=', 'header=')):
            for token in stripped.split():
                key, _, raw = token.partition('=')
                item[key] = raw if key == 'coverage' else value(raw)
    for line in parts.get('messages', []):
        m = ITEM.match(line)
        if m and m.group(1) in by_path:
            by_path[m.group(1)]['messages'].append(m.group(2))
    return items


def size(item):
    return (item['header'] or 0) + (item['body'] or 0) + (item['tail'] or 0)


def covering(items, offset):
    """The items whose bytes in the image hold offset, outermost first; items in compressed data have no
    place in the image"""
    return [i for i in items if i['base'] is not None and not i['compressed'] and
            i['base'] <= offset < i['base'] + size(i)]


def covering_unpacked(items, parent, position):
    """The items that hold position in the uncompressed data of parent, outermost first. A child's offset counts
    from its parent's start with the uncompressed data in place of the body, and an item with uncompressed data
    of its own holds its children there, so the chain ends at it"""
    children = {}
    for i in items:
        if '.' in i['path']:
            children.setdefault(i['path'].rsplit('.', 1)[0], []).append(i)
    chain, current, pos = [], parent, position + (parent['header'] or 0)
    while True:
        hit = [c for c in children.get(current['path'], []) if c['offset'] <= pos < c['offset'] + size(c)]
        if not hit:
            return chain
        current = hit[0]
        chain.append(current)
        if current['uncompressed'] is not None:
            return chain
        pos -= current['offset']


def item_bytes(items, item, image, unpacked, part='body'):
    """An item's header, body or whole bytes: from the image, or for an item inside compressed data from the
    uncompressed data of its nearest ancestor that has some (unpacked(path) reads it), its children's offsets
    added up from there"""
    if item['base'] is not None:
        start, data = item['base'], image
    else:
        chain = ancestors(items, item)
        holder = [n for n, i in enumerate(chain) if i['uncompressed'] is not None][-1]
        below = chain[holder + 1:] + [item]
        start = sum(i['offset'] for i in below) - (chain[holder]['header'] or 0)
        data = unpacked(chain[holder]['path'])
    header, body = item['header'] or 0, item['body'] or 0
    return {'header': data[start:start + header], 'body': data[start + header:start + header + body],
            'whole': data[start:start + size(item)]}[part]


def ancestors(items, item):
    """The items above item, outermost first"""
    by_path = {i['path']: i for i in items}
    parts = item['path'].split('.')
    return [by_path['.'.join(parts[:n])] for n in range(1, len(parts)) if '.'.join(parts[:n]) in by_path]


def subtree(items, item):
    """item and the items below it"""
    prefix = item['path'] + '.'
    return [i for i in items if i is item or i['path'].startswith(prefix)]


def kind(item):
    return item['type'] + ('/' + item['subtype'] if item['subtype'] else '')


def describe(item):
    base = '%Xh' % item['base'] if item['base'] is not None else '-'
    return '[%s] %s %s base=%s size=%Xh' % (item['path'], kind(item), item['name'], base, size(item))


def info_field(items, item, name):
    """The value of the first 'name: value' info line in item's subtree"""
    for i in subtree(items, item):
        for line in i['info']:
            if line.startswith(name + ': '):
                return line[len(name) + 2:]
    return None


def folded(text):
    """A message with its GUIDs, hex values and numbers taken out, apart from the number of the message itself"""
    text = re.sub(r'[0-9A-F]{8}(-[0-9A-F]{4}){3}-[0-9A-F]{12}', 'GUID', text)
    return re.sub(r'\b[0-9A-F]+h\b|(?<![A-Z]-)\b\d+\b', 'N', text)


def review_key(line):
    """What a removed and an added line have in common when the line only moved: an item's type and name, a
    message without its numbers, or the parse status. None for the lines that belong to an item"""
    if line.startswith('parse='):
        return line.split(' ')[0]
    m = re.match(r'^\[(?:[0-9.]+|-)\] (.*)$', line)
    if not m:
        return None
    fields = m.group(1).split(' | ')
    return folded(m.group(1)) if ':' in fields[0] else ' | '.join(fields[:2]).strip()


def unpaired(diff):
    """(what went away, what is new) of a snapshot's unified diff, counted by review_key: items and messages
    without a counterpart among the added lines, and messages and parse statuses without one among the removed"""
    removed, added = collections.Counter(), collections.Counter()
    for line in diff.split('\n'):
        if line[:1] not in ('+', '-') or line.startswith(('+++', '---')):
            continue
        key = review_key(line[1:])
        if key is not None:
            (removed if line[0] == '-' else added)[key] += 1
    news = added - removed
    return dict(removed - added), {k: n for k, n in news.items() if ':' in k.split(' | ')[0] or k[:6] == 'parse='}


def changed_marks(old_text, new_text):
    """How many items got another coverage mark, by (kind, old mark, new mark), '-' for none. Items are matched by
    kind, name and place, so one that only moved to another path keeps its mark"""
    marks = {}
    for item in parse(old_text):
        marks.setdefault(item_key(item), []).append(item['coverage'] or '-')
    changed = collections.Counter()
    for item in parse(new_text):
        before = marks.get(item_key(item))
        if not before:
            continue
        old, new = before.pop(0), item['coverage'] or '-'
        if old != new:
            changed[kind(item), old, new] += 1
    return dict(changed)


# A line of the info that says whether a hash or signature is right
RESULT_LINE = re.compile(r'\s*([^:]*(?:[Hh]ash|[Ss]ignature|[Dd]igest|HMAC|SHA)[^:]*): '
                         r'(valid|invalid|not verified)\b')


def unrecorded(items):
    """(kind, label, result) of the hashes and signatures whose result an item's info shows, while no integrity
    record of the item or of one below it says which bytes they cover. Items in unpacked data can't have records"""
    recorded = set()
    for item in items:
        path = item['path'] if any(r.startswith('integrity ') for r in item['records']) else ''
        while path:
            recorded.add(path)
            path = path.rpartition('.')[0]
    found = []
    for item in items:
        if item['path'] in recorded or item['base'] is None:
            continue
        results = [RESULT_LINE.match(line) for line in item['info']]
        found += [(kind(item), m.group(1).strip(), m.group(2)) for m in results if m]
    return found


def _unrecorded_one(job):
    return collections.Counter((k, re.sub(r'[0-9]+', 'N', label), result)
                               for k, label, result in unrecorded(parse(read(job[0]))))


def line_kind(line):
    """What a snapshot line is, for counting the lines a change adds or removes: an item line by its type, a
    message by its level, number and text with numbers, hex values and GUIDs taken out, an info line by its key"""
    # Messages are "error VOL-003: text" and may have no item ([-]); an item's type and subtype hold no colon
    m = re.match(r'^\[([0-9.]+|-)\] ?(.*)$', line)
    if m and ':' not in m.group(2).split(' | ')[0]:
        return 'item ' + m.group(2).split(' | ')[0].replace(' / ', '/').strip()
    if m:
        return 'message ' + folded(m.group(2))[:100]
    stripped = line.strip()
    if stripped.startswith('| '):
        return 'info ' + stripped[2:].split(':', 1)[0][:60]
    if stripped.startswith(('offset=', 'header=')):
        return 'fields'
    if stripped.startswith('record: '):
        return 'record ' + stripped[8:].split(' ', 1)[0]
    if stripped.startswith('pdata: '):
        return 'pdata ' + stripped[7:].split(' ', 1)[0]
    return 'other ' + stripped[:40]


def item_key(item):
    """What an item is, apart from its path: an insertion renumbers the items after it"""
    return (kind(item), item['name'], item['base'], item['offset'], size(item))


ADDRESS = re.compile(r'^(?:Header |Data )?[Aa]ddress: ')


def addresses(item):
    """The address lines of an item's info"""
    return [line for line in item['info'] if ADDRESS.match(line)]


def address_changes(old, new):
    """(gained, lost, changed) items of two parses of one image, matched by item_key: the ones whose info
    gained address lines, lost them, or holds other ones; a change that finds a VTF gives many items addresses,
    and these tell that from a change that moves the addresses items had"""
    left = {}
    for i in old:
        left.setdefault(item_key(i), []).append(i)
    gained, lost, changed = [], [], []
    for i in new:
        matches = left.get(item_key(i))
        if not matches:
            continue
        before, after = addresses(matches.pop(0)), addresses(i)
        if before == after:
            continue
        (gained if not before else lost if not after else changed).append(i)
    return gained, lost, changed


def item_diff(old, new):
    """(removed, added, changed) items of two parses of one image, matched by item_key, not by path;
    changed items kept their key but not their info, records or messages"""
    left = {}
    for i in old:
        left.setdefault(item_key(i), []).append(i)
    added, changed = [], []
    for i in new:
        matches = left.get(item_key(i))
        if not matches:
            added.append(i)
            continue
        before = matches.pop(0)
        if (before['info'], before['records'], before['pdata'], before['messages']) != (
                i['info'], i['records'], i['pdata'], i['messages']):
            changed.append(i)
    removed = [i for rest in left.values() for i in rest]
    return removed, added, changed


# Python's eval sees these names besides the item's fields, so queries can say any(), len() or re.search()
QUERY_NAMES = {'__builtins__': {}, 'any': any, 'all': all, 'len': len, 'int': int, 're': re, 'min': min,
               'max': max}


# What a query can name: the fields of an item as parse makes them, and what query_item adds
QUERY_FIELDS = sorted(parse('## tree\n[0] Image / UEFI | UEFI image\n')[0])
QUERY_FIELDS += ['size', 'kind', 'image', 'parent']


def query_mistake(expr):
    """What is wrong with a query, or None. Asked before the baselines are read, as a mistake would otherwise come
    back from each worker as a page of traces"""
    try:
        nodes = list(ast.walk(ast.parse(expr, mode='eval')))
    except SyntaxError as e:
        return ('not a Python expression over the fields of an item (%s): %s\nFor a line of the baselines, use '
                'reach or messages with a pattern' % (e.msg, expr))
    names = [n for n in nodes if isinstance(n, ast.Name)]
    known = set(QUERY_NAMES) | set(QUERY_FIELDS) | {n.id for n in names if isinstance(n.ctx, ast.Store)}
    unknown = sorted({n.id for n in names} - known)
    if unknown:
        return 'no such field: %s\nThe fields are %s' % (', '.join(unknown), ', '.join(QUERY_FIELDS))
    return None


def query_item(compiled, by_path, item, image):
    """Evaluates a compiled query with the item's fields as names; parent is the item above it, or None"""
    parent = by_path.get(item['path'].rsplit('.', 1)[0]) if '.' in item['path'] else None
    names = dict(item, size=size(item), kind=kind(item), image=image, info='\n'.join(item['info']),
                 messages='\n'.join(item['messages']), parent=parent)
    return eval(compiled, dict(QUERY_NAMES), names)


def _query_one(job):
    path, expr = job
    image = os.path.basename(path).rsplit('.snap', 1)[0]
    items = parse(read(path))
    by_path = {i['path']: i for i in items}
    compiled = compile(expr, '<query>', 'eval')
    return image, [describe(i) for i in items if query_item(compiled, by_path, i, image)]


def _group_one(job):
    """How often each combination of some fields' values, numbers folded, is in the items matching the query"""
    path, expr, fields = job
    image = os.path.basename(path).rsplit('.snap', 1)[0]
    items = parse(read(path))
    by_path = {i['path']: i for i in items}
    compiled, found = compile(expr, '<query>', 'eval'), {}
    for item in items:
        if not query_item(compiled, by_path, item, image):
            continue
        values = [item.get(f, kind(item) if f == 'kind' else '') for f in fields.split(',')]
        key = tuple(re.sub(r'\b[0-9A-Fa-f]*\d[0-9A-Fa-f]*h?\b', 'N', str(v)) for v in values)
        count, first = found.get(key, (0, item['path']))
        found[key] = (count + 1, first)
    return image, found


def _survey_one(job):
    """The bytes around the base of each item matching the query, before and after it, as hex split at the base"""
    path, expr, images_dir, before, after = job
    image = os.path.basename(path).rsplit('.snap', 1)[0]
    items = parse(read(path))
    by_path = {i['path']: i for i in items}
    compiled = compile(expr, '<query>', 'eval')
    found = [i for i in items if i['base'] is not None and query_item(compiled, by_path, i, image)]
    if not found:
        return image, []
    with open(os.path.join(images_dir, image), 'rb') as f:
        data = f.read()
    return image, [('%s | %s' % (data[max(0, i['base'] - before):i['base']].hex(' ').upper(),
                                 data[i['base']:i['base'] + after].hex(' ').upper()), describe(i)) for i in found]


def _holding_one(job):
    """The indexes of the patterns that match a line of one snapshot"""
    path, patterns = job
    text = read(path)
    return [i for i, pattern in enumerate(patterns) if re.search(pattern, text, re.M)]


def _messages_one(job):
    path, pattern, group = job
    image = os.path.basename(path).rsplit('.snap', 1)[0]
    rx = re.compile(pattern)
    text = read(path)
    found = []
    items = None
    for line in sections(text).get('messages', []):
        if not rx.search(line):
            continue
        m = ITEM.match(line)
        key = image
        if group != 'image' and m:
            items = items if items is not None else parse(text)
            item = next((i for i in items if i['path'] == m.group(1)), None)
            if item is None:
                key = '-'
            elif group == 'chain':
                key = ' > '.join(kind(i) for i in ancestors(items, item) + [item])
            else:
                key = '%s: %s' % (group, info_field(items, item, group))
        found.append((key, line))
    return image, found


def scan(paths, worker, extra, jobs):
    """worker over each snapshot, in parallel processes; results in the order of paths"""
    jobs_list = [(p,) + tuple(extra) for p in paths]
    if jobs > 1:
        # A sandbox that refuses the semaphores a process pool needs leaves one process
        try:
            with ProcessPoolExecutor(jobs) as pool:
                return list(pool.map(worker, jobs_list, chunksize=8))
        except (OSError, PermissionError) as e:
            sys.stderr.write('running in one process: %s\n' % e)
    return [worker(j) for j in jobs_list]


def find_all(data, needle):
    """Every offset of needle in data"""
    out, start = [], data.find(needle)
    while start >= 0:
        out.append(start)
        start = data.find(needle, start + 1)
    return out
