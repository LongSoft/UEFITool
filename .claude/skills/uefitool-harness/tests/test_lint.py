"""Tests of lint.py on synthetic sources. Run: harness.py selftest"""
import os
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import lint  # noqa: E402

HEADER = textwrap.dedent('''\
    #pragma pack(push, 1)
    typedef struct EFI_GUID_ {
        UINT32 Data1;
    } EFI_GUID;
    struct PACKED_ENTRY {
        UINT16 a;
    };
    #pragma pack(pop)
    typedef struct LOOSE_ {
        UINT32 a;
    } LOOSE;
    ''')


def git(repo, *args):
    subprocess.run(['git', '-C', repo] + list(args), capture_output=True, check=True)


class Rules(unittest.TestCase):
    def test_packed_types_are_the_ones_inside_pack_regions(self):
        packed = lint.packed_types([HEADER])
        self.assertEqual(packed, {'EFI_GUID', 'EFI_GUID_', 'PACKED_ENTRY'})
        self.assertNotIn('LOOSE', packed)

    def test_structures_outside_of_the_packing_are_named_with_their_line(self):
        loose = 'typedef struct LOOSE_ENTRY_ {\n    UINT8 a;\n} LOOSE_ENTRY;\n'
        self.assertEqual(lint.unpacked_structs(HEADER + loose), [(HEADER.count('\n') + 3, 'LOOSE_ENTRY')])
        self.assertEqual(lint.unpacked_structs(loose), [])
        self.assertEqual(lint.unpacked_structs(
            HEADER + 'struct HelperType {\n};\nenum A {\n    ONE\n} A_KIND;\n'), [])

    def test_integers_of_packed_structures_need_little_endian_types(self):
        header = textwrap.dedent('''\
            #pragma pack(push, 1)
            typedef struct ENTRY_ {
                LE_UINT32 Size; // fine
                UINT8 Kind;
                UINT8 Name[8];
                UINT32 Offset;
                CHAR16 Text[4];
                UINT16 : 16;
                union {
                    LittleEndianBits<UINT32, 0, 24> Next;
                    LittleEndianBits<UINT32, 24, 8> Attributes;
                };
                UINT32 Type : 7;
                UINT8 a : 1, b : 7;
            } ENTRY;
            #define ENTRY_HEADER_DEF \\
                LE_UINT32 Cookie;   \\
                UINT32 NumEntries
            #pragma pack(pop)
            typedef struct LOOSE_ {
                UINT32 a : 3;
                UINT64 b;
            } LOOSE;
            ''')
        self.assertEqual([(n, name) for n, name in lint.host_integers(header)],
                         [(6, 'Offset'), (7, 'Text'), (13, 'Type'), (14, 'a'), (18, 'NumEntries')])

    def test_c_casts_outside_comments_and_strings(self):
        code = textwrap.dedent('''\
            const UINT8* p = (const UINT8*)data.constData();
            // a comment with (char*)x in it
            printf("(char*)s");
            char* q = static_cast<char*>(malloc(4));
            int n = (int)size;
            ''')
        self.assertEqual(lint.c_casts(code), [(1, '(const UINT8*)')])

    def test_c_casts_after_qualifier_macros_and_to_classes_with_conversions(self):
        code = textwrap.dedent('''\
            stream.next_in = (z_const Bytef*)input.data();
            const unsigned char* u = (unsigned char*)p;
            QRegularExpression regexp((QString)UString(digits));
            void setPattern(QString);
            bool operator==(QString) const;
            Q_DECLARE_METATYPE(QString)
            QString s = static_cast<QString>(name);
            ''')
        self.assertEqual(lint.c_casts(code), [(1, '(z_const Bytef*)'), (2, '(unsigned char*)'), (3, '(QString)')])

    def test_a_conditional_choosing_between_two_bit_fields_is_found(self):
        header = textwrap.dedent('''\
            typedef union {
                LittleEndianBits<UINT32, 0, 10> DirSize;
                LittleEndianBits<UINT32, 10, 4>
                    SpiBlockSize;
            } V0;
            ''')
        names = lint.bit_field_names([header])
        code = textwrap.dedent('''\
            const UINT32 dirSize = hdr.Version ? hdr.v1.DirSize : hdr.DirSize;
            const UINT32 size = hdr.Version ? (UINT32)hdr.v1.DirSize : (UINT32)hdr.DirSize;
            const UINT32 shift = big ? hdr.SpiBlockSize : 0;
            const UINT32 other = big ? a.Size : b->SpiBlockSize;
            f(big ? hdr.SpiBlockSize : hdr.DirSize, 1);
            ''')
        self.assertEqual(lint.bits_ternaries(code, names),
                         [(1, 'hdr.v1.DirSize : hdr.DirSize'), (5, 'hdr.SpiBlockSize : hdr.DirSize')])

    def test_usprintf_with_to_local_8_bit_is_found_across_lines(self):
        code = textwrap.dedent('''\
            msg(usprintf("%s: %s", a.toLocal8Bit(),
                         b.toLocal8Bit()));
            msg(usprintf("%u", n) + name);
            std::cout << name.toLocal8Bit();
            // usprintf("%s", x.toLocal8Bit())
            ''')
        self.assertEqual(lint.qt_varargs(code), [1])

    def test_reads_through_unpacked_multibyte_casts(self):
        code = textwrap.dedent('''\
            UINT32 a = *reinterpret_cast<const UINT32*>(data + 1);
            UINT16 b = reinterpret_cast<const UINT16*>(data)[2];
            UINT32 c = reinterpret_cast<const LOOSE*>(data)->a;
            EFI_GUID g = *reinterpret_cast<const EFI_GUID*>(data);
            UINT8 d = *reinterpret_cast<const UINT8*>(data);
            UINT32 e = readUnaligned(reinterpret_cast<const UINT32*>(data));
            UINT32 f = calculateChecksum32(reinterpret_cast<const UINT32*>(data), size);
            ''')
        found = lint.aligned_reads(code, {'EFI_GUID'})
        self.assertEqual(found, [(1, 'UINT32', 'dereferenced'), (2, 'UINT16', 'indexed'),
                                 (3, 'LOOSE', 'member access')])

    def test_zero_bytes_are_found(self):
        self.assertEqual(lint.zero_bytes('int a;\nconst char* b = "x\0y";\n'), [2])
        self.assertEqual(lint.zero_bytes('const char* b = "x\\0y";\n'), [])

    def test_bytes_copied_into_an_integer_of_the_host_are_found(self):
        code = ('UINT32 size = 0;\nmemcpy(&size, data.data() + 4, sizeof(size));\n'
                'uint16_t word;\nstd::memcpy( &word, bytes, 2);\n'
                '{\n    LE_UINT32 size;\n    memcpy(&size, data.data(), sizeof(size));\n}\n'
                'UINT8 byte;\nmemcpy(&byte, data.data(), 1);\nHEADER header;\nmemcpy(&header, data.data(), 8);\n'
                '// UINT32 old; memcpy(&old, data.data(), 4);\n')
        self.assertEqual(lint.host_copies(code), [(2, 'size'), (4, 'word')])

    def test_shared_access_keys_and_shortcuts_in_a_ui_file(self):
        ui = textwrap.dedent('''\
            <ui><widget class="QMainWindow">
              <widget class="QMenuBar" name="menuBar">
                <widget class="QMenu" name="menuFile"><property name="title"><string>&amp;File</string></property>
                  <addaction name="actionOpen"/><addaction name="actionOptions"/><addaction name="actionSave"/>
                </widget>
                <widget class="QMenu" name="menuView"><property name="title"><string>&amp;View</string></property>
                  <addaction name="actionOpen"/><addaction name="actionTools"/>
                </widget>
                <addaction name="menuFile"/><addaction name="menuView"/>
              </widget>
              <action name="actionOpen"><property name="text"><string>&amp;Open...</string></property>
                <property name="shortcut"><string>Ctrl+O</string></property></action>
              <action name="actionOptions"><property name="text"><string>&amp;Options &amp;&amp; more</string>
                </property><property name="shortcut"><string>Ctrl+O</string></property></action>
              <action name="actionSave"><property name="text"><string>Save &amp;&amp; &amp;Quit</string></property>
                <property name="shortcut"><string>Ctrl+S</string></property></action>
              <action name="actionTools"><property name="text"><string>&amp;Tools</string></property>
                <property name="shortcut"><string>Ctrl+J</string></property></action>
            </widget></ui>
            ''')
        self.assertEqual(lint.access_key('Save && &Quit'), 'q')
        self.assertIsNone(lint.access_key('Fish && Chips'))
        self.assertEqual(lint.gui_keys(ui), ['menu menuFile: &o in actionOpen, actionOptions',
                                             'shortcut Ctrl+O: actionOpen, actionOptions'])

    FORM = ('<ui><widget class="QMenuBar" name="menuBar"><widget class="QMenu" name="menuItem">'
            '<property name="title"><string>&amp;Item</string></property>'
            '<addaction name="actionCut"/><addaction name="separator"/><addaction name="actionHashes"/></widget>'
            '<addaction name="menuItem"/></widget>%s</ui>')

    @staticmethod
    def action(name, text, shortcut=''):
        """An action as Qt's designer writes it"""
        key = '<property name="shortcut"><string>%s</string></property>' % shortcut if shortcut else ''
        return ('<action name="%s"><property name="text"><string>%s</string></property>%s</action>'
                % (name, text.replace('&', '&amp;'), key))

    def test_entries_without_a_letter_or_a_key_are_found(self):
        ui = self.FORM % (self.action('actionCut', 'Cut') + self.action('actionHashes', '&Hashes', 'Ctrl+J'))
        self.assertEqual(lint.gui_keys(ui), ['menu menuItem: actionCut has no access key',
                                             'shortcut: actionCut has none'])

    def test_a_key_that_the_code_sets_counts(self):
        ui = self.FORM % (self.action('actionCut', '&Cut') + self.action('actionHashes', '&Hashes', 'Ctrl+J'))
        for call in ('setShortcut(QKeySequence("Ctrl+X"))', 'setShortcuts(QKeySequence::Cut)'):
            self.assertEqual(lint.gui_keys(ui, {'a.cpp': 'ui->actionCut->%s;' % call}), [])

    def test_a_key_that_a_system_keeps_for_itself_is_found(self):
        ui = self.FORM % (self.action('actionCut', '&Cut', 'Ctrl+Alt+D') +
                          self.action('actionHashes', '&Hashes', 'Ctrl+J'))
        found = lint.gui_keys(ui)
        self.assertEqual(len(found), 1, found)
        self.assertTrue(found[0].startswith('shortcut Ctrl+Alt+D: actionCut never gets it, as macOS '), found)

    def test_a_menu_put_together_in_the_code_is_judged_as_a_whole(self):
        ui = self.FORM % (self.action('actionCut', '&Cut', 'Ctrl+X') +
                          self.action('actionCopy', '&Copy', 'Ctrl+C') +
                          self.action('actionHashes', '&Hashes', 'Ctrl+J'))
        code = ('QList<QAction*> actions = ui->menuItem->actions();\n'
                'const int hashes = actions.indexOf(ui->actionHashes);\n'
                'QMenu::exec(actions << ui->actionCopy, gp);\nui->actionCut->trigger();\n')
        self.assertEqual(lint.gui_keys(ui, {'a.cpp': code}),
                         ['menu menuItem in a.cpp: &c in actionCopy, actionCut'])

    def test_entries_that_the_code_adds_need_letters_too(self):
        code = ('void A::show()\n{\n    menu.addAction(tr("Copy as hex"));\n'
                '    menu.addAction(tr("&Copy"));\n'
                '    menu.addAction(tr("&Clear"));\n}\n\nvoid B::show()\n{\n    menu.addAction(tr("&Copy"));\n'
                '    menu.addAction(QString(text).replace("&", "&&"));\n}\n')
        self.assertEqual(lint.menu_entry_faults(code), [(3, '"Copy as hex" has no access key'),
                                                        (5, '"&Clear" shares &c with "&Copy"')])

    def test_an_action_that_takes_or_loses_a_submenu_is_found(self):
        # On macOS, Qt leaves the old entry in the menu each time
        code = 'void A::fill()\n{\n    ui->actionSelect->setMenu(menu);\n    // action->setMenu(menu)\n}\n'
        self.assertEqual(lint.changed_submenus(code), [3])

    def test_a_text_that_loses_letters_on_windows_is_found(self):
        code = ('const std::string name(text.toLocal8Bit());\n'
                'text += std::string(static_cast<const char*>(\n    name(index).toLocal8Bit())) + ",";\n'
                'const std::string fine = uToUtf8(text);\ninfo.hex(label.toLocal8Bit(), 1);\n'
                'std::ifstream file(path.toLocal8Bit());\n')
        self.assertEqual(lint.local_strings(code), [1, 2])

    def test_vendored_code_is_skipped(self):
        for path in ('common/third-party/LZMA/x.h', 'tests/third_party/doctest/doctest.h'):
            self.assertTrue(lint.SKIP.search(path), path)
        for path in ('common/ffsparser.cpp', 'common/crypto/rsa.c', 'common/crypto/sm3.h'):
            self.assertFalse(lint.SKIP.search(path), path)

    def test_cast_rules_leave_c_code_alone(self):
        for path in ('common/crypto/rsa.h', 'common/crypto/sha2.h', 'common/crypto/sha1.c',
                     'common/bounds_safety.h'):
            self.assertTrue(lint.C_CODE.search(path), path)
        self.assertFalse(lint.C_CODE.search('common/ffsparser.cpp'))


