"""Tests of taskscheck.py. Run: harness.py selftest"""
import contextlib
import hashlib
import io
import lzma
import os
import re
import struct
import sys
import unittest
import zlib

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

    def test_an_update_in_a_file_of_coreboot_keeps_its_size(self):
        tree = self.microcode_tree([make_crafted.plain_update(0x906EA, 0x800)], [0])
        for kind, has_task in (('CPD partition/Data', True), ('CBFS file/Microcode', False)):
            inside = Tree([item('0', kind)] + tree.items, dict(tree.data))
            inside.image = tree.image
            for name in ('larger-microcode', 'smaller-microcode'):
                self.assertEqual(taskscheck.TASKS[name](inside, 0) is not None, has_task, (kind, name))

    def test_the_fit_of_the_saved_image_is_read_from_its_bytes(self):
        old = [make_crafted.plain_update(0x906EA, 0x400), make_crafted.plain_update(0x906EB, 0x400)]
        tree = self.microcode_tree(old, [0, 0x400])
        task = taskscheck.TASKS['larger-microcode'](tree, 0)
        new = [task.files['new.bin'], old[1]]
        self.assertEqual(task.wrong(self.microcode_tree(new, [0, 0x800])), [])
        self.assertEqual(len(task.wrong(self.microcode_tree(new, [0, 0x400]))), 1)
        self.assertIn("the item isn't the new one", task.wrong(tree))

    def test_an_update_for_another_processor_comes_behind_one_that_a_fit_names(self):
        old = [make_crafted.plain_update(0x906EA, 0x800), make_crafted.plain_update(0x906EB, 0x800)]
        tree = self.microcode_tree(old, [0])
        for seed, size in ((0, 0x800), (1, 0x400)):  # Every second one is as small as an update can be
            task = taskscheck.TASKS['microcode-insert'](tree, seed)
            new = task.files['new.bin']
            self.assertEqual(task.line, 'insert after microcode 906EA new.bin')
            self.assertEqual((len(new), struct.unpack_from('<I', new, 12)[0]), (size, 0x5A5A5))
            self.assertEqual(sum(struct.unpack('<%dI' % (size // 4), new)) % 2 ** 32, 0)
        self.assertEqual(task.wrong(self.microcode_tree([old[0], new, old[1]], [0, 0x800])), [])
        self.assertEqual(task.wrong(self.microcode_tree([*old, new], [0, 0x1000])),
                         ["the new update isn't behind the old one"])
        self.assertEqual(task.wrong(tree)[0], "the new update isn't there once")
        self.assertIsNone(taskscheck.TASKS['microcode-insert'](self.microcode_tree(old, []), 0))

    def test_an_update_is_removed_if_the_fit_names_another_one(self):
        old = [make_crafted.plain_update(0x906EA, 0x400), make_crafted.plain_update(0x906EB, 0x400)]
        task = taskscheck.TASKS['microcode-remove'](self.microcode_tree(old, [0, 0x400]), 0)
        self.assertEqual(task.line, 'remove microcode 906EA')
        self.assertEqual(task.wrong(self.microcode_tree(old[1:], [0])), [])
        self.assertEqual(task.wrong(self.microcode_tree(old, [0]))[0], 'the update is still there')
        self.assertEqual(task.wrong(self.microcode_tree([], []))[0], '0 updates instead of 1')
        self.assertIsNone(taskscheck.TASKS['microcode-remove'](self.microcode_tree(old, [0]), 0))

    def test_an_update_in_a_container_for_one_gets_none_beside_it(self):
        old = [make_crafted.plain_update(cpu, 0x400) for cpu in (0x906EA, 0x906EB)]
        for kind, is_chosen in (('File/Raw', True), ('CBFS file/Microcode', False), ('CPD partition/Code', False)):
            tree = self.microcode_tree(old, [0, 0x400])
            tree.items.insert(0, item('0', kind))
            for name in ('microcode-insert', 'microcode-remove'):
                with self.subTest(kind=kind, name=name):
                    self.assertEqual(taskscheck.TASKS[name](tree, 0) is not None, is_chosen)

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

    def test_the_hashes_of_the_vendor_do_not_pass_for_raw_data(self):
        hashes = item('0', 'File/Freeform', FIRST + ' | AMI v3 protected ranges hash file')
        tree = Tree([hashes, item('0.0', 'Section/Raw', body=16)], {'0.0': b'1' * 16})
        self.assertIsNone(taskscheck.option_rom_task(tree, 0))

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

    def table_tree(self, result, checksum=None, sections=1):
        """Raw sections with four bytes and an ACPI table, and what the parser says about the checksum"""
        table = bytearray(make_crafted.acpi_table(b'SSDT', b'TABLE_ID', b'aml code'))
        if checksum is not None:
            table[9] = checksum
        items, data = [item('0', 'File/Freeform', FIRST)], {}
        for n in range(sections):
            path = '0.%d' % n
            items += [item(path, 'Section/Raw', header=4, body=4 + len(table)),
                      item(path + '.0', 'ACPI table', offset=8, header=36, body=len(table) - 36,
                           info=['Checksum: %02Xh, %s' % (table[9], result)])]
            data[path] = b'raw ' + bytes(table)
        return Tree(items, data)

    def test_the_checksum_of_a_patched_table_has_to_follow_if_it_was_right(self):
        tree = self.table_tree('valid')
        task = taskscheck.TASKS['table-checksum'](tree, 0)
        old = tree.data['0.0']
        patched = old[:-1] + bytes([old[-1] ^ 0xFF])
        self.assertEqual(task.line, '%s 19 O:%X:%02X' % (FIRST, len(old) - 1, patched[-1]))
        right = bytearray(patched)
        right[4 + 9] = (right[4 + 9] - sum(right[4:])) % 256
        self.assertEqual(task.wrong(Tree(tree.items, {'0.0': bytes(right)})), [])
        self.assertEqual(task.wrong(Tree(tree.items, {'0.0': patched})), ["the item isn't the new one"])

    def test_any_other_checksum_of_a_table_has_to_stay(self):
        for result, checksum in (('invalid', 0x5A), ('not set', 0)):
            tree = self.table_tree(result, checksum)
            task = taskscheck.TASKS['table-checksum'](tree, 0)
            old = tree.data['0.0']
            patched = old[:-1] + bytes([old[-1] ^ 0xFF])
            self.assertEqual(task.wrong(Tree(tree.items, {'0.0': patched})), [])

    def test_one_of_several_tables_is_replaced_with_its_section(self):
        tree = self.table_tree('valid', sections=2)
        task = taskscheck.TASKS['table-checksum'](tree, 1)
        self.assertEqual(task.line, 'replace %s 19 2/2 body new.bin' % FIRST)
        self.assertEqual(task.files['new.bin'][:-1], tree.data['0.1'][:-1])

    def hashed_tree(self, volumes, records=('stored-hash group=%d offset=0h algorithm=Bh form=1', )):
        """Equal volumes with a driver in each, and one item with a hash that stands for all of them"""
        items = []
        volume = make_crafted.volume([make_crafted.ffs_file(FIRST, 7, make_crafted.raw_section(b'code'))])
        holder = item('%d' % volumes, 'Section/Raw', base=volumes * len(volume), body=32)
        for n in range(volumes):
            base = n * len(volume)
            items += [item('%d' % n, 'Volume/FFSv2', base=base, header=0x48, body=len(volume) - 0x48),
                      item('%d.0' % n, 'File/DXE driver', FIRST, base=base + 0x48, header=24, body=8)]
            holder['records'] += ['integrity mechanism=x algorithm=Bh result=valid group=%d range=%Xh+%Xh'
                                  % (n + 1, base, len(volume))] + [r % (n + 1) for r in records]
        tree = Tree(items + [holder])
        tree.image = volume * volumes + hashlib.sha256(volume).digest()
        return tree

    def test_a_driver_under_an_unsigned_hash_is_removed_from_each_volume_the_hash_stands_for(self):
        make = taskscheck.TASKS['unsigned-hash']
        self.assertEqual(make(self.hashed_tree(1), 0).line, 'remove %s' % FIRST)
        tree = self.hashed_tree(2)
        task = make(tree, 0)
        self.assertEqual(task.line, 'remove %s all' % FIRST)
        self.assertEqual(task.wrong(tree), ['2 files instead of 0'])
        self.assertIsNone(make(self.hashed_tree(1, records=()), 0))
        far = self.hashed_tree(1)
        far.items[1]['base'] = 0x100000
        self.assertIsNone(make(far, 0))

    def test_a_driver_is_also_removed_from_one_of_the_volumes_alone(self):
        make = taskscheck.TASKS['one-copy']
        self.assertEqual(make(self.hashed_tree(2), 1).line, 'remove %s 2/2' % FIRST)
        self.assertIsNone(make(self.hashed_tree(1), 0))

    def test_a_flash_descriptor_with_a_hash_is_changed_in_both_copies(self):
        image = bytes(0x2000)
        covers = ['integrity mechanism=descriptor-hash algorithm=Bh result=valid group=1 range=0h+1000h']
        stored = ['stored-hash group=1 offset=320h algorithm=Bh form=2']
        items = [item('0', 'Region/Descriptor', base=0, body=0x4000, records=covers),
                 item('0.0', 'Descriptor/Main', 'Descriptor', base=0, body=0x1000, records=stored),
                 item('0.1', 'Descriptor/Backup', 'Backup 1', base=0x1000, body=0x1000, records=stored)]
        tree = Tree(items)
        tree.image = image
        task = taskscheck.TASKS['unsigned-hash'](tree, 0)
        self.assertEqual(task.line.split('\n'), ['image ' + hashlib.sha256(image).hexdigest(),
                                                 'replace item 0.0 body new.bin', 'replace item 0.1 body new.bin'])
        new = task.files['new.bin']
        self.assertEqual((len(new), len([n for n in range(0x1000) if new[n]])), (0x1000, 1))
        result = Tree(items)
        result.image = new * 2
        self.assertEqual((task.wrong(result), task.wrong(tree)), ([], ["the change isn't in both copies"]))

    def dxe_volume(self, letters, packed=1):
        """A volume with a DXE core and drivers with these letters. A small letter is data, and P the a priori
        file, which lists the driver A"""
        files = {'P': (taskscheck.APRIORI[0], 2, b'A' * 16)}
        items, data = [item('0', 'Volume/FFSv2', compressed=packed)], {}
        for n, letter in enumerate('C' + letters):
            kind = {'C': 5}.get(letter, 7 if letter.isupper() else 2)
            guid, kind, body = files.get(letter, (letter.upper().encode() * 16, kind, letter.encode() * 0x20))
            path = '0.%d' % n
            file = bytearray(guid + bytes(8) + body)
            file[18] = kind
            items.append(item(path, 'File/' + {5: 'DXE core', 7: 'DXE driver', 2: 'Freeform'}[kind], 'name',
                              compressed=packed))
            items.append(item(path + '.0', 'Section/Raw', compressed=packed))
            data[path], data[path + '.0'] = bytes(file), body
        return Tree(items, data)

    def with_foreign(self, tree, letters, task):
        """The result of the task with the files in this order, and N as the new one"""
        after = self.dxe_volume(letters, tree.items[0]['compressed'])
        after.data['0.%d' % (letters.index('N') + 1)] = task.files['new.bin']
        return after

    def test_a_foreign_driver_goes_into_the_volume_with_the_dxe_core(self):
        tree = self.dxe_volume('ABd')
        task = taskscheck.foreign_driver_task(tree, 0)
        self.assertEqual(task.line.split('\n')[1], 'insert into item 0 new.bin')
        self.assertGreater(len(task.files['new.bin']), 0x4000)
        self.assertEqual(task.files, taskscheck.foreign_driver_task(tree, 1).files)
        self.assertEqual(task.wrong(self.with_foreign(tree, 'ABdN', task)), [])
        self.assertEqual(task.wrong(tree), ["the new file isn't there once"])
        lost = self.with_foreign(tree, 'AdN', task)
        self.assertEqual(task.wrong(lost), ["the other files aren't those from before"])
        other = self.with_foreign(tree, 'ABdN', task)
        other.data['0.2'] = other.data['0.2'][:-1] + b'x'
        self.assertEqual(task.wrong(other), ["the other files aren't those from before"])
        # Outside of packed data, code can be linked for its new place
        tree = self.dxe_volume('AB', 0)
        task = taskscheck.foreign_driver_task(tree, 0)
        other = self.with_foreign(tree, 'ABN', task)
        other.data['0.2'] = other.data['0.2'][:-1] + b'x'
        self.assertEqual(task.wrong(other), [])
        self.assertIsNone(taskscheck.foreign_driver_task(drivers(), 0))

    def test_a_foreign_driver_goes_past_volumes_of_older_phoenix_firmware(self):
        tree = self.dxe_volume('AB')
        tree.items[0]['subtype'] = 'Phoenix'
        self.assertIsNone(taskscheck.foreign_driver_task(tree, 0))
        # Another volume with a DXE core can have it
        newer = self.dxe_volume('AB')
        for i in newer.items:
            path = '1' + i['path'][1:]
            if i['path'] in newer.data:
                tree.data[path] = newer.data[i['path']]
            tree.items.append(dict(i, path=path))
        task = taskscheck.foreign_driver_task(tree, 0)
        self.assertEqual(task.line.split('\n')[1], 'insert into item 1 new.bin')

    def test_files_with_one_guid_keep_their_order_when_others_do_not(self):
        tree = self.dxe_volume('ABBE')
        for n, end in (('0.2', b'1'), ('0.3', b'2')):
            tree.data[n] += end
        task = taskscheck.foreign_driver_task(tree, 0)
        after = self.with_foreign(tree, 'BBNAE', task)
        after.data['0.1'] += b'1'
        after.data['0.2'] += b'2'
        self.assertEqual(task.wrong(after), [])
        after.data['0.1'], after.data['0.2'] = after.data['0.2'], after.data['0.1']
        self.assertEqual(task.wrong(after), ['files with one GUID changed places'])

    def test_another_start_order_needs_a_question(self):
        for before, after, asks in (('ABd', 'ABNd', False), ('ABd', 'dNAB', False), ('ABd', 'BANd', True),
                                    ('PABDe', 'PBNDAe', False), ('PABDe', 'PADNBe', True)):
            tree = self.dxe_volume(before)
            task = taskscheck.foreign_driver_task(tree, 0)
            result = self.with_foreign(tree, after, task)
            self.assertEqual(task.has_new_start_order(result), asks, before + ' ' + after)
            question = 'Question start-order: Drivers start in another order'
            wrong = taskscheck.wrong_question(task, result, question)
            self.assertEqual(wrong, [] if asks else ['asks about a start order that is as before'])
            wrong = taskscheck.wrong_question(task, result, 'Question own-file: ')
            self.assertEqual(wrong, ["doesn't ask about the new start order"] if asks else [])
        self.assertEqual(taskscheck.wrong_question(taskscheck.Task('', {}, None), None, ''), [])

    def large_tree(self, letters, size, version='FFSv2', header=4, place=4, inner='FFSv2'):
        """An image of a volume with a file, whose second section has a body of this size: a volume with the DXE
        core, these files and 5000h free bytes"""
        tree = self.dxe_volume(letters)
        for i in tree.items:
            i['path'] = '0.0.1.0' + i['path'][1:]
        tree.items[0]['subtype'] = inner
        around = [item('0', 'Volume/' + version), item('0.0', 'File/Volume image', 'outer'),
                  item('0.0.0', 'Section/Raw', body=8),
                  item('0.0.1', 'Section/Volume image', offset=place, header=header, body=size)]
        free = item('0.0.1.0.%d' % (len(letters) + 1), 'Free space', body=0x5000)
        data = {'0.0.1.0' + path[1:]: content for path, content in tree.data.items()}
        return Tree([*around, *tree.items, free], dict(data, **{'0.0': b'v' * 0x20}))

    def with_large_file(self, letters, task, size, **fields):
        """The result of the task with N as the new file"""
        after = self.large_tree(letters, size, **fields)
        after.data['0.0.1.0.%d' % (letters.index('N') + 1)] = task.files['new.bin']
        return after

    def test_a_volume_just_below_16_mb_gets_a_file_that_makes_it_larger(self):
        tree = self.large_tree('AB', 0xFF0000)
        task = taskscheck.large_volume_task(tree, 0)
        self.assertEqual(task.line.split('\n')[1], 'insert into item 0.0.1.0 new.bin')
        file = task.files['new.bin']
        self.assertEqual(len(file), 0x5000 + 0xFFFC + 0x10000)
        self.assertLess(len(zlib.compress(file)), 0x200)
        self.assertTrue(task.asks_version)
        for text, wrong in (("Volume image section of X gets larger than 16 MB, and FFSv2 can't hold that", 0),
                            ("The image isn't what a flash chip holds, but only holds such an image", 0),
                            ('Volume 5C60F367 lacks 20h bytes', 0), ('File D6A2CB7F would move', 1)):
            self.assertEqual(len(taskscheck.wrong_refusals('large-volume', 'Refused: ' + text)), wrong)
        larger = dict(header=8, place=0, version='FFSv3')
        self.assertEqual(task.wrong(self.with_large_file('ABN', task, 0x1010000, **larger)), [])
        self.assertEqual(task.wrong(tree), ["the new file isn't there once"])
        for fields, wrong in (
                (dict(larger, header=4, place=4), 'the section has a header of 4 bytes'),
                (dict(larger, place=4), 'the volume begins at another place of its file'),
                (dict(larger, version='FFSv2'), 'the volumes are FFSv2 FFSv2, not FFSv3 FFSv2'),
                (dict(larger, inner='FFSv3'), 'the volumes are FFSv3 FFSv3, not FFSv3 FFSv2')):
            self.assertEqual(task.wrong(self.with_large_file('ABN', task, 0x1010000, **fields)), [wrong])
        small = self.with_large_file('ABN', task, 0xFFFFF0, **larger)
        self.assertEqual(task.wrong(small), ['the section is smaller than 16 MB'])
        lost = self.with_large_file('AN', task, 0x1010000, **larger)
        self.assertEqual(task.wrong(lost), ["the other files aren't those from before"])

    def test_only_a_volume_near_the_limit_in_a_short_section_is_made_larger(self):
        self.assertIsNotNone(taskscheck.large_volume_task(self.large_tree('A', 0xEFFFFC), 0))
        self.assertIsNone(taskscheck.large_volume_task(self.large_tree('A', 0xEFFFF0), 0))
        self.assertIsNone(taskscheck.large_volume_task(self.large_tree('A', 0x1000000, header=8), 0))
        self.assertIsNone(taskscheck.large_volume_task(self.dxe_volume('A'), 0))
        self.assertIsNone(taskscheck.large_volume_task(drivers(), 0))

    def test_the_large_volume_can_be_another_one_than_that_of_the_dxe_core(self):
        tree = self.large_tree('AB', 0xFF0000)
        next(i for i in tree.items if i['subtype'] == 'DXE core')['subtype'] = 'DXE driver'
        small = [item('0.1', 'File/Volume image'), item('0.1.0', 'Section/Volume image', header=4, body=0x100000),
                 item('0.1.0.0', 'Volume/FFSv2'), item('0.1.0.0.0', 'File/DXE core')]
        tree.items[1:1] = small
        task = taskscheck.large_volume_task(tree, 0)
        self.assertEqual(task.line.split('\n')[1], 'insert into item 0.0.1.0 new.bin')
        tree.items = [dict(i, subtype='Phoenix') if i['path'] == '0.0.1.0' else i for i in tree.items]
        self.assertIsNone(taskscheck.large_volume_task(tree, 0))

    def test_another_version_needs_a_question_and_nothing_else_does(self):
        question = 'Question volume-version: A volume changes from FFSv2 to FFSv3'
        for version, asks in (('FFSv2', True), ('FFSv3', False)):
            task = taskscheck.large_volume_task(self.large_tree('A', 0xFF0000, version=version), 0)
            wrong = taskscheck.wrong_question(task, None, question)
            self.assertEqual(wrong, [] if asks else ['asks about a new version that no volume needs'])
            wrong = taskscheck.wrong_question(task, None, 'Question own-file: ')
            self.assertEqual(wrong, ["doesn't ask about the new version of a volume"] if asks else [])

    def test_a_larger_window_needs_a_question_and_nothing_else_does(self):
        def tree(*windows):
            sections = [dict(item('0.%d' % n, 'Section/GUID defined'), info=['LZMA dictionary size: %Xh' % window])
                        for n, window in enumerate(windows)]
            return Tree([item('0', 'Volume/FFSv2')] + sections)
        old, question = tree(0x4000, 0x1000000, 0x800000), 'Question larger-window: '
        for windows, asks in (((0x4000, 0x1000000, 0x800000), False), ((0x4000, 0x1000000, 0x1000000), True),
                              ((0x1000000, 0x1000000, 0x1000000), True), ((0x4000, 0x1000000), False)):
            new = tree(*windows)
            self.assertEqual(taskscheck.wrong_window(old, new, question, {}),
                             [] if asks else ['asks about a larger window that no data has'])
            self.assertEqual(taskscheck.wrong_window(old, new, 'Question own-file: ', {}),
                             ["doesn't ask about the larger window of packed data"] if asks else [])

    def test_a_new_file_can_bring_packed_data_with_a_larger_window(self):
        def tree(count):
            packed = dict(item('0', 'Section/GUID defined'), info=[taskscheck.WINDOW_LINE])
            return Tree([packed] * count)

        question = 'Question larger-window: Packed with a larger dictionary'
        files = {'new.bin': b'header' + taskscheck.LARGE_WINDOW_HEADER + b'packed'}
        missing = ["doesn't ask about the larger window of packed data"]
        self.assertEqual(taskscheck.wrong_window(tree(2), tree(3), '', files), [])
        self.assertEqual(taskscheck.wrong_window(tree(2), tree(4), '', files), missing)
        self.assertEqual(taskscheck.wrong_window(tree(2), tree(4), question, files), [])
        self.assertEqual(taskscheck.wrong_window(tree(2), tree(3), '', {'new.bin': b'header'}), missing)

    def binary_tree(self, bodies, stated=0, behind=b'', level=9):
        """An image with a compressed BIOS binary at 100h that has PE32 images with these bodies, and one more in
        another place. The header can state another size of the stream, which can have bytes behind it"""
        items, data = [item('0', 'Image/AMD')], {}
        items.append(item('0.0', 'PSP file/BIOS directory', base=0x100, uncompressed=1))
        for n, body in enumerate((*bodies, b'x' * 0x800)):
            path = '0.0.%d' % n if n < len(bodies) else '0.1'
            items.append(item(path, 'File/PEI module', FIRST))
            items.append(item(path + '.0', 'Section/PE32 image', body=len(body), header=4))
            data[path + '.0'] = body
        stream = zlib.compress(b''.join(bodies), level) + behind
        header = bytearray(0x100)
        struct.pack_into('<I', header, 0x14, stated or len(stream))
        tree = Tree(items, data)
        tree.image = bytes(0x100) + bytes(header) + stream + b'\xff' * 0x100
        return tree

    def test_a_module_in_a_compressed_bios_binary_gets_other_bytes(self):
        bodies = [b'a' * 0x1000, b'b' * 0x3000, b'c' * 0x80]
        tree = self.binary_tree(bodies)
        for seed, number, changed in ((0, 0, 0x100), (2, 1, 0x100), (1, 1, 0x1800), (3, 1, 0x1800)):
            task = taskscheck.TASKS['amd-binary'](tree, seed)
            new, old = task.files['new.bin'], bodies[number]
            self.assertEqual(task.line, 'replace %s 10 %d/4 body new.bin' % (FIRST, number + 1))
            start = (len(old) - changed) // 2
            self.assertEqual((len(new), new[:start], new[start + changed:]),
                             (len(old), old[:start], old[start + changed:]))
            # Noise, which makes the stream longer
            self.assertGreater(len(zlib.compress(new[start:start + changed])), changed)
            changed_bodies = bodies[:number] + [new] + bodies[number + 1:]
            self.assertEqual(task.wrong(self.binary_tree(changed_bodies)), [])
            # A tool that leaves the old bytes
            self.assertEqual(task.wrong(tree), ["the item isn't the new one", "the binary hasn't the new data"])

    def test_the_stream_of_a_compressed_bios_binary_has_the_size_that_its_header_states(self):
        bodies = [b'a' * 0x1000]
        task = taskscheck.TASKS['amd-binary'](self.binary_tree(bodies), 0)
        new = [task.files['new.bin']]
        size = len(zlib.compress(new[0]))
        wrong = ["the stream of the binary hasn't the size that its header states"]
        for stated, behind in ((size - 1, b''), (size + 1, b''), (size + 1, b'\0')):
            self.assertEqual(task.wrong(self.binary_tree(new, stated, behind)), wrong)
        longer = self.binary_tree(new + [b'more'])
        self.assertEqual(task.wrong(longer), ['the data of the binary has another size'])

    def test_a_whole_compressed_bios_binary_is_replaced(self):
        bodies = [bytes(b % 4 for b in hashlib.shake_128(b'').digest(0x4000))]
        tree = self.binary_tree(bodies)
        tree.image = tree.image.replace(b'\0' * 0x14, b'h' * 0x14, 1)
        task = taskscheck.TASKS['new-amd-binary'](tree, 0)
        self.assertEqual(task.line, 'image %s\nreplace item 0.0 new.bin' % hashlib.sha256(tree.image).hexdigest())
        new = task.files['new.bin']
        size = struct.unpack_from('<I', new, 0x14)[0]
        self.assertEqual((new[:0x14], len(new)), (tree.image[0x100:0x114], 0x100 + size))
        self.assertEqual(zlib.decompress(new[0x100:]), bodies[0])
        # The same data in a stream of another size
        self.assertNotEqual(size, len(zlib.compress(bodies[0], 9)))
        result = Tree(tree.items, {})
        result.image = tree.image[:0x100] + new + b'\xff' * 0x80
        self.assertEqual(task.wrong(result), [])
        self.assertEqual(task.wrong(tree), ["the binary isn't the new one"])
        # A binary that was packed as the task does it still gets another stream
        for level in (5, 6):
            tree = self.binary_tree(bodies, level=level)
            new = taskscheck.TASKS['new-amd-binary'](tree, 0).files['new.bin']
            self.assertNotEqual(new, tree.image[0x100:0x100 + len(new)])

    def test_a_compressed_bios_binary_with_more_data_has_to_be_refused(self):
        bodies = [b'abcd' * 0x400]
        tree = self.binary_tree(bodies)
        task = taskscheck.TASKS['new-amd-binary'](tree, 1)
        data = zlib.decompress(task.files['new.bin'][0x100:])
        self.assertEqual(data, b'\xff' * 0x1000 + bodies[0])
        self.assertEqual(task.wrong(tree), ['a binary that unpacks to another size was taken'])

    def coreboot_tree(self, bodies, stream=None):
        """A file system: a file that has these modules in packed data, an empty one, and one that isn't packed"""
        data = b''.join(bodies)
        stream = stream or lzma.compress(data, format=lzma.FORMAT_ALONE)
        image = b''
        for name, body, attributes in ((b'fspm.bin', stream, struct.pack('>4sIII', b'BCZL', 16, 1, len(data))),
                                       (b'config', b'text', b'')):
            first = 24 + 16
            image += struct.pack('>8sIIII', b'LARCHIVE', len(body), 0x60, first if attributes else 0,
                                 first + len(attributes)) + name.ljust(16, b'\0') + attributes + body
            image += b'\xff' * (-len(image) % 64)
            if name == b'fspm.bin':
                room = 0x3000 - len(image)
                image += struct.pack('>8sIIII', b'LARCHIVE', room - 28, 0xFFFFFFFF, 0, 28) + bytes(4)
                image = image.ljust(0x3000, b'\xff')
        items = [item('0', 'Image/Raw'), item('0.0', 'CBFS/', 'CBFS | COREBOOT', base=0),
                 item('0.0.0', 'CBFS file/FSP', 'CBFS file | fspm.bin', base=0, uncompressed=len(data)),
                 item('0.0.1', 'CBFS file/Raw', 'CBFS file | config', base=0x3000)]
        parts = {}
        for n, body in enumerate(bodies):
            items.append(item('0.0.0.%d' % n, 'File/PEI module', FIRST))
            items.append(item('0.0.0.%d.0' % n, 'Section/Raw', body=len(body), header=4))
            parts['0.0.0.%d.0' % n] = body
        tree = Tree(items, parts)
        tree.image = image.ljust(0x4000, b'\xff')
        return tree

    def test_a_module_in_a_packed_coreboot_file_gets_other_bytes(self):
        bodies = [b'a' * 0x1000, b'b' * 0x3000, b'c' * 0x80]
        tree = self.coreboot_tree(bodies)
        for name, seed, number, changed in (('coreboot-module', 0, 0, 0x100), ('coreboot-module', 1, 1, 0x100),
                                            ('coreboot-move', 0, 1, 0x1800)):
            task = taskscheck.TASKS[name](tree, seed)
            new, old = task.files['new.bin'], bodies[number]
            self.assertEqual(task.line, 'replace %s 19 %d/3 body new.bin' % (FIRST, number + 1))
            start = (len(old) - changed) // 2
            self.assertEqual((new[:start], new[start + changed:]), (old[:start], old[start + changed:]))
            self.assertNotEqual(new, old)
            changed_bodies = bodies[:number] + [new] + bodies[number + 1:]
            self.assertEqual(task.wrong(self.coreboot_tree(changed_bodies)), [])
            # A tool that leaves the old bytes
            self.assertEqual(task.wrong(tree), ["the item isn't the new one", "fspm.bin hasn't changed"])

    def test_a_coreboot_file_that_cant_be_unpacked_is_found(self):
        bodies = [b'a' * 0x1000]
        task = taskscheck.TASKS['coreboot-module'](self.coreboot_tree(bodies), 0)
        new = [task.files['new.bin']]
        stream = lzma.compress(new[0], format=lzma.FORMAT_ALONE)[:-0x40]
        self.assertEqual(task.wrong(self.coreboot_tree(new, stream)), ["fspm.bin can't be unpacked"])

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

    def test_a_task_is_only_refused_for_the_reasons_it_can_have(self):
        for task, text, wrong in (
                ('remove', "The image isn't what a flash chip holds, but only holds such an image", 0),
                ('remove', 'Volume 5C60F367 lacks 20h bytes', 1), ('driver', 'Volume 5C60F367 lacks 20h bytes', 0),
                ('driver', "File X can't have another size", 0),
                ('driver', 'Volume header checksum is invalid', 1),
                ('driver', "PSP binary can't hold data of another size", 1),
                ('new-amd-binary', "PSP binary can't hold data of another size", 0),
                ('new-amd-binary', 'BIOS binary lacks 25h bytes', 0),
                ('insert', 'warning IMG-010 at 0h: Volume has room for another executable at base 20h', 0),
                ('foreign-driver', 'warning IMG-010 at 0h: Volume has room for another executable at base 20h', 0),
                ('patch', 'warning IMG-010 at 0h: Volume has room for another executable at base 20h', 1)):
            with self.subTest(task=task, text=text):
                self.assertEqual(len(taskscheck.wrong_refusals(task, 'Refused: ' + text)), wrong)
        broken = self.REFUSED.out + '\nRefused: error 2 at 100h: Volume header checksum is invalid'
        self.assertEqual(taskscheck.wrong_refusals('driver', broken),
                         ['is refused, as error * at * Volume header checksum is invalid'])

    def test_every_expected_refusal_belongs_to_a_task(self):
        self.assertLessEqual(set(taskscheck.REFUSALS), set(taskscheck.TASKS))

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


class Hashes(unittest.TestCase):
    """What every task has to leave right"""
    def check(self, places, expected, text=''):
        """The findings when these bytes of an image with Dell's hashes of two equal volumes are others"""
        records = ['integrity mechanism=x algorithm=4h result=valid group=%d range=%Xh+2000h' % (n + 1, n * 0x2000)
                   for n in range(2)]
        records += ['stored-hash group=%d offset=0h algorithm=4h form=1' % (n + 1) for n in range(2)]
        old, new = Tree([item('0', 'Volume/FFSv2', base=0, body=0x4000)]), Tree([])
        old.image = make_crafted.hashes_of_two_equal_volumes()
        old.items.append(item('1', 'Dell volume hash table entry', base=old.image.index(b'__MHTS__') + 8, body=164,
                              records=records))
        image = bytearray(old.image)
        for place in places:
            image[place] ^= 0xFF
        new.image = bytes(image)
        found = taskscheck.wrong_hashes(old, new, text)
        self.assertEqual([re.sub(r' at [0-9A-F]+h', '', line) for line in found], expected)

    def test_a_hash_that_could_follow_a_change_in_both_volumes_has_to(self):
        wrong = 'the dell hash is wrong now, and nothing asked about it'
        self.check([], [])
        self.check([0x100, 0x2100], ['the dell hash could be calculated anew, and is wrong now'] + [wrong] * 3)

    def test_a_change_in_one_of_them_needs_a_question(self):
        wrong = 'the dell hash is wrong now, and nothing asked about it'
        self.check([0x100], [wrong] * 4)
        self.check([0x100], [], 'Question broken-hash: Hashes')


class Processes(unittest.TestCase):
    def test_where_no_process_can_be_started_one_does_it_all(self):
        # As in the sandbox of an agent, which refuses the semaphores of a pool
        def refused(workers):
            raise PermissionError('no semaphores')
        saved = taskscheck.ProcessPoolExecutor, taskscheck.check_image
        taskscheck.ProcessPoolExecutor, taskscheck.check_image = refused, lambda job: job * 2
        try:
            with contextlib.redirect_stderr(io.StringIO()) as told:
                self.assertEqual(list(taskscheck.check_images([1, 2], 4)), [2, 4])
        finally:
            taskscheck.ProcessPoolExecutor, taskscheck.check_image = saved
        self.assertIn('no semaphores', told.getvalue())


class Runs(unittest.TestCase):
    def test_images_take_turns_with_the_tasks(self):
        names = list(taskscheck.TASKS)
        self.assertEqual(taskscheck.in_turn(0, 2), names[:2])
        self.assertEqual(taskscheck.in_turn(2, 2), names[4:6])
        self.assertEqual(taskscheck.in_turn(len(names), 2), names[:2])
        self.assertEqual(taskscheck.in_turn(1, len(names)), names)

    def test_an_image_is_only_parsed_for_tasks_it_can_have(self):
        hashes, nothing = make_crafted.hashes_of_two_equal_volumes(), b'\xff' * 0x1000
        self.assertTrue(taskscheck.is_worth_it(['unsigned-hash', 'larger-microcode'], hashes))
        self.assertFalse(taskscheck.is_worth_it(['larger-microcode', 'one-copy'], nothing))
        self.assertTrue(taskscheck.is_worth_it(['larger-microcode', 'patch'], nothing))
        self.assertFalse(taskscheck.is_worth_it(['amd-binary'], nothing))
        for cookie in (b'$BHD', b'$BL2'):
            self.assertTrue(taskscheck.is_worth_it(['amd-binary'], b'-' + cookie))
            self.assertTrue(taskscheck.is_worth_it(['new-amd-binary'], b'-' + cookie))
        self.assertFalse(taskscheck.is_worth_it(['new-amd-binary'], nothing))
        for name in ('coreboot-module', 'coreboot-move'):
            self.assertTrue(taskscheck.is_worth_it([name], b'-LARCHIVE'))
            self.assertFalse(taskscheck.is_worth_it([name], nothing))

    def test_the_summary_counts_tasks_and_names_every_finding(self):
        results = [('a.bin', [('patch', 0, [], []), ('driver', 3, [], ['It lacks * bytes'])]),
                   ('b.bin', [('patch', 2, ['ends with 2: x'], []), ('driver', 3, [], ['It lacks * bytes'])])]
        lines, count = taskscheck.summary(results)
        self.assertEqual(count, 1)
        self.assertEqual(lines, ['driver             0 done, 2 refused, 0 with findings',
                                 '     2  It lacks * bytes, such as a.bin',
                                 'patch              1 done, 0 refused, 1 with findings',
                                 '  b.bin patch: ends with 2: x',
                                 "    again: harness.py tasks-check --task patch 'b.bin'"])

    def test_a_task_that_is_refused_in_every_image_is_a_finding(self):
        refused = [('%d.bin' % n, [('patch', 3, [], ['It lacks * bytes'])]) for n in range(30)]
        lines, count = taskscheck.summary(refused)
        self.assertEqual(count, 1)
        self.assertEqual(lines[-1], '  patch: is refused in every image')
        self.assertEqual(taskscheck.summary(refused[1:])[1], 0)
        self.assertEqual(taskscheck.summary(refused + [('b.bin', [('patch', 0, [], [])])])[1], 0)

    def test_a_task_that_no_image_has_is_named(self):
        done = [('a.bin', [('patch', 0, [], []), ('driver', 3, [], ['It lacks * bytes'])]), ('b.bin', [])]
        self.assertEqual(taskscheck.without_images(['patch', 'driver'], done), [])
        self.assertEqual(taskscheck.without_images(['patch', 'one-copy'], done), ['one-copy'])
        self.assertEqual(taskscheck.without_images(['one-copy'], []), ['one-copy'])


if __name__ == '__main__':
    unittest.main()
