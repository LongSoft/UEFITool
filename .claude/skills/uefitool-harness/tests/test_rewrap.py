"""Tests of rewrap.py. Run: harness.py selftest"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import rewrap  # noqa: E402


class Rewrap(unittest.TestCase):
    def check(self, text, expected, limit=20):
        self.assertEqual(rewrap.rewrapped(text, limit), expected)

    def test_a_paragraph_with_a_long_line_is_wrapped_as_a_whole(self):
        self.check('One two three four five\nsix.\n\nLeft as\nit is.\n',
                   'One two three four\nfive six.\n\nLeft as\nit is.\n')

    def test_an_item_of_a_list_keeps_its_indent(self):
        self.check('- One two three four five\n  six\n- Seven\n',
                   '- One two three four\n  five six\n- Seven\n')
        self.check('  12. One two three four\n', '  12. One two three\n      four\n')
        self.check('- One\n  - Two three four five six\n    seven\n',
                   '- One\n  - Two three four\n    five six seven\n')

    def test_a_line_never_begins_with_what_would_start_an_item(self):
        # "- four" at the start of a line would be an item of its own
        self.check('One two three fours - five\n', 'One two three\nfours - five\n')
        self.check('One two three four 1. five\n', 'One two three\nfour 1. five\n')

    def test_code_in_a_line_is_not_cut(self):
        self.check('One two `three four five` six\n', 'One two\n`three four five`\nsix\n')

    def test_tables_code_headings_and_front_matter_stay(self):
        for text in ('| One two three | four five |\n', '```\nOne two three four five\n```\n',
                     '# One two three four five\n', '---\nname: one two three four\n---\n',
                     '    One two three four five\n'):
            self.check(text, text)

    def test_a_line_break_that_is_meant_stays(self):
        self.check('One two three four five  \nsix\n', 'One two three four five  \nsix\n')

    def test_what_is_wrapped_already_stays(self):
        text = 'One two three four\nfive six.\n\n- One\n- Two\n'
        self.check(text, text)
        once = rewrap.rewrapped('- One two three four five six seven eight nine\n', 20)
        self.assertEqual(rewrap.rewrapped(once, 20), once)


if __name__ == '__main__':
    unittest.main()
