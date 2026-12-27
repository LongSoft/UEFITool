"""Tests of guicheck.py: the steps of a scenario against what the window tells. Run: harness.py selftest"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import guicheck  # noqa: E402

TEXT = '''
    open image.bin
    # What the dialog says
    do actionAbout
    tell dialog
      > dialog: About | *Copyright* | OK
    answer OK
    tell tree
      > tree: current 0.0
      > tree: 0.0.1 | B.ffs | Remove
'''
STEPS = [('open image.bin', []), ('do actionAbout', []),
         ('tell dialog', ['dialog: About | *Copyright* | OK']), ('answer OK', []),
         ('tell tree', ['tree: current 0.0', 'tree: 0.0.1 | B.ffs | Remove'])]
TOLD = ['step 1', 'step 2', 'step 3', 'dialog: About | (c) Copyright [2] | OK', 'step 4', 'step 5',
        'tree: current 0.0', 'tree: 0.0.1 | B.ffs | Remove', 'done']


def output(lines):
    """What a probe prints, between lines of others"""
    return 'qt: a warning\n' + ''.join('PROBE %s\n' % line for line in lines)


class Scenarios(unittest.TestCase):
    def check(self, expected, told, code=0):
        self.assertEqual(guicheck.findings(STEPS, output(told), code), expected)

    def test_a_scenario_is_steps_with_the_lines_they_print(self):
        self.assertEqual(guicheck.parse(TEXT), STEPS)
        self.assertEqual(guicheck.steps_file(STEPS),
                         'open image.bin\ndo actionAbout\ntell dialog\nanswer OK\ntell tree\n')

    def test_a_line_before_any_step_is_a_mistake(self):
        with self.assertRaises(ValueError):
            guicheck.parse('  > tree: current 0.0\nopen image.bin\n')

    def test_a_window_that_shows_what_it_has_to_has_no_findings(self):
        self.check([], TOLD)

    def test_another_line_is_found(self):
        self.check(['step 3, tell dialog: "dialog: none" instead of "dialog: About | *Copyright* | OK"'],
                   TOLD[:3] + ['dialog: none'] + TOLD[4:])

    def test_a_missing_line_is_found(self):
        self.check(['step 5, tell tree: nothing instead of "tree: 0.0.1 | B.ffs | Remove"'], TOLD[:7] + TOLD[8:])

    def test_a_line_too_many_is_found(self):
        self.check(['step 5, tell tree: "tree: 0.0.2 | C.ffs | Keep" is too much'],
                   TOLD[:8] + ['tree: 0.0.2 | C.ffs | Keep'] + TOLD[8:])

    def test_what_was_triggered_is_no_output_of_a_step(self):
        for line in ('used actionAbout', 'offers 1 | File', 'made 1 | File', 'asked 6 | no', 'refused 2'):
            self.check([], TOLD[:2] + [line] + TOLD[2:])

    def test_actions_that_no_scenario_uses(self):
        outputs = [output(['has actionAbout | F1', 'has actionHashes | ', 'has actionQuit | ', 'step 1',
                           'used actionAbout']), output(['step 1', 'used actionQuit'])]
        self.assertEqual(guicheck.unused(outputs, {}, {}, {}), ['no scenario uses actionHashes'])

    def test_changes_that_are_offered_and_made_in_no_scenario(self):
        outputs = [output(['step 1', 'offers 1 | File', 'offers 2 | File', 'step 2', 'made 1 | File']),
                   output(['step 1', 'offers 1 | Region', 'offers 1 | File', 'made 1 | Volume'])]
        self.assertEqual(guicheck.unused(outputs, {1: 'Replace', 2: 'ReplaceBody'}, {}, {}),
                         ['no scenario saves an image after Replace of Region',
                          'no scenario saves an image after ReplaceBody of File'])

    def test_questions_need_each_answer(self):
        told = ['step 1', 'asked 1 | no', 'asked 1 | not allowed', 'asked 1 | yes', 'asked 2 | yes']
        self.assertEqual(guicheck.unused([output(told)], {}, {1: 'BrokenHash', 2: 'Recovery'}, {}),
                         ['no scenario has the question Recovery and its answer "no"',
                          'no scenario has the question Recovery and its answer "not allowed"'])

    def test_refusals_that_no_scenario_shows(self):
        self.assertEqual(guicheck.unused([output(['step 1', 'refused 2'])], {}, {}, {1: 'Build', 2: 'NotParsed'}),
                         ['no scenario shows the refusal Build'])

    def test_the_kinds_of_an_enumeration(self):
        header = '''
            namespace OtherKinds {
            enum : UINT8 { First = 1 };
            }
            namespace RiskKinds {
            enum : UINT8 {
                BrokenHash = 1,     // A hash = 5 that is right breaks
                Recovery = 3,
                Last = Recovery
            };
            }'''
        self.assertEqual(guicheck.kinds_in(header, 'RiskKinds'), {1: 'BrokenHash', 3: 'Recovery'})
        with self.assertRaises(ValueError):
            guicheck.kinds_in(header, 'RefusalKinds')
        # A kind that can't be told would never be missed
        with self.assertRaises(ValueError):
            guicheck.kinds_in(header.replace('Recovery = 3', 'Recovery = 3, NewOne'), 'RiskKinds')

    def test_a_step_that_cant_be_done_is_found(self):
        self.check(['step 2, do actionAbout: it is gray'],
                   TOLD[:2] + ['failed: it is gray'] + TOLD[2:])

    def test_a_step_that_has_to_fail_is_no_finding(self):
        steps = [('menu', ['failed: no menu opens'])]
        self.assertEqual(guicheck.findings(steps, output(['step 1', 'failed: no menu opens', 'done']), 0), [])
        self.assertEqual(guicheck.findings(steps, output(['step 1', 'menu: Copy', 'done']), 0),
                         ['step 1, menu: "menu: Copy" instead of "failed: no menu opens"'])

    def test_a_scenario_for_a_larger_screen_has_no_findings_but_says_so(self):
        steps = [('needs-screen 1200 800', []), ('tell layout', ['layout: window 1200 x 800'])]
        small = output(['step 1', 'no room: the screen has 1024 x 720', 'done'])
        self.assertEqual(guicheck.findings(steps, small, 0), [])
        self.assertEqual(guicheck.left_out(small), 'the screen has 1024 x 720')
        large = output(['step 1', 'step 2', 'layout: window 1200 x 800', 'done'])
        self.assertEqual(guicheck.findings(steps, large, 0), [])
        self.assertIsNone(guicheck.left_out(large))
        self.assertEqual(guicheck.findings(steps, small, -11),
                         ['step 1, needs-screen 1200 800: it ended with exit code -11'])

    def test_a_dialog_left_open_is_found(self):
        self.check(['a dialog was left open: About'], TOLD[:8] + ['left open: About', 'done'])

    def test_a_program_that_ends_before_its_last_step_is_found(self):
        self.check(['step 2, do actionAbout: it ended with steps left to do'], TOLD[:2] + ['done'])

    def test_a_crash_is_found_with_the_step_it_came_in(self):
        self.check(['step 2, do actionAbout: it ended with exit code -11'], TOLD[:2], -11)
        self.check(['step 5, tell tree: it ended with exit code -6'], TOLD[:8], -6)

    def test_an_end_before_the_last_step_is_found(self):
        self.check(['step 4, answer OK: it ended before it was done'], TOLD[:5])
        self.check(['it ended before it was done'], [])

    def test_a_window_that_hangs_is_found(self):
        self.check(['step 4, answer OK: it was still running'], TOLD[:5], None)


if __name__ == '__main__':
    unittest.main()
