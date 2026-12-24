"""Tests of snapread.py: reading snapshots, items at offsets, queries and item diffs. Run: harness.py selftest"""
import os
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import snapread  # noqa: E402

SNAPSHOT = '''# uefitool_snapshot v1
# size 3000h
## tree
[0] Image / UEFI | UEFI image
  offset=0h base=0h compressed=0
  header=0 body=3000h:0120F53C tail=0
  | Base: 0h
[0.0] Volume / FFSv2 | 61C0F511-A691-4F54-974F-B9A42172CE53
  offset=0h base=0h compressed=0 coverage=full:not-verified
  header=78h:9D6BACD9 body=1F88h:1943592B tail=0
  record: volume ffsVersion=2 usedSpace=0h
  record: volume-cut cutSize=20h
  | Revision: 2
[0.0.0] File / PEI module | 1B45CC0A-156A-428A-AF62-49864DA0E6E6 | PeiCore
  offset=78h base=78h compressed=0
  header=18h:1C4DBA8E body=C4h:CE24E532 tail=0 align=4h:FFFFFFFF
  | Machine type: x86
[0.0.0.0] Section / GUID defined | LZMA
  offset=18h base=90h compressed=0
  header=18h:29318D21 body=ACh:01490C53 tail=0 uncompressed=200h:CA1E48E1
[0.0.0.0.0] Section / PE32 image | PE32 image section
  offset=0h base=- compressed=1
  header=4h:4549F112 body=1FCh:0367F44E tail=0
  | Machine type: x86-64
[0.1] Padding / Empty (0xFF) | Padding
  offset=2000h base=2000h compressed=0
  header=0 body=1000h:00000000 tail=0
## messages
[0.0.0] parseFile: invalid data checksum 12h, should be 34h
[0.0.0.0.0] performSecondPass: the last VTF appears inside compressed item
## security
## addresses
addressDiff=FF800000h
## result
parse=0 (Success)
'''


class Parse(unittest.TestCase):
    def setUp(self):
        self.items = snapread.parse(SNAPSHOT)

    def test_fields_of_each_item(self):
        volume = self.items[1]
        self.assertEqual((volume['path'], volume['depth'], volume['type'], volume['subtype']),
                         ('0.0', 1, 'Volume', 'FFSv2'))
        self.assertEqual((volume['header'], volume['body'], snapread.size(volume)), (0x78, 0x1F88, 0x2000))
        self.assertEqual(volume['records'], ['volume ffsVersion=2 usedSpace=0h', 'volume-cut cutSize=20h'])
        # pdata joins the records, so queries written for one parsing-data line still match
        self.assertEqual(volume['pdata'], 'volume ffsVersion=2 usedSpace=0h; volume-cut cutSize=20h')
        self.assertEqual(self.items[2]['records'], [])
        self.assertEqual(volume['info'], ['Revision: 2'])
        self.assertEqual((volume['coverage'], self.items[0]['coverage']), ('full:not-verified', None))
        file_ = self.items[2]
        self.assertEqual((file_['name'], file_['align'], file_['messages']),
                         ('1B45CC0A-156A-428A-AF62-49864DA0E6E6 | PeiCore', 4,
                          ['parseFile: invalid data checksum 12h, should be 34h']))
        self.assertEqual(self.items[3]['uncompressed'], 0x200)
        self.assertIsNone(self.items[4]['base'])

    def test_items_covering_an_offset_leave_compressed_data_out(self):
        self.assertEqual([i['path'] for i in snapread.covering(self.items, 0xA0)],
                         ['0', '0.0', '0.0.0', '0.0.0.0'])
        self.assertEqual([i['path'] for i in snapread.covering(self.items, 0x2FFF)], ['0', '0.1'])
        self.assertEqual(snapread.covering(self.items, 0x3000), [])

    def test_info_field_is_taken_from_the_item_or_below_it(self):
        self.assertEqual(snapread.info_field(self.items, self.items[2], 'Machine type'), 'x86')
        self.assertEqual(snapread.info_field(self.items, self.items[3], 'Machine type'), 'x86-64')
        self.assertIsNone(snapread.info_field(self.items, self.items[5], 'Machine type'))

    def test_query_sees_fields_and_the_parent(self):
        by_path = {i['path']: i for i in self.items}
        query = compile("type == 'Section' and parent['type'] == 'File' and re.search('LZMA', name)", 'q', 'eval')
        self.assertEqual([i['path'] for i in self.items if snapread.query_item(query, by_path, i, 'x')],
                         ['0.0.0.0'])
        query = compile("'usedSpace=0h' in pdata and size > 0x1000", 'q', 'eval')
        self.assertEqual([i['path'] for i in self.items if snapread.query_item(query, by_path, i, 'x')], ['0.0'])

    def test_a_wrong_query_is_explained_before_any_file_is_read(self):
        for right in ("type == 'Section' and parent['type'] == 'File' and re.search('LZMA', name)",
                      'any(len(line) > 9 and line.islower() for line in records)', 'max(size, 1) > 2',
                      "holder and [t for t in holder if t == kind] or image == info + messages"):
            self.assertIsNone(snapread.query_mistake(right), right)
        self.assertIn('Python expression', snapread.query_mistake('VOL-014'))
        self.assertIn('reach', snapread.query_mistake('hash file has'))
        mistake = snapread.query_mistake("subtyp == 'Raw' or names")
        self.assertIn('names, subtyp', mistake)
        self.assertIn('subtype', mistake)

    def test_values_of_fields_are_counted_with_their_numbers_folded(self):
        folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, folder)
        path = os.path.join(folder, 'image.snap')
        with open(path, 'w') as f:
            f.write('## tree\n[0] Image / UEFI | UEFI image\n[0.0] Entry / Key | Block 1\n'
                    '[0.1] Entry / Key | Block 2Ah\n')
        image, found = snapread._group_one((path, "type == 'Entry'", 'subtype,name'))
        self.assertEqual((image, found), ('image', {('Key', 'Block N'): (2, '0.0')}))

    def test_find_all_finds_overlapping_hits(self):
        self.assertEqual(snapread.find_all(b'aaab', b'aa'), [0, 1])