class Names(unittest.TestCase):
    def test_a_structure_that_two_sources_define_is_found(self):
        # The linker takes the code of one for both, which is seen as a crash far away from them
        texts = {'a.cpp': 'int a;\nstruct Entry {\n    int a;\n};\nstruct Own {\n};\n',
                 'b.cpp': 'struct Entry;\nclass Entry : public Base {\n};\n'}
        self.assertEqual(lint.doubled_structures(texts), [('a.cpp', 2, 'Entry', 'b.cpp:2'),
                                                          ('b.cpp', 2, 'Entry', 'a.cpp:2')])

    def test_the_same_name_in_anonymous_namespaces_or_in_another_structure_is_fine(self):
        local = 'namespace {\n\nstruct Entry {\n    int a;\n};\n\n} // namespace\n'
        inner = 'struct Other {\n    struct Entry {\n    };\n};\n// struct Entry {\n'
        self.assertEqual(lint.doubled_structures({'a.cpp': local, 'b.cpp': local, 'c.cpp': inner,
                                                  'd.cpp': 'struct Entry {\n};\n'}), [])

    def test_two_versions_in_one_header_and_a_function_of_a_class_are_fine(self):
        header = '#if QT\nclass Tree : public Base\n{\n};\n#else\nclass Tree\n{\n};\n#endif\n'
        source = 'class Tree *made()\n{\n}\nstruct Tree make(int a)\n{\n}\nstruct Tree::Inner {\n};\n'
        self.assertEqual(lint.doubled_structures({'a.h': header, 'a.cpp': source}), [])

    def test_a_variable_that_a_read_may_leave_unset_is_found(self):
        code = textwrap.dedent('''\
            static void f(const ByteReader & reader)
            {
                HEADER header;
                HEADER zeros = { };
                LE_UINT32 field;
                UINT8 checked;
                LE_UINT16 size;
                LE_UINT16 unread;
                (void)reader.read(0, header);
                (void)ByteReader(data).read(0, zeros);
                (void)reader.read(4, field);
                if (!reader.read(8, checked))
                    return;
                (void)reader.read(9, checked);
                if (reader.read(10, size) && size != 0)
                    return;
            }
            static void g(const ByteReader & reader, HEADER & header)
            {
                UINT32 other;
                (void)reader.read(0, header);
            }
            ''')
        # GCC can't tell that an integer of a fixed byte order is set, even behind a read that is checked
        self.assertEqual(lint.unset_reads(code), [(3, 'header'), (5, 'field'), (7, 'size')])

    def test_two_draws_of_made_up_data_in_one_statement_are_found(self):
        code = textwrap.dedent('''\
            data += data.substr(next(size - 8),
                                4 + next(4));
            const UINT32 from = next(8);
            const UINT32 length = next(4);
            for (size_t i = 0; i < next(3); i++)
                data += (char)next(256); // next(1), next(2)
            const UINT32 sum = random.next(2) + random.next(3);
            ''')
        self.assertEqual(lint.doubled_draws(code), [1, 7])

    def test_a_byte_of_changeable_data_in_a_check_is_found(self):
        code = textwrap.dedent('''\
            TEST_CASE("a")
            {
                UByteArray bytes = file();
                const UByteArray fixed = file();
                std::string text = "a";
                CHECK(bytes[0] == 'a');
                REQUIRE(bytes.at(0) == 'a');
                CHECK(fixed[0] == 'a');
                CHECK(text[0] == 'a');
                bytes[0] = 'b';
                REQUIRE(size == 1 && bytes[at + 1] == 'a');
            }
            TEST_CASE("b")
            {
                const std::string bytes = "a";
                CHECK(bytes[0] == 'a');
            }
            ''')
        self.assertEqual(lint.changeable_bytes(code), [(6, 'bytes'), (11, 'bytes')])

    def test_words_that_qt_makes_macros_of_are_found(self):
        code = '// slots of a table\nint slots;\nlog("signals");\nvoid emitAll();\nfor (int emit : all)\n'
        self.assertEqual(lint.qt_words(code), [(2, 'slots'), (5, 'emit')])
        # What the macro is there for, and its stand-in for builds without Qt
        self.assertEqual(lint.qt_words('#define emit\nemit dataChanged(index);\n'), [])


