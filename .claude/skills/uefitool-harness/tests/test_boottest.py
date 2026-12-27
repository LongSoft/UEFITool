"""Tests of scripts/boottest.py. Run: python3 tests/test_boottest.py"""
import contextlib
import io
import lzma
import os
import shutil
import sys
import struct
import tempfile
import textwrap
import unittest
from unittest import mock

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import bootcode  # noqa: E402
import bootmachines  # noqa: E402
import boottest  # noqa: E402
import cbfsimage  # noqa: E402
import verifier  # noqa: E402

ITEM = {'path': '0.1', 'base': 4, 'header': 2, 'body': 40, 'tail': 0}


class NewBytes(unittest.TestCase):
    def test_only_the_text_changes_in_the_body(self):
        self.assertEqual(boottest.with_other_text(b'The old text', b'old', b'new'), b'The new text')

    def test_a_text_that_is_not_there_once_is_refused(self):
        for body, new in ((b'', b'new'), (b'old and old', b'new'), (b'The old text', b'newer')):
            with self.assertRaises(ValueError):
                boottest.with_other_text(body, b'old', new)
        for old, new in ((boottest.OLD_TEXT, boottest.NEW_TEXT),
                         (boottest.OLD_PACKED_TEXT, boottest.NEW_PACKED_TEXT)):
            self.assertEqual(len(old), len(new))

    def test_a_text_is_found_in_the_packed_data_that_has_it(self):
        items = [dict(path='0', offset=0, header=0, body=80, tail=0, uncompressed=None),
                 dict(path='0.0', offset=0, header=4, body=30, tail=0, uncompressed=16),
                 dict(path='0.1', offset=34, header=4, body=40, tail=0, uncompressed=16),
                 dict(path='0.1.0', offset=4, header=2, body=6, tail=0, uncompressed=None),
                 dict(path='0.1.1', offset=12, header=2, body=6, tail=0, uncompressed=None)]
        unpacked = {'0.0': b'................', '0.1': b'HH......HH.text.'}
        self.assertEqual(boottest.packed_item_at(items, unpacked, b'text')['path'], '0.1.1')
        with self.assertRaises(ValueError):
            boottest.packed_item_at(items, unpacked, b'other')

    def test_the_text_of_the_shell_is_changed_in_the_form_it_has(self):
        items = [dict(path='0', offset=0, header=0, body=9, tail=0, uncompressed=40),
                 dict(path='0.0', offset=2, header=2, body=36, tail=0, uncompressed=None)]
        for encoding in ('latin-1', 'utf-16-le'):
            data = b'....' + boottest.OLD_PACKED_TEXT.encode(encoding).ljust(36, b'.')
            firmware = boottest.Firmware.__new__(boottest.Firmware)
            firmware.items, firmware.unpacked = items, {'0': data}
            item, old, new = boottest.packed_text(firmware)
            self.assertEqual(item['path'], '0.0')
            self.assertEqual(data.count(old), 1)
            self.assertEqual(new, boottest.NEW_PACKED_TEXT.encode(encoding))
        firmware.unpacked = {'0': b'.' * 40}
        with self.assertRaises(ValueError):
            boottest.packed_text(firmware)

    def test_a_file_gets_another_first_byte_and_nothing_else(self):
        image = bytes(range(50))
        self.assertEqual(boottest.with_other_guid(image, ITEM), b'\xFB' + image[5:46])

    def test_a_file_loses_its_fixed_mark_and_nothing_else(self):
        header = bytearray(range(0x18))
        header[0x13] = 0x47
        cleared = boottest.without_fixed_mark(bytes(header) + b'body')
        self.assertEqual(cleared[0x13], 0x43)
        self.assertEqual(cleared[:0x13] + cleared[0x14:], bytes(header[:0x13] + header[0x14:]) + b'body')

    def test_a_module_grows_by_a_raw_section_behind_its_others(self):
        grown = boottest.grown(b'file with 21 bytes...', 0x10)
        self.assertEqual(grown[:21], b'file with 21 bytes...')
        self.assertEqual(grown[21:28], b'\0\0\0' + b'\x14\0\0\x19')
        self.assertEqual(len(grown), 24 + 4 + 0x10)

    def test_a_module_says_it_has_no_relocations_and_nothing_else_changes(self):
        module = bootcode.pei_module(bootcode.X64)
        flags = 0x18 + 4 + 0x40 + 22  # Behind the headers of the file, the section and the image
        locked = boottest.without_relocations(module)
        self.assertEqual(locked[flags], module[flags] | bootcode.HAS_NO_RELOCATIONS)
        self.assertEqual(locked[:flags] + locked[flags + 1:], module[:flags] + module[flags + 1:])
        self.assertEqual(boottest.without_relocations(locked), locked)

    def test_a_file_without_an_image_cannot_say_so(self):
        for file in (b'', b'no image in here', b'MZ' + b'\0' * 100):
            with self.assertRaises(ValueError):
                boottest.without_relocations(file)

    def test_a_volume_gets_another_version_with_the_right_sum(self):
        header = bytearray(b'z' * 16 + boottest.FFS_V2 + b'\0' * 16 + b'\x48\0' + b'\0' * 22)
        struct.pack_into('<H', header, 0x32, -sum(struct.unpack('<36H', header)) % 0x10000)
        image = b'front' + bytes(header) + b'files'
        volume = {'base': 5}
        changed = boottest.with_version(image, volume, boottest.FFS_V3)
        self.assertEqual(changed[5 + 0x10:5 + 0x20], boottest.FFS_V3)
        self.assertEqual(sum(struct.unpack('<36H', changed[5:5 + 0x48])) % 0x10000, 0)
        same = [n for n in range(len(image)) if image[n] == changed[n]]
        self.assertTrue(set(range(5 + 0x10)) | set(range(5 + 0x34, len(image))) <= set(same))
        self.assertEqual(boottest.with_version(changed, volume, boottest.FFS_V2), image)

    def test_a_file_that_makes_a_volume_too_large_for_a_short_header(self):
        items = [dict(path='0', type='Section', offset=0, header=4, body=0xFF0000, tail=0),
                 dict(path='0.0', type='Volume', offset=4, header=0x48, body=0xFEFFB8, tail=0),
                 dict(path='0.0.0', type='File', offset=0x48, header=0x18, body=0x100, tail=0),
                 dict(path='0.0.1', type='Free space', offset=0x160, header=0, body=0x5000, tail=0)]
        firmware = boottest.Firmware.__new__(boottest.Firmware)
        firmware.items = items
        file = boottest.file_over_limit(firmware, items[1])
        self.assertEqual(len(file), 0x5000 + 0xFFFC + 0x10000)
        self.assertEqual(file[0], boottest.LARGE_FILE_BYTE)
        self.assertEqual(set(file[0x1C:]), {0})

    def test_a_volume_gets_other_files_at_their_places(self):
        volume = b'..XYZ...FG..'
        self.assertEqual(boottest.with_files(volume, {2: b'ABC', 8: b'DE'}), b'..ABC...DE..')
        self.assertEqual(boottest.with_files(volume, {}), volume)


