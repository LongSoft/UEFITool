"""Tests of curate.py: which manifest leaves become corpus images, and their names and records.
Run: harness.py selftest (uefitool-harness)"""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

SCRIPTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts')
IFD = b'\0' * 16 + b'\x5a\xa5\xf0\x0f' + b'\xff' * 0x2000
# The corpus keeps its project tags in meta/projects.json; these stand in for them
PROJECTS = {'source': 'Some source', 'factory': 'Vendor BIOS downloads', 'posts': 'Numbered posts'}


def leaf(root, path, data, origin, hints, chain=(), magic=None):
    full = os.path.join(root, path)
    os.makedirs(os.path.dirname(full), exist_ok=True)
    with open(full, 'wb') as f:
        f.write(data)
    return dict(origin=origin, chain=list(chain), path=path, size=len(data), magic=magic, note=None,
                sha256=hashlib.sha256(data).hexdigest(), hints=hints)


def write_json(path, value):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as f:
        json.dump(value, f)


class Curate(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp()
        write_json(os.path.join(self.root, 'meta', 'projects.json'), PROJECTS)
        write_json(os.path.join(self.root, 'meta', 'issues_all.json'),
                   [dict(number=5, title='Parsing fails', state='OPEN')])
        write_json(os.path.join(self.root, 'meta', 'projects', 'source.json'), [dict(number=12, title='Dock')])
        entries = [
            leaf(self.root, 'extracted/005-bios.zip/BIOS.ROM', IFD, '005-bios.zip', ['ifd'], ['BIOS.ROM']),
            leaf(self.root, 'extracted/005-bios.zip/copy.ROM', IFD, '005-bios.zip', ['ifd'], ['copy.ROM']),
            leaf(self.root, 'downloads/006-notes.txt', b'just text\n' * 500, '006-notes.txt', []),
            leaf(self.root, 'downloads/projects/source-12-dock.bin', IFD + b'1', 'source-12-dock.bin', ['ifd']),
            leaf(self.root, 'downloads/projects/factory-0-laptop.cap', IFD + b'3', 'factory-0-laptop.cap',
                 ['ifd']),
            leaf(self.root, 'downloads/projects/posts-121067-board-dump.bin', IFD + b'4',
                 'posts-121067-board-dump.bin', ['ifd']),
            leaf(self.root, 'downloads/local/old/board.bin', b'\x55' * 0x2000, 'old/board.bin', ['bpdt?']),
            leaf(self.root, 'downloads/local/new/board.bin', IFD + b'2', 'new/board.bin', ['ifd']),
            leaf(self.root, 'downloads/463-crash.dat', b'\x01' * 0x2000, '463-crash.dat', []),
        ]
        write_json(os.path.join(self.root, 'meta', 'manifest_test.json'), dict(entries=entries, errors=[]))

    def tearDown(self):
        shutil.rmtree(self.root)

    def test_images_names_and_records(self):
        r = subprocess.run([sys.executable, '-I', os.path.join(SCRIPTS, 'curate.py'), self.root,
                            os.path.join(self.root, 'meta', 'manifest_test.json')],
                           capture_output=True, text=True, cwd=self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(os.path.join(self.root, 'corpus.json')) as f:
            corpus = {c['name']: c for c in json.load(f)}
        # The copy, the text file and the local file with a weak hint only are left out
        self.assertEqual(sorted(corpus), ['005-BIOS.ROM', '463-crash.dat', 'L-new_board.bin',
                                          'factory-0-laptop.cap', 'posts-121067-board-dump.bin',
                                          'source-12-dock.bin'])
        self.assertEqual(corpus['005-BIOS.ROM']['issue_title'], 'Parsing fails')
        self.assertEqual(corpus['005-BIOS.ROM']['class_'], 'firmware')
        self.assertEqual(corpus['463-crash.dat']['class_'], 'crash-regression')
        self.assertEqual(corpus['source-12-dock.bin']['project'], 'Some source')
        self.assertEqual(corpus['source-12-dock.bin']['project_issue_title'], 'Dock')
        # A download site has no issue list: issue 0 and no title
        self.assertEqual(corpus['factory-0-laptop.cap']['project'], 'Vendor BIOS downloads')
        self.assertIsNone(corpus['factory-0-laptop.cap'].get('project_issue_title'))
        # Numbers of some sources run to six digits
        self.assertEqual(corpus['posts-121067-board-dump.bin']['project_issue'], 121067)
        image = os.path.join(self.root, 'images', '005-BIOS.ROM')
        self.assertEqual(os.stat(image).st_ino,
                         os.stat(os.path.join(self.root, 'extracted/005-bios.zip/BIOS.ROM')).st_ino)

    def test_each_file_of_a_source_that_is_left_out_is_named_with_the_reason(self):
        manifest = os.path.join(self.root, 'meta', 'manifest_test.json')
        with open(manifest) as f:
            data = json.load(f)
        # Bytes that no text has, as text files are left out without a word
        for name, content, hints, magic in (('source-15-weak.bin', b'\x01\xF1' * 0x1800, ['bpdt?'], None),
                                            ('source-17-nothing.bin', b'\x02\xF2' * 0x400, [], None),
                                            ('source-16-tool.bin', IFD + b'7', ['ifd'], 'pe')):
            path = 'downloads/projects/' + name
            data['entries'].append(leaf(self.root, path, content, name, hints, magic=magic))
        write_json(manifest, data)
        r = subprocess.run([sys.executable, '-I', os.path.join(SCRIPTS, 'curate.py'), self.root, manifest],
                           capture_output=True, text=True, cwd=self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual([l for l in r.stdout.splitlines() if l.startswith('left out: ')],
                         ['left out: downloads/projects/source-15-weak.bin (no firmware signature)',
                          'left out: downloads/projects/source-17-nothing.bin (no firmware signature)',
                          'left out: downloads/projects/source-16-tool.bin (a Windows program)'])

    def test_an_archive_leaf_is_not_an_image(self):
        # A cabinet's stored data holds firmware signatures, but its bytes are not an image
        manifest = os.path.join(self.root, 'meta', 'manifest_test.json')
        with open(manifest) as f:
            data = json.load(f)
        data['entries'].append(leaf(self.root, 'downloads/projects/source-13-firmware.cab', b'MSCF' + IFD,
                                    'source-13-firmware.cab', ['ifd'], magic='cab'))
        data['entries'].append(leaf(self.root, 'downloads/projects/source-14-firmware.bin', IFD + b'6',
                                    'source-14-firmware.bin', ['ifd']))
        write_json(manifest, data)
        r = subprocess.run([sys.executable, '-I', os.path.join(SCRIPTS, 'curate.py'), self.root, manifest],
                           capture_output=True, text=True, cwd=self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(os.path.join(self.root, 'corpus.json')) as f:
            names = {c['name'] for c in json.load(f)}
        self.assertIn('source-14-firmware.bin', names)
        self.assertNotIn('source-13-firmware.cab', names)
        self.assertIn('source-13-firmware.cab', r.stdout)

    def test_an_origin_with_a_tag_but_no_number_stops_before_naming(self):
        # It would get a local collection's name, and corpus names never change
        manifest = os.path.join(self.root, 'meta', 'manifest_test.json')
        with open(manifest) as f:
            data = json.load(f)
        data['entries'].append(leaf(self.root, 'downloads/projects/posts-1234567-board.bin', IFD + b'5',
                                    'posts-1234567-board.bin', ['ifd']))
        write_json(manifest, data)
        r = subprocess.run([sys.executable, '-I', os.path.join(SCRIPTS, 'curate.py'), self.root, manifest],
                           capture_output=True, text=True, cwd=self.root)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('posts-1234567-board.bin', r.stderr)
        self.assertFalse(os.path.exists(os.path.join(self.root, 'images')))


if __name__ == '__main__':
    unittest.main()
