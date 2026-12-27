"""A gallery of the window: one item of each kind that the baselines have, with what the window shows for it.

A kind is the type and the subtype of an item. stops() picks few images that hold all kinds, and the item of each
kind to go to. gui_probe.cpp goes there, and prints a card for each. harness.py gui-gallery calls these.
"""
import collections
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import snapread  # noqa: E402

NUMBERED = re.compile(r'Unknown [0-9A-F]+h')
NUMBERED_CARDS = 3  # One looks like the other, so a few of them are enough to look at


def is_numbered(kind):
    """Whether a kind has no name but its number"""
    return NUMBERED.fullmatch(kind[1]) is not None


def kinds_in(path):
    """The name of a baseline's image, {kind: path of its first item}, and how many items it has"""
    items = snapread.parse(snapread.read(path))
    kinds = {}
    for item in items:
        kinds.setdefault((item['type'], item['subtype']), item['path'])
    return re.sub(r'\.snap(\.gz)?$', '', os.path.basename(path)), kinds, len(items)


def choose(found, wanted):
    """Images that hold all wanted kinds, each with the kinds it is there for: always the image with the most kinds
    that are still missing, and of equal ones the one with fewer items, which opens faster"""
    missing, chosen = set(wanted), []
    while missing:
        name, kinds, _ = max(found, key=lambda f: (len(missing & f[1].keys()), -f[2]))
        taken = {kind: path for kind, path in kinds.items() if kind in missing}
        if not taken:
            raise ValueError('no image has ' + ', '.join(' / '.join(kind) for kind in sorted(missing)))
        chosen.append((name, taken))
        missing -= taken.keys()
    return chosen


def stops(normal, brute):
    """[(image, whether it needs a brute-force search, [(kind, path, whether it gets a card)])]. Such a search is
    only made for kinds that no image shows without it"""
    kinds = {kind for _, kinds, _ in normal for kind in kinds}
    searched = {kind for _, kinds, _ in brute for kind in kinds} - kinds
    examples = set(sorted(kind for kind in kinds if is_numbered(kind))[:NUMBERED_CARDS])
    out = []
    for found, wanted, is_brute in ((normal, kinds, False), (brute, searched, True)):
        for name, taken in choose(found, wanted):
            out.append((name, is_brute, [(kind, path, kind in examples or not is_numbered(kind))
                                         for kind, path in sorted(taken.items())]))
    return out


PART = re.compile(r'(header|body|tail|uncompressed)=(?:([0-9A-F]+)h:([0-9A-F]{8})|0)(?= |$)')
SHOWN_PARTS = {'as is': ('Hex view...', 'Extract as is...'), 'body': ('Body hex view...', 'Extract body...'),
               'uncompressed': ('Uncompressed hex view...', 'Extract uncompressed...')}
PICTURE_ENTRY = 'View picture...'


def items_of(text):
    """{path: item} of a baseline, each item with parts: {part: (size, CRC32)} of those that have any bytes"""
    items = {item['path']: dict(item, parts={}) for item in snapread.parse(text)}
    path = None
    for line in snapread.sections(text).get('tree', []):
        m = snapread.ITEM.match(line)
        if m:
            path = m.group(1)
        elif path in items and line.startswith('  header='):
            items[path]['parts'] = {name: (int(size, 16), int(crc, 16)) for name, size, crc in PART.findall(line)
                                    if size}
    return items


def size_of(item, part):
    """How many bytes the item has to extract"""
    names = ('header', 'body', 'tail') if part == 'as is' else (part,)
    return sum(item['parts'].get(name, (0, 0))[0] for name in names)


def judge_file(path, item, part):
    """What is wrong with an extracted file. The whole item is compared part by part, as the baseline has no
    checksum of it"""
    try:
        with open(path, 'rb') as f:
            data = f.read()
    except OSError:
        return 'no file was written'
    os.remove(path)
    if len(data) != size_of(item, part):
        return '%Xh bytes, but the item has %Xh' % (len(data), size_of(item, part))
    start = 0
    for name in ('header', 'body', 'tail') if part == 'as is' else (part,):
        size, crc = item['parts'].get(name, (0, 0))
        if zlib.crc32(data[start:start + size]) != crc:
            return 'other bytes than the item has'
        start += size
    return None