class BootCode(unittest.TestCase):
    def test_the_address_in_the_new_module_leads_to_its_line(self):
        for machine in (bootcode.X64, bootcode.ARM64):
            image = bootcode.pei_module(machine)[0x18 + 4:]
            table = struct.unpack_from('<IIH', image, 2 * bootcode.SECTION_SIZE)
            self.assertEqual(table[:2], (0, 12))
            self.assertEqual(table[2] >> 12, bootcode.RELOCATED_64_BIT)
            address = struct.unpack_from('<Q', image, table[2] & 0xFFF)[0]
            self.assertEqual(image[address:address + len(bootcode.MODULE_LINE)], bootcode.MODULE_LINE)

    def test_a_module_without_relocations_says_so_and_the_driver_loads_anywhere(self):
        for file, stripped in ((bootcode.pei_module(bootcode.X64, has_relocations=False), True),
                               (bootcode.pei_module(bootcode.X64), False), (bootcode.driver(bootcode.X64), False)):
            characteristics = struct.unpack_from('<H', file[0x18 + 4:], 0x40 + 22)[0]
            self.assertEqual(bool(characteristics & bootcode.HAS_NO_RELOCATIONS), stripped)

    def test_the_files_have_their_sizes_and_checksums(self):
        for file in (bootcode.driver(bootcode.ARM64), bootcode.pei_module(bootcode.ARM64)):
            self.assertEqual(int.from_bytes(file[0x14:0x17], 'little'), len(file))
            # The header's sum leaves out the data checksum and the state
            self.assertEqual((sum(file[:0x18]) - file[0x11] - file[0x17]) % 256, 0)
            self.assertEqual((file[0x11], file[0x17]), (0xAA, 0xF8))
            self.assertEqual(file[0x18 + 3], bootcode.PE32_SECTION)

    def test_a_finished_file_has_a_sum_of_its_data_when_it_says_so(self):
        file = bytearray(bootcode.driver(bootcode.X64) + b'more')
        file[0x13] = 0x40
        finished = bootcode.finished(bytes(file))
        self.assertEqual(int.from_bytes(finished[0x14:0x17], 'little'), len(file))
        self.assertEqual((sum(finished[0x18:]) + finished[0x11]) % 256, 0)
        self.assertEqual((sum(finished[:0x18]) - finished[0x11] - finished[0x17]) % 256, 0)
        self.assertEqual(finished[0x18:], bytes(file[0x18:]))


class Modules(unittest.TestCase):
    """Of firmware with a volume of three modules, the last two of which moved"""
    def firmware(self, places, name='PlatformPei', base=None):
        items = [dict(path='0.1', type='Volume', subtype='FFSv2', name='volume', base=base, offset=0)]
        for n, place in enumerate(places):
            items.append(dict(path='0.1.%d' % n, type='File', subtype='PEI module', name='guid | ' + name,
                              base=None, offset=place))
        firmware = boottest.Firmware.__new__(boottest.Firmware)
        firmware.items = items
        return firmware

    def test_those_with_another_offset_moved(self):
        old, new = self.firmware((0x48, 0x100, 0x200)), self.firmware((0x48, 0x180, 0x280))
        self.assertEqual([m['path'] for m in boottest.moved_modules(old, new)], ['0.1.1', '0.1.2'])
        self.assertEqual(boottest.moved_modules(old, old), [])

    def test_only_the_modules_of_the_first_volume_count(self):
        firmware = self.firmware((0x48, 0x100))
        firmware.items.append(dict(path='0.2.0', type='File', subtype='PEI module', name='other', base=None,
                                   offset=0x48))
        volume, modules = boottest.pei_volume(firmware)
        self.assertEqual((volume['path'], [m['path'] for m in modules]), ('0.1', ['0.1.0', '0.1.1']))

    def test_firmware_that_runs_modules_from_memory_must_not_link_the_one_it_needs(self):
        packed, in_flash = self.firmware((0x48,)), self.firmware((0x48,), base=0x1000)
        other = self.firmware((0x48,), name='DxeIpl')
        for firmware, expected in ((packed, True), (in_flash, False), (other, False)):
            volume, modules = boottest.pei_volume(firmware)
            self.assertEqual(boottest.has_to_be_linked_before(volume, modules[0]), expected)


