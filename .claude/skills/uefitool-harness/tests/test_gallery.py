"""Tests for gallery.py. Run: python3 tests/test_gallery.py"""
import json
import os
import re
import sys
import tempfile
import unittest
import zlib

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import gallery  # noqa: E402

PE32, RAW, PAD = ('Section', 'PE32 image'), ('Section', 'Raw'), ('Padding', 'Empty (0xFF)')


def number(n):
    return ('Section', 'Unknown %02Xh' % n)


class Choosing(unittest.TestCase):
    """The fewest images that hold every kind, and the item of each kind to look at"""
    def test_kinds_that_are_only_a_number(self):
        self.assertTrue(gallery.is_numbered(number(0x5A)))
        for kind in (('AMI ROM layout entry', 'Unknown'), PE32, ('Root', '')):
            self.assertFalse(gallery.is_numbered(kind), kind)

    def test_the_image_with_most_kinds_comes_first(self):
        found = [('a', {PE32: '0.1'}, 5), ('b', {PE32: '0.2', RAW: '0.3'}, 90),
                 ('c', {RAW: '0.4', PAD: '0.5'}, 80)]
        self.assertEqual(gallery.choose(found, {PE32, RAW, PAD}), [('c', {RAW: '0.4', PAD: '0.5'}),
                                                                 ('a', {PE32: '0.1'})])

    def test_of_two_equal_images_the_smaller_one(self):
        found = [('large', {PE32: '0.1'}, 500), ('small', {PE32: '0.2'}, 5)]
        self.assertEqual(gallery.choose(found, {PE32}), [('small', {PE32: '0.2'})])

    def test_a_kind_no_image_has(self):
        with self.assertRaisesRegex(ValueError, 'Raw'):
            gallery.choose([('a', {PE32: '0.1'}, 5)], {PE32, RAW})

    def test_cards_and_stops(self):
        numbered = {number(n): '0.%d' % n for n in range(0x20, 0x28)}
        normal = [('a', numbered | {PE32: '0.1'}, 9)]
        brute = [('a', numbered | {PE32: '0.1', RAW: '0.9', number(0x77): '0.8'}, 12)]
        stops = gallery.stops(normal, brute)
        self.assertEqual([(name, is_brute) for name, is_brute, _ in stops], [('a', False), ('a', True)])
        plain, searched = stops[0][2], stops[1][2]
        self.assertEqual({kind for kind, _, _ in plain}, set(numbered) | {PE32})
        self.assertEqual({kind for kind, _, has_card in plain if has_card and gallery.is_numbered(kind)},
                         {number(0x20), number(0x21), number(0x22)})
        self.assertIn((PE32, '0.1', True), plain)
        self.assertEqual(searched, [(RAW, '0.9', True), (number(0x77), '0.8', False)])


HEADER, BODY, TAIL, UNPACKED = b'head', b'the body', b'end', b'what was packed in the body'
ENTRIES = ['Hex view...', 'Body hex view...', 'Uncompressed hex view...', 'Extract as is...', 'Extract body...',
           'Extract uncompressed...', 'Hashes...']


def field(name, data):
    return '%s=%Xh:%08X' % (name, len(data), zlib.crc32(data)) if data else name + '=0'


def baseline(kind=PE32, name='PE32 image section', header=HEADER, body=BODY, tail=TAIL, unpacked=UNPACKED):
    return '\n'.join(['# uefitool_snapshot v1', '## tree', '[0] Image / Intel | Intel image',
                      '  offset=0h base=0h compressed=0', '  header=0 body=10h:00000000 tail=0',
                      '[0.1] %s / %s | %s' % (kind + (name,)), '  offset=4h base=4h compressed=0',
                      '  ' + ' '.join([field('header', header), field('body', body), field('tail', tail)]
                                      + ([field('uncompressed', unpacked)] if unpacked else [])),
                      '  | Full size: Fh (15)', '## messages', '[0.1] warning SEC-001: A message', ''])