class TestNamespace(unittest.TestCase):
    def test_tests_have_to_stand_in_an_anonymous_namespace_up_to_the_end(self):
        head = '#include "unit_tests.h"\n\n'
        inside = head + 'namespace {\n\nTEST_SUITE_BEGIN("a");\n\nTEST_CASE("b")\n{\n}\n\nTEST_SUITE_END();\n\n}\n'
        self.assertFalse(lint.outside_test_namespace(inside))
        self.assertTrue(lint.outside_test_namespace(head + 'TEST_CASE("b")\n{\n}\n'))
        # Opened only after a test, or closed before the end
        self.assertTrue(lint.outside_test_namespace(head + 'TEST_CASE("b")\n{\n}\nnamespace {\n}\n'))
        self.assertTrue(lint.outside_test_namespace(
            head + 'namespace {\nint helper();\n}\n\nTEST_CASE("b")\n{\n}\n'))
        # The usual comment behind the last brace is fine
        self.assertFalse(lint.outside_test_namespace(inside.rstrip() + ' // namespace\n'))
        # A source without tests, such as a helper of the tests, has nothing to wrap
        self.assertFalse(lint.outside_test_namespace(head + 'int helper()\n{\n    return 0;\n}\n'))


class Repo(unittest.TestCase):
    def setUp(self):
        self.repo = tempfile.mkdtemp()
        git(self.repo, 'init', '-q')
        os.makedirs(os.path.join(self.repo, 'common'))
        self.write('common/a.cpp', 'int a;\n' + 'x' * 130 + '\n')
        self.commit()

    def tearDown(self):
        shutil.rmtree(self.repo)

    def commit(self):
        git(self.repo, 'add', '-A')
        # The tests set no git identity, so the commit's author comes from these variables of its own call
        env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL='t@example.invalid',
                   GIT_COMMITTER_NAME='t', GIT_COMMITTER_EMAIL='t@example.invalid')
        subprocess.run(['git', '-C', self.repo, 'commit', '-q', '-m', 'base'], env=env, check=True,
                       capture_output=True)

    def write(self, name, content):
        os.makedirs(os.path.dirname(os.path.join(self.repo, name)), exist_ok=True)
        with open(os.path.join(self.repo, name), 'w') as f:
            f.write(content)


