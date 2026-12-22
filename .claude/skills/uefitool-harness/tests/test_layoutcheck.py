"""Tests of layoutcheck.py: which lines of a log of size changes are bugs. Run: harness.py selftest"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import layoutcheck  # noqa: E402

BUILT = 'built moved=3 linked=1 notLinked=0 grown=0'


def log_of(step, *lines):
    return '\n'.join(['# ' + step] + list(lines) + ['done', ''])


class LayoutCheck(unittest.TestCase):
    """The rules by which a new message or a failed build is a consequence of the change, not a bug"""

    def check(self, expected, step, *lines):
        found = layoutcheck.unexplained('', log_of(step, *lines))
        self.assertEqual([f.partition(': ')[2] for f in found], expected)

    def test_a_build_without_problems_is_fine(self):
        self.check([], 'grow by 1000h [0.1.2] section in the image', BUILT)

    def test_a_problem_is_always_a_finding(self):
        problem = 'problem [0.1.3] now [0.1.3] has another body, at 1000h'
        self.check([problem], 'remove [0.1.2] file in packed data', BUILT, problem)

    def test_a_broken_hash_is_expected(self):
        for text in ('BG-012 at 10h: Hash of the range is invalid', 'HP-004: Signature is invalid',
                     'BG-1: Bytes not covered by any known hash',
                     "RANGE-017 at 0h: Protected ranges given by address (16) can't be verified, as no volume "
                     'top file maps the image'):
            self.check([], 'shrink [0.1.2] section in the image', BUILT, 'message [0.4] error ' + text)

    def test_a_duplicate_is_expected_only_after_doubling(self):
        message = 'message [0.1.3] warning FILE-005 at 10h: File with duplicate GUID'
        self.check([], 'double [0.1.2] file in the image', BUILT, message)
        self.check([message], 'remove [0.1.2] file in the image', BUILT, message)

    def test_a_message_about_the_changed_item_is_about_its_bytes(self):
        inside = 'message [0.1.2.0] error KM-002 at 10h: Unable to parse Key Manifest'
        behind = 'message [0.1.20] error KM-002 at 10h: Unable to parse Key Manifest'
        self.check([behind], 'grow by 1h [0.1.2] file in the image', BUILT, inside, behind)
        self.check([inside], 'remove [0.1.2] file in the image', BUILT, inside)

    def test_a_message_about_the_copy_of_a_doubled_item_is_about_its_bytes(self):
        # The copy goes behind the item, at a place its parts may not be aligned for, or behind a pad file
        copy = 'message [0.19.6.4.0] warning VOL-012 at 5244C4h: Unaligned volume'
        behind = 'message [0.19.6.5.0] warning VOL-012 at 10h: Unaligned volume'
        self.check([behind], 'double [0.19.6.3] section in the image', BUILT, 'copy [0.19.6.4]', copy, behind)
        padded = 'message [0.0.2.9.2.1.0] warning VOL-012 at 1D462h: Unaligned volume'
        self.check([], 'double [0.0.2.9.0] file in the image', BUILT, 'copy [0.0.2.9.2]', padded)
        inside = 'message [0.1.3.0.1.0.0.0.0] warning IMG-013 inside 10h: DXE volume has PEI modules'
        self.check([], 'double [0.1.3.0.0] file in the image', BUILT, 'copy [0.1.3.0.1]', inside)
        self.check([inside], 'grow by 1h [0.1.3.0.0] file in the image', BUILT, inside)

    def test_data_that_is_read_as_a_whole_can_be_wrong_next_to_the_change(self):
        apriori = 'message [-] error SEC-029: Apriori file has size that is not a multiple of 16'
        near = 'message [0.1.2.1.0] warning VOL-012 at 10h: Unaligned volume'
        far = 'message [0.1.3.1.0] warning VOL-012 at 10h: Unaligned volume'
        self.check([far], 'shrink [0.1.2.0] section in the image', BUILT, apriori, near, far)

    def test_a_failed_build_needs_a_known_reason(self):
        why = '[0.1] Lacks 20h bytes in front of its end'
        self.check([], 'grow by 8h [0.1.2] file in the image', 'error 6 missing 20h', why)
        self.check([], 'grow by 8h [0.1.2] file in the image', 'error 10 missing 0h', why)
        self.check([], 'double [0.1.2] file in the image', 'error 11 missing 0h', why)
        self.check(['error 8 missing 0h'], 'grow by 8h [0.1.2] file in the image', 'error 8 missing 0h', why)
        self.check(['the build fails without a reason'], 'grow by 8h [0.1.2] file in the image',
                   'error 6 missing 20h')

    def test_a_log_has_to_be_whole(self):
        log = log_of('remove [0.1.2] file in the image', BUILT)
        self.assertEqual(layoutcheck.unexplained('', log[:-5]), ['the log has no end'])
        self.assertEqual(layoutcheck.unexplained('', ''), ['the log has no end'])
        self.check(['no result of the build'], 'remove [0.1.2] file in the image')
        self.assertEqual(layoutcheck.unexplained('', '# turn [0.1] file in the image\ndone\n'),
                         ['unknown step: # turn [0.1] file in the image'])

    def test_changes_without_room_are_counted_by_reason(self):
        log = (log_of('grow by 8h [0.1.2] file in the image', 'error 6 missing 20h', 'why')[:-5]
               + log_of('shrink [0.1.2] file in the image', 'error 6 missing 8h', 'why')[:-5]
               + log_of('double [0.1.2] file in packed data', 'error 5 missing 0h', 'why'))
        self.assertEqual(layoutcheck.not_built(log), ["can't be packed 1", 'lacks room 2'])


if __name__ == '__main__':
    unittest.main()