class Judging(unittest.TestCase):
    """What the window told for an item, next to what the baseline has for it"""
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = folder.name

    def card(self, header=HEADER, body=BODY, tail=TAIL, unpacked=UNPACKED, **changes):
        files = {}
        for part, data in (('as is', header + body + tail), ('body', body), ('uncompressed', unpacked)):
            if data:
                files[part] = os.path.join(self.folder, part)
                with open(files[part], 'wb') as f:
                    f.write(data)
        card = dict(number=1, path='0.1', type='Section', subtype='PE32 image', name='PE32 image section', text='',
                    info='Full size: Fh (15)', cut=[], menu=list(ENTRIES), extracted=files,
                    hex={part: True for part in files})
        card.update(changes)
        return card

    def judged(self, card, **item):
        return gallery.judge(card, gallery.items_of(baseline(**item))['0.1'])

    def test_all_is_well(self):
        self.assertEqual(self.judged(self.card()), [])

    def test_extracted_files_are_gone_afterwards(self):
        self.judged(self.card())
        self.assertEqual(os.listdir(self.folder), [])

    def test_another_item(self):
        self.assertEqual(self.judged(self.card(subtype='Raw')),
                         ['another item is there: Section / Raw, not Section / PE32 image'])
        self.assertEqual(self.judged({'number': 1, 'path': '0.1'}), ['no item is there'])

    def test_empty_texts(self):
        self.assertEqual(self.judged(self.card(name='')), ['the name is empty'])
        self.assertEqual(self.judged(self.card(info=' ')), ['the info is empty'])

    def test_cut_columns_are_counted_together(self):
        cards = [self.card(cut=['Type']), self.card(cut=['Type', 'Subtype']), self.card(), {'number': 3}]
        self.assertEqual(self.judged(cards[0]), [])
        self.assertEqual(gallery.cut_columns(cards), {'Type': 2, 'Subtype': 1})

    def test_extracted_bytes(self):
        self.assertEqual(self.judged(self.card(tail=b'END')), ['extract as is: other bytes than the item has'])
        self.assertEqual(self.judged(self.card(unpacked=b'less')),
                         ['extract uncompressed: 4h bytes, but the item has 1Bh'])
        card = self.card()
        os.remove(card['extracted']['body'])
        self.assertEqual(self.judged(card), ['extract body: no file was written'])

    def test_entries_of_the_menu(self):
        no_body = self.card(body=b'')
        self.assertEqual(self.judged(no_body, body=b''),
                         ['Body hex view... is offered, but there is nothing to show',
                          'Extract body... is offered, but there is nothing to show'])
        self.assertEqual(self.judged(self.card(menu=ENTRIES[1:])), ['Hex view... is gray'])

    def test_only_pictures_and_sounds_open_in_other_programs(self):
        view, play = 'View picture...', 'Play sound...'
        useless = ' is offered, but there is nothing to show'
        self.assertEqual(self.judged(self.card(menu=ENTRIES + [view, play])), [play + useless, view + useless])
        for kind, entry, other in ((('Picture', 'PNG'), view, play), (('Sound', ''), play, view)):
            card = {'type': kind[0], 'subtype': kind[1]}
            self.assertEqual(self.judged(self.card(menu=ENTRIES + [entry], **card), kind=kind), [])
            self.assertEqual(self.judged(self.card(menu=ENTRIES, **card), kind=kind), [entry + ' is gray'])
            self.assertEqual(self.judged(self.card(menu=ENTRIES + [entry, other], **card), kind=kind),
                             [other + useless])

    def test_free_space_has_no_menu(self):
        kind = ('Free space', '')
        card = self.card(type='Free space', subtype='', unpacked=b'', menu=[])
        self.assertEqual(self.judged(card, kind=kind, unpacked=b''), [])

    def test_the_hex_view_shows_other_bytes(self):
        card = self.card()
        card['hex']['body'] = False
        self.assertEqual(self.judged(card), ['the hex view of the body shows other bytes than were extracted'])

    def test_a_picture_that_is_cut(self):
        self.assertEqual(self.judged(self.card(cutPictures=['tree'])), ['the picture of the tree is cut'])

    def test_a_message_that_leads_elsewhere(self):
        elsewhere = {'message': 'invalid checksum', 'name': 'Setup', 'path': '0.2'}
        self.assertEqual(self.judged(self.card(messageElsewhere=elsewhere)),
                         ['a double click on the message "invalid checksum" selects Setup (0.2), but the baseline '
                          'says that it belongs to this item'])

    def test_a_message_that_is_not_listed(self):
        elsewhere = {'message': 'invalid checksum', 'name': '', 'path': ''}
        self.assertEqual(self.judged(self.card(messageElsewhere=elsewhere)),
                         ['the window doesn\'t list the message "invalid checksum", which the baseline has here'])

    def test_a_window_that_ended_early(self):
        stops = [(PE32, '0.1', True), (RAW, '0.2', True), (PAD, '0.3', False)]
        told = [{'number': 0, 'path': '0.1'}]
        lost = gallery.lost(stops, told, 'PROBE card ...\n', -11)
        self.assertEqual([(card['type'], card['subtype'], card['path']) for card in lost],
                         [RAW + ('0.2',), PAD + ('0.3',)])
        self.assertEqual(lost[0]['findings'], ['the window ended with exit code -11 before it came here'])
        self.assertEqual(gallery.lost(stops, told, '', None)[0]['findings'],
                         ['the window hung before it came here'])
        self.assertEqual(gallery.lost(stops[:1], told, 'PROBE done\n', 0), [])

    def test_the_text_of_a_message(self):
        self.assertEqual(gallery.items_of(baseline())['0.1']['messages'], ['warning SEC-001: A message'])


