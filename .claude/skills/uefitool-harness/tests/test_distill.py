"""Tests of distill.py, the quick set of corpus images. Run: harness.py selftest"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import distill  # noqa: E402

SNAPSHOT = '''## tree
[0] Image / Intel | Intel image
  offset=0h base=0h compressed=0
  | Flash chips: 1
  | Text: BoardName 1.23
[0.1] File / SEC core | 1BA0062E-C779-4582-8566-336AE8F78F09 | Volume Top File
  record: pin reason=ffs-fixed-attribute
  record: file emptyByte=FFh guid=1BA0062E-C779-4582-8566-336AE8F78F09
[0.3] FIT entry /  | Microcode
  | CPU signature: 000906A3h
## messages
[0.1] parseFileHeader: invalid header checksum 5Ah, should be 3Ch
## security
| Key manifest signature check: passed
| Computed IBB hash (SHA256): 60F53620C5AC585D3E0088DEE4E24CE3E5E7786F841649364F6EDEFD34367BA6
## result
'''


class TreeFeatures(unittest.TestCase):
    def test_numbers_and_guids_are_reduced_and_info_is_kept_by_key(self):
        features = distill.tree_features(SNAPSHOT)
        self.assertIn('item:Image / Intel', features)
        self.assertIn('item:File / SEC core', features)
        self.assertIn('record:pin reason=ffs-fixed-attribute', features)
        self.assertIn('record:file emptyByte=<H> guid=<GUID>', features)
        self.assertIn('info:Flash chips', features)
        self.assertIn('info:Text', features)
        self.assertIn('message:parseFileHeader: invalid header checksum <H>, should be <H>', features)
        self.assertIn('fit:Microcode', features)
        self.assertIn('security:| Key manifest signature check: passed', features)
        # Digests differ in every image
        self.assertIn('security:| Computed IBB hash (SHA256): <X>', features)
        # A name in an info value would make every image unique
        self.assertFalse([f for f in features if 'BoardName' in f])

    def test_a_prefix_keeps_modes_apart(self):
        self.assertIn('bf:item:Image / Intel', distill.tree_features(SNAPSHOT, 'bf:'))


class LcovBranches(unittest.TestCase):
    def test_each_direction_taken_counts(self):
        text = ('SF:/repo/common/ffsparser.cpp\nDA:10,3\nBRDA:10,0,0,3\nBRDA:10,0,1,0\nBRDA:12,0,0,-\n'
                'BRDA:12,0,1,-\nend_of_record\nSF:/repo/common/meparser.cpp\nBRDA:5,0,1,2\nend_of_record\n')
        self.assertEqual(distill.lcov_branches(text, '/repo', 'bf:'),
                         {'bf:common/ffsparser.cpp:10:0:0', 'bf:common/meparser.cpp:5:0:1'})


class ProfileBranches(unittest.TestCase):
    """The tools of LLVM as small scripts. Those of another version refuse the profiles of an older build"""

    def branches(self, merge='', export="printf 'SF:/repo/a.cpp\\nBRDA:1,0,0,2\\n'", is_there=True):
        with tempfile.TemporaryDirectory() as folder:
            tools = []
            for name, commands in (('merge', merge or ': > "$4"'), ('export', export)):
                tools.append(os.path.join(folder, name))
                with open(tools[-1], 'w') as f:
                    f.write('#!/bin/sh\n%s\n' % commands)
                os.chmod(tools[-1], 0o755)
            raw = os.path.join(folder, '00000.profraw')
            if is_there:
                open(raw, 'w').close()
            return distill.profile_branches(*tools, 'binary', raw, [], '/repo')

    def test_a_profile_gives_its_branches(self):
        self.assertEqual(self.branches(), {'a.cpp:1:0:0'})

    def test_a_profile_that_cannot_be_read_is_not_one_without_branches(self):
        self.assertIsNone(self.branches(is_there=False))
        self.assertIsNone(self.branches(merge='exit 1'))
        self.assertIsNone(self.branches(export='exit 1'))


class Cover(unittest.TestCase):
    def test_the_cheapest_images_that_cover_everything(self):
        features = {'big': {1, 2, 3, 4}, 'a': {1, 2}, 'b': {3, 4}, 'c': {5}, 'same': {1}}
        # The big image reaches what a and b do, but costs more than both together
        seconds = {'big': 10.0, 'a': 1.0, 'b': 1.0, 'c': 1.0, 'same': 1.0}
        chosen = distill.cover(features, seconds)
        self.assertEqual(sorted(chosen), ['a', 'b', 'c'])

    def test_a_cheap_image_wins_over_a_slow_one_with_the_same_features(self):
        self.assertEqual(distill.cover({'slow': {1}, 'fast': {1}}, {'slow': 5.0, 'fast': 0.1}), ['fast'])

    def test_nothing_to_cover(self):
        self.assertEqual(distill.cover({'empty': set()}, {}), [])

    def test_masks_number_features_once(self):
        table = distill.Features()
        a, b = table.mask(['f1', 'f2']), table.mask(['f2', 'f3'])
        self.assertEqual(distill.count(a & b), 1)
        self.assertEqual(table.decode(a | b), ['f1', 'f2', 'f3'])
        self.assertEqual(distill.cover({'a': a, 'b': b}, {}), ['a', 'b'])


class Quick(unittest.TestCase):
    def setUp(self):
        self.quick = {'commit': 'abcdef0123', 'images': ['a', 'b'], 'known': ['a', 'b', 'c']}

    def test_a_quick_check_takes_the_set_and_images_added_since(self):
        self.assertEqual(distill.quick_names(self.quick, ['a', 'b', 'c', 'd']), ['a', 'b', 'd'])

    def test_a_new_image_with_a_new_feature_joins_the_quick_set(self):
        table = distill.Features()
        quick_mask = table.mask({'x', 'q'})
        masks = {'new': table.mask({'x', 'y'}), 'covered': table.mask({'x'})}
        decisions = distill.new_features(masks, quick_mask, table)
        self.assertEqual(decisions['new'], ['y'])
        self.assertEqual(decisions['covered'], [])

    def test_images_added_together_are_held_against_the_ones_that_joined_before(self):
        table = distill.Features()
        quick = table.mask({'a'})
        masks = {'small': table.mask({'a', 'b'}), 'large': table.mask({'a', 'b', 'c'}), 'own': table.mask({'d'})}
        self.assertEqual(distill.new_features_in_turn(masks, quick, table),
                         {'small': [], 'large': ['b', 'c'], 'own': ['d']})

    def test_distilling_again_is_advised_past_the_threshold(self):
        self.assertEqual(distill.advice(self.quick, 999, threshold=1000), [])
        reasons = distill.advice(self.quick, 1000, threshold=1000)
        self.assertEqual(len(reasons), 1)
        self.assertIn('1000 lines', reasons[0])

    def test_diff_lines_count_by_item_type_and_info_key(self):
        diff = ('--- a\n+++ b\n-[0.1.2] File / DXE driver | 11111111-2222-3333-4444-555555555555 | NameOne\n'
                '+[0.1.2] File / DXE driver | 11111111-2222-3333-4444-555555555555 | NameTwo\n'
                '+  | Machine type: x86-64\n+[0.3] parseFit: FIT entry #12 not found in the image\n')
        self.assertEqual(distill.diff_shapes(diff),
                         {'-item:File / DXE driver', '+item:File / DXE driver', '+info:Machine type',
                          '+item:' + distill.shape('parseFit: FIT entry #12 not found in the image')})

    def test_a_change_the_quick_set_shows_is_no_miss(self):
        diff = '--- a\n+++ b\n-  record: pin reason=rom-hole\n+  record: pin reason=ffs-fixed-attribute\n'
        self.assertEqual(distill.diff_shapes(diff),
                         {'-record: pin reason=rom-hole', '+record: pin reason=ffs-fixed-attribute'})
        shapes = {'a': {'+record: x=<H>'}, 'c': {'+record: x=<H>'}, 'd': {'+message: new'}}
        # c changes outside the quick set, but in a way a shows; d was added after the distill
        self.assertFalse(distill.note_missed(self.quick, shapes))
        self.assertNotIn('missed', self.quick)

    def test_a_change_no_quick_image_shows_is_remembered(self):
        self.assertTrue(distill.note_missed(self.quick, {'a': {'+item:Volume'}, 'c': {'+message: other'}}))
        self.assertEqual(self.quick['missed'], ['+message: other'])
        self.assertIn('no image of the quick set shows, such as: +message: other',
                      distill.advice(self.quick, 0)[0])

    def test_the_set_is_saved_and_loaded(self):
        corpus = tempfile.mkdtemp()
        try:
            self.assertIsNone(distill.load(corpus))
            distill.save(corpus, self.quick)
            self.assertEqual(distill.load(corpus), self.quick)
        finally:
            shutil.rmtree(corpus)



class ChangedLines(unittest.TestCase):
    # git's empty tree: a diff against it counts every line of the files in the index, and needs no commit
    EMPTY_TREE = '4b825dc642cb6eb9a060e54bf8d69288fbee4904'

    def test_parser_sources_count_in_every_folder_of_common_but_tests_and_other_files_do_not(self):
        repo = tempfile.mkdtemp()
        try:
            files = {'common/ffsparser.cpp': 3, 'common/formats/intel/intel_image.cpp': 2,
                     'common/formats/intel/intel_image_tests.cpp': 5, 'common/compression/tiano.cpp': 1,
                     'tests/unit/image_helpers.cpp': 7, 'README.md': 4}
            for name, lines in files.items():
                path = os.path.join(repo, name)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, 'w') as f:
                    f.write('x\n' * lines)
            subprocess.run(['git', '-C', repo, 'init', '-q'], check=True)
            subprocess.run(['git', '-C', repo, 'add', '-A'], check=True)
            self.assertEqual(distill.changed_lines(repo, self.EMPTY_TREE), 3 + 2 + 1)
        finally:
            shutil.rmtree(repo)


if __name__ == '__main__':
    unittest.main()
