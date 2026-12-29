import copy
import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'scripts'))
import uteftree  # noqa: E402

EXAMPLE = os.path.join(HERE, '..', '..', '..', '..', 'common', 'utef', 'examples', 'tree.utef')


def item(path, at, size, **fields):
    return dict({'kind': 'item', 'path': path, 'type': 'file', 'at': at, 'header': 0, 'body': size,
                 'place': [{'at': at, 'size': size}]}, **fields)


def split_tree():
    """An image of 100 bytes with an item at 20 whose data go on at 60, where another item continues it"""
    joined = [{'at': 20, 'size': 10}]
    return [{'kind': 'start', 'image': {'size': 100}},
            item('0', 0, 100, type='image'),
            item('0.0', 20, 10, inner={'at': 100, 'size': 30}),
            item('0.0.0', 100, 10, place=joined + [{'at': 0, 'size': 10}], image_ranges=[{'at': 20, 'size': 10}]),
            item('0.0.1', 110, 20, place=joined + [{'at': 10, 'size': 20}], image_ranges=[{'at': 60, 'size': 20}]),
            item('0.1', 60, 20, continues={'place': joined, 'type': 'file'}),
            {'kind': 'end', 'exit': 'done', 'exit_code': 0}]


class TreeFaults(unittest.TestCase):
    def changed(self, number, **fields):
        """The faults of the tree with fields of a line changed, or taken away with None"""
        lines = copy.deepcopy(split_tree())
        lines[number].update(fields)
        for name in [name for name, value in fields.items() if value is None]:
            del lines[number][name]
        return uteftree.tree_faults(lines)

    def test_the_example_and_joined_data_are_right(self):
        with open(EXAMPLE, encoding='utf-8') as f:
            self.assertEqual(uteftree.tree_faults([json.loads(line) for line in f]), [])
        self.assertEqual(uteftree.tree_faults(split_tree()), [])

    def test_the_root_is_the_whole_image_with_all_its_parts(self):
        self.assertEqual(self.changed(1, header=16, body=80, tail=4), [])
        self.assertEqual(self.changed(1, header=16), ['0, image: the root is not the whole image',
                                                      '0, image: its place is not where it lies'])

    def test_each_rule_finds_what_breaks_it(self):
        inside = [{'at': 20, 'size': 10}]
        cases = [
            (dict(number=2, inner={'at': 101, 'size': 30}), 'its inner does not follow the one before'),
            (dict(number=3, path='0.0.1'), 'its number does not follow'),
            (dict(number=3, image_ranges=None), 'image_ranges belong to the items in joined data'),
            (dict(number=4, image_ranges=[{'at': 60, 'size': 5}, {'at': 20, 'size': 5}]), 'not in the order of the'),
            (dict(number=4, at=105, place=inside + [{'at': 5, 'size': 20}]), 'does not begin behind the item before'),
            (dict(number=4, body=21, place=inside + [{'at': 10, 'size': 21}]), 'does not lie in its parent'),
            (dict(number=4, place=inside + [{'at': 11, 'size': 20}]), 'its place is not where it lies'),
            (dict(number=5, continues=None), 'not one other item continues it'),
            (dict(number=5, path='1.0'), 'comes before the item it lies in'),
            (dict(number=5, at=20, body=10, place=inside), 'another item has its place and type'),
        ]
        for fields, text in cases:
            with self.subTest(text):
                self.assertIn(text, ' / '.join(self.changed(**fields)))

    def test_two_items_without_bytes_cannot_begin_at_one_offset(self):
        lines = [{'kind': 'start', 'image': {'size': 10}}, item('0', 0, 10, type='image'), item('0.0', 5, 0),
                 item('0.1', 5, 5)]
        self.assertEqual(uteftree.tree_faults(lines), ['0.1, file: does not begin behind the item before it'])

    def test_items_in_data_that_was_not_unpacked_lie_in_its_body(self):
        lines = [{'kind': 'start', 'image': {'size': 10}}, item('0', 0, 10, type='image'),
                 item('0.0', 0, 8, packing='huffman'), item('0.0.0', 2, 6)]
        self.assertEqual(uteftree.tree_faults(lines), [])
        lines[3] = item('0.0.0', 2, 7)
        self.assertEqual(uteftree.tree_faults(lines), ['0.0.0, file: does not lie in its parent'])

    def test_a_tree_without_items_is_none(self):
        self.assertEqual(uteftree.tree_faults([{'kind': 'start', 'image': {'size': 10}}]), ['no items'])


if __name__ == '__main__':
    unittest.main()