# As the snapshot tool writes them, items in uncompressed data have offsets that count from their parent's start,
# with the parent's header before the uncompressed data
UNPACKED = '''## tree
[0] Section / GUID defined | LZMA
  offset=0h base=0h compressed=1
  header=18h:1 body=26h:2 tail=0 uncompressed=40h:3
[0.0] Section / Raw | Raw section
  offset=18h base=- compressed=1
  header=4h:4 body=Ch:5 tail=0
[0.1] Section / Compression | Compressed section
  offset=28h base=- compressed=1
  header=9h:6 body=Fh:7 tail=0 uncompressed=10h:8
[0.1.0] Section / Raw | Raw section
  offset=9h base=- compressed=1
  header=4h:9 body=Ch:A tail=0
## messages
'''


class CoveringUnpacked(unittest.TestCase):
    def test_a_position_in_uncompressed_data_maps_to_its_items(self):
        items = snapread.parse(UNPACKED)
        paths = lambda chain: [i['path'] for i in chain]
        self.assertEqual(paths(snapread.covering_unpacked(items, items[0], 0x5)), ['0.0'])
        # The second section holds uncompressed data of its own, so its children are found from it, not here
        self.assertEqual(paths(snapread.covering_unpacked(items, items[0], 0x12)), ['0.1'])
        self.assertEqual(paths(snapread.covering_unpacked(items, items[2], 0x2)), ['0.1.0'])
        self.assertEqual(paths(snapread.covering_unpacked(items, items[0], 0x3F)), [])


class AddressChanges(unittest.TestCase):
    def test_items_gaining_losing_or_changing_addresses_are_told_apart(self):
        def snap(infos):
            return '## tree\n' + ''.join('[0.%d] File / Raw | F%d\n  offset=%Xh base=%Xh\n%s' % (
                n, n, n * 16, n * 16, ''.join('  | %s\n' % l for l in lines)) for n, lines in enumerate(infos))
        old = snapread.parse(snap([[], ['Address: FFFF0000h'], ['Data address: FFFF1000h'], ['Type: 1']]))
        new = snapread.parse(snap([['Address: FFFF0000h'], [], ['Data address: FFFF2000h'], ['Type: 2']]))
        gained, lost, changed = snapread.address_changes(old, new)
        self.assertEqual([[i['name'] for i in g] for g in (gained, lost, changed)], [['F0'], ['F1'], ['F2']])