class LongLines(Repo):
    def test_the_shape_of_lines_is_checked_only_where_they_were_added(self):
        self.write('common/a.cpp', 'int a;\n' + 'x' * 130 + '\ng(a ? b : c);\n')
        self.write('common/crypto/b.c', 'g(a ? b : c);\n')
        self.assertEqual(lint.added_numbers(self.repo, 'HEAD'), {'common/a.cpp': {3}})
        found = [line for line in lint.lint(self.repo) if line.startswith('shape')]
        self.assertEqual(found, ['shape common/a.cpp:3: a ternary inside of a call or an expression'])
        without = lint.lint(self.repo, check_shape=False)
        self.assertEqual([line for line in without if line.startswith('shape')], [])

    def test_lines_of_tests_that_only_moved_keep_their_shape(self):
        self.write('tests/unit/all_tests.cpp', 'g(a ? b : c);\nh(a ? b : c);\n')
        self.write('common/old.cpp', 'm(a ? b : c);\n')
        self.commit()
        self.write('tests/unit/all_tests.cpp', '')
        self.write('common/old.cpp', '')
        self.write('common/new_tests.cpp', '  g(a ? b : c);\nh(a ? b : d);\ng(a ? b : c);\n')
        self.write('common/new.cpp', 'm(a ? b : c);\n')
        # A line counts as moved as often as it went away, and code that moves is checked
        self.assertEqual(lint.added_numbers(self.repo, 'HEAD'), {'common/new_tests.cpp': {2, 3},
                                                                 'common/new.cpp': {1}})

    def test_only_added_lines_and_new_files_count(self):
        self.write('common/a.cpp', 'int a;\n' + 'x' * 130 + '\n' + 'y' * 116 + '\n' + 'z' * 115 + '\n')
        self.write('common/b.h', 'w' * 120 + '\n')
        found = lint.long_lines(self.repo, 'HEAD', ['common/a.cpp', 'common/b.h'])
        self.assertEqual(sorted(found), [('common/a.cpp', 3, 116), ('common/b.h', 1, 120)])

    def test_a_long_line_already_long_at_the_base_is_left_out(self):
        # A reformat re-indents an old long string it can't split; a line made long by the change still counts
        self.write('common/a.cpp', 'int a;\n    ' + 'x' * 130 + '\n' + 'x' * 120 + ' + y;\n')
        found = lint.long_lines(self.repo, 'HEAD', ['common/a.cpp'])
        self.assertEqual(found, [('common/a.cpp', 3, 125)])

    def test_scripts_and_build_files_count_too(self):
        self.write('tools/run.py', 'x = 1\n' + 'y' * 116 + '\n')
        self.write('tests/CMakeLists.txt', 'z' * 117 + '\n')
        self.write('tests/notes.txt', 'w' * 130 + '\n')
        self.write('.claude/skills/a/scripts/steps.h', 'v' * 118 + '\n')
        self.write('.claude/skills/a/scripts/part.c', 'u' * 119 + '\n')
        found = lint.long_lines(self.repo, 'HEAD', lint.OTHER_LINES)
        self.assertEqual(sorted(found), [('.claude/skills/a/scripts/part.c', 1, 119),
                                         ('.claude/skills/a/scripts/steps.h', 1, 118),
                                         ('tests/CMakeLists.txt', 1, 117), ('tools/run.py', 2, 116)])

    def test_the_texts_for_agents_count_but_for_tables_and_the_front_matter(self):
        long = 'x' * 116
        self.write('AGENTS.md', long + '\n| ' + long + ' |\n')
        self.write('.claude/skills/a/SKILL.md', '---\ndescription: %s\n---\ntext\n%s\n' % (long, long))
        self.write('README.md', long + '\n')
        found = lint.long_lines(self.repo, 'HEAD', lint.AGENT_TEXTS)
        self.assertEqual(sorted(found), [('.claude/skills/a/SKILL.md', 5, 116), ('AGENTS.md', 1, 116)])