class Room(unittest.TestCase):
    """What the lines of a build's log say about the steps it took for more room"""
    PASSING = '  Step 1, files pass those that stay: '
    ORDER = '  Step 2, another order of drivers (by %s): '
    WINDOW = '  Step 3, a larger window: '

    def order_log(self, *ends):
        lines = [self.PASSING + 'lacks 1000h bytes, 1000h before']
        orders = ('likeness', 'size', 'type and size', 'size, with all settings')
        lines += [self.ORDER % name + end for name, end in zip(orders, ends)]
        return '\n'.join(lines + [self.WINDOW + 'nothing here gains from it'])

    def test_each_step_lacks_what_its_best_build_lacked(self):
        self.assertEqual(boottest.room_lacking(self.WINDOW + 'fits, 3A0h bytes were lacking'), {0: 0x3A0, 3: 0})
        alone = self.WINDOW.replace(':', ' and the old order of drivers:') + 'lacks 50h bytes, 3A0h before\n'
        self.assertEqual(boottest.room_lacking(alone + self.WINDOW + 'lacks 20h bytes, 50h before'),
                         {0: 0x3A0, 3: 0x20})
        log = self.order_log('lacks 210h bytes, 1000h before', 'lacks 33h bytes, 210h before',
                             'lacks 1200h bytes, 33h before', 'lacks 40h bytes, 33h before')
        self.assertEqual(boottest.room_lacking(log), {0: 0x1000, 1: 0x1000, 2: 0x33})
        self.assertEqual(boottest.room_lacking(self.order_log('fits, 1000h bytes were lacking')),
                         {0: 0x1000, 1: 0x1000, 2: 0})
        self.assertEqual(boottest.room_lacking('no steps'), {})

    def test_the_room_left_is_enough_for_the_step_and_for_none_before_it(self):
        self.assertEqual(boottest.room_to_leave({0: 0x3A0, 1: 0}, 1), 0)
        self.assertEqual(boottest.room_to_leave({0: 0x1000, 2: 0x1000, 3: 0x33}, 3), 0x38)
        self.assertEqual(boottest.room_to_leave({0: 0x1000, 1: 0x500, 3: 0x4F0}, 3), 0x4F0)

    def test_a_new_driver_gets_a_size_between_what_the_step_can_take_and_those_before_it(self):
        lacking = {0: 0x30000, 1: 0x30000, 2: 0x2E000, 3: 0x28000}
        self.assertEqual(boottest.size_for_step(lacking, 3, 0x40000), 0x40000 - 0x2B000)
        self.assertEqual(boottest.size_for_step({0: 0x3000, 3: 0}, 3, 0x4000), 0x4000 - 0x1800)
        for few, size in (({0: 0x1000, 3: 0x1000}, 0x4000), ({0: 0x1000, 2: 0x35, 3: 0x35}, 0x4000),
                          ({0: 0x1000}, 0x4000), ({}, 0x4000), (lacking, 0x2B000)):
            with self.assertRaisesRegex(ValueError, 'step 3'):
                boottest.size_for_step(few, 3, size)

    def test_a_step_that_gains_nothing_cannot_be_tested(self):
        for lacking, step in (({0: 0x1000, 3: 0x1000}, 3), ({0: 0x1000, 1: 0x35, 3: 0x33}, 3), ({0: 0x1000}, 1),
                              ({}, 1)):
            with self.assertRaisesRegex(ValueError, 'step %d' % step):
                boottest.room_to_leave(lacking, step)


class Starts(unittest.TestCase):
    """How often an image has to start before a change of it counts as good"""

    def started(self, outcomes, **more):
        """The verdict, the lines printed, and how often the image with the driver was started, whose starts end
        like this: whether it boots, and whether the driver runs"""
        images = mock.Mock()
        images.run_builder.return_value = mock.Mock(returncode=0, stdout='the words', stderr='')
        ends = [(True, 1.0, b'')] + [(booted, 2.0, bootcode.DRIVER_LINE if runs else b'')
                                     for booted, runs in outcomes]
        images.boot.side_effect = ends
        out = io.StringIO()
        with mock.patch.object(boottest, 'packed_volume', return_value=[dict(path='0.1')]), \
                mock.patch.object(boottest, 'room_lacking', return_value={boottest.ORDER_STEP: 0}), \
                mock.patch.object(boottest, 'REPORTED', []), contextlib.redirect_stdout(out):
            good = boottest.boot_step(images, 'a machine', mock.Mock(path='prepared'), boottest.ORDER_STEP, [],
                                      'the words', **more)
        return good, out.getvalue(), images.boot.call_count - 1

    def test_an_image_starts_once_unless_more_starts_are_asked_for(self):
        self.assertEqual(self.started([(True, True)] * 5)[::2], (True, 1))
        good, out, count = self.started([(True, True)] * 5, starts=4)
        self.assertEqual((good, count), (True, 4))
        self.assertEqual(len(out.splitlines()), 1)
        self.assertIn('(8.0 s)', out)  # Of all starts

    def test_one_start_that_fails_is_a_failure_and_ends_the_test(self):
        for bad in ((False, False), (False, True), (True, False)):
            good, out, count = self.started([(True, True), (True, True), bad, (True, True)], starts=4)
            self.assertEqual((good, count), (False, 3))
            self.assertIn('start 3 of 4', out)
            self.assertIn('FAILED', out)


