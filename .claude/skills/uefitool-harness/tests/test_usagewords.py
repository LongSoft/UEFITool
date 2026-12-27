"""Tests of usagewords.py. Run: harness.py selftest"""
import os
import sys
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import usagewords  # noqa: E402

EXTRACT = '''UEFIExtract 1.0
Usage: UEFIExtract {-h | --help} - show help.
       UEFIExtract imagefile        - generate report.
       UEFIExtract imagefile dump   - only generate dump.
         --brute-force after imagefile also searches the data.
       UEFIExtract imagefile ITEM_1 ... [ -o FILE_1 ... ] [ -m MODE_1 ... ]
         Mode is one of: all, body, file.
         Modes other than all and info skip items with children.
       UEFIExtract imagefile find {header | all} PATTERN [ --count ]
         An item named "find" is dumped with -i find.
       UEFIExtract imagefile find file PATTERNSFILE
         Do the search of each line of a file.
'''
BUILD = '''UEFIBuild 1.0
Usage: UEFIBuild IMAGE LIST -o NEW_IMAGE [options]

LIST is a text file. A single
CHANGE is one of
  replace ITEM FILE          the whole item, with its header
  replace ITEM body FILE     only what is behind the header
  insert before ITEM FILE    a new file, also "after" or "into" an item
  remove ITEM
  GUID TYPE P:FIND:WRITE     bytes, also at an offset with O:OFFSET:WRITE
An ITEM is one of
  GUID [file]                a file
  GUID TYPE                  a section of it
  volume GUID, at ADDRESS
If several items fit, 2/3 behind the item means the second one of three, and "all" every one.

Options:
  -o, --output NEW_IMAGE     what was done goes to NEW_IMAGE.log
  --allow RISK               answer a question with yes: broken-hash,
                             own-file or larger-window. For several, give the option several times
  --                         the end of the options

Exit codes: 0 done, 1 wrong arguments, 7 not enough memory. With
any code but 0 there is no new image
'''
GUID = '33333333-0000-0000-0000-000000000001'


def named(kind, words):
    return {(kind, word) for word in words.split()}


class Extract(unittest.TestCase):
    def test_the_usage_names_options_modes_and_scopes(self):
        self.assertEqual(usagewords.of_extract(EXTRACT),
                         named('option', '-h --help --brute-force -o -m -i --count') | named('mode', 'dump find')
                         | {('mode', '')} | named('scope', 'header all file')
                         | named('dump mode', 'all body file'))

    def test_a_command_tries_what_it_has(self):
        self.assertEqual(usagewords.tried_extract(['image.bin']), {('mode', '')})
        self.assertEqual(usagewords.tried_extract(['image.bin', 'dump', '--brute-force']),
                         {('mode', 'dump'), ('option', '--brute-force')})
        self.assertEqual(usagewords.tried_extract(['image.bin', '--brute-force']),
                         {('mode', ''), ('option', '--brute-force')})
        self.assertEqual(usagewords.tried_extract(['image.bin', 'find', '--count', 'all', 'AA']),
                         {('mode', 'find'), ('option', '--count'), ('scope', 'all')})
        self.assertEqual(usagewords.tried_extract(['image.bin', GUID, GUID, '-m', 'body', 'file', '-o', 'all']),
                         {('option', '-m'), ('option', '-o'), ('dump mode', 'body'), ('dump mode', 'file')})

    def test_a_pattern_or_a_name_is_no_option(self):
        self.assertEqual(usagewords.tried_extract(['image.bin', 'find', 'all', 'text:--dump']),
                         {('mode', 'find'), ('scope', 'all')})


class Build(unittest.TestCase):
    def test_the_usage_names_changes_items_risks_and_exit_codes(self):
        self.assertEqual(usagewords.of_build(BUILD),
                         named('option', '-o --output --allow --') | named('exit code', '0 1 7')
                         | {('change', c) for c in ('replace', 'replace body', 'insert before', 'insert after',
                                                    'insert into', 'remove', 'P:', 'O:', 'LIST')}
                         | named('item', 'GUID file TYPE volume at 2/3 all')
                         | named('risk', 'broken-hash own-file larger-window'))

    def test_a_command_tries_what_it_has(self):
        self.assertEqual(usagewords.tried_build(['image.bin', 'changes.txt', '-o', 'new.bin'], 0),
                         {('change', 'LIST'), ('option', '-o'), ('exit code', '0')})
        self.assertEqual(usagewords.tried_build(['image.bin', 'insert', 'after', GUID, 'x.ffs', '--allow',
                                                 'own-file'], 4),
                         {('change', 'insert after'), ('item', 'GUID'), ('option', '--allow'),
                          ('risk', 'own-file'), ('exit code', '4')})
        self.assertEqual(usagewords.tried_build(['image.bin', 'replace', GUID, '19', '2/3', 'body', 'x.bin'], 0),
                         {('change', 'replace body'), ('item', 'GUID'), ('item', 'TYPE'), ('item', '2/3'),
                          ('exit code', '0')})
        self.assertEqual(usagewords.tried_build(['image.bin', GUID, '19', 'P:00:01', 'O:0:01'], 0),
                         {('change', 'P:'), ('change', 'O:'), ('item', 'GUID'), ('item', 'TYPE'),
                          ('exit code', '0')})
        self.assertEqual(usagewords.tried_build(['image.bin', 'remove', 'volume', GUID, 'all'], 0),
                         {('change', 'remove'), ('item', 'volume'), ('item', 'all'), ('exit code', '0')})
        self.assertEqual(usagewords.tried_build(['image.bin', 'replace', GUID, 'file', '--', '-x.ffs'], 0),
                         {('change', 'replace'), ('item', 'GUID'), ('item', 'file'), ('option', '--'),
                          ('exit code', '0')})

    def test_help_and_wrong_arguments_change_nothing(self):
        self.assertEqual(usagewords.tried_build(['--help'], 0), {('option', '--help'), ('exit code', '0')})
        self.assertEqual(usagewords.tried_build([], 1), {('exit code', '1')})


class Untried(unittest.TestCase):
    def test_says_what_has_no_case(self):
        wanted, tried = usagewords.of_build(BUILD), named('risk', 'broken-hash') | named('exit code', '0 1')
        self.assertIn('exit code 7', usagewords.untried(wanted, tried))
        self.assertNotIn('exit code 7', usagewords.untried(wanted, tried, {('exit code', '7')}))
        self.assertNotIn('risk broken-hash', usagewords.untried(wanted, tried))
        self.assertEqual(usagewords.untried({('mode', '')}, set()), ['mode without a word'])

    def test_an_exception_that_the_usage_lacks_is_told(self):
        self.assertEqual(usagewords.untried(set(), set(), {('option', '--gone')}),
                         ['option --gone, only an exception'])


if __name__ == '__main__':
    unittest.main()
