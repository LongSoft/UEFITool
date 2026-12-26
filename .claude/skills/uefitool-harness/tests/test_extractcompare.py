"""Tests for extractcompare.py. Run: python3 tests/test_extractcompare.py"""
import os
import sys
import tempfile
import textwrap
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import extractcompare  # noqa: E402

# Writes what UEFIExtract does next to the image, with one line and one file that depend on the version
TOOL = '''\
    #!%s
    import os, sys
    name, version = sys.argv[1], %r
    assert sys.argv[2:] == ['all'] and open(name).read() == 'the image'
    os.makedirs(name + '.dump/0 Volume')
    open(name + '.dump/0 Volume/body.bin', 'w').write(version if %r else 'body')
    open(name + '.report.txt', 'w').write('Type\\nVolume\\n' + version + '\\n')
    os.makedirs(name + '.dump/1 ' + version)
    print('done')
    '''


class ExtractCompare(unittest.TestCase):
    """Two versions of the tool get the same image, and each difference of what they write is told"""
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.image = os.path.join(self.dir.name, 'a real name.rom')
        with open(self.image, 'w') as f:
            f.write('the image')

    def tool(self, name, version, changes_body=False):
        path = os.path.join(self.dir.name, name)
        with open(path, 'w') as f:
            f.write(textwrap.dedent(TOOL) % (sys.executable, version, changes_body))
        os.chmod(path, 0o700)
        return path

    def test_the_same_output_has_no_differences(self):
        self.assertEqual(extractcompare.compared(self.tool('a', 'File'), self.tool('b', 'File'), self.image), [])

    def test_each_difference_is_told_and_nothing_is_written_next_to_the_image(self):
        old, new = self.tool('a', 'File'), self.tool('b', 'Section', True)
        self.assertEqual(extractcompare.compared(old, new, self.image),
                         ['differs: image.bin.dump/0 Volume/body.bin',
                          'gone: image.bin.dump/1 File/',
                          'new: image.bin.dump/1 Section/',
                          'differs: image.bin.report.txt at line 3: "File", now "Section"'])
        self.assertEqual(sorted(os.listdir(self.dir.name)), ['a', 'a real name.rom', 'b'])

    def test_a_tool_that_fails_is_a_difference(self):
        self.assertEqual(extractcompare.compared(self.tool('a', 'File'), '/usr/bin/false', self.image)[0],
                         'differs: exit code')


if __name__ == '__main__':
    unittest.main()