class LineKind(unittest.TestCase):
    def test_lines_reduce_to_their_kind(self):
        self.assertEqual(snapread.line_kind('[0.1.2] Volume / FFSv2 | 8C8CE578-8A3D-4F1C-9935-896185C32DD3'),
                         'item Volume/FFSv2')
        self.assertEqual(snapread.line_kind('[0.1] parseFile: invalid data checksum 12h, should be 34h'),
                         'message parseFile: invalid data checksum N, should be N')
        self.assertEqual(snapread.line_kind('[-] performBruteForcePass: brute-force search found 3 items'),
                         'message performBruteForcePass: brute-force search found N items')
        self.assertEqual(snapread.line_kind('[0.0.3] Free space'), 'item Free space')
        self.assertEqual(snapread.line_kind('  | Machine type: x86'), 'info Machine type')
        self.assertEqual(snapread.line_kind('  record: volume-cut cutSize=20h'), 'record volume-cut')


class ItemBytes(unittest.TestCase):
    def test_bytes_come_from_the_image_or_the_uncompressed_data_holding_them(self):
        items = snapread.parse(UNPACKED.replace('offset=0h base=0h', 'offset=0h base=10h'))
        image = bytes(range(256))
        unpacked = {'0': bytes(range(100, 164)), '0.1': bytes(range(200, 216))}.get
        self.assertEqual(snapread.item_bytes(items, items[0], image, unpacked, 'header'), image[0x10:0x28])
        # The raw section starts at 18h of the LZMA section, right after its header: at 0 of the data
        self.assertEqual(snapread.item_bytes(items, items[1], image, unpacked), bytes(range(104, 116)))
        self.assertEqual(snapread.item_bytes(items, items[2], image, unpacked, 'whole'), bytes(range(116, 140)))
        # The raw section in the second compressed section starts at 9h, its header's size
        self.assertEqual(snapread.item_bytes(items, items[3], image, unpacked), bytes(range(204, 216)))


class Survey(unittest.TestCase):
    def test_bytes_around_each_selected_item_are_split_at_its_base(self):
        work = tempfile.mkdtemp()
        try:
            images = os.path.join(work, 'images')
            os.makedirs(images)
            with open(os.path.join(images, 'image.bin'), 'wb') as f:
                f.write(bytes(range(256)) * 32)
            snap = os.path.join(work, 'image.bin.snap')
            with open(snap, 'w') as f:
                f.write(SNAPSHOT)
            image, found = snapread._survey_one((snap, "kind == 'File/PEI module'", images, 4, 2))
            self.assertEqual(image, 'image.bin')
            self.assertEqual([p for p, _ in found], ['74 75 76 77 | 78 79'])
            self.assertIn('[0.0.0] File/PEI module', found[0][1])
            # An item in compressed data has no bytes in the image to show
            self.assertEqual(snapread._survey_one((snap, "kind == 'Section/PE32 image'", images, 4, 2))[1], [])
        finally:
            shutil.rmtree(work)


class Messages(unittest.TestCase):
    def test_grouped_by_chain_and_by_field(self):
        d = tempfile.mkdtemp()
        path = os.path.join(d, 'image.bin.snap')
        with open(path, 'w') as f:
            f.write(SNAPSHOT)
        try:
            image, found = snapread._messages_one((path, 'VTF|checksum', 'chain'))
            self.assertEqual(image, 'image.bin')
            self.assertEqual([k for k, _ in found], ['Image/UEFI > Volume/FFSv2 > File/PEI module',
                                                     'Image/UEFI > Volume/FFSv2 > File/PEI module > Section/GUID '
                                                     'defined > Section/PE32 image'])
            _, found = snapread._messages_one((path, 'checksum', 'Machine type'))
            self.assertEqual(found, [('Machine type: x86',
                                      '[0.0.0] parseFile: invalid data checksum 12h, should be 34h')])
        finally:
            shutil.rmtree(d)