class Shares(unittest.TestCase):
    """An image with many stops is shown by several windows at the same time"""
    def test_an_image_with_many_stops(self):
        stops = [(PE32, '0.%d' % i, True) for i in range(5)]
        self.assertEqual(gallery.shares([('a', False, stops), ('b', True, stops[:2])], 2),
                         [('a', False, stops[:2]), ('a', False, stops[2:4]), ('a', False, stops[4:]),
                          ('b', True, stops[:2])])


# Stands in for the window: a card for each stop, and an end as its first argument asks for
PROBE = '''\
#!%s
import json, os, sys, time
out, _, stops, image = sys.argv[1:]
for line in open(stops).read().split('\\n'):
    if line in ('', 'brute'):
        continue
    where, _, message = line.partition('\\t')
    number, path = where.split(' ')
    if path == '0.2' and %r == 'crash':
        os._exit(3)
    if path == '0.2' and %r == 'hang':
        time.sleep(60)
    for name in ('tree', 'info'):
        open('%%s/%%s-%%s.png' %% (out, number, name), 'w').write(path)
    card = dict(number=int(number), path=path, type='Section', subtype='PE32 image', name='N', text=message,
                info='I', cut=[], menu=[], extracted={}, hex={})
    print('PROBE card ' + json.dumps(card), file=sys.stderr, flush=True)
print('PROBE done', file=sys.stderr)
'''


class Visiting(unittest.TestCase):
    """The window goes to each stop of an image, and no end of it loses a card"""
    def visit(self, ending, timeout=20):
        with tempfile.TemporaryDirectory() as folder:
            probe = os.path.join(folder, 'probe')
            with open(probe, 'w') as f:
                f.write(PROBE % (sys.executable, ending, ending))
            os.chmod(probe, 0o700)
            text = baseline(header=b'', body=b'', tail=b'', unpacked=b'')
            stops = [(PE32, '0.1', True), (RAW, '0.2', True)]
            cards = gallery.visit([probe], 'an image.rom', ('name', True, stops), text,
                                  os.path.join(folder, 'out'), dict(os.environ), timeout)
            for card in cards:
                for path in card.get('pictures', {}).values():
                    self.assertTrue(os.path.exists(path))
            with open(os.path.join(folder, 'out', 'stops.txt')) as f:
                return cards, f.read()

    def test_cards_and_stops_file(self):
        cards, written = self.visit('well')
        self.assertEqual(written, 'brute\n0 0.1\twarning SEC-001: A message\n1 0.2\n')
        self.assertEqual([(card['image'], card['path'], card['has_card']) for card in cards],
                         [('name', '0.1', True), ('name', '0.2', True)])
        self.assertEqual(cards[0]['findings'], [])
        self.assertEqual(cards[1]['findings'], ['no such item in the baseline'])

    def test_a_crash(self):
        cards, _ = self.visit('crash')
        self.assertEqual([card['findings'] for card in cards],
                         [[], ['the window ended with exit code 3 before it came here']])

    def test_a_window_that_hangs(self):
        cards, _ = self.visit('hang', timeout=2)
        self.assertEqual([card['findings'] for card in cards], [[], ['the window hung before it came here']])