class Preparations(unittest.TestCase):
    def test_a_section_gets_a_stream_with_another_window_that_holds_the_same_data(self):
        section = b'\0\0\0\x02' + bytes(range(16)) + b'\x18\0\x01\0' + b'old stream'
        data = b'data ' * 1000
        new = boottest.packed_anew(section, data, 0x10000)
        self.assertEqual(int.from_bytes(new[:3], 'little'), len(new))
        self.assertEqual(new[3:0x18], section[3:0x18])
        self.assertEqual(new[0x18:0x1D], b'\x5A' + (0x10000).to_bytes(4, 'little'))  # Without bits of context
        self.assertEqual(new[0x1D:0x25], len(data).to_bytes(8, 'little'))
        self.assertEqual(lzma.decompress(new[0x18:], format=lzma.FORMAT_ALONE), data)

    def test_drivers_change_places_but_not_the_files_that_firmware_looks_up_first(self):
        items = [dict(path='0.1', type='Volume', subtype='FFSv2', name='volume')]
        kinds = ('Freeform', 'DXE core', 'DXE driver', 'Pad', 'Application', 'DXE driver', 'Freeform')
        files = {}
        for n, kind in enumerate(kinds):
            path = '0.1.%d' % n
            files[path] = bytes([n]) * 0x20
            items.append(dict(path=path, type='File', subtype=kind, name=''))
            items.append(dict(path=path + '.0', type='File', subtype='DXE driver', name='of another volume'))
        files['0.1.0'] = boottest.DXE_APRIORI + b'list'
        images = boottest.Firmware.__new__(boottest.Firmware)
        images.items, images.whole = items, lambda item: files[item['path']]
        found = boottest.scattered(images, '0.1')
        self.assertEqual({i['path'] for i in found}, {'0.1.2', '0.1.4', '0.1.5', '0.1.6'})
        self.assertNotEqual(found, sorted(found, key=lambda i: i['path']))
        self.assertEqual(found, boottest.scattered(images, '0.1'))

    def test_a_filler_leaves_the_rest_of_the_free_space(self):
        for free, base, rest in ((0x1000, 0x500, 0), (0x1003, 0x4FD, 0x38), (0x20005, 0x1003B, 0x1000)):
            filler = boottest.filler(dict(base=base, body=free), 0, rest)
            place = base + -base % 8
            self.assertEqual(place + len(filler) + rest, base + free)
            self.assertEqual(int.from_bytes(filler[0x14:0x17], 'little'), len(filler))


class Changes(unittest.TestCase):
    """With a program in the place of the console tool, which writes what it got to the new image"""
    PROGRAM = """
        words = sys.argv[1:]
        with open(words[1]) as f:
            text = f.read()
        for word, code in (('refuse', 3), ('fail', 1)):
            if word in text:
                sys.stderr.write('This is why')
                sys.exit(code)
        with open(words[words.index('-o') + 1], 'w') as f:
            f.write(words[0] + '\\n' + text + ' '.join(words[4:]))
        """

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        program = os.path.join(self.dir, 'builder')
        with open(program, 'w') as f:
            f.write('#!%s\nimport sys\n' % sys.executable + textwrap.dedent(self.PROGRAM))
        os.chmod(program, 0o755)
        self.images = boottest.Images.__new__(boottest.Images)
        self.images.tools, self.images.work = boottest.Tools('snapshot', program), self.dir
        self.images.path, self.images.image = 'image.fd', b'image'

    def test_a_list_names_its_image_and_every_question_is_allowed(self):
        path = self.images.changed('new', ['remove item 0.1'])
        with open(path) as f:
            image, first, second, options = f.read().split('\n')
        self.assertEqual((image, second), ('image.fd', 'remove item 0.1'))
        self.assertEqual(first, 'image 6105d6cc76af400325e94d588ce511be5bfdbb73b437dc51eca43917d7a43e3d')
        self.assertEqual(options.split(' ')[::2], ['--allow'] * len(boottest.RISKS))
        self.assertEqual(options.split(' ')[1::2], list(boottest.RISKS))

    def test_other_options_and_fewer_answers(self):
        self.images.run_builder('new', ['remove item 0.1'], None, ['--log'], risks=['recovery'])
        with open(self.images.image_path('new')) as f:
            self.assertEqual(f.read().split('\n')[-1], '--allow recovery --log')

    def test_an_item_is_replaced_whole_or_only_its_body(self):
        with open(self.images.replaced('new', ITEM, b'bytes', 'body ')) as f:
            self.assertIn('\nreplace item 0.1 body new.bin\n', f.read())
        with open(os.path.join(self.dir, 'new.bin'), 'rb') as f:
            self.assertEqual(f.read(), b'bytes')
        with open(self.images.replaced('new', ITEM, b'bytes')) as f:
            self.assertIn('\nreplace item 0.1 new.bin\n', f.read())

    def test_an_image_that_was_not_saved_stops_the_run_and_says_why(self):
        for line in ('refuse', 'fail'):
            with self.assertRaisesRegex(RuntimeError, 'This is why'):
                self.images.changed('new', [line])

    def test_only_a_refusal_counts_as_one(self):
        self.assertTrue(self.images.is_refused('new', ['refuse']))
        self.assertFalse(self.images.is_refused('new', ['fail']))
        self.assertFalse(self.images.is_refused('new', ['remove item 0.1']))


