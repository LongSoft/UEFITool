"""Tests of sourcelists.py on a synthetic tree. Run: harness.py selftest"""
import os
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import sourcelists  # noqa: E402


class SourceLists(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.repo = folder.name
        self.write('common/sources.cmake',
                   'SET(COMMON_SOURCES\n types.cpp\n formats/intel/pfr.cpp\n third-party/zlib/zutil.c\n)\n'
                   'SET(COMMON_NONQT_SOURCES\n string.cpp\n)\nSET(COMMON_BUILDER_SOURCES\n ops.cpp\n)\n')
        self.write('common/meson.build',
                   "sources: ['types.cpp', 'formats/intel/pfr.cpp', 'string.cpp']\nsources: ['ops.cpp']\n")
        self.write('UEFITool/uefitool.pro', 'HEADERS += ../common/formats/intel/pfr.h\n'
                   'SOURCES += \\\n ../common/types.cpp \\\n ../common/formats/intel/pfr.cpp \\\n'
                   ' ../common/third-party/zlib/zutil.c \\\n ../common/ops.cpp\n')
        self.write('tests/CMakeLists.txt', '${COMMON}/formats/intel/pfr_tests.cpp\n')
        for name in ('types.cpp', 'string.cpp', 'ops.cpp', 'third-party/zlib/zutil.c', 'formats/formats.h',
                     'formats/intel/pfr.cpp', 'formats/intel/pfr.h', 'formats/intel/pfr.md',
                     'formats/intel/pfr_tests.cpp'):
            self.write('common/' + name, '')

    def write(self, path, text):
        path = os.path.join(self.repo, path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write(text)

    def change(self, path, old, new):
        text = sourcelists.read(self.repo, path)
        self.assertIn(old, text)
        self.write(path, text.replace(old, new))

    def test_lists_that_agree_have_no_faults(self):
        self.assertEqual(sourcelists.faults(self.repo), [])

    def test_a_tree_without_the_list_has_nothing_to_check(self):
        os.remove(os.path.join(self.repo, 'common', 'sources.cmake'))
        self.assertEqual(sourcelists.faults(self.repo), [])

    def test_a_source_one_build_lacks_or_has_alone_is_found(self):
        self.change('common/meson.build', "'types.cpp'", "'other.cpp'")
        self.change('common/meson.build', "'ops.cpp'", '')
        self.change('UEFITool/uefitool.pro', ' ../common/types.cpp \\\n', '')
        self.assertEqual(sourcelists.faults(self.repo),
                         ['common/meson.build lacks ops.cpp',
                          'common/meson.build lacks types.cpp',
                          'common/meson.build has other.cpp, which is not in common/sources.cmake',
                          'UEFITool/uefitool.pro lacks types.cpp'])

    def test_the_decoder_of_webp_pictures_belongs_only_into_the_build_of_the_window(self):
        name = 'third-party/libwebp/src/dec/webp_dec.c'
        self.write('common/' + name, '')
        self.write('common/sources.cmake', sourcelists.read(self.repo, 'common/sources.cmake')
                   + 'SET(COMMON_WEBP_SOURCES\n %s\n)\n' % name)
        self.assertEqual(sourcelists.faults(self.repo), ['UEFITool/uefitool.pro lacks ' + name])
        self.change('UEFITool/uefitool.pro', ' ../common/ops.cpp\n',
                    ' ../common/ops.cpp \\\n ../common/%s\n' % name)
        self.assertEqual(sourcelists.faults(self.repo), [])

    def test_a_source_listed_twice_or_not_there_is_found(self):
        self.change('UEFITool/uefitool.pro', ' ../common/types.cpp \\\n', ' ../common/types.cpp \\\n' * 2)
        os.remove(os.path.join(self.repo, 'common', 'string.cpp'))
        self.assertEqual(sourcelists.faults(self.repo),
                         ['COMMON_NONQT_SOURCES names string.cpp, which is not there',
                          'UEFITool/uefitool.pro has types.cpp twice'])

    def test_a_format_without_description_header_or_tests_is_found(self):
        for suffix in ('.h', '.md', '_tests.cpp'):
            os.remove(os.path.join(self.repo, 'common/formats/intel/pfr' + suffix))
        self.assertEqual(sourcelists.faults(self.repo),
                         ['common/formats/intel/pfr.cpp has no pfr%s next to it' % s
                          for s in ('.h', '.md', '_tests.cpp')])

    def test_a_table_of_names_belongs_to_the_format_it_is_named_after(self):
        for path, old in (('common/sources.cmake', ' formats/intel/pfr.cpp\n'),
                          ('common/meson.build', "'formats/intel/pfr.cpp', "),
                          ('UEFITool/uefitool.pro', ' ../common/formats/intel/pfr.cpp \\\n')):
            self.change(path, old, old + old.replace('pfr.cpp', 'pfr_names.cpp'))
        self.write('common/formats/intel/pfr_names.cpp', '')
        self.assertEqual(sourcelists.faults(self.repo), [])

    def test_a_table_of_names_without_its_format_is_found(self):
        self.write('common/formats/intel/fit_names.cpp', '')
        self.assertIn('common/formats/intel/fit_names.cpp has no fit_names.h next to it',
                      sourcelists.faults(self.repo))

    def test_a_format_no_build_knows_is_found(self):
        for suffix in ('.cpp', '.h', '.md', '_tests.cpp'):
            self.write('common/formats/amd/psp' + suffix, '')
        self.assertEqual(sourcelists.faults(self.repo),
                         ['common/sources.cmake lacks formats/amd/psp.cpp',
                          'UEFITool/uefitool.pro lacks common/formats/amd/psp.h',
                          'tests/CMakeLists.txt lacks common/formats/amd/psp_tests.cpp'])

    def test_tests_in_a_program_are_found(self):
        self.write('UEFIExtract/CMakeLists.txt', ' ../common/formats/intel/pfr_tests.cpp\n')
        self.assertEqual(sourcelists.faults(self.repo),
                         ['UEFIExtract/CMakeLists.txt builds ../common/formats/intel/pfr_tests.cpp into a '
                          'program'])


if __name__ == '__main__':
    unittest.main()
