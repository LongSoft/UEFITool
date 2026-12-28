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
        """Those with one stream that a reader takes. Some have fields that it skips or names it doesn't know"""
        with open(os.path.join(EXAMPLES, '..', 'vectors.json'), encoding='utf-8') as f:
            names = [name for name, vector in json.load(f).items()
                     if [answer.get('accepted') for answer in vector['says']] == [True]]
        self.assertGreater(len(names), 40)
        odd = []
        for name in names:
            with open(os.path.join(EXAMPLES, name), encoding='utf-8') as f:
                if utefschema.stream_faults(f.read(), SCHEMA):
                    odd.append(name)
        self.assertEqual(sorted(odd), [
            'finding_new_type.utef', 'new_microcode.utef', 'new_region.utef', 'new_type_of_the_root.utef',
            'new_type_with_guid_only.utef', 'new_type_with_number.utef', 'new_type_with_number_only.utef',
            'new_type_without_number.utef', 'new_types_same_place.utef', 'newer.utef',
            'outcome_new_risk_allowed.utef', 'outcome_new_risk_open.utef', 'outcome_new_words.utef',
            'run_new_words.utef', 'subtype_on_none.utef', 'which_in_findings.utef'])

    def test_numbers_of_lines_need_the_list_they_count_in(self):
        start = {'kind': 'start', 'format': 'utef', 'version': 1, 'content': 'outcome', 'program': 'A',
                 'program_version': '1', 'image': {'sha256': '0' * 64, 'size': 1}}
        remark = {'kind': 'remark', 'level': 'info', 'line': 2, 'text': 'a'}
        end = {'kind': 'end', 'exit': 'done', 'exit_code': 0}

        def faults(*lines):
            return utefschema.stream_faults(''.join(json.dumps(line) + '\n' for line in lines), SCHEMA)
        self.assertEqual(faults(start, remark, end), ['line 2: has a line of a list that "start" doesn\'t name'])
        named = dict(start, list={'form': 'text', 'sha256': '0' * 64})
        self.assertEqual(faults(named, remark, end), [])
        del remark['line']
        self.assertEqual(faults(start, remark, end), [])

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

    def test_texts_and_lists_have_an_end(self):
        note = {'kind': 'note', 'text': 'a' * 65536}
        self.assertEqual(self.faults(note), [])
        self.assertEqual(self.faults(dict(note, text='a' * 65537)), ['line.text has 65537 characters'])
        self.assertEqual(self.faults({'kind': 'code', 'value': '0x1\n', 'port': '0x80'}), ["line.value is '0x1\\n'"])
        item = {'type': 'section', 'place': [{'at': 0, 'size': 1}] * 32}
        self.assertEqual(self.faults(dict(note, text='a', item=item)), [])
        item['place'].append({'at': 0, 'size': 1})
        self.assertEqual(self.faults(dict(note, text='a', item=item)), ['line.item.place has too many items'])

    def test_a_field_stands_only_where_its_condition_holds(self):
        guid, place = 'A' * 8 + '-AAAA' * 3 + '-' + 'A' * 12, [{'at': 0, 'size': 4}]
        lines = {
            'item': dict(path='0.1', place=place, type='padding', subtype='zero', at=0, header=0, body=4),
            'change': dict(do='remove', item={'guid': guid}), 'refusal': dict(reason='build', error='no-room', missing=1),
            'call': dict(module=1, what='entry', ending='returned', status='0x0'), 'end': dict(exit='refused', exit_code=3),
            'handler': dict(module=1, how='any', function='0x10'), 'module': dict(id=1, role='main'),
            'start': dict(format='utef', version=1, content='changes')}
        wrong = [
            ('item', dict(guid=guid)), ('item', dict(number=1)), ('item', dict(tail=0)), ('item', dict(path='0', at=1)),
            ('item', dict(type='file', subtype='pad')), ('item', dict(type='volume', subtype='ffs2', guid=guid, name='A')),
            ('item', dict(continues={'type': 'padding', 'place': place}, header=1)), ('item', dict(image_ranges=place * 3)),
            ('change', dict(do='insert')), ('change', dict(position='after')), ('change', dict(do='patch')),
            ('change', dict(do='patch', patches=[{'write': '00', 'offset': 0}])), ('change', dict(item={'path': '0.1'})),
            ('change', dict(do='replace', bytes='00', size=1)), ('change', dict(do='replace', bytes='00', file='a')),
            ('change', dict(do='replace', file='/a')), ('change', dict(do='replace', file='a\\b')),
            ('change', dict(item={'guid': guid, 'which': '0/2'})), ('change', dict(item={'guid': guid, 'section': 16})),
            ('refusal', dict(reason='container')), ('refusal', dict(error='has-to-stay')),
            ('call', dict(reason='why')), ('call', dict(what='notification')), ('call', dict(number=1)),
            ('call', dict(ending='loop')), ('end', dict(new_image={'sha256': '0' * 64, 'size': 1})),
            ('handler', dict(how='guid')), ('handler', dict(guid=guid)), ('module', dict(wanted_for=guid)),
            ('start', dict(content='tree')), ('start', dict(plan=True)), ('start', dict(list={'form': 'text'}))]
        for kind, fields in lines.items():
            self.assertEqual(self.faults(dict(fields, kind=kind)), [], kind)
        for kind, fields in wrong:
            self.assertNotEqual(self.faults(dict(lines[kind], kind=kind, **fields)), [], (kind, fields))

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
