"""Tests of rebuildcheck.py: build logs against the snapshots of the same images. Run: harness.py selftest"""
import os
import re
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import rebuildcheck  # noqa: E402

ITEM = '''[%s] %s | item
  offset=%s base=%s compressed=0
  header=%s:1C4DBA8E body=C4h:CE24E532 tail=0%s
%s%s'''
BUILT = 'build=0 (Success)'


def snapshot(items, messages=()):
    """A snapshot of messages and (path, type, info lines, {'records': [...], 'base': ..., 'unpacked': True})"""
    tree = ''
    for path, kind, info, *more in items:
        more = more[0] if more else {}
        tree += ITEM % (path, kind, more.get('offset', '0h'), more.get('base', '0h'),
                        '18h' if kind.endswith('no CRC32') else '1Ch',
                        ' uncompressed=40h:1C45ECFA' if more.get('unpacked') else '',
                        ''.join('  record: %s\n' % r for r in more.get('records', ())),
                        ''.join('  | %s\n' % line for line in info))
    return '# uefitool_snapshot v1\n## tree\n%s## messages\n%s## result\nparse=0 (Success)\n' % (
        tree, ''.join(m + '\n' for m in messages))


def log(*lines, result=(), status='Image: the same'):
    return '# uefitool_snapshot build log v1\n# %s\n## build\n%s## result\n%s' % (
        status, ''.join(l + '\n' for l in lines), ''.join(l + '\n' for l in (BUILT,) + tuple(result)))


def integrity(start, size, result='valid', group=1):
    return 'integrity mechanism=ami-v3 algorithm=Bh result=%s group=%d range=%Xh+%Xh' % (
        result, group, start, size)


WRONG_FILE = ('0.1', 'File / Raw', ['Header checksum: 3Ch, invalid, should be 5Ah', 'Data checksum: AAh, valid'])
RIGHT_FILE = ('0.1', 'File / Raw', ['Header checksum: 3Ch, valid', 'Data checksum: 11h, valid'])
FIXED = '[0.1] File header checksum: 5Ah, was 3Ch'


