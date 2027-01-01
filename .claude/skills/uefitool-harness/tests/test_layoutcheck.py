"""Tests of layoutcheck.py: which lines of a log of size changes are bugs. Run: harness.py selftest"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import layoutcheck  # noqa: E402

BUILT = 'built moved=3 linked=1 notLinked=0 grown=0 passed=0 reordered=0 widened=0 versions=0'


def log_of(step, *lines):
    return '\n'.join(['# ' + step] + list(lines) + ['done', ''])


class LayoutCheck(unittest.TestCase):
    """The rules by which a new message or a failed build is a consequence of the change, not a bug"""

    def check(self, expected, step, *lines, outcome='clean', snapshot=''):
        found = layoutcheck.unexplained(snapshot, log_of(step, *lines, 'outcome ' + outcome))
        self.assertEqual([f.partition(': ')[2] for f in found], expected)

    def test_a_build_without_problems_is_fine(self):
        self.check([], 'grow by 1000h [0.1.2] section in the image', BUILT)

    def test_the_hash_of_the_built_image_is_no_finding(self):
        self.check([], 'grow by 1h [0.1.2] file in the image', BUILT, 'image ' + '0f' * 32)
        for line in ('image ' + '0f' * 31, 'image'):
            self.check([line], 'grow by 1h [0.1.2] file in the image', BUILT, line)

    def test_a_problem_is_always_a_finding(self):
        problem = 'problem [0.1.3] now [0.1.3] has another body, at 1000h'
        self.check([problem], 'remove [0.1.2] file in packed data', BUILT, problem)

    def test_an_address_of_free_space_can_lead_to_a_file_that_passed_others(self):
        step = 'grow by 1000h [0.1.2] file in the image'
        passed = BUILT.replace('passed=0', 'passed=1')
        problem = 'problem [0.4.7] Address FFF58000h led to "Volume free space", and leads to "Padding file" now'
        lines = [problem, 'effects moved-target']
        self.check([], step, passed, *lines, outcome='asks moved-target')
        # Only when a file passed others, only for free space, and only if the user is asked about it
        self.check([problem], step, BUILT, *lines, outcome='asks moved-target')
        self.check([problem], step, passed, problem)
        other = problem.replace('"Volume free space"', '"DxeIpl"')
        inside = problem.replace('to "Volume', 'into "Volume').replace(' space",', ' space" at 8h,')
        for line in (other, inside):
            self.check([line], step, passed, line, 'effects moved-target', outcome='asks moved-target')

    def test_a_broken_hash_is_expected(self):
        for text in ('BG-012 at 10h: Hash of the range is invalid', 'HP-004: Signature is invalid',
                     'BG-1: Bytes not covered by any known hash',
                     'FASR-008 at 10h: Event 3 of the FASR manifest at 3000h (Volume 1) measures no volume of '
                     'the image',
                     "RANGE-017 at 0h: Protected ranges given by address (16) can't be verified, as no volume "
                     'top file maps the image'):
            self.check([], 'shrink [0.1.2] section in the image', BUILT, 'message [0.4] error ' + text,
                       'effects broken-hash', outcome='asks broken-hash')

    def test_a_duplicate_is_expected_only_after_doubling(self):
        message = 'message [0.1.3] warning FILE-005 at 10h: File with duplicate GUID'
        self.check([], 'double [0.1.2] file in the image', BUILT, message, outcome='asks own-file')
        self.check([message], 'remove [0.1.2] file in the image', BUILT, message, outcome='asks own-file')

    def test_a_message_about_the_changed_item_is_about_its_bytes(self):
        inside = 'message [0.1.2.0] error KM-002 at 10h: Unable to parse Key Manifest'
        behind = 'message [0.1.20] error KM-002 at 10h: Unable to parse Key Manifest'
        self.check([behind], 'grow by 1h [0.1.2] file in the image', BUILT, inside, behind,
                   outcome='refused message asks own-file')
        self.check([inside], 'remove [0.1.2] file in the image', BUILT, inside, outcome='refused message')

    def test_a_message_about_the_copy_of_a_doubled_item_is_about_its_bytes(self):
        # The copy goes behind the item, at a place its parts may not be aligned for, or behind a pad file
        copy = 'message [0.19.6.4.0] warning VOL-012 at 5244C4h: Unaligned volume'
        behind = 'message [0.19.6.5.0] warning VOL-012 at 10h: Unaligned volume'
        self.check([behind], 'double [0.19.6.3] section in the image', BUILT, 'copy [0.19.6.4]', copy, behind,
                   outcome='refused message asks own-file')
        padded = 'message [0.0.2.9.2.1.0] warning VOL-012 at 1D462h: Unaligned volume'
        self.check([], 'double [0.0.2.9.0] file in the image', BUILT, 'copy [0.0.2.9.2]', padded,
                   outcome='asks own-file')
        inside = 'message [0.1.3.0.1.0.0.0.0] warning IMG-013 inside 10h: DXE volume has PEI modules'
        self.check([], 'double [0.1.3.0.0] file in the image', BUILT, 'copy [0.1.3.0.1]', inside,
                   outcome='asks own-file')
        self.check([inside], 'grow by 1h [0.1.3.0.0] file in the image', BUILT, inside, outcome='refused message')

    def test_data_that_is_read_as_a_whole_can_be_wrong_next_to_the_change(self):
        apriori = 'message [-] error SEC-029: Apriori file has size that is not a multiple of 16'
        near = 'message [0.1.2.1.0] warning VOL-012 at 10h: Unaligned volume'
        far = 'message [0.1.3.1.0] warning VOL-012 at 10h: Unaligned volume'
        self.check([far], 'shrink [0.1.2.0] section in the image', BUILT, apriori, near, far,
                   outcome='refused message')

    def test_updates_change_their_size_like_files(self):
        for step in ('grow by 400h', 'grow by 1000h', 'shrink'):
            step += ' [0.1.2.0] microcode in the image'
            self.check([], step, BUILT, 'effects recovery', outcome='asks recovery')
            self.check([], step, 'error 10 missing 400h', '[0.1.2.1] Would move, but has to stay',
                       outcome='refused build')

    def test_a_failed_build_needs_a_known_reason(self):
        why = '[0.1] Lacks 20h bytes in front of its end'
        step = 'grow by 8h [0.1.2] file in the image'
        for number in (6, 10, 11):
            self.check([], step, 'error %d missing 0h' % number, why, outcome='refused build')
        self.check(['error 8 missing 0h'], step, 'error 8 missing 0h', why, outcome='refused build')
        self.check(['the build fails without a reason'], step, 'error 6 missing 20h', outcome='refused build')

    def test_a_failed_build_is_refused_and_asks_nothing(self):
        why = '[0.1] Lacks 20h bytes in front of its end'
        step = 'grow by 8h [0.1.2] file in the image'
        self.check([], step, 'error 6 missing 20h', why, outcome='refused capsule build')
        for outcome in ('clean', 'asks recovery', 'refused message', 'refused build asks recovery'):
            self.check(['the build failed, but outcome ' + outcome], step, 'error 6 missing 20h', why,
                       outcome=outcome)

    def test_every_build_needs_an_outcome(self):
        found = layoutcheck.unexplained('', log_of('remove [0.1.2] file in the image', BUILT))
        self.assertEqual(found, ['remove [0.1.2] file in the image: no outcome'])
        self.check(['no outcome'], 'remove [0.1.2] file in the image', BUILT, outcome='asks')
        self.check(['no outcome'], 'remove [0.1.2] file in the image', BUILT, outcome='refused for nothing')

    def test_another_tree_is_always_a_finding(self):
        self.check(['refused for its tree'], 'remove [0.1.2] file in the image', BUILT, outcome='refused tree')

    def test_a_message_about_a_hash_needs_a_question_or_a_refusal(self):
        message = 'message [0.4] error BG-012 at 10h: Hash of the range is invalid'
        step = 'remove [0.1.2] file in the image'
        hidden = 'nothing asks about ' + message
        self.check([hidden], step, BUILT, message)
        self.check([hidden], step, BUILT, message, 'effects recovery', outcome='asks recovery')
        self.check([], step, BUILT, message, 'effects unverified-hash', outcome='asks unverified-hash')
        self.check([], step, BUILT, message, outcome='refused container')
        # Without a question about a hash, such a message is one that nothing explains
        self.check([], step, BUILT, message, outcome='refused message')
        self.check([], step, BUILT, message, 'note [0.4] ' + message.partition('] ')[2])
        self.check([hidden], step, BUILT, message, 'note [0.4] 2 files moved')

    def test_a_note_can_say_why_a_message_is_new(self):
        message = 'message [0.4] warning IMG-009 at 10h: Volume is not covered by any known hash or signature'
        step = 'grow by 400h [0.1.2] microcode in the image'
        note = 'note [0.4] ' + message.partition('] ')[2]
        self.check([], step, BUILT, message, note + ', as it differs from its copy now')
        self.check(['nothing asks about ' + message], step, BUILT, message, note + ' by 2 hashes')

    def test_any_other_message_is_asked_about_or_refused(self):
        near = 'message [0.1.2.1.0] warning VOL-012 at 10h: Unaligned volume'
        step = 'shrink [0.1.2.0] section in the image'
        self.check(['nothing asks about ' + near], step, BUILT, near)
        self.check(['nothing asks about ' + near], step, BUILT, near, 'effects broken-hash',
                   outcome='asks broken-hash')
        self.check([], step, BUILT, near, outcome='refused message')
        self.check([], step, BUILT, near, outcome='asks own-file')

    def test_a_refusal_for_a_message_needs_one_that_nothing_else_explains(self):
        hashed = 'message [0.4] error BG-012 at 10h: Hash of the range is invalid'
        own = 'message [0.1.2.0] error KM-002 at 10h: Unable to parse Key Manifest'
        step = 'grow by 8h [0.1.2] file in the image'
        found = 'refused for messages that a question is about'
        self.check([found], step, BUILT, hashed, 'effects broken-hash', outcome='refused message asks broken-hash')
        self.check([found], step, BUILT, own, outcome='refused message asks own-file')
        signed = 'message [0.1.2.0] warning SEC-009 at 10h: Signed GUIDed section without attribute'
        self.check([], step, BUILT, signed, outcome='asks own-file')
        broken = 'message [0.1] error AMI-002 at 10h: Unknown or corrupted AMI protected ranges hash file'
        self.check([], step, BUILT, broken, 'effects broken-hash', outcome='refused message asks broken-hash')
        self.check([found], step, BUILT, outcome='refused message')

    def test_every_effect_has_its_question_and_every_question_its_effect(self):
        step = 'grow by 8h [0.1.2] file in the image'
        effects = 'effects broken-hash unverified-hash recovery moved-target wrong-checksum'
        self.check([], step, BUILT, effects,
                   outcome='asks broken-hash unverified-hash recovery moved-target wrong-checksum')
        self.check(['nothing asks about moved-target'], step, BUILT, effects,
                   outcome='asks broken-hash unverified-hash recovery wrong-checksum')
        self.check(['no reason to ask about moved-target'], step, BUILT, outcome='asks moved-target')
        self.check(['no reason to ask about own-file'], step, BUILT, outcome='asks own-file')
        # Also asked for a copy of the volume that the machine starts from
        self.check([], step, BUILT, outcome='asks recovery')

    def test_another_start_order_is_asked_about_and_comes_from_a_reordered_volume(self):
        step = 'grow by 1000h [0.1.2] file in packed data'
        reordered = BUILT.replace('reordered=0', 'reordered=1')
        self.check([], step, reordered, 'effects start-order', outcome='asks start-order')
        self.check(['nothing asks about start-order'], step, reordered, 'effects start-order')
        self.check(['no reason to ask about start-order'], step, reordered, outcome='asks start-order')
        # Files that firmware doesn't start by their order can change places without a question
        self.check([], step, reordered)
        self.check(['drivers start in another order, but no volume got one'], step, BUILT, 'effects start-order',
                   outcome='asks start-order')

    def test_a_change_of_an_apriori_file_gives_another_start_order_without_a_reordered_volume(self):
        file = ('[0.1.2] File / Freeform | %s | Name\n  | Full size: 6Ch (108)\n'
                '[0.1.2.0] Section / Raw | Raw section\n')
        pei, dxe = '1B45CC0A-156A-428A-AF62-49864DA0E6E6', 'FC510EE7-FFDC-11D4-BD41-0080C73C8881'
        finding = ['drivers start in another order, but no volume got one']
        cases = ((pei, 'shrink [0.1.2.0] section', []), (dxe, 'shrink [0.1.2.0] section', []),
                 (pei, 'remove [0.1.2] file', []), (pei, 'shrink [0.1.20] file', finding),
                 (pei, 'shrink [0.1] file', finding),
                 (pei.replace('1B', '1C'), 'shrink [0.1.2.0] section', finding))
        for guid, change, expected in cases:
            with self.subTest(guid=guid, change=change):
                self.check(expected, change + ' in the image', BUILT, 'effects start-order',
                           outcome='asks start-order', snapshot=file % guid)
        # The user has to be asked all the same
        self.check(['nothing asks about start-order'], 'shrink [0.1.2.0] section in the image', BUILT,
                   'effects start-order', snapshot=file % pei)

    def test_a_volume_of_another_version_is_asked_about_and_nothing_else_is(self):
        step = 'grow by 1000h [0.1.2] section in packed data'
        changed = BUILT.replace('versions=0', 'versions=2')
        self.check([], step, changed, outcome='asks volume-version')
        self.check(['nothing asks about volume-version'], step, changed)
        self.check(['no reason to ask about volume-version'], step, BUILT, outcome='asks volume-version')

    def test_a_larger_window_is_asked_about_and_nothing_else_is(self):
        step = 'grow by 1000h [0.1.2] file in packed data'
        widened = BUILT.replace('widened=0', 'widened=2')
        self.check([], step, widened, outcome='asks larger-window')
        self.check(['nothing asks about larger-window'], step, widened)
        self.check(['no reason to ask about larger-window'], step, BUILT, outcome='asks larger-window')

    def test_a_volume_that_cannot_get_another_version_is_a_reason_to_fail(self):
        self.check([], 'grow by 1000h [0.1.2] section in packed data', 'error 16 missing 0h',
                   "failed [0.1.2] The PEI core can't read FFSv3", outcome='refused build')

    def test_a_step_for_room_has_to_be_needed(self):
        step = 'grow by 1000h [0.1.2] file in packed data'
        for field, outcome in (('passed', 'clean'), ('reordered', 'clean'), ('widened', 'asks larger-window')):
            built = BUILT.replace(field + '=0', field + '=2')
            self.check([], step, built, outcome=outcome)
            self.check(["problem step 2 wasn't needed"], step, built, "problem step 2 wasn't needed",
                       outcome=outcome)
        self.check(['no result of the build'], step, 'built moved=3 linked=1 notLinked=0 grown=0')

    def test_code_that_cannot_run_is_refused(self):
        step = 'double [0.1.2] file in the image'
        not_linked = BUILT.replace('notLinked=0', 'notLinked=1')
        self.check([], step, not_linked, outcome='refused not-linked')
        self.check(['new code is linked for another place, but outcome clean'], step, not_linked)
        self.check(['refused for new code that is linked for its place'], step, BUILT,
                   outcome='refused not-linked')

    def test_packed_data_that_was_damaged_can_have_another_message_once_it_is_whole(self):
        old = '## messages\n[0.1.0] error SEC-018: Compressed data is damaged: a block is empty\n'
        lines = [BUILT, 'message [%s] error SEC-017 at 60h: Decompressed size stored in header 4h differs']
        for path, snapshot, count in (('0.1.0', old, 0), ('0.1.0', '## messages\n', 1), ('0.2.0', old, 1)):
            log = log_of('remove [0.1.0.0.3] file in packed data', lines[0], lines[1] % path,
                         'outcome refused message')
            self.assertEqual(len(layoutcheck.unexplained(snapshot, log)), count, path + snapshot)

    def test_a_grown_hash_file_can_look_like_one_with_a_short_size(self):
        short = 'message [0.1.0] warning PHX-001 at 48h: Phoenix protected ranges hash file has 94h bytes'
        lines = [BUILT, 'problem [0.1] now [0.1] has 2 items, not 3', short,
                 'message [0.1] error FILE-001 at 0h: File header parsing failed with invalid size']
        grown = 'grow by 8h [0.1.0] file in the image'
        refused = 'outcome refused tree message asks own-file'
        self.assertEqual(layoutcheck.unexplained('', log_of(grown, *lines, refused)), [])
        self.assertEqual(layoutcheck.not_built(log_of(grown, *lines, refused)), ['would get another size 1'])
        # Only the changed file, only if it grew, and never in an image that would be saved
        for step, outcome in (('grow by 8h [0.1.1] file in the image', refused),
                              ('remove [0.1.0] file in the image', refused),
                              (grown, 'outcome asks own-file')):
            self.assertNotEqual(layoutcheck.unexplained('', log_of(step, *lines, outcome)), [], step + outcome)

    def test_a_log_has_to_be_whole(self):
        log = log_of('remove [0.1.2] file in the image', BUILT, 'outcome clean')
        self.assertEqual(layoutcheck.unexplained('', log[:-5]), ['the log has no end'])
        self.assertEqual(layoutcheck.unexplained('', ''), ['the log has no end'])
        self.check(['no result of the build'], 'remove [0.1.2] file in the image')
        self.assertEqual(layoutcheck.unexplained('', '# turn [0.1] file in the image\ndone\n'),
                         ['unknown step: # turn [0.1] file in the image'])

    def test_two_logs_are_compared_change_by_change(self):
        first, second = 'grow by 8h [0.1.2] file in the image', 'shrink [0.1.2] file in the image'
        image, other = 'image ' + '1' * 64, 'image ' + '2' * 64
        fails, worse = ('error 6 missing 8h', 'lacks 8h'), ('error 6 missing 139000h', 'lacks 139000h')
        for old, new, kind in (((BUILT, image), (BUILT, image), 'the same'),
                               ((BUILT, image), (BUILT, other), 'another image'),
                               (fails, (BUILT, image), 'built now'),
                               ((BUILT, image), fails, 'fails now'),
                               (fails, fails, 'the same'),
                               ((), (BUILT, image), 'another image'),  # A log that ends in a build
                               (fails, worse, 'fails for another reason')):
            with self.subTest(kind=kind):
                compared = layoutcheck.compared(log_of(first, *old), log_of(first, *new))
                self.assertEqual(compared, [(kind, first, new[0] if kind != 'the same' else '')])
        # Changes that only one of the logs has, and one that comes twice
        both = log_of(first, *fails)[:-5] + log_of(second, *fails)
        self.assertEqual(layoutcheck.compared(both, log_of(first, *worse)),
                         [('fails for another reason', first, worse[0]), ('only in the old log', second, '')])
        self.assertEqual(layoutcheck.compared(log_of(second, *fails), both),
                         [('only in the new log', first, ''), ('the same', second, '')])
        twice = log_of(first, *fails)[:-5] + log_of(first, BUILT, image)
        self.assertEqual([kind for kind, _, _ in layoutcheck.compared(twice, twice)], ['the same'] * 2)

    def test_changes_without_room_are_counted_by_reason(self):
        log = (log_of('grow by 8h [0.1.2] file in the image', 'error 6 missing 20h', 'why')[:-5]
               + log_of('shrink [0.1.2] file in the image', 'error 6 missing 8h', 'why')[:-5]
               + log_of('double [0.1.2] file in packed data', 'error 5 missing 0h', 'why'))
        self.assertEqual(layoutcheck.not_built(log), ["can't be packed 1", 'lacks room 2'])


if __name__ == '__main__':
    unittest.main()