class Whitespace(Repo):
    def test_what_git_refuses_in_a_commit_is_found_before_it(self):
        self.write('common/third-party/old.txt', 'one\n')
        self.commit()
        self.write('common/third-party/old.txt', 'one\ntwo  \n')
        self.write('common/third-party/LICENSE', 'text\n\n')
        self.write('common/new.cpp', 'int a;\n')
        self.assertEqual(lint.whitespace_faults(self.repo, 'HEAD'),
                         ['common/third-party/LICENSE:2: new blank line at EOF.',
                          'common/third-party/old.txt:2: trailing whitespace.'])
        self.assertEqual([f for f in lint.text_findings(self.repo, 'HEAD') if f.startswith('whitespace')],
                         ['whitespace ' + f for f in lint.whitespace_faults(self.repo, 'HEAD')])


class Makers(Repo):
    def test_the_companies_behind_firmware_are_vendors(self):
        self.write('common/new.md', 'The mak' 'er signs it.\nEach vendor has a key, and make_crafted.py none.\n')
        self.assertEqual(lint.misspelled(self.repo, 'HEAD'), [('common/new.md', 1, 'vendor" or "manufacturer')])


class EmptyLines(Repo):
    def test_a_second_empty_line_is_found_where_it_was_added(self):
        self.write('common/old.cpp', 'int a;\n\n\nint b;\n')
        self.commit()
        self.write('common/old.cpp', 'int a;\n\n\nint b;\n\nint c;\n')
        self.write('common/new.cpp', 'int a;\n\n\nint b;\n')
        self.assertEqual(lint.double_empty_lines(self.repo, 'HEAD', ['common/old.cpp', 'common/new.cpp']),
                         [('common/new.cpp', 3)])


