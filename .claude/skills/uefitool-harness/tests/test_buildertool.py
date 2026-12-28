"""Tests of buildertool.py. Run: harness.py selftest"""
import os
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import buildertool  # noqa: E402
from buildertool import Case, Outcome  # noqa: E402


class Faults(unittest.TestCase):
    def faults(self, case, outcome, before=None, after=None):
        return buildertool.faults(case, outcome, before or {}, after or before or {})

    def test_a_run_as_expected_has_no_faults(self):
        case = Case('plan', ['image.bin'], 0, 'can be saved', ())
        self.assertEqual(self.faults(case, Outcome(0, 'It can be saved\n', '')), [])
        case = Case('refused', ['image.bin'], 3, 'refused', ())
        self.assertEqual(self.faults(case, Outcome(3, 'Refused: no room\n', 'It is refused\n')), [])

    def test_another_exit_code_is_a_fault(self):
        case = Case('open', ['image.bin'], 4, '--allow', ())
        self.assertEqual(self.faults(case, Outcome(3, '', 'nothing without --allow')), ['exit code 3, not 4'])

    def test_a_failure_says_why_on_stderr_and_a_success_nothing(self):
        case = Case('wrong', ['image.bin'], 1, '', ())
        self.assertEqual(self.faults(case, Outcome(1, 'No image', '')), ['nothing on stderr'])
        case = Case('done', ['image.bin'], 0, '', ())
        self.assertEqual(self.faults(case, Outcome(0, '', 'warning')), ["on stderr: 'warning'"])

    def test_a_missing_text_is_a_fault(self):
        case = Case('done', ['image.bin'], 0, 'Saved as', ())
        self.assertEqual(self.faults(case, Outcome(0, 'Done', '')), ["'Saved as' isn't printed"])

    def test_files_have_to_be_the_new_ones_and_the_old_ones_as_they_were(self):
        case = Case('done', ['image.bin'], 0, '', ('new.bin', 'new.bin.log'))
        before = {'image.bin': b'a', 'old.bin': b'b'}
        after = {'image.bin': b'c', 'new.bin': b'd', 'new.bin.tmp': b''}
        self.assertEqual(self.faults(case, Outcome(0, '', ''), before, after),
                         ['new.bin.log is missing', 'new.bin.tmp is left over', 'image.bin changed',
                          'old.bin is gone'])

    def test_the_new_image_has_to_hold_what_the_change_leads_to(self):
        case = Case('done', ['image.bin'], 0, '', ('new.bin',),
                    buildertool.holding(b'one', b'two', without=[b'old']))
        for data, wrong in ((b'one two', False), (b'two one', True), (b'one', True), (b'one two old', True)):
            self.assertEqual(self.faults(case, Outcome(0, '', ''), {}, {'new.bin': data}),
                             ['new.bin holds something else'] * wrong)

    def test_an_outcome_for_programs_is_all_there_is_on_stdout(self):
        case = Case('stream', ['image.bin', '--utef'], 0, '', ())
        start = ('{"kind":"start","format":"utef","version":1,"content":"outcome","program":"UEFIBuild",'
                 '"program_version":"1"}\n')
        stream = start + '{"kind":"end","exit":"done","exit_code":0}\n'
        self.assertEqual(self.faults(case, Outcome(0, stream, '')), [])
        self.assertEqual(self.faults(case, Outcome(0, stream.replace('\n', '\r\n'), '')), ['wrong line ends'])
        self.assertEqual(self.faults(case, Outcome(0, stream.replace(':0', ':3'), '')), ['wrong start or end'])
        self.assertEqual(self.faults(case, Outcome(0, start, '')), ['wrong start or end'])
        note = start + '{"kind":"note"}\n' + stream[len(start):]
        self.assertEqual(self.faults(case, Outcome(0, note, '')), ['line 2: line lacks text'])
        note = start + '{"kind":"note","text":"Na\u2028med"}\n' + stream[len(start):]
        self.assertEqual(self.faults(case, Outcome(0, note, '')), [])
        found = self.faults(case, Outcome(0, 'Saved as new.bin\n' + stream, ''))
        self.assertEqual([text.split(':')[0] for text in found], ['not all lines are JSON'])

    def test_a_file_that_is_replaced_may_change(self):
        case = Case('done', ['image.bin'], 0, '', ('new.bin',))
        self.assertEqual(self.faults(case, Outcome(0, '', ''), {'new.bin': b'a'}, {'new.bin': b'b'}), [])


class Examples(unittest.TestCase):
    """The outcomes among the examples of the exchange format are what the program writes"""
    start = b'{"kind":"start","program_version":"%s"}\n'

    def test_only_the_version_of_the_program_may_differ(self):
        end = b'{"kind":"end","exit":"done"}\n'
        self.assertEqual(buildertool.outcome_faults(self.start % b'1.0' + end, self.start % b'2.0' + end), [])
        self.assertEqual(buildertool.outcome_faults(self.start % b'1.0' + end, self.start % b'1.0'),
                         ['1 lines, not 2'])
        self.assertEqual(buildertool.outcome_faults(self.start % b'1' + end, self.start % b'1' + b'end\n'),
                         ['no stream'])
        other = self.start % b'1' + b'{"kind":"end"}\n'
        self.assertEqual(buildertool.outcome_faults(self.start % b'1' + end, other), ['line 2 is another one'])

    def test_each_outcome_has_its_list(self):
        folder = os.path.join(buildertool.REPO, 'common', 'utef', 'examples')
        outcomes = {name for name in os.listdir(folder) if name.startswith('outcome')}
        self.assertEqual(outcomes, {outcome for _, outcome, _ in buildertool.EXAMPLES})
        for changes, _, _ in buildertool.EXAMPLES:
            self.assertTrue(os.path.exists(os.path.join(folder, changes)), changes)


class Cases(unittest.TestCase):
    def test_every_exit_code_has_a_case(self):
        with tempfile.TemporaryDirectory() as folder:
            cases = buildertool.cases(folder)
            self.assertEqual({case.code for case in cases}, set(range(7)))
            self.assertEqual(len({case.name for case in cases}), len(cases))


if __name__ == '__main__':
    unittest.main()
