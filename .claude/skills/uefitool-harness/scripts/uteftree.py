"""Holds a tree in UTEF, the exchange format in common/utef, against the rules on its items that a schema can't say:
where each item lies, in which order they come, and what joined data have to have."""
import collections
import json
import subprocess

import utefschema


def end_of(item):
    return item['at'] + item['header'] + item['body'] + item.get('tail', 0)


class Tree:
    """Takes the items of a stream one after another, and notes what is wrong about them"""

    def __init__(self, image_size):
        self.image_size, self.next_inner = image_size, image_size
        self.items, self.holders, self.last = {}, {}, {}
        self.joined, self.rests = [], collections.Counter()
        self.places, self.faults = set(), []

    def fault(self, item, text):
        self.faults.append('%s, %s: %s' % (item['path'], item['type'], text))

    def add(self, item):
        path = item['path']
        parent = path.rpartition('.')[0]
        self.items[path] = item
        if parent and parent not in self.items:
            self.fault(item, 'comes before the item it lies in')
            return
        # The item whose own data this one lies in, or None in the bytes of the image
        self.holders[path] = self.holder_below(parent) if parent else None
        self.check_offsets(item, parent)
        self.check_place(item, self.holders[path])
        self.check_inner(item)
        key = json.dumps([item['place'], item['type']])
        if key in self.places:
            self.fault(item, 'another item has its place and type')
        self.places.add(key)
        if 'continues' in item:
            self.rests[json.dumps(item['continues']['place'])] += 1

    def holder_below(self, parent):
        return parent if 'inner' in self.items[parent] else self.holders[parent]

    def check_offsets(self, item, parent):
        if not parent:
            if item['path'] != '0' or item['at'] != 0 or end_of(item) != self.image_size:
                self.fault(item, 'the root is not the whole image')
            return
        above = self.items[parent]
        start, size = above['at'] + above['header'], above['body']
        if 'inner' in above:
            start, size = above['inner']['at'], above['inner']['size']
        elif 'packing' in above:
            self.fault(item, 'lies in packed data that has no inner')
        if item['at'] < start or end_of(item) > start + size:
            self.fault(item, 'does not lie in its parent')
        row, begin, end = self.last.get(parent, (-1, -1, 0))
        if int(item['path'].rpartition('.')[2]) != row + 1:
            self.fault(item, 'its number does not follow')
        if item['at'] < end or item['at'] == begin:
            self.fault(item, 'does not begin behind the item before it')
        self.last[parent] = row + 1, item['at'], end_of(item)

    def check_place(self, item, holder):
        start, wanted = 0, []
        if holder:
            start, wanted = self.items[holder]['inner']['at'], self.items[holder]['place']
        if item['place'] != wanted + [{'at': item['at'] - start, 'size': end_of(item) - item['at']}]:
            self.fault(item, 'its place is not where it lies')
        is_in_joined = bool(holder) and 'packing' not in self.items[holder]
        if is_in_joined != ('image_ranges' in item):
            self.fault(item, 'image_ranges belong to the items in joined data, and to no others')
        ranges = item.get('image_ranges', [])
        if any(a['at'] + a['size'] > b['at'] for a, b in zip(ranges, ranges[1:])):
            self.fault(item, 'its image_ranges are not in the order of the image')

    def check_inner(self, item):
        if 'inner' not in item:
            return
        if item['inner']['at'] != self.next_inner:
            self.fault(item, 'its inner does not follow the one before')
        self.next_inner = item['inner']['at'] + item['inner']['size']
        if 'packing' not in item:
            self.joined.append(item)
            if self.holders[item['path']]:
                self.fault(item, 'joined data in data of another item')

    def finish(self):
        for item in self.joined:
            if self.rests[json.dumps(item['place'])] != 1:
                self.fault(item, 'not one other item continues it')
        if not self.items:
            self.faults.append('no items')
        return self.faults


def tree_faults(lines):
    """What is wrong about the items of a tree, given as the objects of its lines"""
    tree = Tree(lines[0]['image']['size'])
    for line in lines:
        if line['kind'] == 'item':
            tree.add(line)
    return tree.finish()


def check_image(job):
    """(number of items, faults) of the tree that UEFIExtract writes of an image"""
    program, image, schema = job
    printed = subprocess.run([program, image, 'utef'], capture_output=True).stdout.decode('utf-8')
    lines = [json.loads(line) for line in utefschema.lines_of(printed)] if printed.endswith('\n') else []
    if not lines or lines[-1]['kind'] != 'end':
        return 0, ['the stream has no end']
    if any(line['kind'] == 'problem' for line in lines):
        return 0, []  # What can't be opened has no tree
    count = sum(line['kind'] == 'item' for line in lines)
    return count, utefschema.stream_faults(printed, schema) + tree_faults(lines)