class Texts(Repo):
    PAGE = '# Page\n\n## The build log\n\ntext\n\n## Replaced items\n'

    def page_faults(self, text):
        self.write('.claude/skills/a/references/page.md', self.PAGE)
        self.write('.claude/skills/a/SKILL.md', text)
        return lint.page_faults(self.repo)

    def test_a_heading_needs_an_empty_line_above_it(self):
        self.assertEqual(self.page_faults('# A\ntext\n## B\n\n```\nx\n# a comment\n```\n'),
                         [('.claude/skills/a/SKILL.md', 3, 'no empty line above the heading "B"')])

    def test_a_page_or_a_section_that_is_not_there_is_found(self):
        self.assertEqual(self.page_faults('See `references/page.md`, and (`references/page.md`, The build log\n'
                                          'and Replaced items).\n'), [])
        self.assertEqual(self.page_faults('| a | `references/page.md`, Replaced items |\n| b | c |\n'), [])
        self.write('.claude/skills/b/references/other.md', '# Other\n')
        self.assertEqual(self.page_faults('In the skill b, `references/other.md`.\n'), [])
        self.assertEqual(self.page_faults('See `references/gone.md`.\n(`references/page.md`, Gone).\n'),
                         [('.claude/skills/a/SKILL.md', 1, 'no page references/gone.md'),
                          ('.claude/skills/a/SKILL.md', 2, 'references/page.md has no section "Gone"')])


class Spelling(Repo):
    # The term is built from its words, so this file holds none of the spellings the rule finds
    TERM = ' '.join(['brute', 'force'])

    def test_a_term_split_over_lines_and_comment_marks_is_found(self):
        t = self.TERM
        self.write('common/a.cpp', '// The %s search\n// stops early: %s\n//   %s\n' % (t, 'Brute', 'force')
                   + 'int bruteForce; // brute-force\nout << "## %s";\n' % t)
        self.write('tools/doc.py', '"""Runs the brute-\nforce search, and the brute\n    force one"""\n')
        self.assertEqual(sorted(lint.misspelled(self.repo, 'HEAD')),
                         [('common/a.cpp', 1, 'brute-force'), ('common/a.cpp', 2, 'brute-force'),
                          ('tools/doc.py', 2, 'brute-force')])

    def test_old_lines_are_left_alone(self):
        self.write('common/a.cpp', '// %s\n' % self.TERM)
        git(self.repo, 'add', '-A')
        env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL='t@example.invalid',
                   GIT_COMMITTER_NAME='t', GIT_COMMITTER_EMAIL='t@example.invalid')
        subprocess.run(['git', '-C', self.repo, 'commit', '-q', '-m', 'old'], env=env, check=True,
                       capture_output=True)
        self.write('common/a.cpp', '// %s\n// and the %s pass\n' % (self.TERM, self.TERM))
        self.assertEqual(lint.misspelled(self.repo, 'HEAD'), [('common/a.cpp', 2, 'brute-force')])


class Labels(Repo):
    def test_labels_of_added_lines_not_written_as_words_are_found(self):
        self.write('common/a.cpp', 'int a;\n'
                   'info = usprintf("Full size: %Xh\\nNumBlocks: %u", size, blocks);\n'
                   'info += UString("\\nRegion Id: ") + id;\n'
                   '// info += UString("\\nOldName: ");\n'
                   'msgInfo(usprintf("FitTable at base: %Xh", base), index);\n'
                   'msgError(\n    usprintf("The store can\'t be parsed: %s",\n             reason), index);\n'
                   'info += usprintf("Region ID: %u\\n", id);\n')
        self.write('UEFITool/window.cpp', 'setText("FileName: ");\n')
        self.assertEqual(lint.wrong_labels(self.repo, 'HEAD'),
                         [('common/a.cpp', 2, 'NumBlocks', 'NumBlocks'), ('common/a.cpp', 3, 'Region Id', 'Id')])

    def test_labels_given_to_the_calls_of_an_info_are_judged(self):
        self.write('common/a.cpp', 'item.info.text("NumBlocks", count);\n'
                   'info.result("The key isn\'t known", false);\n'
                   'info.named("Region ID", id, name);\n'
                   'info.size(\n    "Region Id", size);\n'
                   'results.notVerified("Signature", "the firmware doesn\'t hold the Key");\n')
        self.assertEqual(lint.wrong_labels(self.repo, 'HEAD'),
                         [('common/a.cpp', 1, 'NumBlocks', 'NumBlocks'),
                          ('common/a.cpp', 2, "The key isn't known", "isn't"),
                          ('common/a.cpp', 5, 'Region Id', 'Id')])

    def test_texts_in_tests_are_bytes_of_an_image(self):
        self.write('common/formats/vendor/firmware_tests.cpp', 'const std::string code = "Compile Date:%s";\n')
        self.assertEqual(lint.wrong_labels(self.repo, 'HEAD'), [])

    def test_names_of_json_fields_are_no_labels(self):
        self.write('common/utef/writer.cpp', 'line.text("kind", "item").number("exit_code", code);\n')
        self.assertEqual(lint.wrong_labels(self.repo, 'HEAD'), [])

    def test_every_label_of_a_fit_info_is_judged(self):
        self.write('common/fitparser.cpp', 'info = usprintf("Local offset: %08Xh, KmSvn: %02Xh", offset, svn);\n'
                   'bpInfo += UString("OBB Hash (") + type + "): ";\n')
        self.assertEqual(lint.wrong_labels(self.repo, 'HEAD'),
                         [('common/fitparser.cpp', 1, 'KmSvn', 'KmSvn'),
                          ('common/fitparser.cpp', 2, 'OBB Hash', 'Hash')])


