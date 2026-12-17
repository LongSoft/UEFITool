"""Tests of shape.py on synthetic sources. Run: harness.py selftest"""
import os
import sys
import textwrap
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import lint  # noqa: E402
import shape  # noqa: E402


def faults(check, code):
    return check(lint.strip_code(textwrap.dedent(code)))


class Ternaries(unittest.TestCase):
    def test_one_plain_choice_on_one_line_is_fine(self):
        self.assertEqual(faults(shape.ternary_faults, '''\
            const UINT32 size = known ? header.Size : 0;
            total += known ? 1 : 0;
            return known ? first : second;
            const UINT32 sizeOfSomethingWithALongName =
                known ? header.Size : 0;
            const char* text = "a ? b : c"; // really?
            '''), [])

    def test_nested_choices_are_found(self):
        self.assertEqual(faults(shape.ternary_faults, '''\
            return a ? b : c ? d : e;
            '''), [(1, 'one ternary inside of another')])

    def test_a_choice_over_several_lines_is_found_where_it_starts(self):
        self.assertEqual(faults(shape.ternary_faults, '''\
            int x;
            const UString result = known ? UString("a")
                                         : UString("b");
            '''), [(2, 'a ternary over several lines')])

    def test_a_choice_inside_of_a_call_or_a_longer_expression_is_found(self):
        self.assertEqual(faults(shape.ternary_faults, '''\
            call(a ? b : c);
            const UINT32 size = 4 + (a ? b : c);
            const UString text = UString(a ? "x" : "y");
            '''), [(n, 'a ternary inside of a call or an expression') for n in (1, 2, 3)])

    def test_preprocessor_lines_are_left_alone(self):
        self.assertEqual(faults(shape.ternary_faults, '''\
            #define MIN(a, b) (((a) < (b)) \\
                ? (a) : (b))
            '''), [])


class Conditions(unittest.TestCase):
    def test_four_parts_are_fine_and_five_are_not(self):
        self.assertEqual(faults(shape.condition_faults, '''\
            if (a && b && (c || d))
                return;
            if (a && b && (c || d)
                && e)
                return;
            return a || b || c || d || e || f;
            '''), [(3, 5), (6, 6)])

    def test_each_part_of_a_for_loop_counts_alone(self):
        self.assertEqual(faults(shape.condition_faults, '''\
            for (bool x = a && b && c; x && d && e; x = f && g && h)
                call();
            '''), [])


class Steps(unittest.TestCase):
    def test_counting_in_a_statement_of_its_own_or_a_for_loop_is_fine(self):
        self.assertEqual(faults(shape.step_faults, '''\
            for (size_t i = 0; i < count; i++) {
                offset++;
                --left;
            }
            std::for_each(a, b, [](int x) { count++; });
            '''), [])

    def test_a_loop_after_the_labels_of_a_switch_counts_like_any_other(self):
        self.assertEqual(faults(shape.step_faults, '''\
            switch (kind) {
                case Types::Image:
                case Types::Region:
                    for (size_t i = 0; i < count; i++)
                        call(i);
                    break;
                default:
                    while (left-- > 0)
                        call(left);
            }
            '''), [8])

    def test_counting_inside_of_a_call_an_index_or_a_condition_is_found(self):
        self.assertEqual(faults(shape.step_faults, '''\
            reader.read(offset++, byte);
            data[next++] = 1;
            while (left-- > 0)
                call(++group);
            '''), [1, 2, 3, 4])


class Texts(unittest.TestCase):
    def test_a_line_break_is_fine_only_at_the_end_of_a_text(self):
        code = textwrap.dedent('''\
            info += usprintf("Size: %u\\n", size);
            info += usprintf("Size: %u\\nType: %u\\n", size, type);
            info += usprintf("Size: %u\\n"
                             "Type: %u\\n", size, type);
            info += UString("\\nType: none");
            // "a\\nb"
            ''')
        self.assertEqual(shape.text_faults(code), [2, 3, 5])


