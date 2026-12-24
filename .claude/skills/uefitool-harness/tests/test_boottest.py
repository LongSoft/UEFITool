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

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import bootcode  # noqa: E402
import boottest  # noqa: E402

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
    WINDOW = '  Step 1, a larger window: '
    PASSING = '  Step 2, files pass those that stay: '
    ORDER = '  Step 3, another order of drivers (by %s): '

    def order_log(self, *ends):
        lines = [self.WINDOW + 'nothing here gains from it', self.PASSING + 'lacks 1000h bytes, 1000h before']
        orders = ('likeness', 'size', 'type and size', 'size, with all settings')
        return '\n'.join(lines + [self.ORDER % name + end for name, end in zip(orders, ends)])

    def test_each_step_lacks_what_its_best_build_lacked(self):
        self.assertEqual(boottest.room_lacking(self.WINDOW + 'fits, 3A0h bytes were lacking'), {0: 0x3A0, 1: 0})
        log = self.order_log('lacks 210h bytes, 1000h before', 'lacks 33h bytes, 210h before',
                             'lacks 1200h bytes, 33h before', 'lacks 40h bytes, 33h before')
        self.assertEqual(boottest.room_lacking(log), {0: 0x1000, 2: 0x1000, 3: 0x33})
        self.assertEqual(boottest.room_lacking(self.order_log('fits, 1000h bytes were lacking')),
                         {0: 0x1000, 2: 0x1000, 3: 0})
        self.assertEqual(boottest.room_lacking('no steps'), {})

    def test_the_room_left_is_enough_for_the_step_and_for_none_before_it(self):
        self.assertEqual(boottest.room_to_leave({0: 0x3A0, 1: 0}, 1), 0)
        self.assertEqual(boottest.room_to_leave({0: 0x1000, 2: 0x1000, 3: 0x33}, 3), 0x38)
        self.assertEqual(boottest.room_to_leave({0: 0x1000, 1: 0x500, 3: 0x4F0}, 3), 0x4F0)

    def test_a_step_that_gains_nothing_cannot_be_tested(self):
        for lacking, step in (({0: 0x1000, 3: 0x1000}, 3), ({0: 0x1000, 1: 0x35, 3: 0x33}, 3), ({0: 0x1000}, 1),
                              ({}, 1)):
            with self.assertRaisesRegex(ValueError, 'step %d' % step):
                boottest.room_to_leave(lacking, step)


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


class Boots(unittest.TestCase):
    """With a program in the place of QEMU"""
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        self.variables = os.path.join(self.dir, 'variables.fd')
        with open(self.variables, 'w') as f:
            f.write('variables')

    def machine(self, body):
        program = os.path.join(self.dir, 'qemu')
        with open(program, 'w') as f:
            f.write('#!%s\nimport sys, time\n' % sys.executable + textwrap.dedent(body))
        os.chmod(program, 0o755)
        return dict(program=program, code='variables.fd', variables='variables.fd', arguments=[])

    def boot(self, body, seconds):
        work = os.path.join(self.dir, 'work')
        return boottest.boot(self.machine(body), 'code.fd', self.variables, work, seconds)

    def test_the_marker_on_the_console_ends_the_wait(self):
        booted, seconds, text = self.boot('''
            console = next(a for a in sys.argv if a.startswith('file:'))[5:]
            with open(console, 'wb') as f:
                f.write(b'\\x1b[2J' + b'UEFITOOL-\\x1b[0mBOOT-OK')
            time.sleep(60)
            ''', 30)
        self.assertTrue(booted)
        self.assertLess(seconds, 30)
        self.assertEqual(text, boottest.MARKER)

    def test_a_machine_that_stops_or_hangs_did_not_boot(self):
        for body in ('sys.exit(1)', 'time.sleep(60)'):
            booted, seconds, text = self.boot(body, 1)
            self.assertFalse(booted)
            self.assertLess(seconds, 30)
            self.assertEqual(text, b'')

    def test_the_folder_has_to_hold_all_files_of_the_firmware(self):
        names = ('variables.fd', 'code.fd')
        program = self.machine('print("/nowhere"); print(%r)' % self.dir)['program']
        self.assertIsNone(boottest.firmware_folder(program, names))
        with open(os.path.join(self.dir, 'code.fd'), 'w') as f:
            f.write('code')
        self.assertEqual(boottest.firmware_folder(program, names), self.dir)
        self.assertIsNone(boottest.firmware_folder(os.path.join(self.dir, 'no-qemu'), names))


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


class Results(unittest.TestCase):
    def test_every_test_of_a_machine_runs_and_one_failure_fails_it(self):
        seen = []

        def test(name, passed):
            seen.append(name)
            return passed
        self.assertFalse(boottest.side_by_side([(test, 'first', False), (test, 'second', True)]))
        self.assertTrue(boottest.side_by_side([(test, 'third', True)]))
        self.assertEqual(sorted(seen), ['first', 'second', 'third'])

    def run_with(self, arm, x64):
        saved = boottest.boot_arm, boottest.boot_x64
        boottest.boot_arm, boottest.boot_x64 = lambda tool, work: arm, lambda tool, work: x64
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out):
                return boottest.run('tool'), out.getvalue()
        finally:
            boottest.boot_arm, boottest.boot_x64 = saved

    def test_one_failure_fails_the_run_and_a_missing_machine_is_named(self):
        self.assertEqual(self.run_with(True, True), (True, ''))
        self.assertFalse(self.run_with(False, True)[0])
        self.assertFalse(self.run_with(True, False)[0])
        passed, out = self.run_with(None, True)
        self.assertTrue(passed)
        self.assertIn('AArch64: skipped', out)


if __name__ == '__main__':
    unittest.main()