class MessageNumbers(Repo):
    HEADER = ('namespace MessageFormats {\nenum MessageFormat {\n    Volume = 1 * MESSAGES_PER_FORMAT,\n'
              '    File = 2 * MESSAGES_PER_FORMAT,\n};\n}\n')
    LETTERS = '    { MessageFormats::Volume, "VOL" },\n    { MessageFormats::File, "FILE" },\n'
    NUMBERS = ('namespace VolumeMessages {\nenum VolumeMessage {\n    Unaligned = MessageFormats::Volume + 1,\n'
               '    TooBig = MessageFormats::Volume + 2,\n};\n}\n')
    CODE = ('msgError(VolumeMessages::Unaligned, text, index);\n'
            'item.errors.push_back(MessageText(VolumeMessages::TooBig, text));\n')
    LIST = '| VOL-001 | warning | Unaligned volume |\n| VOL-002 | error | Volume is too big |\n'

    def faults(self, **changed):
        files = dict(header=self.HEADER, letters=self.LETTERS, numbers=self.NUMBERS, code=self.CODE,
                     list=self.LIST)
        files.update(changed)
        # messages.h holds the formats and the numbers of the core's messages
        self.write('common/messages.h', files['header'] + files['numbers'])
        self.write('common/messages.cpp', files['letters'])
        self.write('common/volume.cpp', files['code'])
        self.write('common/messages.md', files['list'])
        # Tests name numbers to check them, which isn't a place that adds a message
        self.write('common/formats/volume_tests.cpp', 'CHECK(number == VolumeMessages::Unaligned);\n')
        return lint.message_number_faults(self.repo)

    def test_numbers_used_and_listed_once_are_right(self):
        self.assertEqual(self.faults(), [])

    def test_a_tree_without_numbers_has_nothing_to_check(self):
        self.assertEqual(lint.message_number_faults(self.repo), [])

    def test_a_number_given_twice_is_found(self):
        self.assertEqual(self.faults(numbers=self.NUMBERS.replace('+ 2', '+ 1'),
                                     list='| VOL-001 | error | Both |\n'),
                         ['VOL-001 is both VolumeMessages::Unaligned and VolumeMessages::TooBig'])

    def test_a_number_used_in_two_places_or_in_none_is_found(self):
        self.assertEqual(self.faults(code='msgError(VolumeMessages::Unaligned, a);\n' * 2),
                         ['VOL-001 VolumeMessages::Unaligned is used in 2 places of the code, not in one',
                          'VOL-002 VolumeMessages::TooBig is used in 0 places of the code, not in one'])

    def test_a_place_that_only_compares_a_number_adds_no_message(self):
        compared = ('if (number == VolumeMessages::Unaligned || number != VolumeMessages::TooBig)\n'
                    'case VolumeMessages::TooBig:\n')
        self.assertEqual(self.faults(code=self.CODE + compared), [])
        self.assertEqual(self.faults(code=compared),
                         ['VOL-001 VolumeMessages::Unaligned is used in 0 places of the code, not in one',
                          'VOL-002 VolumeMessages::TooBig is used in 0 places of the code, not in one'])

    def test_a_number_missing_in_the_list_listed_twice_or_unknown_is_found(self):
        self.assertEqual(self.faults(list='| VOL-001 | error | A |\n' * 2 + '| VOL-009 | error | B |\n'),
                         ['VOL-001 VolumeMessages::Unaligned is listed 2 times in the .md files, not once',
                          'VOL-002 VolumeMessages::TooBig is listed 0 times in the .md files, not once',
                          'VOL-009 is listed, but no number in the code'])

    def test_the_line_of_a_removed_message_stays(self):
        self.assertEqual(self.faults(list=self.LIST + '| VOL-003 | error | Not used any more: Volume is odd |\n'),
                         [])

    def test_a_format_without_letters_or_with_those_of_another_is_found(self):
        self.assertEqual(self.faults(letters=self.LETTERS.replace('"FILE"', '"VOL"')),
                         ['the letters VOL stand for Volume and File'])
        self.assertEqual(self.faults(letters=self.LETTERS.split('\n')[0]), ['File has no letters in messages.cpp'])

    def test_a_number_of_another_format_is_found(self):
        self.assertEqual(self.faults(numbers=self.NUMBERS.replace('Volume + 2', 'File + 2'),
                                     list=self.LIST.replace('VOL-002', 'FILE-002')),
                         ['VolumeMessages::TooBig has a number of File'])