def judge_menu(card, item):
    """What the menu lacks, or offers without a use. Free space has no menu"""
    found = []
    offers = {entry: size_of(item, part) > 0 for part, entries in SHOWN_PARTS.items() for entry in entries}
    if item['type'] != 'Section':  # Whether one holds a picture isn't in the baseline
        offers[PICTURE_ENTRY] = item['type'] == 'Picture'
    for entry, is_useful in sorted(offers.items()) if item['type'] != 'Free space' else ():
        if entry in card['menu'] and not is_useful:
            found.append(entry + ' is offered, but there is nothing to show')
        elif is_useful and entry not in card['menu']:
            found.append(entry + ' is gray')
    return found


def judge(card, item):
    """What is wrong with a card, next to the item of the baseline. The extracted files are deleted"""
    if 'name' not in card:
        return ['no item is there']
    found = ['the %s is empty' % field for field in ('name', 'type', 'info') if not card[field].strip()]
    for part, path in card['extracted'].items():
        problem = judge_file(path, item, part)
        if problem:
            found.append('extract %s: %s' % (part, problem))
    if (card['type'], card['subtype']) != (item['type'], item['subtype']):
        return ['another item is there: %s / %s, not %s / %s'
                % (card['type'], card['subtype'], item['type'], item['subtype'])]
    found += judge_menu(card, item)
    found += ['the hex view of the %s shows other bytes than were extracted'
              % ('item' if part == 'as is' else part)
              for part, is_same in card['hex'].items() if not is_same]
    found += ['the picture of the %s is cut' % name for name in card.get('cutPictures', [])]
    elsewhere = card.get('messageElsewhere')
    if elsewhere and elsewhere['path']:
        found.append('a double click on the message "%(message)s" selects %(name)s (%(path)s), but the baseline '
                     'says that it belongs to this item' % elsewhere)
    elif elsewhere:
        found.append('the window doesn\'t list the message "%(message)s", which the baseline has here' % elsewhere)
    return found


def cut_columns(cards):
    """{column: how many cards have a text that doesn't fit into it}. The columns start with one width for all
    items, so this is no fault of a single kind"""
    return dict(collections.Counter(column for card in cards for column in card.get('cut', [])))


def lost(image_stops, cards, output, code):
    """Cards for the stops of an image that the window never came to. code is None for one that hung"""
    told = {card['number'] for card in cards}
    if code == 0 and output.rstrip().endswith('PROBE done') and len(told) == len(image_stops):
        return []
    reason = 'the window hung' if code is None else 'the window ended with exit code %d' % code
    return [dict(number=n, path=path, type=kind[0], subtype=kind[1], findings=[reason + ' before it came here'])
            for n, (kind, path, _) in enumerate(image_stops) if n not in told]


def shares(all_stops, size):
    """The stops of each image in parts of at most this size, each for a window of its own"""
    return [(name, is_brute, stops_there[i:i + size]) for name, is_brute, stops_there in all_stops
            for i in range(0, len(stops_there), size)]


