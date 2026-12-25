"""Tests of guids.py, which adds the GUIDs of the LVFS to common/guids.csv. Run: harness.py selftest"""
import contextlib
import io
import os
import sys
import tempfile
import unittest
from unittest import mock

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..')
sys.path.insert(0, ROOT)
import guids  # noqa: E402

A, B, C, D = ['%s-0000-0000-0000-000000000000' % (letter * 8) for letter in 'ABCD']


def lines(*rows):
    return ''.join(row + '\n' for row in rows)


class Merging(unittest.TestCase):
    def run_main(self, own, args, theirs):
        """What guids.py prints, and the list afterwards. theirs is the list in the file that args names"""
        with tempfile.TemporaryDirectory() as folder:
            paths = [os.path.join(folder, name) for name in ('own.csv', 'theirs.csv')]
            for path, text in zip(paths, (own, theirs)):
                with open(path, 'w', newline='') as f:
                    f.write(text)
            out = io.StringIO()
            try:
                with mock.patch.object(guids, 'GUIDS', paths[0]), contextlib.redirect_stdout(out):
                    guids.main([paths[1] if arg == 'FILE' else arg for arg in args])
            finally:
                with open(paths[0], newline='') as f:
                    self.after = f.read()
            return out.getvalue()

    def test_new_guids_come_to_their_place_and_nothing_else_changes(self):
        out = self.run_main(lines(A + ',Own', C + ',OnlyHere'), ['FILE'],
                            lines(D + ',Last', A + ',Own', B.lower() + ',Between'))
        self.assertEqual(self.after, lines(A + ',Own', B + ',Between', C + ',OnlyHere', D + ',Last'))
        self.assertIn('+ %s,Between' % B, out)
        self.assertIn('2 new', out)
        self.assertNotIn('OnlyHere', out)

    def test_a_known_guid_keeps_its_name(self):
        out = self.run_main(lines(A + ',Own'), ['FILE'], lines(A + ',Theirs'))
        self.assertEqual(self.after, lines(A + ',Own'))
        self.assertIn('%s stays Own, the other list has Theirs' % A, out)

    def test_lines_that_are_no_guid_with_a_name_are_left_out(self):
        bad = [B + ',', B + ',Two,Names', B, B + ',na me', B + ',caf\u00e9', B[:-1] + ',Short', '#comment,Name']
        out = self.run_main(lines(A + ',Own'), ['FILE'], lines(*bad + [C + ',Good']))
        self.assertEqual(self.after, lines(A + ',Own', C + ',Good'))
        self.assertEqual(out.count('left out'), len(bad))

    def test_something_else_than_a_list_changes_nothing(self):
        with self.assertRaisesRegex(SystemExit, 'no list of GUIDs'):
            self.run_main(lines(A + ',Own'), ['FILE'], '<!DOCTYPE html>\n<html>\n')
        self.assertEqual(self.after, lines(A + ',Own'))

    def test_a_list_with_windows_line_ends_is_read(self):
        self.run_main(lines(A + ',Own'), ['FILE'], (B + ',New\r\n'))
        self.assertEqual(self.after, lines(A + ',Own', B + ',New'))


class Checking(unittest.TestCase):
    def test_the_list_of_the_repository_is_right(self):
        with open(guids.GUIDS, newline='', encoding='utf-8') as f:
            self.assertEqual(guids.mistakes(f.read()), [])

    def test_mistakes_are_found(self):
        for text, mistake in ((lines(B + ',Second', A + ',First'), 'line 2: not in the order of the GUIDs'),
                              (lines(A + ',One', A + ',Two'), 'line 2: the GUID is there already'),
                              (lines(A.lower() + ',One'), 'line 1: not a GUID in capital letters and a name'),
                              (lines(A + ',One', ''), 'line 2: not a GUID in capital letters and a name'),
                              (A + ',One', 'no line end at the end')):
            with self.subTest(mistake):
                self.assertEqual(guids.mistakes(text), [mistake])


if __name__ == '__main__':
    unittest.main()