class Tidy(unittest.TestCase):
    SIZE = "exceeds recommended size/complexity thresholds [readability-function-size]"
    OUTPUT = '\n'.join((
        '/r/common/a.cpp:10:5: warning: 37 is a magic number [readability-magic-numbers]',
        "/r/common/a.cpp:12:1: warning: function 'parse' " + SIZE,
        '/r/common/a.cpp:12:1: note: 9 parameters (threshold 8)',
        "/r/common/a.cpp:30:1: warning: function 'addItem' " + SIZE,
        '/r/common/a.cpp:30:1: note: 12 parameters (threshold 8)',
        "/r/common/a.cpp:50:1: warning: function 'walk' " + SIZE,
        '/r/common/a.cpp:61:9: note: nesting level 5 starts here (threshold 4)',
        "/r/common/a.cpp:70:1: warning: do not use 'else' after 'return' [readability-else-after-return]"))

    def test_findings_are_read_with_their_lines(self):
        found, hints = shape.read_tidy('/r', self.OUTPUT)
        self.assertEqual(found, [
            ('common/a.cpp', 10, '37 is a magic number'),
            ('common/a.cpp', 12, "function 'parse' has 9 parameters, at most 8 are allowed"),
            ('common/a.cpp', 70, "do not use 'else' after 'return'")])
        self.assertEqual(hints, [('common/a.cpp', 61, "function 'walk' has more than 4 levels here")])

    def test_an_error_of_the_compiler_is_a_finding(self):
        found, _ = shape.read_tidy('/r', "/r/common/a.cpp:3:1: error: unknown type name 'X' "
                                         '[clang-diagnostic-error]\n')
        self.assertEqual(found, [('common/a.cpp', 3, "unknown type name 'X'")])


    def test_the_size_of_a_field_in_a_header_needs_no_name(self):
        number = '48 is a magic number; consider replacing it with a named constant'
        self.assertTrue(shape.is_field_size('common/a.h', '    UINT8 Hash[48]; // SHA-384', number))
        self.assertFalse(shape.is_field_size('common/a.cpp', '    UINT8 Hash[48];', number))
        self.assertFalse(shape.is_field_size('common/a.h', '    return size + 48;', number))

    def test_the_place_and_width_of_some_bits_of_a_field_need_no_name(self):
        shift = '24 is a magic number; consider replacing it with a named constant'
        width = '7 is a magic number; consider replacing it with a named constant'
        line = '        LittleEndianBits<UINT32, 24, 7> Type; // One of the types'
        self.assertTrue(shape.is_field_size('common/a.h', line, shift))
        self.assertTrue(shape.is_field_size('common/a.h', line, width))
        self.assertTrue(shape.is_field_size('common/a.h', '    LittleEndianBits<UINT32, 0, 24> Size; \\', shift))
        # clang-format puts the name of a member with a long comment on the next line
        self.assertTrue(shape.is_field_size('common/a.h', '        LittleEndianBits<UINT32, 0, 24>', shift))
        self.assertFalse(shape.is_field_size('common/a.cpp', line, shift))
        self.assertFalse(shape.is_field_size('common/a.h', '    const UINT32 type = (value >> 24) & 7;', shift))

    def test_a_changed_header_is_checked_through_the_source_of_its_name(self):
        compiled = {'common/a.cpp', 'common/b.cpp'}
        self.assertEqual(shape.sources_to_check({'common/a.h': {1}}, compiled), ['common/a.cpp'])

    def test_a_source_that_an_old_build_does_not_know_is_a_finding(self):
        added = {path: {1} for path in ('common/a.cpp', 'common/new.cpp', 'common/new.h', 'common/new_tests.cpp',
                                        'tests/unit/new_tests.cpp', 'tests/snapshot/new.cpp')}
        self.assertEqual(shape.unknown_sources(added, {'common/a.cpp'}), ['common/new.cpp'])


class ChangedLines(unittest.TestCase):
    def test_only_changed_lines_are_reported(self):
        texts = {'common/a.cpp': 'f(a ? b : c);\ng(a ? b : c);\n', 'tests/unit/a_tests.cpp': 'f(a ? b : c);\n'}
        added = {'common/a.cpp': {2}, 'tests/unit/a_tests.cpp': {1}}
        self.assertEqual(shape.source_findings(texts, added), [
            'shape common/a.cpp:2: a ternary inside of a call or an expression',
            'shape tests/unit/a_tests.cpp:1: a ternary inside of a call or an expression'])

    def test_texts_with_several_lines_are_only_looked_for_in_the_engine(self):
        line = 'x = usprintf("a\\nb");\n'
        texts = {'common/a.cpp': line, 'common/formats/a_tests.cpp': line, 'UEFIExtract/b.cpp': line}
        added = {path: {1} for path in texts}
        self.assertEqual(shape.source_findings(texts, added), [
            'shape common/a.cpp:1: a text with several lines; add them one by one, with ItemInfo'])

    def test_a_fault_counts_when_any_of_its_lines_changed(self):
        texts = {'common/a.cpp': 'if (a && b && c\n    && d && e)\n    f();\n'}
        self.assertEqual(shape.source_findings(texts, {'common/a.cpp': {2}}),
                         ['shape common/a.cpp:1: a condition with 5 parts, at most 4 are allowed'])


if __name__ == '__main__':
    unittest.main()