class Hashes(unittest.TestCase):
    """What the verifier says in the machine, against what UEFIBuilder said before"""
    ASKED = """What they lead to
  Allowed broken-hash: Hashes or signatures that are right won't be any more
    AMI v3 protected range hash covers the change at 200h
  Allowed recovery: The change is on the recovery path
    Dell volume hash is no part of this question
  Note: 1 hash calculated anew: Dell volume hash over 0h to 1000h
"""
    RIGHT = verifier.Verdict('ami-v3', True, 0x100, ((0, 0x20),))
    WRONG = RIGHT._replace(is_right=False)
    OTHER = verifier.Verdict('dell-volume-hash', True, 0x200, ((0, 0x20),))

    def test_nothing_asked_and_all_right(self):
        self.assertEqual(boottest.disagreements([self.RIGHT, self.OTHER], 'Changes\n'), [])

    def test_a_question_for_each_wrong_one(self):
        self.assertEqual(boottest.disagreements([self.WRONG, self.OTHER], self.ASKED), [])
        for old, new in (('broken-hash', 'unverified-hash'), ('Allowed', 'Question')):
            asked = self.ASKED.replace(old, new)
            self.assertEqual(boottest.disagreements([self.WRONG, self.OTHER], asked), [])

    def test_a_wrong_one_without_a_question(self):
        self.assertEqual(boottest.disagreements([self.WRONG, self.OTHER], 'Changes\n'),
                         ['AMI v3 protected range hash is wrong, and UEFIBuilder did not ask about it'])
        broken = self.OTHER._replace(is_right=False)
        self.assertEqual(boottest.disagreements([self.WRONG, broken], self.ASKED),
                         ['Dell volume hash is wrong, and UEFIBuilder did not ask about it'])

    def test_a_question_without_a_wrong_one(self):
        self.assertEqual(boottest.disagreements([self.RIGHT, self.OTHER], self.ASKED),
                         ['UEFIBuilder asked about the AMI v3 protected range hash, which is right'])

    def test_a_question_about_a_hash_that_the_verifier_does_not_see(self):
        self.assertEqual(boottest.disagreements([self.OTHER], self.ASKED),
                         ['UEFIBuilder asked about the AMI v3 protected range hash, which the verifier has not '
                          'found'])

    def test_old_hashes(self):
        old, new = [('ami-v3', b'1'), ('dell-volume-hash', b'2')], [('ami-v3', b'3'), ('dell-volume-hash', b'4')]
        broken = self.OTHER._replace(is_right=False)
        self.assertEqual(boottest.not_noticed([self.WRONG, broken], old, new), [])
        self.assertEqual(len(boottest.not_noticed([self.WRONG, self.OTHER], old, new)), 1)
        self.assertEqual(len(boottest.not_noticed(None, old, new)), 1)

    def test_a_hash_that_the_change_left_alone(self):
        """One of two of a kind can stay as it was, but not all of them"""
        old, new = [('ami-v3', b'1'), ('ami-v3', b'2')], [('ami-v3', b'1'), ('ami-v3', b'3')]
        self.assertEqual(boottest.not_noticed([self.RIGHT, self.WRONG], old, new), [])
        self.assertEqual(len(boottest.not_noticed([self.WRONG, self.WRONG], old, new)), 1)
        self.assertEqual(boottest.not_noticed([self.RIGHT, self.RIGHT], old, old),
                         ['the change left the hashes of ami-v3 as they were'])

    def test_hashes_that_are_missing(self):
        """A verdict that vanishes must not look like nothing wrong"""
        expected = {'ami-v3': 2, 'boot-guard-ibb': 1}
        self.assertEqual(boottest.miscounted([self.RIGHT, self.WRONG], {'ami-v3': 2}), [])
        self.assertEqual(boottest.miscounted([self.RIGHT, self.OTHER], expected),
                         ['the verifier found the AMI v3 protected range hash 1 times instead of 2',
                          'the verifier found the Boot Guard IBB hash 0 times instead of 1',
                          'the verifier found the Dell volume hash 1 times instead of 0'])
        self.assertEqual(boottest.miscounted(None, expected), ['the verifier did not come to its end'])

    def test_new_hashes_that_the_log_does_not_state(self):
        old = [('ami-v3', b'1'), ('ami-v3', b'2'), ('dell-volume-hash', b'3')]
        new = [('ami-v3', b'4'), ('ami-v3', b'5'), ('dell-volume-hash', b'3')]
        line = '  [0.3.2.0] Raw section of a file: AMI v3 protected range hash: calculated anew, 5c8a5816...\n'
        note = '  Note: 9 hashes calculated anew, the first one: Dell volume hash over 1000h to 2000h\n'
        self.assertEqual(boottest.not_stated(note + 2 * line, old, new), [])
        self.assertEqual(boottest.not_stated(note + line, old, new),
                         ['UEFIBuilder stated 1 new AMI v3 protected range hash instead of 2'])
        dell = line.replace('AMI v3 protected range', 'Dell volume')
        self.assertEqual(boottest.not_stated(2 * line + dell, old, new),
                         ['UEFIBuilder stated 1 new Dell volume hash instead of 0'])
        new[2] = ('dell-volume-hash', b'6')
        self.assertEqual(boottest.not_stated(2 * line + 4 * dell, old, new), [])
        self.assertEqual(boottest.not_stated(2 * line + 3 * dell, old, new),
                         ['UEFIBuilder stated 3 new Dell volume hash instead of 4'])

    def test_which_kinds_are_wrong(self):
        """One wrong hash is enough for its kind"""
        found = [self.RIGHT, self.WRONG, self.OTHER]
        self.assertEqual(boottest.unlike(found, {'ami-v3'}), [])
        self.assertEqual(boottest.unlike(found, set()), ['the AMI v3 protected range hash is wrong'])
        self.assertEqual(boottest.unlike(found, {'ami-v3', 'dell-volume-hash'}),
                         ['the Dell volume hash is still right'])

    def test_a_verifier_that_broke_off(self):
        self.assertEqual(boottest.disagreements(None, 'Changes\n'), ['the verifier did not come to its end'])
        self.assertEqual(boottest.unlike(None, set()), ['the verifier did not come to its end'])


