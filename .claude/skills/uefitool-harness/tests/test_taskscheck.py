"""Tests of taskscheck.py. Run: harness.py selftest"""
import os
import struct
import sys
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import make_crafted  # noqa: E402
import taskscheck  # noqa: E402
from taskscheck import Run  # noqa: E402

FIRST, SECOND = '11111111-0000-0000-0000-000000000001', '11111111-0000-0000-0000-000000000002'


def item(path, kind, name='', **fields):
    type_, _, subtype = kind.partition('/')
    out = dict(path=path, type=type_, subtype=subtype, name=name, offset=0, base=None, header=0, body=0, tail=0,
               uncompressed=None, compressed=0, records=[], info=[], messages=[])
    out.update(fields)
    return out


class Tree:
    """What a firmware image is for the tasks: its items and their bytes"""
    image = b''

    def __init__(self, items, data=()):
        self.items, self.data = items, dict(data)

    def body(self, wanted):
        return self.data[wanted['path']]

    whole = body


def drivers():
    """Two drivers with the same GUID in packed data, one that has to stay in place, and one in the image"""
    image = b'MZ' + bytes(range(64)) + b'\0' * 64
    items = [item('0', 'Volume/FFSv2')]
    data = {}
    for n, (guid, packed, records) in enumerate(((FIRST, 1, []), (FIRST, 1, []), (SECOND, 1, ['pin reason=x']),
                                                 (SECOND, 0, []))):
        path = '0.%d' % n
        items.append(item(path, 'File/DXE driver', guid + ' | Name', body=len(image) + 4, header=24,
                          compressed=packed, records=records))
        items.append(item(path + '.0', 'Section/PE32 image', 'PE32 image section', body=len(image), header=4,
                          compressed=packed))
        file = make_crafted.ffs_file(guid, 7, make_crafted.section(0x10, image))
        data[path], data[path + '.0'] = file, image
    return Tree(items, data)


