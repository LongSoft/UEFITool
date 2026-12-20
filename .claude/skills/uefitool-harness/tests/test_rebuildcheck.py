"""Tests of rebuildcheck.py: build logs against the snapshots of the same images. Run: harness.py selftest"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import rebuildcheck  # noqa: E402

ITEM = '''[%s] %s | item
  offset=0h base=0h fixed=0 compressed=0
  header=%s:1C4DBA8E body=C4h:CE24E532 tail=0
%s'''


def snapshot(items, messages=()):
    """A snapshot of (path, type, info lines) and messages"""
    tree = ''.join(ITEM % (path, kind, '18h' if kind.endswith('no CRC32') else '1Ch',
                           ''.join('  | %s\n' % line for line in info)) for path, kind, info in items)
    return '# uefitool_snapshot v1\n## tree\n%s## messages\n%s## result\nparse=0 (Success)\n' % (
        tree, ''.join(m + '\n' for m in messages))


def log(*lines, result=(), status='Image: the same'):
    return '# uefitool_snapshot build log v1\n# %s\n## build\n%s## result\n%s' % (
        status, ''.join(l + '\n' for l in lines), ''.join(l + '\n' for l in result))


WRONG_FILE = ('0.1', 'File / Raw', ['Header checksum: 3Ch, invalid, should be 5Ah', 'Data checksum: AAh, valid'])
RIGHT_FILE = ('0.1', 'File / Raw', ['Header checksum: 3Ch, valid', 'Data checksum: 11h, valid'])
FIXED = '[0.1] File header checksum: 5Ah, was 3Ch'


class Unexplained(unittest.TestCase):
    def check(self, items, entries, expected, messages=(), result=()):
        self.assertEqual(rebuildcheck.unexplained(snapshot(items, messages), log(*entries, result=result)),
                         expected)

    def test_a_change_of_an_invalid_field_is_explained(self):
        self.check([WRONG_FILE], [FIXED], [])
        self.check([('0.1', 'Volume / FFSv2', ['Checksum: 4CB1h, invalid, should be CA97h'])],
                   ['[0.1] Volume header checksum: CA97h, was 4CB1h'], [])
        self.check([('0.1', 'Section / GUID defined', ['Checksum: 9ECAD3F2h, invalid, should be 67E70D8Eh'])],
                   ['[0.1] Section checksum: 67E70D8Eh, was 9ECAD3F2h'], [])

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
        self.check([WRONG_FILE], [kept + ', covered by [0.2], [0.3]'], [])
        self.check([WRONG_FILE], [kept], [kept])
        self.check([RIGHT_FILE], [kept + ', covered by [0.2]'], [kept + ', covered by [0.2]'])

    def test_an_invalid_field_that_a_change_below_made_right_needs_no_line(self):
        wrong = ('0.1', 'File / Raw', ['Data checksum: 11h, invalid, should be 12h'])
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'])
        self.check([wrong, section], ['[0.1.0] Section checksum: 00000002h, was 00000001h'], [])

    def test_a_file_with_a_header_of_another_format_is_left_out(self):
        self.check([('0.1', 'File / Raw', ['File name: _P00'] + WRONG_FILE[2])], [], [])

    def test_a_crc32_in_the_data_it_covers_has_no_right_value(self):
        self.check([('0.1', 'Section / no CRC32', ['Checksum: 00000001h, invalid, should be 00000002h'])], [], [])

    def test_a_kept_field_over_a_change_is_explained_by_it(self):
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'])
        self.check([RIGHT_FILE, section],
                   ['[0.1.0] Section checksum: 00000002h, was 00000001h',
                    '[0.1] File data checksum: kept 11h, calculated 10h, covered by [0.2]'], [])

    def test_a_kept_field_is_no_reason(self):
        section = ('0.1.0', 'Section / GUID defined', ['Checksum: 00000001h, invalid, should be 00000002h'])
        line = '[0.1] File data checksum: 10h, was 11h, as [0.1.0] changed'
        self.check([RIGHT_FILE, section],
                   ['[0.1.0] Section checksum: kept 00000001h, calculated 00000002h, covered by [0.2]', line],
                   [line])

    def test_a_tail_is_explained_by_its_message(self):
        item = ('0.1', 'File / Raw', [])
        line = '[0.1] File tail: 5D84h, was A384h'
        self.check([item], [line], [], ['[0.1] error FILE-005: Invalid file tail value A384h'])
        self.check([item], [line], [line])

    def test_a_changed_length_of_a_volume_is_found(self):
        # The info's "Length" is the one of the blocks
        item = ('0.1', 'Volume / NVRAM', ['Length: 20000h (131072), invalid, should be 10000h'])
        line = '[0.1] Volume length: 10000h, was 20000h'
        self.check([item], [line], [line])
        self.check([item], [], [])

    def test_a_copied_header_is_explained_by_the_message_about_its_length(self):
        item = ('0.1', 'Volume / NVRAM', ['Checksum: 4CB1h, invalid, should be CA97h'])
        line = '[0.1] Header copied, it states 20000h bytes of a volume of 10000h'
        for rest in ('runs into the next volume, taken as 10000h', 'is cut short by 10000h bytes of free space'):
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
        items = [('0.1', 'Section / Compressed', []), inner]
        self.check(items, ['[0.1.0] File header checksum: 5Ah, was 3Ch', line + ', as [0.1.0] changed'], [])
        self.check([('0.1', 'Section / Compressed', [])], [line], [line])

    def test_a_change_in_packed_data_explains_nothing_above_it(self):
        items = [('0.1', 'File / Raw', ['Data checksum: 11h, invalid, should be 12h']),
                 ('0.1.0', 'Section / Compressed', []),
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
        status = 'Image: 10h bytes, was 20h'
        self.assertEqual(rebuildcheck.unexplained(snapshot([]), log(status=status)), [status])
        self.assertEqual(rebuildcheck.unexplained(snapshot([]), log(status='Image: 2 bytes changed')), [])

    def test_an_incomplete_log_is_found(self):
        self.assertEqual(rebuildcheck.unexplained(snapshot([]), '## build\n'), ['the build log is incomplete'])


if __name__ == '__main__':
    unittest.main()