def visit(command, image, image_stops, baseline, folder, env, timeout):
    """Sends the window to the stops of one image, and returns a card for each, with its findings and pictures.
    command starts the probe, and folder is emptied for what it writes"""
    name, is_brute, stops_there = image_stops
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    items = items_of(baseline)
    lines = ['brute'] if is_brute else []
    for number, (_, path, _) in enumerate(stops_there):
        messages = items[path]['messages'] if path in items else []
        lines.append('%d %s' % (number, path) + ('\t' + messages[0] if messages else ''))
    stops_file = os.path.join(folder, 'stops.txt')
    with open(stops_file, 'w') as f:
        f.write('\n'.join(lines) + '\n')
    try:
        r = subprocess.run(command + [folder, '--gallery', stops_file, image], env=env, capture_output=True,
                           timeout=timeout)
        output, code = r.stderr.decode('utf-8', 'replace'), r.returncode
    except subprocess.TimeoutExpired as e:
        output, code = (e.stderr or b'').decode('utf-8', 'replace'), None
    cards = [json.loads(line[len(CARD):]) for line in output.split('\n')
             if line.startswith(CARD) and line.endswith('}')]
    for card in cards:
        item = items.get(card['path'])
        card['findings'] = judge(card, item) if item else ['no such item in the baseline']
        card['pictures'] = {picture: os.path.join(folder, '%d-%s.png' % (card['number'], picture))
                            for picture in PICTURES if 'name' in card}
    cards += lost(stops_there, cards, output, code)
    for card in cards:
        kind, _, has_card = stops_there[card['number']]
        card.update(image=name, has_card=has_card, type=kind[0], subtype=kind[1])
    return cards


CARD = 'PROBE card '
TEXTS = ('type', 'subtype', 'name', 'text', 'info', 'menu', 'findings')
PICTURES = ('tree', 'info')
CARDS_PLACE = '@@CARDS@@'
STATES = ('changed', 'new', 'same')


def digest(card):
    """What a card looks like, as a short text: another one means that the window shows something else"""
    seen = hashlib.sha256(json.dumps([card.get(name) for name in TEXTS]).encode())
    for name in PICTURES:
        path = card.get('pictures', {}).get(name)
        if path:
            with open(path, 'rb') as f:
                seen.update(hashlib.sha256(f.read()).digest())
    return seen.hexdigest()[:16]


def page_card(card, folder, before):
    """A card as the page takes it, its pictures copied into the folder. before has the digests of the last page"""
    kind = card['type'] + ' / ' + card['subtype']
    mark = digest(card)
    out = {name: card.get(name, [] if name in ('menu', 'findings') else '') for name in TEXTS}
    out.update(kind=kind, digest=mark, image=card.get('image', ''), path=card['path'],
               state='new' if kind not in before else 'same' if before[kind] == mark else 'changed')
    for name in PICTURES:
        out[name + 'Picture'] = ''
        source = card.get('pictures', {}).get(name)
        if source:
            file_name = '%s-%s-%s.png' % (re.sub(r'[^A-Za-z0-9]+', '-', kind).strip('-').lower(), mark, name)
            shutil.copyfile(source, os.path.join(folder, 'pictures', file_name))
            out[name + 'Picture'] = 'pictures/' + file_name
    return out


def write_page(folder, cards):
    """Writes index.html with a card for each kind: first those with findings, then those that look different from
    the last page. Only the pictures of the last page are deleted from the folder"""
    os.makedirs(os.path.join(folder, 'pictures'), exist_ok=True)
    memory = os.path.join(folder, 'cards.json')
    before = {}
    if os.path.exists(memory):
        with open(memory) as f:
            before = json.load(f)
    shown = [page_card(card, folder, before) for card in cards]
    shown.sort(key=lambda card: (not card['findings'], STATES.index(card['state']), card['kind']))
    used = {os.path.basename(card[name + 'Picture']) for card in shown for name in PICTURES}
    for name in os.listdir(os.path.join(folder, 'pictures')):
        if name.endswith('.png') and name not in used:
            os.remove(os.path.join(folder, 'pictures', name))
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'gallery.html')) as f:
        page = f.read()
    # Nothing in a text of an image can end the script that holds it
    data = json.dumps(shown).replace('<', '\\u003c')
    with open(os.path.join(folder, 'index.html'), 'w') as f:
        f.write(page.replace(CARDS_PLACE, data))
    with open(memory, 'w') as f:
        json.dump({card['kind']: card['digest'] for card in shown}, f, indent=1, sort_keys=True)
    return shown
