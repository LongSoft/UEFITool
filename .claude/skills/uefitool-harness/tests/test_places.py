"""Tests of places.py: run with python3 -I -m unittest discover, or harness.py selftest"""
import os
import re
import sys
import unittest
from unittest import mock

SKILLS = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.join(SKILLS, 'uefitool-harness', 'scripts'))
import places  # noqa: E402

FOLDERS = ((places.corpus, 'UEFITOOL_CORPUS', 'corpus'), (places.builds, 'UEFITOOL_BUILDS', 'builds'),
           (places.fuzz, 'UEFITOOL_FUZZ', 'fuzz'),
           (places.corpus_tools, 'UEFITOOL_CORPUS_TOOLS', os.path.join('tools', 'corpus-tools')))


class Places(unittest.TestCase):
    def test_all_folders_lie_in_one(self):
        with mock.patch.dict(os.environ):
            for folder, variable, name in FOLDERS:
                os.environ.pop(variable, None)
                self.assertEqual(folder(), os.path.join(os.path.expanduser('~'), 'UEFILab', name))

    def test_a_variable_moves_its_folder_alone(self):
        for folder, variable, _ in FOLDERS:
            others = [(f, f()) for f, _, _ in FOLDERS if f is not folder]
            with mock.patch.dict(os.environ, {variable: os.path.join('~', 'elsewhere')}):
                self.assertEqual(folder(), os.path.join(os.path.expanduser('~'), 'elsewhere'))
                self.assertEqual([(f, f()) for f, _ in others], others)

    def test_no_other_script_has_a_folder_of_its_own(self):
        # A default in a second script would stay behind when the folders move
        wrong = []
        for folder, _, files in os.walk(SKILLS):
            for name in files:
                path = os.path.join(folder, name)
                if not name.endswith('.py') or name in ('places.py', os.path.basename(__file__)):
                    continue
                with open(path, encoding='utf-8') as f:
                    if re.search(r"environ\.get\('UEFITOOL_(CORPUS|BUILDS|FUZZ|CORPUS_TOOLS)'", f.read()):
                        wrong.append(os.path.relpath(path, SKILLS))
        self.assertEqual(wrong, [])


if __name__ == '__main__':
    unittest.main()
