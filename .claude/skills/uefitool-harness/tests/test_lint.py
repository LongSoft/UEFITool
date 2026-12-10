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

    def test_c_casts_outside_comments_and_strings(self):
        code = textwrap.dedent('''\
            const UINT8* p = (const UINT8*)data.constData();
            // a comment with (char*)x in it
            printf("(char*)s");
            char* q = static_cast<char*>(malloc(4));
            int n = (int)size;
            ''')
        self.assertEqual(lint.c_casts(code), [(1, '(const UINT8*)')])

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
                </action>
              <action name="actionTools"><property name="text"><string>&amp;Tools</string></property></action>
            </widget></ui>
            ''')
        self.assertEqual(lint.access_key('Save && &Quit'), 'q')
        self.assertIsNone(lint.access_key('Fish && Chips'))
        self.assertEqual(lint.gui_keys(ui), ['menu menuFile: &o in actionOpen, actionOptions',
                                             'shortcut Ctrl+O: actionOpen, actionOptions'])

    def test_vendored_and_generated_code_is_skipped(self):
        for path in ('common/generated/x.cpp', 'common/LZMA/x.h', 'tests/third_party/doctest/doctest.h'):
            self.assertTrue(lint.SKIP.search(path), path)
        for path in ('common/ffsparser.cpp', 'common/crypto/rsa.c', 'common/digest/sm3.h'):
            self.assertFalse(lint.SKIP.search(path), path)

    def test_cast_rules_leave_c_code_alone(self):
        for path in ('common/crypto/rsa.h', 'common/digest/sha2.h', 'common/digest/sha1.c',
                     'common/bounds_safety.h'):
            self.assertTrue(lint.C_CODE.search(path), path)
        self.assertFalse(lint.C_CODE.search('common/ffsparser.cpp'))


class Repo(unittest.TestCase):
    def setUp(self):
        self.repo = tempfile.mkdtemp()
        git(self.repo, 'init', '-q')
        os.makedirs(os.path.join(self.repo, 'common'))
        self.write('common/a.cpp', 'int a;\n' + 'x' * 130 + '\n')
        git(self.repo, 'add', '-A')
        # The tests set no git identity, so the commit's author comes from these variables of its own call
        env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL='t@example.invalid',
                   GIT_COMMITTER_NAME='t', GIT_COMMITTER_EMAIL='t@example.invalid')
        subprocess.run(['git', '-C', self.repo, 'commit', '-q', '-m', 'base'], env=env, check=True,
                       capture_output=True)

    def tearDown(self):
        shutil.rmtree(self.repo)

    def write(self, name, content):
        os.makedirs(os.path.dirname(os.path.join(self.repo, name)), exist_ok=True)
        with open(os.path.join(self.repo, name), 'w') as f:
            f.write(content)


class LongLines(Repo):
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
        found = lint.long_lines(self.repo, 'HEAD', lint.OTHER_LINES)
        self.assertEqual(sorted(found), [('tests/CMakeLists.txt', 1, 117), ('tools/run.py', 2, 116)])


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


class LeakTerms(Repo):
    def test_added_lines_of_any_file_holding_a_term_are_found(self):
        terms = os.path.join(os.path.dirname(self.repo), os.path.basename(self.repo) + '-terms.txt')
        with open(terms, 'w') as f:
            f.write('# sources\nSecretTool\n\nsample-42\n')
        old = os.environ.get('UEFITOOL_LEAK_TERMS')
        os.environ['UEFITOOL_LEAK_TERMS'] = terms
        try:
            self.write('common/a.cpp', 'int a; // from secrettool\n' + 'x' * 130 + '\n')
            os.makedirs(os.path.join(self.repo, 'docs'))
            self.write('docs/notes.md', 'Seen on Sample-42 first.\n')
            self.assertEqual(lint.leak_terms(), ['SecretTool', 'sample-42'])
            found = [l for l in lint.lint(self.repo) if l.startswith('leak-term')]
            self.assertEqual(found, ['leak-term common/a.cpp:1: "SecretTool"',
                                     'leak-term docs/notes.md:1: "sample-42"'])
        finally:
            os.remove(terms)
            if old is None:
                del os.environ['UEFITOOL_LEAK_TERMS']
            else:
                os.environ['UEFITOOL_LEAK_TERMS'] = old

    def test_no_list_finds_nothing(self):
        old = os.environ.pop('UEFITOOL_LEAK_TERMS', None)
        try:
            self.assertEqual(lint.leak_terms(), [])
        finally:
            if old is not None:
                os.environ['UEFITOOL_LEAK_TERMS'] = old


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

    def test_staged_lines_are_checked_in_the_index(self):
        self.write('common/c.cpp', 'int  untouched( int x );\nint  b ;\n')
        git(self.repo, 'add', 'common/c.cpp')
        self.write('common/c.cpp', 'int  untouched( int x );\nint b;\n')
        self.assertEqual(lint.format_changed(self.repo, 'HEAD', staged=True, check=True), ['common/c.cpp'])
        self.assertEqual(lint.format_changed(self.repo, 'HEAD', check=True), [])


if __name__ == '__main__':
    unittest.main()
