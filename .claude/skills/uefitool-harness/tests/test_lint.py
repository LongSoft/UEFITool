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
        with open(os.path.join(self.repo, name), 'w') as f:
            f.write(content)


class LongLines(Repo):
    def test_only_added_lines_and_new_files_count(self):
        self.write('common/a.cpp', 'int a;\n' + 'x' * 130 + '\n' + 'y' * 116 + '\n' + 'z' * 115 + '\n')
        self.write('common/b.h', 'w' * 120 + '\n')
        found = lint.long_lines(self.repo, 'HEAD', ['common/a.cpp', 'common/b.h'])
        self.assertEqual(sorted(found), [('common/a.cpp', 3, 116), ('common/b.h', 1, 120)])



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
