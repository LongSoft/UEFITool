import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'scripts'))
import utefschema  # noqa: E402

REPO = os.path.abspath(os.path.join(HERE, '..', '..', '..', '..'))
EXAMPLES = os.path.join(REPO, 'common', 'utef', 'examples')
SCHEMA = utefschema.load(REPO)


class Lines(unittest.TestCase):
    def faults(self, line):
        return utefschema.faults(line, SCHEMA, SCHEMA)

    def test_all_examples_of_the_format_fit(self):
        names = [name for name in sorted(os.listdir(EXAMPLES)) if name.endswith('.utef') and name != 'newer.utef']
        self.assertGreater(len(names), 5)
        for name in names:
            with open(os.path.join(EXAMPLES, name), encoding='utf-8') as f:
                self.assertEqual(utefschema.stream_faults(f.read(), SCHEMA), [], name)

    def test_each_rule_finds_what_breaks_it(self):
        end = {'kind': 'end', 'exit': 'done', 'exit_code': 0}
        self.assertEqual(self.faults(end), [])
        self.assertEqual(self.faults(dict(end, exit='well')), ["line.exit is 'well'"])
        self.assertEqual(self.faults(dict(end, exit_code='0')), ['line.exit_code is no integer'])
        self.assertEqual(self.faults(dict(end, exit_code=True)), ['line.exit_code is no integer'])
        self.assertEqual(self.faults(dict(end, exit_code=-1)), ['line.exit_code is -1'])
        self.assertEqual(self.faults(dict(end, more=1)), ['line has a field more'])
        self.assertEqual(self.faults(dict(end, **{'x-more': 1})), [])
        self.assertEqual(self.faults({'kind': 'note'}), ['line lacks text'])
        self.assertEqual(self.faults({'kind': 'note', 'text': ''}), ["line.text is ''"])
        self.assertEqual(self.faults({'kind': 'resolved', 'line': 1, 'items': []}),
                         ['line.items has too few items'])
        self.assertEqual(self.faults({'kind': 'resolved', 'line': 0, 'items': [{}]}),
                         ['line.line is 0', 'line.items[0] lacks place', 'line.items[0] lacks type'])

    def test_a_keyword_nobody_reads_stops_the_check(self):
        with self.assertRaisesRegex(ValueError, 'uniqueItems'):
            utefschema.faults([], {'uniqueItems': True}, SCHEMA)

    def test_only_a_line_feed_ends_a_line(self):
        # JSON allows these inside of a text, and str.splitlines takes each for the end of a line
        text = json.dumps({'kind': 'note', 'text': 'a\u2028b\u2029c\x85d'}, ensure_ascii=False) + '\n'
        self.assertEqual(utefschema.stream_faults(text * 2, SCHEMA), [])
        self.assertEqual(utefschema.lines_of(text * 2), [text[:-1]] * 2)

    def test_a_stream_names_its_wrong_lines(self):
        text = '\n'.join(json.dumps(line) for line in ({'kind': 'end'}, {'kind': 'what'}, {'kind': 'note'})) + '\n'
        self.assertEqual(utefschema.stream_faults(text, SCHEMA), ["line 2: line.kind is 'what'",
                                                                  'line 3: line lacks text'])


if __name__ == '__main__':
    unittest.main()