class ItemDiff(unittest.TestCase):
    def test_an_inserted_item_renumbers_nothing(self):
        old = snapread.parse(SNAPSHOT)
        inserted = SNAPSHOT.replace('[0.1] Padding', '[0.2] Padding').replace(
            '## messages', '[0.1] Raw / Store | NVAR store\n  offset=1000h base=1000h compressed=0 '
                           'marking=0\n  header=0 body=1000h:0 tail=0\n## messages')
        inserted = inserted.replace('| Revision: 2', '| Revision: 3')
        removed, added, changed = snapread.item_diff(old, snapread.parse(inserted))
        self.assertEqual(removed, [])
        self.assertEqual([i['path'] for i in added], ['0.1'])
        self.assertEqual([i['path'] for i in changed], ['0.0'])


class Marks(unittest.TestCase):
    def test_changed_marks_are_counted_by_what_they_were_and_are(self):
        new = SNAPSHOT.replace('coverage=full:not-verified', 'coverage=full:valid')
        new = new.replace('offset=78h base=78h compressed=0',
                          'offset=78h base=78h compressed=0 coverage=partial:valid')
        self.assertEqual(snapread.changed_marks(SNAPSHOT, new),
                         {('Volume/FFSv2', 'full:not-verified', 'full:valid'): 1,
                          ('File/PEI module', '-', 'partial:valid'): 1})
        self.assertEqual(snapread.changed_marks(SNAPSHOT, SNAPSHOT), {})

    def test_an_item_that_moved_to_another_path_keeps_its_mark(self):
        new = SNAPSHOT.replace('[0.0', '[0.5')
        self.assertEqual(snapread.changed_marks(SNAPSHOT, new), {})


class Unrecorded(unittest.TestCase):
    def test_a_result_without_a_record_of_its_item_or_one_below_is_named(self):
        text = SNAPSHOT.replace('  | Revision: 2\n', '  | Body hash: valid\n')
        self.assertEqual(snapread.unrecorded(snapread.parse(text)), [('Volume/FFSv2', 'Body hash', 'valid')])
        below = text.replace('  | Machine type: x86\n',
                             '  record: integrity mechanism=x group=1 result=valid\n  | Machine type: x86\n')
        self.assertEqual(snapread.unrecorded(snapread.parse(below)), [])
        # A checksum is no protection, and neither is a text that only speaks of a hash
        other = SNAPSHOT.replace('  | Revision: 2\n',
                                 '  | Header checksum: 12h, valid\n  | Hash algorithm: SHA-256\n')
        self.assertEqual(snapread.unrecorded(snapread.parse(other)), [])


class Unpaired(unittest.TestCase):
    """What went away without a counterpart, and which messages are new: the rest of a difference is only moved"""

    def test_a_renumbered_item_has_a_counterpart(self):
        diff = '--- old\n+++ new\n-[0.1] Padding / Data | Padding\n+[0.2] Padding / Data | Padding\n'
        self.assertEqual(snapread.unpaired(diff), ({}, {}))

    def test_an_item_that_went_away_is_named(self):
        diff = ('-[0.1] File / Raw | GUID one\n-[0.2] File / Raw | GUID two\n+[0.1] File / Raw | GUID two\n'
                '+[0.3] PCD database /  | PCD database\n')
        self.assertEqual(snapread.unpaired(diff), ({'File / Raw | GUID one': 1}, {}))

    def test_messages_pair_without_their_numbers(self):
        diff = ('-[0] error VOL-003: Wrong checksum 12h\n+[0.1] error VOL-003: Wrong checksum 34h\n'
                '+[-] warning FIT-001: No FIT at 100h\n-[0] info ADDR-001: Gone\n')
        self.assertEqual(snapread.unpaired(diff),
                         ({'info ADDR-001: Gone': 1}, {'warning FIT-001: No FIT at N': 1}))

    def test_another_parse_status_is_new(self):
        self.assertEqual(snapread.unpaired('-parse=0\n+parse=39\n'), ({'parse=0': 1}, {'parse=39': 1}))


if __name__ == '__main__':
    unittest.main()