def coreboot_file(name, kind, data, size):
    """A file that takes so many bytes"""
    header = struct.pack('>8sIIII', b'LARCHIVE', len(data), kind, 0, 24 + 24) + name.ljust(24, b'\0')
    return (header + data).ljust(size, b'\xff')


def coreboot_image(place, stream):
    """An image with the payload at one of two places"""
    segments = struct.pack('>4sIIQII', b'CODE', 1, 56, 0, len(stream), 0x1000)
    segments += struct.pack('>4sIIQII', b'ENTR', 0, 0, 0, 0, 0)
    files = [coreboot_file(b'config', 0x50, b'text', 0x400), coreboot_file(b'stage', 0x50, b'text', 0x400)]
    files.insert(place, coreboot_file(b'fallback/payload', 0x20, segments + stream, 0x400))
    return b''.join(files)


class Coreboot(unittest.TestCase):
    """The new driver's line, the end of the start, and whether the payload is where it should be"""
    STREAM = bytes(range(0x80, 0xC0)) * 8

    class Images:
        """The builder puts the payload at this place, and the machine shows this"""
        machine = bootcode.X64

        def __init__(self, folder, place, text):
            self.image = coreboot_image(0, Coreboot.STREAM)
            self.items = [{'path': '0.1.%d' % n, 'subtype': 'DXE driver'} for n in range(2)]
            self.folder, self.place, self.text, self.lines, self.booted = folder, place, text, [], None

        def driver(self, noise_size=0):
            return b'driver' + bytes(noise_size)

        def new_bytes(self, name, content):
            pass

        def saved(self, name, image):
            path = os.path.join(self.folder, name)
            with open(path, 'wb') as f:
                f.write(image)
            return path

        def changed(self, name, lines):
            self.lines += lines
            return self.saved(name, coreboot_image(self.place, Coreboot.STREAM[::-1]))

        def boot(self, name, code, seconds=1):
            with open(code, 'rb') as f:
                self.booted = f.read()
            return bootmachines.NOTHING_TO_BOOT in self.text, 1.0, self.text

    def run_with(self, test, place, text, *arguments):
        """(whether the test passed, the images it used)"""
        folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, folder)
        images = self.Images(folder, place, text)
        with contextlib.redirect_stdout(io.StringIO()):
            return test(images, *arguments), images

    def test_the_driver_has_to_run_from_the_payload_at_the_expected_place(self):
        good = bootcode.DRIVER_LINE + bootmachines.NOTHING_TO_BOOT
        for place, moves, text, expected in (
                (0, False, good, True), (1, True, good, True), (1, False, good, False), (0, True, good, False),
                (0, False, bootcode.DRIVER_LINE, False), (0, False, bootmachines.NOTHING_TO_BOOT, False)):
            passed, images = self.run_with(boottest.boot_payload, place, text, 'coreboot', moves)
            self.assertEqual(passed, expected, (place, moves, text))
            name = 'moved-driver' if moves else 'driver'
            self.assertEqual(images.lines, ['insert into item 0.1 %s.bin' % name])

    def test_a_payload_with_a_wrong_byte_in_its_stream_must_not_start(self):
        for text, expected in ((b'', True), (bootmachines.NOTHING_TO_BOOT, False)):
            passed, images = self.run_with(boottest.boot_broken_payload, 1, text, 'coreboot')
            self.assertEqual(passed, expected)
            right = coreboot_image(1, self.STREAM[::-1])
            wrong = [n for n, (a, b) in enumerate(zip(images.booted, right)) if a != b]
            self.assertEqual(len(wrong), 1)
            start = right.index(self.STREAM[::-1])
            self.assertTrue(start < wrong[0] < start + len(self.STREAM))