def update(signature, revision, size=0x400):
    data = bytearray(struct.pack('<IIIIIIIII', 1, revision, 0x20230101, signature, 0, 1, 1, size - 48, size))
    data += b'\x5A' * (size - len(data))
    data[16:20] = struct.pack('<I', -sum(struct.unpack('<%dI' % (size // 4), data)) % 2 ** 32)
    return bytes(data)


class Choices(unittest.TestCase):
    def test_a_name_says_which_one_of_several_it_means(self):
        tree = drivers()
        by_path = {i['path']: i for i in tree.items}
        self.assertEqual(taskscheck.name_of_file(tree.items, by_path['0.1']), FIRST + ' 2/2')
        self.assertEqual(taskscheck.name_of_section(tree.items, by_path['0.0.0'], '10'), FIRST + ' 10 1/2')
        tree.items = tree.items[:3]
        self.assertEqual(taskscheck.name_of_file(tree.items, by_path['0.0']), FIRST)

    def test_a_section_counts_for_the_nearest_file_around_it(self):
        items = [item('0', 'File/Volume image', FIRST), item('0.0', 'Section/PE32 image'),
                 item('0.1', 'File/DXE driver', SECOND), item('0.1.0', 'Section/PE32 image')]
        self.assertEqual(taskscheck.name_of_section(items, items[1], '10'), FIRST + ' 10')
        self.assertEqual(taskscheck.name_of_section(items, items[3], '10'), SECOND + ' 10')

    def test_an_update_gets_another_revision_and_the_right_checksum(self):
        old = update(0x306F2, 0x38)
        tree = Tree([item('0', 'Intel microcode', 'Intel microcode', body=len(old), base=0x100,
                          info=['CPU signature: 000306F2h'])], {'0': old})
        task = taskscheck.microcode_task(tree, 0)
        new = task.files['new.bin']
        self.assertEqual(task.line, 'replace microcode 306F2 new.bin')
        self.assertEqual(sum(struct.unpack('<%dI' % (len(new) // 4), new)) % 2 ** 32, 0)
        self.assertNotEqual(new[4:8], old[4:8])
        self.assertEqual((len(new), new[:4], new[20:]), (len(old), old[:4], old[20:]))
        self.assertEqual(task.wrong(tree), ["the item isn't the new one"])
        self.assertEqual(task.wrong(Tree(tree.items, {'0': new})), [])
        moved = Tree([dict(tree.items[0], base=0x200)], {'0': new})
        self.assertEqual(task.wrong(moved), ['the item moved'])

    def microcode_tree(self, updates, offsets):
        """An image with these updates in a file, and what the parser finds of them"""
        image = make_crafted.volume_with_updates(b''.join(updates).ljust(0x1800, b'\xff'), offsets)
        items, data, base = [], {}, 0x1000
        for n, new in enumerate(updates):
            signature = struct.unpack_from('<I', new, 12)[0]
            items.append(item('0.%d' % n, 'Intel microcode', base=base, info=['CPU signature: %08Xh' % signature]))
            data['0.%d' % n], base = new, base + len(new)
        tree = Tree(items, data)
        tree.image = image
        return tree

    def test_an_update_that_a_fit_names_gets_400h_bytes_more_or_less(self):
        old = [make_crafted.plain_update(0x906EA, 0x800), make_crafted.plain_update(0x906EB, 0x800)]
        tree = self.microcode_tree(old, [0])
        for name, size in (('larger-microcode', 0xC00), ('smaller-microcode', 0x400)):
            for seed in range(3):  # Only the first one is named
                task = taskscheck.TASKS[name](tree, seed)
                new = task.files['new.bin']
                self.assertEqual(task.line, 'replace microcode 906EA new.bin')
                self.assertEqual((len(new), struct.unpack_from('<II', new, 28)), (size, (size - 48, size)))
                self.assertEqual(sum(struct.unpack('<%dI' % (size // 4), new)) % 2 ** 32, 0)
                self.assertEqual(new[48:0x300], old[0][48:0x300])
        self.assertIsNone(taskscheck.TASKS['larger-microcode'](self.microcode_tree(old, []), 0))
        smallest = self.microcode_tree([make_crafted.plain_update(0x906EA, 0x400)], [0])
        self.assertIsNone(taskscheck.TASKS['smaller-microcode'](smallest, 0))

    def test_the_fit_of_the_saved_image_is_read_from_its_bytes(self):
        old = [make_crafted.plain_update(0x906EA, 0x400), make_crafted.plain_update(0x906EB, 0x400)]
        tree = self.microcode_tree(old, [0, 0x400])
        task = taskscheck.TASKS['larger-microcode'](tree, 0)
        new = [task.files['new.bin'], old[1]]
        self.assertEqual(task.wrong(self.microcode_tree(new, [0, 0x800])), [])
        self.assertEqual(len(task.wrong(self.microcode_tree(new, [0, 0x400]))), 1)
        self.assertIn("the item isn't the new one", task.wrong(tree))

    def test_a_driver_in_packed_data_gets_a_larger_image(self):
        tree = drivers()
        task = taskscheck.driver_task(tree, 1)
        self.assertEqual(task.line, 'replace %s 10 2/2 body new.bin' % FIRST)
        self.assertEqual(task.files['new.bin'], tree.data['0.1.0'] + b'\0' * 0x200)
        self.assertEqual(task.wrong(Tree(tree.items, dict(tree.data, **{'0.1.0': task.files['new.bin']}))), [])

    def test_a_raw_section_grows_by_half_and_one_with_an_option_rom_comes_first(self):
        items = [item('0', 'File/Freeform', FIRST), item('0.0', 'Section/Raw', body=16),
                 item('0.1', 'Section/Raw', body=16), item('0.1.0', 'Option ROM')]
        tree = Tree(items, {'0.0': b'1' * 16, '0.1': b'abcdefgh' * 2})
        task = taskscheck.option_rom_task(tree, 0)
        self.assertEqual((task.line, task.files['new.bin']),
                         ('replace %s 19 2/2 body new.bin' % FIRST, b'abcdefgh' * 3))

    def test_a_copy_of_a_driver_has_a_guid_of_its_own_and_a_valid_header(self):
        tree = drivers()
        task = taskscheck.insert_task(tree, 0)
        new = task.files['new.bin']
        self.assertEqual(task.line, 'insert after %s 1/2 new.bin' % FIRST)
        self.assertNotEqual(new[:16], tree.data['0.0'][:16])
        self.assertEqual(new[24:], tree.data['0.0'][24:])
        self.assertEqual((sum(new[:24]) - new[17] - new[23]) % 256, 0)
        self.assertEqual(task.wrong(tree), ['4 files instead of 5', "the new file isn't there once"])

    def test_a_driver_that_has_to_stay_is_not_removed(self):
        tree = drivers()
        lines = {taskscheck.remove_task(tree, n).line for n in range(12)}
        self.assertEqual(lines, {'remove %s 1/2' % FIRST, 'remove %s 2/2' % FIRST, 'remove %s 2/2' % SECOND})
        self.assertEqual(taskscheck.remove_task(tree, 0).wrong(tree), ['4 files instead of 3'])

    def test_files_of_older_phoenix_firmware_are_only_changed_in_their_place(self):
        tree = drivers()
        tree.items[0]['subtype'] = 'Phoenix'
        self.assertIsNone(taskscheck.insert_task(tree, 0))
        self.assertIsNone(taskscheck.remove_task(tree, 0))
        self.assertIsNotNone(taskscheck.driver_task(tree, 0))

    def test_a_file_with_a_name_in_the_place_of_its_guid_has_nothing_a_list_can_name_it_by(self):
        tree = drivers()
        for i in tree.items:
            i['name'] = i['name'].replace(FIRST, '_R01').replace(SECOND, 'KbcService')
        self.assertEqual([make(tree, 0) for make in taskscheck.TASKS.values()], [None] * len(taskscheck.TASKS))

    def test_pad_files_do_not_count(self):
        items = drivers().items
        self.assertEqual(taskscheck.file_count(items + [item('0.9', 'File/Pad')]), taskscheck.file_count(items))

    def test_a_patch_is_for_bytes_that_are_there_once(self):
        tree = drivers()
        task = taskscheck.patch_task(tree, 3)
        guid, kind, patch = task.line.split(' ')
        _, find, write = patch.split(':')
        body = tree.data['0.3.0']
        self.assertEqual((guid, kind, len(find), body.count(bytes.fromhex(find))), (SECOND, '10', 32, 1))
        new = dict(tree.data, **{'0.3.0': body.replace(bytes.fromhex(find), bytes.fromhex(write))})
        self.assertEqual(task.wrong(Tree(tree.items, new)), [])
        self.assertEqual(task.wrong(tree), ["the item isn't the new one"])

    def test_an_image_without_such_an_item_has_no_task(self):
        empty = Tree([item('0', 'Volume/FFSv2')])
        self.assertEqual([make(empty, 0) for make in taskscheck.TASKS.values()], [None] * len(taskscheck.TASKS))


class Findings(unittest.TestCase):
    PLANNED, DONE = Run(0, 'can be saved', '', set()), Run(0, 'Saved', '', {'new.fd', 'new.fd.log'})
    REFUSED = Run(3, '  Refused: Volume 5C60F367 (0.3 at 100h) lacks 20h bytes', 'It is refused', set())

    def findings(self, plan, run):
        return taskscheck.findings(plan, run)

    def test_a_saved_image_and_a_refusal_are_no_findings(self):
        self.assertEqual(self.findings(self.PLANNED, self.DONE), [])
        self.assertEqual(self.findings(self.REFUSED, self.REFUSED), [])
        question = Run(4, 'Question broken-hash: It breaks', 'open', set())
        self.assertEqual(self.findings(question, self.DONE), [])

    def test_everything_else_is_one(self):
        crash = Run(-11, '', '', set())
        self.assertEqual(self.findings(crash, crash), ['ends with -11: '])
        wrong_list = Run(2, '', 'Line 2: 3 items fit\n', set())
        self.assertEqual(self.findings(wrong_list, wrong_list), ['ends with 2: Line 2: 3 items fit'])
        self.assertEqual(self.findings(self.PLANNED, self.REFUSED), ['the plan ends with 0, and the run with 3'])
        question = Run(4, 'Question recovery: It changes', 'open', set())
        self.assertEqual(self.findings(question, self.REFUSED), ['the plan ends with 4, and the run with 3'])
        no_question = Run(4, 'nothing', 'open', set())
        self.assertEqual(self.findings(no_question, self.DONE), ['the plan ends with 4 without a question'])

    def test_a_refusal_says_why(self):
        silent = self.REFUSED._replace(out='What they lead to')
        self.assertEqual(self.findings(silent, silent), ['is refused without a reason'])

    def test_files_are_there_after_a_good_run_only(self):
        self.assertEqual(self.findings(self.PLANNED, self.DONE._replace(files={'new.fd'})),
                         ['new.fd.log is missing'])
        self.assertEqual(self.findings(self.REFUSED, self.REFUSED._replace(files={'new.fd'})),
                         ['new.fd is left over'])
        self.assertEqual(self.findings(self.PLANNED._replace(files={'x.tmp'}), self.DONE),
                         ['x.tmp is left over by the plan'])

    def test_a_refusal_that_blames_the_program_is_one(self):
        text = 'Refused: X changed\n  Way out: Please report this with the log, as it is a fault of the program'
        blamed = self.REFUSED._replace(out=text)
        self.assertEqual(self.findings(blamed, blamed), ['blames the program: X changed'])

    def test_refusals_count_by_their_words(self):
        text = ('What they lead to\n  Refused: Volume 5C60F367-A505 lacks 20h more bytes\n    In the way: x\n'
                '  Refused: DxeCore needs AmiBoardInfo2 at 1/2\n')
        self.assertEqual(taskscheck.refusals(text), ['Volume * lacks * more bytes', '* needs * at *'])


class Runs(unittest.TestCase):
    def test_images_take_turns_with_the_tasks(self):
        names = list(taskscheck.TASKS)
        self.assertEqual(taskscheck.in_turn(0, 2), names[:2])
        self.assertEqual(taskscheck.in_turn(2, 2), names[4:6])
        self.assertEqual(taskscheck.in_turn(4, 2), names[:2])
        self.assertEqual(taskscheck.in_turn(1, 9), names)

    def test_the_summary_counts_tasks_and_names_every_finding(self):
        results = [('a.bin', [('patch', 0, [], []), ('driver', 3, [], ['It lacks * bytes'])]),
                   ('b.bin', [('patch', 2, ['ends with 2: x'], []), ('driver', 3, [], ['It lacks * bytes'])])]
        lines, count = taskscheck.summary(results)
        self.assertEqual(count, 1)
        self.assertEqual(lines, ['driver             0 done, 2 refused, 0 with findings',
                                 '     2  It lacks * bytes, such as a.bin',
                                 'patch              1 done, 0 refused, 1 with findings',
                                 '  b.bin patch: ends with 2: x'])

    def test_a_task_that_is_refused_in_every_image_is_a_finding(self):
        refused = [('%d.bin' % n, [('patch', 3, [], ['It lacks * bytes'])]) for n in range(30)]
        lines, count = taskscheck.summary(refused)
        self.assertEqual(count, 1)
        self.assertEqual(lines[-1], '  patch: is refused in every image')
        self.assertEqual(taskscheck.summary(refused[1:])[1], 0)
        self.assertEqual(taskscheck.summary(refused + [('b.bin', [('patch', 0, [], [])])])[1], 0)


if __name__ == '__main__':
    unittest.main()