class Unexplained(unittest.TestCase):
    def check(self, items, entries, expected, messages=(), result=None, status=None):
        # The image of most of these has changed, and is parsed again without new messages
        if status is None and any(re.search(r'h, was ', e) for e in entries) and any(
                len(i) < 4 or i[3].get('base') != '-' for i in items):
            status = 'Image: 1 bytes changed'
        if result is None:
            result = ['Parsed again: Success, 0 messages gone, 0 new'] if status else []
        status = status or 'Image: the same'
        self.assertEqual(rebuildcheck.unexplained(snapshot(items, messages),
                                                  log(*entries, result=result, status=status)), expected)

    def test_a_change_of_an_invalid_field_is_explained(self):
        self.check([WRONG_FILE], [FIXED], [])
        self.check([('0.1', 'Volume / FFSv2', ['Checksum: 4CB1h, invalid, should be CA97h'])],
                   ['[0.1] Volume header checksum: CA97h, was 4CB1h'], [])
        self.check([('0.1', 'Section / GUID defined', ['Checksum: 9ECAD3F2h, invalid, should be 67E70D8Eh'])],
                   ['[0.1] Section checksum: 67E70D8Eh, was 9ECAD3F2h'], [])

    def test_a_hash_that_comes_out_differently_is_found(self):
        self.check([RIGHT_FILE], [], [], result=['Hashes: 2 can be calculated anew'])
        self.check([RIGHT_FILE], [], ['other hash: [0.1] 24h'],
                   result=['Hashes: 2 can be calculated anew', 'other hash: [0.1] 24h'])

    def test_the_checksum_of_a_fit_is_explained(self):
        fit = ('0.1', 'FIT', ['Checksum: 9Fh, invalid, should be 1Fh'])
        self.check([fit], ['[0.1] FIT checksum: 1Fh, was 9Fh'], [])
        self.check([fit], ['[0.1] FIT checksum: 2Fh, was 9Fh'], ['[0.1] FIT checksum: 2Fh, was 9Fh'])
        self.check([fit], [], ['[0.1] FIT checksum: 9Fh is invalid, and the log has no line for it'])
        # It covers the entries, and says nothing when it isn't used
        self.check([('0.1', 'FIT', ['Checksum: 9Fh, not used'])], [], [])
        kept = '[0.1] FIT checksum: kept 9Fh, calculated 1Fh, covered by [0.2]'
        self.check([fit + ({'base': '40h'},), ('0.2', 'Region / BIOS', [], {'records': [integrity(0x4F, 1)]})],
                   [kept], [])

    def test_the_checksum_in_a_block_of_a_volume_is_explained(self):
        volume = ('0.1', 'Volume / FFSv2', [])
        for kind, name in (('HP volume block', 'HP $HCS block'), ('HP version block', 'HP version block')):
            block = ('0.1.5', kind, ['Checksum: 9FA0B0C0h, invalid, should be 1F203040h'])
            line = '[0.1] %s checksum: 1F203040h, was 9FA0B0C0h' % name
            self.check([volume, block], [line], [])
            self.check([volume, block], [line.replace('1F2', '2F2')], [line.replace('1F2', '2F2')])
            self.check([volume, block], [],
                       ['[0.1] %s checksum: 9FA0B0C0h is invalid, and the log has no line for it' % name])
        block = ('0.1.5', 'HP version block', ['Checksum: 9FA0B0C0h, invalid, should be 1F203040h'])
        self.check([('0.1', 'Padding / Non-empty', []), block], [], [])
        # A hash over the 4 bytes at 4h of the block keeps them as they are. The block behind it has no checksum
        block = ('0.1.5', 'HP volume block', ['Checksum: 9FA0B0C0h, invalid, should be 1F203040h'])
        signature = ('0.1.6', 'HP volume block', ['Signature: valid'], {'offset': '10h'})
        line = '[0.1] HP $HCS block checksum: kept 9FA0B0C0h, calculated 1F203040h, covered by [0.2]'
        for offset, found in ((3, [line]), (4, []), (7, []), (8, [line])):
            region = ('0.2', 'Region / BIOS', [], {'records': [integrity(offset, 1)]})
            self.check([volume, block, signature, region], [line], found)

    def test_a_change_of_a_valid_field_is_not(self):
        self.check([RIGHT_FILE], [FIXED], [FIXED])

    def test_a_field_the_parser_has_no_result_for_is_not(self):
        line = '[0.1] File size: 20h, was 1Fh'
        self.check([RIGHT_FILE], [line], [line])

    def test_an_invalid_field_without_a_line_is_found(self):
        self.check([WRONG_FILE], [],
                   ['[0.1] File header checksum: 3Ch is invalid, and the log has no line for it'])

    def test_other_values_than_the_parsers_are_found(self):
        for line in ('[0.1] File header checksum: 5Bh, was 3Ch', '[0.1] File header checksum: 5Ah, was 3Dh'):
            self.check([WRONG_FILE], [line], [line])

    def test_a_field_over_something_that_changed_is_explained(self):
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'])
        below = '[0.1.0] Section checksum: 00000002h, was 00000001h'
        above = '[0.1] File data checksum: 10h, was 11h, as [0.1.0] changed'
        self.check([RIGHT_FILE, section], [below, above], [])
        # One that was wrong by itself gets another value than the parser's, which doesn't know of the change
        wrong = ('0.1', 'File / Raw', ['Data checksum: 11h, invalid, should be 12h'])
        self.check([wrong, section], [below, '[0.1] File data checksum: 10h, was 11h'], [])

    def test_a_reason_that_did_not_change_or_lies_elsewhere_is_found(self):
        line = '[0.1] File data checksum: 10h, was 11h, as [0.1.0] changed'
        self.check([RIGHT_FILE, ('0.1.0', 'Section / Raw', [])], [line], [line])
        other = ('0.2', 'File / Raw', ['Header checksum: 3Ch, invalid, should be 5Ah'])
        line = '[0.1] File data checksum: 10h, was 11h, as [0.2] changed'
        self.check([RIGHT_FILE, other], ['[0.2] File header checksum: 5Ah, was 3Ch', line], [line])

    def test_a_kept_field_is_explained_by_the_hash_over_it(self):
        kept = '[0.1] File header checksum: kept 3Ch, calculated 5Ah'
        def holder(path, *records):
            return (path, 'File / Raw', [], {'records': records})
        over, beside = integrity(0x10, 1), integrity(0x11, 1)
        self.check([WRONG_FILE, holder('0.2', over)], [kept + ', covered by [0.2]'], [])
        self.check([WRONG_FILE, holder('0.2', over), holder('0.3', over)],
                   [kept + ', covered by [0.2], [0.3]'], [])
        # Those named have to be the ones over the field, and all of them
        for items, names in (([], ', covered by [0.2]'),
                             ([holder('0.2', over)], ''),
                             ([holder('0.2', over), holder('0.3', over)], ', covered by [0.2]'),
                             ([holder('0.2', over), holder('0.3', beside)], ', covered by [0.2], [0.3]'),
                             ([holder('0.2', integrity(0x10, 1, 'invalid'))], ', covered by [0.2]')):
            self.check([WRONG_FILE] + items, [kept + names], [kept + names])
        right = [RIGHT_FILE, holder('0.2', over)]
        self.check(right, [kept + ', covered by [0.2]'], [kept + ', covered by [0.2]'])

    def test_a_change_under_a_hash_is_found(self):
        for result in ('valid', 'not-verified'):
            holder = ('0.2', 'File / Raw', [], {'records': [integrity(0, 0x100, result)]})
            self.check([WRONG_FILE, holder], [FIXED], [FIXED])
        self.check([WRONG_FILE, ('0.2', 'File / Raw', [], {'records': [integrity(0, 0x100, 'invalid')]})], [FIXED],
                   [])

    def test_the_bytes_of_a_signature_are_covered_too(self):
        block = 'signature-block group=2 range=10h+1h'
        for result, expected in (('valid', [FIXED]), ('invalid', [])):
            records = [integrity(0x800, 0x10, result, group=2), block]
            self.check([WRONG_FILE, ('0.2', 'File / Raw', [], {'records': records})], [FIXED], expected)

    def test_an_item_with_dropped_records_covers_everything(self):
        kept = '[0.1] File header checksum: kept 3Ch, calculated 5Ah, covered by [0.2]'
        item = ('0.2', 'File / Raw', [], {'records': ['pin reason=not-understood cause=records-dropped']})
        self.check([WRONG_FILE, item], [kept], [])
        self.check([WRONG_FILE, item], [FIXED], [FIXED])

    def test_a_field_in_unpacked_data_has_no_hash_over_it(self):
        item = WRONG_FILE + ({'base': '-'},)
        holder = ('0.2', 'File / Raw', [], {'records': [integrity(0, 0x1000)]})
        self.check([item, holder], [FIXED], [])
        kept = '[0.1] File header checksum: kept 3Ch, calculated 5Ah, covered by [0.2]'
        self.check([item, holder], [kept], [kept])

    def test_a_hash_in_unpacked_data_covers_bytes_of_the_image(self):
        holder = ('0.2.0', 'File / Raw', [], {'base': '-', 'records': [integrity(0, 0x1000)]})
        kept = '[0.1] File header checksum: kept 3Ch, calculated 5Ah, covered by [0.2.0]'
        self.check([WRONG_FILE, holder], [kept], [])
        self.check([WRONG_FILE, holder], [FIXED], [FIXED])

    def test_an_invalid_field_that_a_change_below_made_right_needs_its_line(self):
        wrong = ('0.1', 'File / Raw', ['Data checksum: 11h, invalid, should be 12h'])
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'])
        below = '[0.1.0] Section checksum: 00000002h, was 00000001h'
        line = '[0.1] File data checksum: 11h is right now, as [0.1.0] changed'
        self.check([wrong, section], [below, line], [])
        missing = '[0.1] File data checksum: 11h is invalid, and the log has no line for it'
        self.check([wrong, section], [below], [missing])
        # Without the change, with another value, or for one that was right before
        self.check([wrong, section], [line, below], [line])
        other = line.replace('11h', '13h')
        self.check([wrong, section], [below, other], [other])
        self.check([RIGHT_FILE, section], [below, line], [line])

    def test_a_change_below_is_no_reason_for_a_header_checksum(self):
        # They cover neither the data of a file nor the files of a volume
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'])
        below = '[0.1.0] Section checksum: 00000002h, was 00000001h'
        missing = '[0.1] File header checksum: 3Ch is invalid, and the log has no line for it'
        self.check([WRONG_FILE, section], [below], [missing])
        for line in ('[0.1] File header checksum: 5Bh, was 3Ch',
                     '[0.1] File header checksum: 3Ch is right now, as [0.1.0] changed'):
            self.check([WRONG_FILE, section], [below, line], [line])
        volume = ('0.1', 'Volume / FFSv2', ['Checksum: 4CB1h, invalid, should be CA97h'])
        line = '[0.1] Volume header checksum: DEADh, was 4CB1h'
        self.check([volume, section], [below, line], [line])
        volume = ('0.1', 'Volume / FFSv2', ['Checksum: 4CB1h, valid'])
        line = '[0.1] Volume header checksum: DEADh, was 4CB1h, as [0.1.0] changed'
        self.check([volume, section], [below, line], [line])

    def test_a_header_checksum_follows_a_changed_crc32_in_the_header(self):
        volume = ('0.1', 'Volume / FFSv2', ['Checksum: 4CB1h, valid'])
        file = ('0.1.0', 'File / Raw', ['Header checksum: 3Ch, invalid, should be 5Ah'])
        self.check([volume, file],
                   ['[0.1.0] File header checksum: 5Ah, was 3Ch',
                    '[0.1] Volume CRC32: 00000001h, was 00000002h, as [0.1.0] changed',
                    '[0.1] Volume header checksum: CA97h, was 4CB1h, as [0.1.0] changed'], [])

    def test_a_file_of_older_phoenix_firmware_has_its_fields_at_other_places(self):
        volume = ('0', 'Volume / Phoenix', [])
        self.check([volume, WRONG_FILE], [], [
            '[0.1] File header checksum: 3Ch is invalid, and the log has no line for it'])
        self.check([volume, WRONG_FILE], [FIXED], [])
        kept = '[0.1] File header checksum: kept 3Ch, calculated 5Ah, covered by [0.2]'
        for offset, expected in ((2, []), (0x10, [kept])):
            holder = ('0.2', 'File / Raw', [], {'records': [integrity(offset, 1)]})
            self.check([volume, WRONG_FILE, holder], [kept], expected)

    def test_a_crc32_in_the_data_it_covers_has_no_right_value(self):
        self.check([('0.1', 'Section / no CRC32', ['Checksum: 00000001h, invalid, should be 00000002h'])], [], [])

    def test_a_kept_field_over_a_change_is_found(self):
        # The item has to be copied instead
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'],
                   {'base': '40h'})
        holder = ('0.2', 'File / Raw', [], {'records': [integrity(0x11, 1)]})
        below = '[0.1.0] Section checksum: 00000002h, was 00000001h'
        kept = '[0.1] File data checksum: kept 11h, calculated 10h, covered by [0.2]'
        self.check([RIGHT_FILE, section, holder], [below, kept], [kept])
        wrong = ('0.1', 'File / Raw', ['Data checksum: 11h, invalid, should be 12h'])
        self.check([wrong, section, holder], [below, kept], [kept])
        # The change left the value as it was
        same = kept.replace('10h', '12h')
        self.check([wrong, section, holder], [below, same], [])

    def test_an_item_copied_for_a_hash_is_explained(self):
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'],
                   {'base': '40h'})
        holder = ('0.2', 'File / Raw', [], {'records': [integrity(0x11, 1)]})
        line = "[0.1] Copied, its File data checksum can't follow a change, covered by [0.2]"
        self.check([WRONG_FILE, section, holder], [line], [])
        # Without a hash over the checksum, or with another one named
        self.check([RIGHT_FILE, section], [line], [line])
        other = line.replace('[0.2]', '[0.3]')
        self.check([RIGHT_FILE, section, holder], [other], [other])
        # Without anything in it to correct: nothing wrong, not in the data, under a hash too, or in packed data
        right = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, valid'])
        self.check([WRONG_FILE, right, holder], [line], [line])
        wide = ('0.2', 'File / Raw', [], {'records': [integrity(0, 0x100)]})
        self.check([RIGHT_FILE, section, wide], [line], [line])
        packed = ('0.1.0', 'Section / Compressed', [], {'unpacked': True})
        inner = ('0.1.0.0', 'File / Raw', ['Header checksum: 3Ch, invalid, should be 5Ah'], {'base': '-'})
        self.check([RIGHT_FILE, packed, inner, holder], [line], [line])
        deleted = ('0.1.0', 'File / Raw', ['State: E0h (deleted)'] + WRONG_FILE[2], {'base': '40h'})
        self.check([RIGHT_FILE, deleted, holder], [line], [line])

    def test_an_item_copied_for_its_tail_needs_another_field_to_correct(self):
        # The tail lies behind the header and the body of 1Ch and C4h bytes, in the last two of them here
        holder = ('0.2', 'File / Raw', [], {'records': [integrity(0xDE, 2)]})
        line = "[0.1] Copied, its File tail can't follow a change, covered by [0.2]"
        self.check([WRONG_FILE, holder], [line], [])
        self.check([RIGHT_FILE, holder], [line], [line])

    def test_a_kept_field_is_no_reason(self):
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'],
                   {'base': '40h'})
        holder = ('0.2', 'File / Raw', [], {'records': [integrity(0x58, 4)]})
        line = '[0.1] File data checksum: 10h, was 11h, as [0.1.0] changed'
        self.check([RIGHT_FILE, section, holder],
                   ['[0.1.0] Section checksum: kept 00000001h, calculated 00000002h, covered by [0.2]', line],
                   [line])

    def test_a_tail_is_explained_by_its_message(self):
        item = ('0.1', 'File / Raw', ['Header checksum: 7Bh, valid', 'Data checksum: A2h, valid'])
        line = '[0.1] File tail: 5D84h, was A384h'
        message = ['[0.1] error FILE-005: Invalid file tail value A384h']
        self.check([item], [line], [], message)
        self.check([item], [line], [line])
        other = '[0.1] File tail: 5D85h, was A384h'
        self.check([item], [other], [other], message)

    def test_the_size_in_amd_zlib_header_is_explained_by_its_message(self):
        # The message tells no value: the stream fills the body of the section
        item = ('0.1', 'Section / GUID defined', [])
        line = '[0.1] Compressed size: C4h, was 7281C687h'
        message = ['[0.1] error SEC-015: AMD Zlib-compressed section with invalid compressed size']
        self.check([item], [line], [], message)
        self.check([item], [line], [line])
        other = '[0.1] Compressed size: C5h, was 7281C687h'
        self.check([item], [other], [other], message)
        self.check([item], [], ['[0.1] Compressed size is invalid, and the log has no line for it'], message)

    def test_the_size_in_a_compressed_bios_binary_lies_in_its_body(self):
        item = {'type': 'PSP file', 'holder': None, 'header': 0, 'body': 0x180, 'tail': 0}
        self.assertEqual(rebuildcheck.field_offset(item, 'Compressed size'), (0x14, 4))
        item = {'type': 'Section', 'holder': None, 'header': 0x118, 'body': 0x80, 'tail': 0}
        self.assertEqual(rebuildcheck.field_offset(item, 'Compressed size'), (0x2C, 4))

    def test_a_tail_follows_the_checksums_of_its_file(self):
        # It is their inverse
        item = ('0.1', 'File / Raw', ['Header checksum: 3Ch, invalid, should be 5Ah', 'Data checksum: 11h, valid'])
        self.check([item], [FIXED, '[0.1] File tail: EEA5h, was EEC3h, as [0.1] changed'], [])
        for line in ('[0.1] File tail: EEA4h, was EEC3h, as [0.1] changed',
                     '[0.1] File tail: EEA5h, was EEC3h, as [0.2] changed'):
            self.check([item], [FIXED, line], [line])
        right = ('0.1', 'File / Raw', ['Header checksum: 3Ch, valid', 'Data checksum: 11h, valid'])
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'])
        line = '[0.1] File tail: EEC3h, was EEC4h, as [0.1.0] changed'
        self.check([right, section], ['[0.1.0] Section checksum: 00000002h, was 00000001h', line], [line])

    def test_a_changed_length_of_a_volume_is_found(self):
        # No line of the info says that it is wrong, as "Block size" is about the blocks
        item = ('0.1', 'Volume / NVRAM', ['Block size: 20000h (131072), invalid, should be 10000h (65536)'])
        line = '[0.1] Volume length: 10000h, was 20000h'
        self.check([item], [line], [line])
        self.check([item], [], [])

    def test_a_copied_header_is_explained_by_the_message_about_its_length(self):
        item = ('0.1', 'Volume / NVRAM', ['Checksum: 4CB1h, invalid, should be CA97h'])
        line = '[0.1] Header copied, it states 20000h bytes of a volume of 10000h'
        for rest in ('runs into the next volume, taken as 10000h', 'is cut short by 10000h bytes of free space',
                     'cuts through a range of the Phoenix flash map, taken as 30000h'):
            self.check([item], [line], [], ['[0.1] error VOL-002: Volume size stored in header 20000h ' + rest])
        self.check([item], [line], [line])

    def test_a_copied_file_explains_what_is_wrong_in_it(self):
        line = "[0.1] Copied, its state isn't valid"
        deleted = ('0.1', 'File / Raw', ['State: E0h (deleted)', 'Header checksum: 3Ch, invalid, should be 5Ah'])
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'])
        self.check([deleted, section], [line], [])
        self.check([('0.1', 'File / Raw', ['State: F8h'])], [line], [line])

    def test_an_item_whose_items_do_not_fill_it_is_found(self):
        line = '[0.1] Copied, its items have 8h bytes of its Ch'
        self.check([RIGHT_FILE], [line], [line])

    def test_unpacked_data_needs_a_change_in_it(self):
        line = '[0.1] Unpacked data: changed at 10h, packed data kept'
        inner = ('0.1.0', 'File / Raw', ['Header checksum: 3Ch, invalid, should be 5Ah'])
        items = [('0.1', 'Section / Compressed', [], {'unpacked': True}), inner]
        self.check(items, ['[0.1.0] File header checksum: 5Ah, was 3Ch', line + ', as [0.1.0] changed'], [])
        self.check([('0.1', 'Section / Compressed', [])], [line], [line])

    def test_a_change_in_packed_data_explains_nothing_above_it(self):
        items = [('0.1', 'File / Raw', ['Data checksum: 11h, invalid, should be 12h']),
                 ('0.1.0', 'Section / Compressed', [], {'unpacked': True}),
                 ('0.1.0.0', 'File / Raw', ['Header checksum: 3Ch, invalid, should be 5Ah'])]
        inner = ['[0.1.0.0] File header checksum: 5Ah, was 3Ch',
                 '[0.1.0] Unpacked data: changed at 10h, packed data kept, as [0.1.0.0] changed']
        missing = '[0.1] File data checksum: 11h is invalid, and the log has no line for it'
        self.check(items, inner, [missing])
        other = '[0.1] File data checksum: 13h, was 11h'
        self.check(items, inner + [other], [other])
        items[0] = ('0.1', 'File / Raw', [])
        above = '[0.1] File data checksum: 13h, was 11h, as [0.1.0.0] changed'
        self.check(items, inner + [above], [above])

    def test_a_new_message_of_the_result_is_found(self):
        message = 'new message: [0.1] error FILE-001: something'
        self.check([], [], [message], result=['Parsed again: Success, 0 messages gone, 1 new', message])

    def test_another_wrong_size_of_a_block_map_is_no_new_message(self):
        was, now = ('[0.1] error VOL-003: Volume size stored in header 100h differs from calculated using block '
                    'map %sh' % size for size in ('C9F2', 'B16A'))
        self.check([], [], [], [was], ['new message: ' + now])
        self.check([], [], ['new message: ' + now], [was.replace('0.1', '0.2')], ['new message: ' + now])

    def test_an_image_of_another_size_is_found(self):
        self.check([], [], ['Image: 10h bytes, was 20h'], status='Image: 10h bytes, was 20h')

    def test_changed_bytes_outside_of_the_fields_are_found(self):
        again = ['Parsed again: Success, 0 messages gone, 0 new']
        self.check([WRONG_FILE], [FIXED], [], status='Image: 1 bytes changed', result=again)
        status = 'Image: 4097 bytes changed, 4096 of them in no field, the first at 1000h'
        self.check([WRONG_FILE], [FIXED], [status], status=status, result=again)
        self.check([], [], ['the image changed, and the log has no line for it'], status='Image: 1 bytes changed',
                   result=again)

    def test_a_change_that_does_not_reach_the_image_is_found(self):
        self.check([WRONG_FILE], [FIXED], ['a field in the image changed, and the image is the same'],
                   status='Image: the same')

    def test_an_image_that_is_parsed_differently_now_is_found(self):
        for again, expected in ((['Parsed again: Invalid image, 1 messages gone, 0 new'],
                                 ['Parsed again: Invalid image, 1 messages gone, 0 new']),
                                ([], ['the changed image was not parsed again'])):
            self.check([WRONG_FILE], [FIXED], expected, status='Image: 1 bytes changed', result=again)

    def test_a_build_that_fails_is_found(self):
        failed = log(result=()).replace(BUILT, 'build=1 (Invalid parameter)')
        self.assertEqual(rebuildcheck.unexplained(snapshot([]), failed), ['build=1 (Invalid parameter)'])

    def test_an_incomplete_log_is_found(self):
        self.assertEqual(rebuildcheck.unexplained(snapshot([]), '## build\n'), ['the build log is incomplete'])


if __name__ == '__main__':
    unittest.main()