class Lz4Payload(unittest.TestCase):
    """The same payload packed with LZ4, in the place of the largest empty file"""
    DATA = b'code' + bytes(0x3000) + b'more code' + b'\xff' * 0x2000
    SMALL, LARGE = 0x100, 0x1000

    def test_a_frame_with_repeats_unpacks_to_the_same_data(self):
        for data in (b'', b'a', bytes(11), bytes(12), bytes(13), bytes(24), bytes(25), bytes(26), self.DATA,
                     *(b'x' * text + bytes(run) + b'the end of it' for text in (0, 13, 14, 15, 269, 270)
                       for run in (12, 18, 19, 20, 274, 275, 530)), bytes(boottest.LZ4_BLOCK + 20)):
            frame = boottest.lz4_of_repeats(data)
            self.assertEqual(cbfsimage.unlz4(frame), data)
        self.assertLess(len(boottest.lz4_of_repeats(self.DATA)), 0x100)

    def image(self, method, stream, *empty_sizes):
        """A file, the payload with a packed segment and one that isn't, empty files, and the last file"""
        first, plain = 3 * struct.calcsize(cbfsimage.SEGMENT), b'plain data'
        payload = struct.pack(cbfsimage.SEGMENT, b'CODE', method, first, 0x1000, len(stream), 0x8000)
        payload += struct.pack(cbfsimage.SEGMENT, b'DATA', 0, first + len(stream), 0x9000, len(plain), 0x10)
        payload += struct.pack(cbfsimage.SEGMENT, b'ENTR', 0, 0, 0x1234, 0, 0) + stream + plain
        size = -(-(48 + len(payload)) // 64) * 64
        empty = [struct.pack('>8sIIII', b'LARCHIVE', n - 28, 0xFFFFFFFF, 0, 28) + bytes(4) + b'\xff' * (n - 28)
                 for n in empty_sizes]
        return b''.join([b'\xff' * 0x40, coreboot_file(b'config', 0x50, b'text', 0x40),
                         coreboot_file(b'fallback/payload', 0x20, payload, size), *empty,
                         coreboot_file(b'stage', 0x50, b'text', 0x40)])

    def test_the_payload_moves_into_the_largest_empty_file(self):
        for method, stream in ((1, lzma.compress(self.DATA, format=lzma.FORMAT_ALONE)),
                               (2, boottest.lz4_of_repeats(self.DATA)), (0, self.DATA)):
            old = self.image(method, stream, self.SMALL, self.LARGE)
            new = boottest.with_lz4_payload(old)
            (before, ), (after, ) = cbfsimage.file_systems(old), cbfsimage.file_systems(new)
            self.assertEqual((len(new), after.start, after.end), (len(old), before.start, before.end))
            self.assertEqual([f.name for f in after.files], ['config', '', '', 'fallback/payload', '', 'stage'])
            kept = [0, 2, 5]
            self.assertEqual([after.files[n].start for n in kept], [before.files[n].start for n in (0, 2, 4)])
            self.assertEqual(after.files[1].start, before.files[1].start)
            payload = after.files[3]
            self.assertEqual(payload.start, before.files[3].start)
            self.assertEqual(cbfsimage.unpacked(new, payload), ([self.DATA, b'plain data'], []))
            self.assertEqual([s[0] for s in cbfsimage.streams_of(new, payload)], [cbfsimage.LZ4] * 2)
            entries = [struct.unpack_from(cbfsimage.SEGMENT, new, payload.data + n * 28) for n in range(3)]
            self.assertEqual([(e[0], e[3], e[5]) for e in entries],
                             [(b'CODE', 0x1000, 0x8000), (b'DATA', 0x9000, 0x10), (b'ENTR', 0x1234, 0)])
            for n in (1, 2, 4):
                file = after.files[n]
                self.assertIn(file.type, cbfsimage.EMPTY)
                self.assertEqual(new[file.data:file.end].strip(b'\xff'), b'')

    def test_a_wrong_byte_spoils_all_behind_it(self):
        text = bytes(range(256)) * 0x40
        packed = lzma.compress(text, format=lzma.FORMAT_ALONE)
        self.assertEqual(boottest.wrong_place(cbfsimage.LZMA, 0x10000), boottest.BROKEN_BYTE)
        self.assertEqual(boottest.wrong_place(cbfsimage.LZMA, len(packed)), len(packed) // 2)
        frame = bytearray(boottest.lz4_of_repeats(text))
        # In a text it is one wrong byte
        frame[boottest.BROKEN_BYTE] ^= 0xFF
        found = cbfsimage.unlz4(bytes(frame))
        self.assertEqual(len([n for n in range(len(text)) if text[n] != found[n]]), 1)
        frame[boottest.BROKEN_BYTE] ^= 0xFF
        frame[boottest.wrong_place(cbfsimage.LZ4, len(frame))] ^= 0xFF
        self.assertRaises(ValueError, cbfsimage.unlz4, bytes(frame))

    def test_without_room_there_is_no_such_image(self):
        self.assertIsNone(boottest.with_lz4_payload(self.image(0, self.DATA)))
        self.assertIsNone(boottest.with_lz4_payload(self.image(0, self.DATA, 0x80)))

    def test_both_payloads_are_tested(self):
        class Images:
            def __init__(self, tools, machine, work, path=None):
                self.path, self.image = path, path or b'image'

            def saved(self, name, image):
                return image
        for packed, expected in ((None, ['coreboot']), (b'packed', ['coreboot', 'coreboot with LZ4'])):
            out = io.StringIO()
            with mock.patch.multiple(boottest, Images=Images, with_lz4_payload=lambda image, new=packed: new,
                                     side_by_side=lambda tests: tests), \
                    mock.patch.object(bootmachines.COREBOOT, 'firmware', lambda: 'path'), \
                    contextlib.redirect_stdout(out), tempfile.TemporaryDirectory() as work:
                tests = boottest.boot_coreboot('tools', work)
            self.assertEqual(sorted({test[2] for test in tests}), expected)
            self.assertEqual({test[1].path for test in tests if test[2] != 'coreboot'}, {packed} - {None})
            self.assertEqual('LZ4: skipped' in out.getvalue(), packed is None)


class Results(unittest.TestCase):
    def test_every_test_of_a_machine_runs_and_one_failure_fails_it(self):
        seen = []

        def test(name, passed):
            seen.append(name)
            return passed
        self.assertFalse(boottest.side_by_side([(test, 'first', False), (test, 'second', True)]))
        self.assertTrue(boottest.side_by_side([(test, 'third', True)]))
        self.assertEqual(sorted(seen), ['first', 'second', 'third'])

    def test_a_test_that_raises_is_a_failure_with_its_name_and_the_others_go_on(self):
        def boot_large(images, machine):
            raise SystemExit('the image was not saved\nmore of its output')

        def boot_moved(images, machine, count):
            raise ValueError('no room')
        seen, out = [], io.StringIO()
        with contextlib.redirect_stdout(out):
            passed = boottest.side_by_side([(boot_large, None, 'x86-64'), (boot_moved, None, 'AArch64', 1),
                                            (lambda images, machine: seen.append(machine) or True, None, 'other')])
        self.assertFalse(passed)
        self.assertEqual(seen, ['other'])
        self.assertIn('x86-64, large: FAILED, SystemExit: the image was not saved\n', out.getvalue())
        self.assertIn('AArch64, moved: FAILED, ValueError: no room\n', out.getvalue())

    def test_the_folder_of_a_failed_machine_stays_and_is_named(self):
        def raising(tools, work):
            raise ValueError('no firmware volume')
        for test, stays in ((lambda tools, work: True, False), (lambda tools, work: False, True), (raising, True),
                            (lambda tools, work: None, False)):
            folders, out = [], io.StringIO()

            def machine(tools, work, test=test, folders=folders):
                folders.append(work)
                return test(tools, work)
            with contextlib.redirect_stdout(out):
                result = boottest.run_machine('tools', 'AArch64', machine, 'missing')
            with self.subTest(stays=stays, raises=test is raising):
                self.assertEqual(os.path.isdir(folders[0]), stays)
                self.assertEqual(folders[0] in out.getvalue(), stays)
                self.assertEqual(result is False, stays)
                failed = 'AArch64: FAILED, ValueError: no firmware volume' in out.getvalue()
                self.assertEqual(failed, test is raising)
            shutil.rmtree(folders[0], ignore_errors=True)

    @contextlib.contextmanager
    def own_folder(self):
        """Where the folders of failed machines go in a test"""
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(tempfile, 'tempdir', folder):
            yield

    def run_with(self, arm, x64, fusion=True, coreboot=True, elf=True):
        out = io.StringIO()
        results = {'boot_arm': arm, 'boot_x64': x64, 'boot_fusion': fusion, 'boot_coreboot': coreboot,
                   'boot_elf': elf}
        tests = {name: lambda tool, work, result=result: result for name, result in results.items()}
        with mock.patch.multiple(boottest, **tests), contextlib.redirect_stdout(out), self.own_folder():
            return boottest.run('tool'), out.getvalue()

    def test_the_last_line_counts_what_was_reported(self):
        def machine(tools, work):
            results = [boottest.report('first', True, 1, b''), boottest.report('second', False, 1, b''),
                       boottest.side_by_side([(self.fail, None, 'third')])]
            return all(results)
        names = ('boot_arm', 'boot_x64', 'boot_fusion', 'boot_coreboot', 'boot_elf')
        tests = {name: lambda tools, work: None for name in names[1:]}
        for _ in range(2):  # The count of a run begins anew
            out = io.StringIO()
            with mock.patch.multiple(boottest, boot_arm=machine, **tests), contextlib.redirect_stdout(out), \
                    self.own_folder():
                self.assertFalse(boottest.run('tool'))
            self.assertRegex(out.getvalue(),
                             r'\nboot-test: 3 results, 2 failed, left out: x86-64, AArch64 in Fusion, '
                                             r'AArch64 in an ELF file, coreboot\n$')

    def test_one_failure_fails_the_run_and_a_missing_machine_is_named(self):
        self.assertEqual(self.run_with(True, True), (True, 'boot-test: 0 results, 0 failed\n'))
        self.assertFalse(self.run_with(False, True)[0])
        self.assertFalse(self.run_with(True, False)[0])
        self.assertFalse(self.run_with(True, True, False)[0])
        passed, out = self.run_with(None, True)
        self.assertTrue(passed)
        self.assertIn('AArch64: skipped', out)
        self.assertIn('Fusion: skipped', self.run_with(True, True, None)[1])
        self.assertFalse(self.run_with(True, True, True, False)[0])
        passed, out = self.run_with(True, True, True, None)
        self.assertTrue(passed)
        self.assertRegex(out, r'^coreboot: skipped, .*UEFITOOL_COREBOOT_IMAGE.*\n')
        self.assertTrue(out.endswith('boot-test: 0 results, 0 failed, left out: coreboot\n'))
        self.assertFalse(self.run_with(True, True, elf=False)[0])
        self.assertIn('ELF file: skipped', self.run_with(True, True, elf=None)[1])


if __name__ == '__main__':
    unittest.main()