class Page(unittest.TestCase):
    """The page and its pictures, made once and made again"""
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = folder.name

    def card(self, subtype, tree=b'a picture', findings=(), **changes):
        """A card with its pictures where the window left them"""
        run = tempfile.mkdtemp(dir=self.folder, prefix='run-')
        pictures = {}
        for name, data in (('tree', tree), ('info', b'another one')):
            pictures[name] = os.path.join(run, name + '.png')
            with open(pictures[name], 'wb') as f:
                f.write(data)
        return dict(dict(type='Section', subtype=subtype, path='0.1', name='A name', text='', info='Size: 1h',
                         menu=[], findings=list(findings), pictures=pictures), **changes)

    def write(self, *cards):
        out = os.path.join(self.folder, 'page')
        gallery.write_page(out, list(cards))
        with open(os.path.join(out, 'index.html')) as f:
            page = f.read()
        return page, json.loads(re.search(r'<script id="cards" type="application/json">(.*?)</script>', page,
                                          re.S).group(1))

    def test_texts_of_an_image_stay_texts(self):
        name = '</script><b>&"\u2028<!--'
        page, cards = self.write(self.card('Raw', name=name))
        self.assertEqual(cards[0]['name'], name)
        self.assertNotIn('<b>&', page)
        self.assertNotIn('<!--' + '"', page)

    def test_nothing_comes_from_the_network(self):
        page, _ = self.write(self.card('Raw'))
        self.assertIsNone(re.search(r'https?:|@import|src="//', page))

    def test_order(self):
        _, cards = self.write(self.card('B'), self.card('C', findings=['the name is empty']), self.card('A'))
        self.assertEqual([card['subtype'] for card in cards], ['C', 'A', 'B'])
        self.assertEqual({card['state'] for card in cards}, {'new'})

    def test_made_again(self):
        self.write(self.card('A'), self.card('B'), self.card('C'))
        _, cards = self.write(self.card('A'), self.card('B', tree=b'looks different'), self.card('C'),
                              self.card('D'))
        self.assertEqual([(card['subtype'], card['state']) for card in cards],
                         [('B', 'changed'), ('D', 'new'), ('A', 'same'), ('C', 'same')])

    def test_pictures_of_cards_that_are_gone(self):
        self.write(self.card('A'), self.card('B'))
        kept = os.path.join(self.folder, 'page', 'my notes.txt')
        with open(kept, 'w') as f:
            f.write('mine')
        _, cards = self.write(self.card('A'))
        self.assertTrue(os.path.exists(kept))
        self.assertEqual(sorted(os.listdir(os.path.join(self.folder, 'page', 'pictures'))),
                         sorted(os.path.basename(cards[0][name]) for name in ('treePicture', 'infoPicture')))

    def test_a_card_without_pictures(self):
        _, cards = self.write(dict(type='Section', subtype='Raw', path='0.1', findings=['the window hung']))
        self.assertEqual((cards[0]['treePicture'], cards[0]['infoPicture'], cards[0]['name']), ('', '', ''))

    def test_the_digest(self):
        card = self.card('A')
        self.assertEqual(gallery.digest(card), gallery.digest(self.card('A')))
        for other in (self.card('A', tree=b'x'), self.card('A', info='Size: 2h'),
                      self.card('A', menu=['Hashes...']), self.card('A', findings=['x'])):
            self.assertNotEqual(gallery.digest(card), gallery.digest(other))


if __name__ == '__main__':
    unittest.main()