class UnstableLayout(Repo):
    def fake(self, name, body):
        path = os.path.join(os.path.dirname(self.repo), os.path.basename(self.repo) + '-' + name)
        with open(path, 'w') as f:
            f.write('#!%s -I\nimport sys\n%s\n' % (sys.executable, body))
        os.chmod(path, 0o755)
        self.addCleanup(os.remove, path)
        return path

    def test_a_layout_that_changes_on_every_pass_is_found(self):
        stable = self.fake('stable', 'sys.stdout.write(sys.stdin.read().strip() + "\\n")')
        flipping = self.fake('flipping', 'sys.stdout.write(" " + sys.stdin.read())')
        self.assertEqual(lint.unstable_layout(stable, self.repo, ['common/a.cpp']), [])
        self.assertEqual(lint.unstable_layout(flipping, self.repo, ['common/a.cpp']), ['common/a.cpp'])

    def test_changed_sources_are_the_changed_and_untracked_ones(self):
        self.assertEqual(lint.changed_sources(self.repo, 'HEAD'), [])
        self.write('common/a.cpp', 'int a2;\n')
        self.write('common/n.h', 'int n;\n')
        self.assertEqual(lint.changed_sources(self.repo, 'HEAD'), ['common/a.cpp', 'common/n.h'])



TOOLS = lint.clang_format_tools()
STYLE = 'BasedOnStyle: WebKit\nColumnLimit: 115\nPointerAlignment: Left\n'


class ToolLookup(unittest.TestCase):
    def test_environment_names_the_binary_and_its_script(self):
        d = tempfile.mkdtemp()
        try:
            for name in ('clang-format', 'git-clang-format'):
                with open(os.path.join(d, name), 'w') as f:
                    f.write('')
                os.chmod(os.path.join(d, name), 0o755)
            old = os.environ.get('UEFITOOL_CLANG_FORMAT')
            os.environ['UEFITOOL_CLANG_FORMAT'] = os.path.join(d, 'clang-format')
            try:
                self.assertEqual(lint.clang_format_tools(),
                                 (os.path.join(d, 'git-clang-format'), os.path.join(d, 'clang-format')))
            finally:
                if old is None:
                    del os.environ['UEFITOOL_CLANG_FORMAT']
                else:
                    os.environ['UEFITOOL_CLANG_FORMAT'] = old
        finally:
            shutil.rmtree(d)


@unittest.skipUnless(TOOLS, 'no clang-format')
class FormatChangedLines(Repo):
    def setUp(self):
        super().setUp()
        self.write('.clang-format', STYLE)
        self.write('common/c.cpp', 'int  untouched( int x );\nint b;\n')
        git(self.repo, 'add', '-A')
        env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL='t@example.invalid',
                   GIT_COMMITTER_NAME='t', GIT_COMMITTER_EMAIL='t@example.invalid')
        subprocess.run(['git', '-C', self.repo, 'commit', '-q', '-m', 'style'], env=env, check=True,
                       capture_output=True)

    def read(self, name):
        with open(os.path.join(self.repo, name)) as f:
            return f.read()

    def test_only_changed_lines_and_new_files_are_formatted(self):
        self.write('common/c.cpp', 'int  untouched( int x );\nint  b ;\n')
        self.write('common/new.h', 'int  n ;\n')
        self.assertEqual(lint.format_changed(self.repo, 'HEAD', check=True), ['common/c.cpp', 'common/new.h'])
        self.assertEqual(lint.format_changed(self.repo, 'HEAD'), ['common/c.cpp', 'common/new.h'])
        self.assertEqual(self.read('common/c.cpp'), 'int  untouched( int x );\nint b;\n')
        self.assertEqual(self.read('common/new.h'), 'int n;\n')
        self.assertEqual(lint.format_changed(self.repo, 'HEAD', check=True), [])
        self.assertEqual([l for l in lint.lint(self.repo) if l.startswith('format')], [])

    def test_the_sources_of_a_skill_are_formatted_too(self):
        self.write('.claude/skills/a/scripts/probe.cpp', 'int  n ;\n')
        self.assertEqual(lint.format_changed(self.repo, 'HEAD'), ['.claude/skills/a/scripts/probe.cpp'])
        self.assertEqual(self.read('.claude/skills/a/scripts/probe.cpp'), 'int n;\n')

    def test_staged_lines_are_checked_in_the_index(self):
        self.write('common/c.cpp', 'int  untouched( int x );\nint  b ;\n')
        git(self.repo, 'add', 'common/c.cpp')
        self.write('common/c.cpp', 'int  untouched( int x );\nint b;\n')
        self.assertEqual(lint.format_changed(self.repo, 'HEAD', staged=True, check=True), ['common/c.cpp'])
        self.assertEqual(lint.format_changed(self.repo, 'HEAD', check=True), [])


if __name__ == '__main__':
    unittest.main()
