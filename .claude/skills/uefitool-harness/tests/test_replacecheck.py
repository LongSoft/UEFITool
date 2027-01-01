"""Tests of replacecheck.py: logs of replaced items against the snapshot of the image. Run: harness.py selftest"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import replacecheck  # noqa: E402

# A file summed over a CRC32 section, which holds the raw section that is replaced, and a file beside it with a
# section of the same kind. Sizes: the sections have 1Ch and 4h bytes of header, the files 18h
ITEMS = (
    ('0', 'Image / UEFI', 0, 0, 0x200, (), ()),
    ('0.0', 'Volume / FFSv2', 0, 0x48, 0x1B8, ('Checksum: 1111h, valid',), ()),
    ('0.0.0', 'File / Freeform', 0x48, 0x18, 0x28,
     ('Header checksum: 22h, valid', 'Data checksum: 33h, valid'), ()),
    ('0.0.0.0', 'Section / GUID defined', 0x60, 0x1C, 0xC, ('Checksum: 44444444h, valid',), ()),
    ('0.0.0.0.0', 'Section / Raw', 0x7C, 4, 8, (), ()),
    ('0.0.1', 'File / Raw', 0x88, 0x18, 8, ('Header checksum: 55h, valid', 'Data checksum: AAh, valid'), ()),
    ('0.0.1.0', 'Section / Raw', 0xA0, 4, 4, (), ()),
)
REPLACED = ['[0.0.0.0.0] byte at 87h']
BUILD = ['[0.0.0.0.0] Body replaced',
         '[0.0.0.0] Section checksum: 99999999h, was 44444444h, as [0.0.0.0.0] changed',
         '[0.0.0] File data checksum: 77h, was 33h, as [0.0.0.0.0] changed']
CHANGED = ['59h+1h', '78h+4h', '87h+1h']
DEFAULT = {'replaced': REPLACED, 'build': BUILD, 'changed': CHANGED, 'effects': [], 'items': [], 'wrong tails': [],
           'back': ['[0.0.0.0.0] put back'], 'parsed': ['parse=0'], 'own': ['[0.0.0] own bytes'],
           'result': ['done']}


def tree_of(items):
    tree = ''
    for path, kind, base, header, body, info, records in items:
        unpacked = ' uncompressed=40h:1C45ECFA' if 'packed' in records else ''
        tree += '[%s] %s | item\n  offset=0h base=%Xh compressed=0\n' % (path, kind, base)
        tree += '  header=%Xh:1C4DBA8E body=%Xh:CE24E532 tail=0%s\n' % (header, body, unpacked)
        tree += ''.join('  record: %s\n' % r for r in records if r != 'packed')
        tree += ''.join('  | %s\n' % line for line in info)
    return tree


def snapshot(items=ITEMS, result='parse=0 (Success)', messages=''):
    return '# uefitool_snapshot v1\n## tree\n%s## messages\n%s## result\n%s\n' % (
        tree_of(items), messages, result)


def with_item(path, info=None, records=None, items=ITEMS):
    """The items with other info lines or records in one of them"""
    return tuple(i[:5] + (i[5] if info is None else info, i[6] if records is None else records)
                 if i[0] == path else i for i in items)


def changed_item(path, info=None, records=None):
    """The lines of the log about one item of the changed image"""
    return tree_of(i for i in with_item(path, info, records) if i[0] == path).split('\n')[:-1]


def integrity(start, size, result='valid', group=1, mechanism='ami-v3'):
    return 'integrity mechanism=%s algorithm=Bh result=%s group=%d range=%Xh+%Xh' % (
        mechanism, result, group, start, size)


class Unexplained(unittest.TestCase):
    def check(self, expected, items=ITEMS, image=None, items_=(), **sections):
        """The section of the log with the items of the changed image is items_ here"""
        parts = {name.replace('_', ' '): lines for name, lines in dict(DEFAULT, **sections).items()}
        parts['items'] = items_
        log = '# uefitool_snapshot replace log v1\n' + ''.join(
            '## %s\n%s' % (name, ''.join(l + '\n' for l in lines))
            for name, lines in parts.items() if lines is not None)
        self.assertEqual(replacecheck.unexplained(image or snapshot(items), log), expected)

    def test_a_checksum_that_is_wrong_now_needs_an_effect(self):
        table = ('0.0.2', 'ACPI table / AML', 0xB0, 0x24, 0, ('Checksum: 12h, valid', 'CRC32 checksum: valid'), ())
        after = table[:5] + (('Checksum: 12h, invalid, should be 34h', 'CRC32 checksum: invalid'), ())
        items_ = tree_of([after]).split('\n')[:-1]
        effects = ['wrong-checksum [0.0.2] Checksum of "item": 12h, invalid, should be 34h',
                   'wrong-checksum [0.0.2] CRC32 checksum of "item": invalid']
        self.check([], ITEMS + (table,), items_=items_, effects=effects)
        self.check(['[0.0.2] CRC32 checksum is wrong now, and no effect says so'], ITEMS + (table,), items_=items_,
                   effects=effects[:1])
        self.check(['[0.0.2] CRC32 checksum is not wrong now, but an effect says so',
                    '[0.0.2] Checksum is not wrong now, but an effect says so'], ITEMS + (table,), effects=effects)
        # The message about its item says it, and one that was wrong before is nothing new
        self.check([], ITEMS + (table,), items_=items_, effects=['new-message [0.0.2] error Wrong'])
        self.check([], ITEMS + (after,), items_=items_)
        # Also when the change is in the item that gives it its name
        self.check([], ITEMS + (after,), items_=[items_[0].replace('| item', '| other')] + items_[1:])
        self.check(['[0.0.2] CRC32 checksum is wrong now, and no effect says so'], ITEMS + (table,),
                   items_=[items_[0].replace('| item', '| other')] + items_[1:], effects=effects[:1])

    def check_new_hash(self, expected, more=(), more_after=(), items=ITEMS, **sections):
        """The second file holds the hash of the first one, and its checksum follows a new one"""
        records = (integrity(0x48, 0x40, group=5), 'stored-hash group=5 offset=4h algorithm=4h form=1')
        items = tuple(i[:4] + (0x14,) + i[5:] if i[0] == '0.0.1.0' else i
                      for i in with_item('0.0.1.0', records=records, items=items))
        build = BUILD + ['[0.0.1.0] AMI v3 protected range hash: calculated anew, 01234567..., was 89abcdef..., '
                         'as [0.0.0.0] changed',
                         '[0.0.1] File data checksum: 12h, was AAh, as [0.0.1.0] changed']
        parts = {'build': build, 'changed': CHANGED + ['99h+1h', 'A4h+14h'],
                 'items_': tree_of(i for i in items if i[0] == '0.0.1.0').split('\n')[:-1] + list(more_after)}
        left_out = ['no item of the kind %s was replaced' % i[1] for i in more]
        self.check(expected + left_out, items + more, **dict(parts, **sections))

    def test_a_hash_that_nobody_signed_is_new_after_a_change_under_it(self):
        self.check_new_hash([])
        # It has to be right, and breaks nothing then
        text = 'the ami-v3 hash of [0.0.1.0] is new, %s now, and the effect is %s'
        records = (integrity(0x48, 0x40, 'invalid', 5),)
        self.check_new_hash([text % ('invalid', None)], items_=changed_item('0.0.1.0', records=records))
        self.check_new_hash([text % ('valid', 'breaks-hash')],
                            effects=['breaks-hash [0.0.1.0] group=5 Hash covers the change at 59h'])

    def test_a_signed_hash_over_the_same_bytes_breaks_beside_a_new_one(self):
        other = ('0.0.2', 'Flash map entry / ', 0xC0, 4, 0x14, (),
                 (integrity(0x48, 0x40, group=6), 'stored-hash group=6 offset=4h algorithm=4h form=1'))
        signature = ('0.0.3', 'Signature / ', 0xE0, 4, 4, (), (integrity(0xC0, 0x18, group=7, mechanism='rsa'),))
        effect = 'breaks-hash [0.0.2] group=6 Hash covers the change at 59h'
        wrong = other[:6] + ((integrity(0x48, 0x40, 'invalid', 6),),)
        still_right = ['the ami-v3 hash of [0.0.2] covers a change, and is still valid']
        for after, expected in ((wrong, []), (other, still_right)):
            self.check_new_hash(expected, more=(other, signature), effects=[effect],
                                more_after=tree_of([after, signature]).split('\n')[:-1])

    def test_the_hash_of_a_flash_descriptor_is_new_though_the_descriptor_was_replaced(self):
        region = ('0.1', 'Region / Descriptor', 0x1000, 0, 0x4000, (),
                  ('integrity mechanism=descriptor-hash algorithm=Bh result=valid group=5 range=1000h+1000h',))
        descriptor = ('0.1.0', 'Flash descriptor / Main', 0x1000, 0, 0x1000, (),
                      ('stored-hash group=5 offset=320h algorithm=Bh form=2',))
        hash_line = ('[0.1.0] Flash descriptor hash: calculated anew, 01234567..., was 89abcdef..., '
                     'as [0.1.0] changed')
        parts = {'replaced': REPLACED + ['[0.1.0] byte at 1FFFh'], 'items_': tree_of([region]).split('\n')[:-1],
                 'back': DEFAULT['back'] + ['[0.1.0] put back']}
        build = BUILD + ['[0.1.0] Body replaced']
        items = ITEMS + (region, descriptor)
        self.check([], items, build=build + [hash_line], changed=CHANGED + ['1320h+20h', '1FFFh+1h'], **parts)
        self.check(['[0.1.0] has 0 new hashes, not 1'], items, build=build,
                   changed=CHANGED + ['1FFFh+1h'], **parts)

    def check_table(self, expected, item, line, changed, after=(), back=()):
        """A build with a changed byte at the end of a table, and with it put back"""
        path, last = item[0], item[2] + item[3] + item[4] - 1
        build = BUILD + ['[%s] Body replaced' % path] + (['[%s] %s' % (path, line)] if line else [])
        self.check(expected, ITEMS + (item,), build=build, items_=tree_of(after).split('\n')[:-1],
                   replaced=REPLACED + ['[%s] byte at %Xh' % (path, last)],
                   changed=CHANGED + changed + ['%Xh+1h' % last],
                   back=DEFAULT['back'] + ['[%s] put back' % path] + list(back))

    def test_the_checksum_of_a_table_that_was_right_follows_a_change_in_it(self):
        line = 'Checksum: 11h, was 12h, as [0.0.2] changed'
        for kind, header, place in (('ACPI table / AML', 0x24, 'B9h+1h'), ('Video BIOS table / ', 0x30, 'CAh+1h'),
                                    ('Video BIOS table / ', 0x50, 'EAh+1h')):
            table = ('0.0.2', kind, 0xB0, header, 0x10, ('Checksum: 12h, valid',), ())
            self.check_table([], table, line, [place])
            self.check_table(['[0.0.2] Checksum was not corrected'], table, None, [])
            self.check_table(['changed: BAh+1h'], table, line, [place, 'BAh+1h'])
            for other in ('Checksum: 11h, was 13h, as [0.0.2] changed',
                          'Checksum: 12h, was 12h, as [0.0.2] changed',
                          'Checksum: 11h, was 12h, as [0.0.0.0.0] changed', 'Checksum: 11h, was 12h'):
                self.check_table(['[0.0.2] ' + other], table, other, [place])

    def test_the_checksum_of_a_table_that_was_wrong_stays(self):
        line = 'Checksum: 11h, was 12h, as [0.0.2] changed'
        for info in ('Checksum: 12h, invalid, should be 34h', 'Checksum: 00h, not set, should be 34h'):
            table = ('0.0.2', 'ACPI table / AML', 0xB0, 0x24, 0x10, (info,), ())
            self.check_table([], table, None, [])
            self.check_table(['[0.0.2] ' + line, 'changed: B9h+1h'], table, line, ['B9h+1h'])
            # The change can make it right by chance, and then the byte put back is a change to a right one
            self.check_table([], table, None, [], back=['B9h+1h'])
            self.check_table(['put back: BAh+1h'], table, None, [], back=['BAh+1h'])
        table = ('0.0.2', 'ACPI table / AML', 0xB0, 0x24, 0x10, ('Checksum: 12h, invalid, should be 34h',), ())
        self.check_table(['put back: B9h+1h'], table, None, [], [table], ['B9h+1h'])

    def test_a_hash_that_stays_as_it_was_is_found(self):
        records = (integrity(0x48, 0x40, 'invalid', 5),)
        self.check_new_hash(['[0.0.1.0] has 0 new hashes, not 1',
                             'the ami-v3 hash of [0.0.1.0] is new, invalid now, and the effect is None'],
                            build=BUILD, changed=CHANGED, items_=changed_item('0.0.1.0', records=records))

    def test_a_new_hash_that_nothing_explains_is_found(self):
        line = '[0.0.1.0] Some hash: calculated anew, 01234567..., was 89abcdef..., as [0.0.0.0] changed'
        self.check(['[0.0.1.0] has 1 new hashes, not 0'], build=BUILD + [line])
        # The bytes next to it have to stay
        self.check_new_hash(['changed: A3h+15h'], changed=CHANGED + ['99h+1h', 'A3h+15h'])

    def test_a_change_with_the_fields_over_it_is_explained(self):
        self.check([])

    def test_an_incomplete_log_is_found(self):
        self.check(['the log is incomplete'], result=None)
        self.check(['the log has no section back, parsed'], back=None, parsed=None)

    def test_an_error_of_the_builder_is_found(self):
        self.check(['replace error 5 at [0.0]'], replaced=REPLACED + ['replace error 5 at [0.0]'], changed=None,
                   effects=None, items_=None, back=None, parsed=None)
        self.check(['own error 5 at [0.0.0]'], own=['[0.0.0] own bytes', 'own error 5 at [0.0.0]'])

    def test_bytes_that_change_elsewhere_are_found(self):
        self.check(['changed: 88h+1h'], changed=CHANGED + ['88h+1h'])
        self.check(['changed: 77h+5h'], changed=['59h+1h', '77h+5h', '87h+1h'])
        self.check(['changed: 3 more ranges'], changed=CHANGED + ['3 more ranges'])
        self.check(['changed: size 100h, was 200h'], changed=CHANGED + ['size 100h, was 200h'])

    def test_a_replaced_byte_that_stays_is_found(self):
        self.check(['[0.0.0.0.0] the byte at 87h is the same'], changed=CHANGED[:2])
        self.check(['[0.0.0.0.0] was not replaced'], build=BUILD[1:])

    def test_a_checksum_that_a_change_writes_over_gets_its_right_value(self):
        # The checksum is the last word of the volume and of its version block, whose last byte is replaced
        def check(expected, line, state, changed=('1FCh+3h',)):
            block = ('0.0.2', 'HP version block', 0x1E0, 0, 0x20, ('Checksum: 9ABCDEF0h, ' + state,), ())
            items = ITEMS + (block,)
            build = BUILD + ['[0.0.2] Body replaced'] + [line] * bool(line)
            image = snapshot(items).replace('offset=0h base=1E0h', 'offset=1E0h base=1E0h')
            self.check(expected, image=image, replaced=REPLACED + ['[0.0.2] byte at 1FFh'], build=build,
                       changed=CHANGED + list(changed))
        name = '[0.0] HP version block checksum: '
        right, wrong = 'valid', 'invalid, should be 12345678h'
        for state in (right, wrong):
            line = name + '12345678h, was A5BCDEF0h, as [0.0.2] changed'
            check([], line, state)
            check([line.partition(', as')[0]], line.partition(', as')[0], state)
            # The change can't have left the old value
            line = name + '12345678h, was 9ABCDEF0h, as [0.0.2] changed'
            check([line], line, state)
        # Without a line about the field, the byte has to differ
        check(['[0.0.2] the byte at 1FFh is the same'], '', right, ())

    def test_a_kind_of_item_that_isnt_replaced_is_found(self):
        self.check(['no item of the kind Section / Raw was replaced'], replaced=[], build=[], changed=[], back=[])
        split = with_item('0.0.1', records=('split-item-rest itemBase=48h',), items=ITEMS[:6])
        self.check([], items=split)
        self.check(['no item of the kind File / Raw was replaced'], items=ITEMS[:6])

    def test_only_the_free_space_of_a_volume_with_files_can_stay_as_it_is(self):
        space = (('0.0.2', 'Free space / ', 0xA8, 0, 0x158, (), ()),)
        left_out = ['no item of the kind Free space /  was replaced']
        for version, expected in ((2, []), (0, left_out)):
            volume = with_item('0.0', records=('volume ffsVersion=%d revision=2' % version,))
            self.check(expected, items=volume + space)
        self.check(left_out, items=ITEMS + (('0.1', 'Free space / ', 0x200, 0, 0x10, (), ()),))

    def test_a_range_can_lie_in_places_that_touch(self):
        places = [(0x59, 0x5A), (0x58, 0x59), (0x5B, 0x5C)]
        self.assertTrue(replacecheck.is_inside(0x58, 0x5A, places))
        self.assertFalse(replacecheck.is_inside(0x58, 0x5C, places))
        self.assertFalse(replacecheck.is_inside(0x57, 0x59, places))

    def test_a_field_that_isnt_over_the_change_is_found(self):
        line = '[0.0.1] File data checksum: 12h, was AAh, as [0.0.0.0.0] changed'
        self.check([line], build=BUILD + [line], changed=CHANGED + ['99h+1h'])

    def test_the_checksum_of_hps_version_block_follows_a_change_in_its_volume(self):
        # It is the last word of the volume
        line = '[0.0] HP version block checksum: 12345678h, was 9ABCDEF0h, as [0.0.0.0.0] changed'
        self.check([], build=BUILD + [line], changed=CHANGED + ['1FCh+4h'])
        other = '[0.0] HP version block checksum: 12345678h, was 9ABCDEF0h'
        self.check([other], build=BUILD + [other], changed=CHANGED + ['1FCh+4h'])
        # That of a $HCS block lies in the block
        line = '[0.0] HP $HCS block checksum: 12345678h, was 9ABCDEF0h, as [0.0.0.0.0] changed'
        items = ITEMS + (('0.0.2', 'HP volume block', 0x20, 0, 0x10, ('Checksum: 9ABCDEF0h, valid',), ()),)
        kind = 'no item of the kind HP volume block /  was replaced'
        self.check([kind], items=items, build=BUILD + [line], changed=CHANGED + ['4h+4h'])
        self.check(['changed: 24h+4h', kind], items=items, build=BUILD + [line], changed=CHANGED + ['24h+4h'])

    def test_a_field_that_was_right_has_to_name_the_change(self):
        line = '[0.0.0] File data checksum: 77h, was 33h'
        self.check([line], build=BUILD[:2] + [line])
        self.check([line + ', as [0.0.1] changed'], build=BUILD[:2] + [line + ', as [0.0.1] changed'])

    def test_a_field_that_was_wrong_names_no_change(self):
        items = with_item('0.0.0', info=('Data checksum: 33h, invalid, should be 34h',))
        self.check([], items=items, build=BUILD[:2] + ['[0.0.0] File data checksum: 77h, was 33h'])
        self.check([BUILD[2]], items=items)
        other = '[0.0.0] File data checksum: 77h, was 35h'
        self.check([other], items=items, build=BUILD[:2] + [other])

    def test_a_wrong_field_can_be_right_for_the_changed_bytes(self):
        line = '[0.0.0] File data checksum: 33h is right now, as [0.0.0.0.0] changed'
        self.check([line], build=BUILD[:2] + [line], changed=CHANGED[1:])
        self.check([], build=BUILD[:2] + [line], changed=CHANGED[1:],
                   items=with_item('0.0.0', info=('Data checksum: 33h, invalid, should be 34h',)))

    def test_a_field_that_is_wrong_after_the_change_is_found(self):
        wrong = ('Header checksum: 22h, valid', 'Data checksum: 33h, invalid, should be 77h')
        unexplained = ['[0.0.0] File data checksum: 33h is wrong after the change']
        self.check(unexplained, items_=changed_item('0.0.0', info=wrong))
        # It was wrong before too, and now in another way
        before = with_item('0.0.0', info=('Data checksum: 33h, invalid, should be 34h',))
        build = BUILD[:2]
        self.check(unexplained, items=before, build=build, changed=CHANGED[1:],
                   items_=changed_item('0.0.0', info=wrong))
        self.check([], items=before, build=build, changed=CHANGED[1:],
                   items_=changed_item('0.0.0', info=before[2][5]))
        # An item that wasn't there before has fields of its own
        other = [line.replace('offset=0h', 'offset=8h') for line in changed_item('0.0.0', info=wrong)]
        self.check([], items_=other)

    def test_a_wrong_tail_is_found_by_its_message(self):
        message = '[0.0.0] error FILE-011: Invalid file tail value 1234h'
        unexplained = ['[0.0.0] File tail: 1234h is wrong after the change']
        item = changed_item('0.0.0')
        self.check(unexplained, items_=item, wrong_tails=[message])
        image = snapshot(messages=message + '\n')
        # One that was wrong follows the data checksum
        self.check(unexplained, image=image, items_=item, wrong_tails=[message])
        self.check([], image=image, items_=item, wrong_tails=[message], build=BUILD[:2], changed=CHANGED[1:])

    def test_the_crc32_of_a_volume_has_to_be_there_after_the_change(self):
        items = with_item('0.0', records=('volume hasAppleCrc32=1',))
        self.check([], items=items, items_=changed_item('0.0', records=('volume hasAppleCrc32=1',)))
        self.check(['[0.0] Volume CRC32 is wrong after the change'], items=items,
                   items_=changed_item('0.0', records=('volume hasAppleCrc32=0',)))

    def check_hash(self, expected, before, after, effects, path='0.0.1', **sections):
        """One item with a hash before and after the change"""
        self.check(expected, items=with_item(path, records=before), items_=changed_item(path, records=after),
                   effects=effects, **sections)

    def test_a_hash_over_a_change_has_to_be_named(self):
        effect = '%s [0.0.1] group=1 AMI v3 protected range hash covers the change at %s'
        broken = (integrity(0x80, 8, 'invalid'),)
        for result, kind in (('valid', 'breaks-hash'), ('not-verified', 'may-break-hash')):
            before = (integrity(0x80, 8, result),)
            self.check_hash([], before, broken, [effect % (kind, '87h')])
            found = 'the ami-v3 hash of [0.0.1] has a change, and the effect is '
            self.check_hash([found + 'None '], before, broken, [])
            for wrong in (effect % (kind, '86h'), effect % (kind, '59h'), effect % ('other-hash', '87h'),
                          effect.replace('covers the change at %s', 'is wrong now%.0s') % (kind, '')):
                text = wrong.split(' ', 3)
                self.check_hash([found + text[0] + ' ' + text[3]], before, broken, [wrong])

    def test_the_other_volume_that_a_hash_stands_for_has_to_be_one_of_its_own(self):
        before = (integrity(0x80, 8), integrity(0x180, 8, group=2))
        after = (integrity(0x80, 8, 'invalid'), integrity(0x180, 8, group=2))
        effect = ('breaks-hash [0.0.1] group=1 AMI v3 protected range hash covers the change at 87h. '
                  "It stands for the volume at %s too, which doesn't have this change")
        self.check_hash([], before, after, [effect % '180h'])
        for place in ('80h', '184h'):
            found = 'the ami-v3 hash of [0.0.1] has nothing at %s, and the effect says so' % place
            self.check_hash([found], before, after, [effect % place])

    def test_each_hash_of_an_item_is_compared(self):
        before = (integrity(0x80, 8), integrity(0x84, 4, group=2))
        after = (integrity(0x80, 8, 'invalid'), integrity(0x84, 4, 'invalid', group=2))
        effects = ['breaks-hash [0.0.1] group=%d AMI v3 protected range hash covers the change at 87h' % group
                   for group in (1, 2)]
        self.check_hash([], before, after, effects)
        self.check_hash(['the ami-v3 hash of [0.0.1] has a change, and the effect is None '], before, after,
                        effects[:1])
        self.check_hash([effects[1].replace('=2', '=3').replace('group=3 ', '') + ', and there is no such hash'],
                        before[:1], after[:1], [effects[0], effects[1].replace('=2', '=3')])

    def test_a_hash_over_a_change_that_is_still_valid_covers_less(self):
        before, effects = (integrity(0x80, 8),), [
            'breaks-hash [0.0.1] group=1 AMI v3 protected range hash covers the change at 87h']
        self.check_hash(['the ami-v3 hash of [0.0.1] covers a change, and is still valid'], before, before,
                        effects)
        # A signature that is right for the other copy of the bytes covers that one now
        self.check_hash([], before, (integrity(0x180, 8),), effects)
        # One of the unpacked data can stay right when a byte of the packed data changes
        items = with_item('0.0.0.0.0', records=('packed',), items=with_item('0.0.1', records=before))
        self.check([], items=items, items_=changed_item('0.0.1', records=before), effects=effects)

    def test_a_hash_that_breaks_outside_of_its_ranges_has_its_value_among_the_changes(self):
        before = (integrity(0x100, 8),)
        for after, kind, text in (
                ((integrity(0x100, 8, 'invalid'),), 'breaks-hash', 'is wrong now'),
                ((integrity(0x100, 8, 'not-verified'),), 'may-break-hash', "can't be verified any more"),
                ((), 'breaks-hash', "isn't found any more")):
            effect = '%s [%%s] group=1 AMI v3 protected range hash %s' % (kind, text)
            for path in ('0.0.0.0.0', '0.0.0'):
                self.check_hash([], before, after, [effect % path], path)
                self.check_hash(['the ami-v3 hash of [%s] has the effects [], not [(\'%s\', %r)]' % (
                    path, kind, ' ' + text)], before, after, [], path)
            self.check_hash([effect.replace('group=1 ', '') % '0.0.1' + ', and none of its items changed'],
                            before, after, [effect % '0.0.1'])
            # With other items in the tree, the hash can be gone, but not wrong
            tree = 'other-tree [0.0.0] 1 item differs'
            expected = [effect.replace('group=1 ', '') % '0.0.1' + ', and none of its items changed']
            self.check_hash(expected if 'wrong' in text else [], before, after, [effect % '0.0.1', tree])

    def test_a_hash_that_is_still_valid_isnt_called_broken(self):
        before = (integrity(0x100, 8),)
        self.check_hash(["the ami-v3 hash of [0.0.0] has the effects [('breaks-hash', ' is wrong now')], not []"],
                        before, before, ['breaks-hash [0.0.0] group=1 AMI v3 protected range hash is wrong now'],
                        '0.0.0')
        wrong = (integrity(0x80, 8, 'invalid'),)
        self.check_hash([], wrong, wrong, [])
        effect = 'breaks-hash [0.0.1] %sAMI v3 protected range hash covers the change at 87h'
        self.check_hash([effect % '' + ', and it was wrong before'], wrong, wrong, [effect % 'group=1 '])

    def test_the_bytes_of_a_signature_can_have_room_next_to_it(self):
        own = 'signature-block group=1 range=84h+4h'
        # The parser tells whether a valid one is still right
        self.check_hash([], (integrity(0x100, 8), own), (integrity(0x100, 8), own), [])
        unverified = (integrity(0x100, 8, 'not-verified'), own)
        effect = 'may-break-hash [0.0.1] group=1 AMI v3 protected range hash itself changed at %s'
        self.check_hash([], unverified, unverified, [effect % '87h'])
        self.check_hash(['the ami-v3 hash of [0.0.1] has a change, and the effect is None '], unverified,
                        unverified, [])

    def test_a_hash_without_a_range_may_break_with_any_change(self):
        record = ('integrity mechanism=boot-guard-obb algorithm=Bh result=not-verified group=1 range=unknown',)
        effect = "may-break-hash [0.0.1] group=1 Boot Guard OBB hash doesn't say what it covers"
        self.check_hash([], record, record, [effect])
        self.check_hash(['the boot-guard-obb hash of [0.0.1] names no range, and the effect is None '], record,
                        record, [])

    def test_a_signature_also_breaks_when_its_key_changes(self):
        for name, is_explained in (('PSP file signature', True), ('PSP file hash', False)):
            effect = 'breaks-hash [0.0.1] %%s%s is wrong now' % name
            for key in (True, False):
                before = snapshot(with_item('0.0.1', records=(integrity(0x100, 8),)))
                if key:
                    before = before.replace('Section / Raw | item', 'Section / Raw | AMD public key')
                found = [] if key and is_explained else [effect % '' + ', and none of its items changed']
                self.check(found, image=before, effects=[effect % 'group=1 '],
                           items_=changed_item('0.0.1', records=(integrity(0x100, 8, 'invalid'),)))

    def test_a_key_without_an_item_lies_where_the_security_info_says(self):
        # The replaced byte is at 87h, and the key has 100h bytes
        effect = 'breaks-hash [0.0.1] %sHP signature is wrong now'
        before = snapshot(with_item('0.0.1', records=(integrity(0x180, 8),)))
        for start, is_in_key in ((0x87, True), (0x88, False)):
            image = before.replace('## result', '## security\n| Public key: at base %Xh\n## result' % start)
            found = [] if is_in_key else [effect % '' + ', and none of its items changed']
            self.check(found, image=image, effects=[effect % 'group=1 '],
                       items_=changed_item('0.0.1', records=(integrity(0x180, 8, 'invalid'),)))

    def test_another_item_with_a_hash_of_the_same_bytes_doesnt_stand_for_a_changed_one(self):
        effect = "breaks-hash [0.0.0.0.0] group=1 ME module hash isn't found any more"
        record = (integrity(0x100, 8),)
        before = with_item('0.0.0.0.0', records=record)
        for other in (record, ()):
            self.check([], items=before, items_=changed_item('0.0.1.0', records=other), effects=[effect])
        self.check(["the ami-v3 hash of [0.0.0.0.0] has the effects [], not [('breaks-hash', "
                    '" isn\'t found any more")]'], items=before, items_=changed_item('0.0.1.0', records=record))

    def test_an_unverified_hash_of_a_partition_is_wrong_when_another_one_in_it_is(self):
        # Only a known change in the partition tells the parser that no range it doesn't know matches
        effect = 'may-break-hash [0.0.1.0] %s hash is wrong now'
        wrong = effect % 'ME partition' + ', and none of its items changed'
        for mechanism, path, found in (('me-partition-hash', '0.0.0.0', []), ('me-partition-hash', '0', [wrong]),
                                       ('ami-v3', '0.0.0.0', [wrong])):
            before, after = ITEMS, []
            for item, number, kind, results in (('0.0.1.0', 1, mechanism, ('not-verified', 'invalid')),
                                                (path, 2, 'me-module-hash', ('valid', 'invalid'))):
                old, new = (integrity(0x100 + 8 * number, 8, result, number, kind) for result in results)
                before = with_item(item, records=(old,), items=before)
                after += changed_item(item, records=(new,))
            self.check(found, items=before, items_=after, effects=[
                (effect % 'ME partition').replace('] ', '] group=1 '),
                'breaks-hash [%s] group=2 ME module hash is wrong now' % path])

    def test_a_change_on_a_recovery_path_has_to_be_named(self):
        record = ('recovery-path reason=boot-block',)
        effect = 'recovery-path [0.0.0] Boot block on the recovery path changed at 59h'
        self.check([], items=with_item('0.0.0', records=record), effects=[effect])
        self.check(['[0.0.0] has 0 effects on recovery paths, not 1'], items=with_item('0.0.0', records=record))
        self.check(['[0.0.1] has 1 effects on recovery paths, not 0'], items=with_item('0.0.1', records=record),
                   effects=[effect.replace('0.0.0', '0.0.1')])

    def test_a_wrong_field_that_doesnt_cover_the_change_stays(self):
        items = with_item('0.0.0', info=('Header checksum: 22h, invalid, should be 23h',))
        line = '[0.0.0] File header checksum: 23h, was 22h'
        self.check([line], items=items, build=BUILD + [line], changed=['58h+2h'] + CHANGED[1:])

    def test_bytes_that_dont_come_back_are_found(self):
        self.check(['put back: 59h+1h'], back=['[0.0.0.0.0] put back', '59h+1h'])
        self.check(['put back: 59h+1h'], back=['59h+1h'])

    def test_a_wrong_field_over_the_change_is_right_when_the_bytes_are_back(self):
        items = with_item('0.0.0.0', info=('Checksum: 44444444h, invalid, should be 55555555h',))
        build = [BUILD[0], '[0.0.0.0] Section checksum: 99999999h, was 44444444h', BUILD[2]]
        # The data checksum over it was right for the wrong one
        self.check([], items=items, build=build, back=['[0.0.0.0.0] put back', '59h+1h', '78h+4h'])
        self.check(['put back: 98h+1h'], items=items, build=build, back=['[0.0.0.0.0] put back', '98h+1h'])

    def test_own_bytes_change_only_wrong_fields_of_the_item_and_those_over_them(self):
        self.check(['own bytes: 58h+1h'], own=['[0.0.0] own bytes', '58h+1h'])
        items = with_item('0.0.1', info=('Header checksum: 55h, invalid, should be 56h',))
        self.check([], items=items, own=['[0.0.1] own bytes', '98h+1h', '[0.0.0] own bytes'])
        self.check(['own bytes: 98h+1h'], items=items, own=['[0.0.1] own bytes', '[0.0.0] own bytes', '98h+1h'])

    def check_hash_with_own_bytes(self, expected, own, covered=(0x48, 0x11), more=()):
        """The second file holds a hash of some bytes in front of it, and two headers have a wrong checksum"""
        records = (integrity(*covered, group=5), 'stored-hash group=5 offset=4h algorithm=4h form=1')
        items = with_item('0.0', info=('Checksum: 1111h, invalid, should be 2222h',))
        items = with_item('0.0.0', info=('Header checksum: 22h, invalid, should be 23h',), items=items)
        items = tuple(i[:4] + (0x14,) + i[5:] if i[0] == '0.0.1.0' else i
                      for i in with_item('0.0.1.0', records=records, items=items)) + more
        after = tree_of(i for i in items if i[0] == '0.0.1.0' or i in more).split('\n')[:-1]
        left_out = ['no item of the kind %s was replaced' % i[1] for i in more]
        self.check(left_out + expected, items=items, items_=after, own=own)

    def test_a_hash_over_a_field_that_own_bytes_correct_is_new(self):
        renewed = ['99h+1h', 'A4h+14h']
        unexplained = ['own bytes: ' + line for line in renewed]
        self.check_hash_with_own_bytes([], ['[0.0.0] own bytes', '58h+1h'] + renewed)
        # The header of the file around it stays
        self.check_hash_with_own_bytes(['own bytes: 98h+1h'], ['[0.0.0] own bytes', '58h+1h', '98h+1h'] + renewed)
        # Not without a change under it, and not for the change that another item makes
        self.check_hash_with_own_bytes(unexplained, ['[0.0.0] own bytes'] + renewed)
        self.check_hash_with_own_bytes(unexplained, ['[0.0.0] own bytes', '58h+1h', '[0.0.1] own bytes'] + renewed)

    def test_a_hash_in_the_own_bytes_of_an_item_stays(self):
        self.check_hash_with_own_bytes(['own bytes: 99h+1h', 'own bytes: A4h+14h'],
                                       ['[0.0] own bytes', '32h+2h', '99h+1h', 'A4h+14h'], covered=(0, 0x48))

    def test_a_signed_hash_over_a_field_that_own_bytes_correct_stays(self):
        signature = ('0.0.2', 'Signature / ', 0xE0, 4, 4, (), (integrity(0xA0, 0x18, group=7, mechanism='rsa'),))
        self.check_hash_with_own_bytes(['own bytes: 99h+1h', 'own bytes: A4h+14h'],
                                       ['[0.0.0] own bytes', '58h+1h', '99h+1h', 'A4h+14h'], more=(signature,))

    def test_a_hash_over_a_field_that_is_right_when_the_bytes_are_back_is_new(self):
        items = with_item('0.0.0.0', info=('Checksum: 44444444h, invalid, should be 55555555h',))
        build = [BUILD[0], '[0.0.0.0] Section checksum: 99999999h, was 44444444h', BUILD[2],
                 '[0.0.1.0] AMI v3 protected range hash: calculated anew, 01234567..., was 89abcdef..., '
                 'as [0.0.0.0] changed', '[0.0.1] File data checksum: 12h, was AAh, as [0.0.1.0] changed']
        back = ['[0.0.0.0.0] put back', '59h+1h', '78h+4h', '99h+1h', 'A4h+14h']
        self.check_new_hash([], items=items, build=build, back=back)
        self.check_new_hash(['put back: 99h+1h', 'put back: A4h+14h'], back=back[:1] + back[3:])

    def test_own_bytes_correct_the_size_in_amds_zlib_header(self):
        # AMD's header of 100h bytes ends the header of its section, and states the size of the stream at 14h
        items = tuple(i[:3] + (0x118,) + i[4:] if i[0] == '0.0.0.0' else i for i in ITEMS)
        message = '[0.0.0.0] error SEC-015: AMD Zlib-compressed section with invalid compressed size\n'
        self.check([], image=snapshot(items, messages=message), own=['[0.0.0.0] own bytes', '8Ch+4h'])
        self.check(['own bytes: 8Ch+4h'], items=items, own=['[0.0.0.0] own bytes', '8Ch+4h'])

    def test_a_volume_cut_short_gets_a_new_header_with_its_own_bytes(self):
        image = snapshot(messages='[0.0] error VOL-004: Volume size stored in header 400h is cut short by 200h\n')
        own = ['[0.0] own bytes', '20h+2h', '32h+2h']
        self.check([], image=image, own=own)
        self.check(['own bytes: 20h+2h', 'own bytes: 32h+2h'], own=own)
        self.check(['own bytes: 20h+2h'], image=image, own=['[0.0.0] own bytes', '20h+2h'])

    def test_the_changed_image_is_parsed_with_the_same_result(self):
        self.check(['the changed image is parsed with parse=39'], parsed=['parse=39'])
        self.check(['the changed image is parsed with parse=39'], parsed=['parse=39'],
                   effects=['other-tree [0.0] 1 item differs'])
        self.check([], parsed=['parse=39'], effects=['other-tree [0] 1 item differs'])
        self.check([], image=snapshot(result='parse=39 (Volumes not found)'), parsed=['parse=39'])


# A file with a packed section. Its data of 60h bytes is a file with a section, which has packed data of its own:
# two raw sections of 4h + 8h and 4h + 4h bytes. Items in packed data have no base, and their offsets count from
# the header of the item around them on
PACKED_TREE = """# uefitool_snapshot v1
## tree
[0] Image / UEFI | image
  offset=0h base=0h compressed=0
  header=0 body=200h:1C4DBA8E tail=0
[0.0] File / Freeform | outer
  offset=40h base=40h compressed=0
  header=18h:1C4DBA8E body=68h:CE24E532 tail=0
  | Data checksum: 33h, valid
[0.0.0] Section / Compressed | packed
  offset=18h base=58h compressed=1
  header=8h:1C4DBA8E body=60h:CE24E532 tail=0 uncompressed=80h:1C45ECFA
[0.0.0.0] File / Freeform | inner
  offset=8h base=- compressed=1
  header=18h:1C4DBA8E body=68h:CE24E532 tail=0
  | Data checksum: 44h, valid
[0.0.0.0.0] Section / Compressed | packed again
  offset=18h base=- compressed=1
  header=8h:1C4DBA8E body=60h:CE24E532 tail=0 uncompressed=14h:1C45ECFA
[0.0.0.0.0.0] Section / Raw | first
  offset=8h base=- compressed=1
  header=4h:1C4DBA8E body=8h:CE24E532 tail=0
[0.0.0.0.0.1] Section / Raw | second
  offset=14h base=- compressed=1
  header=4h:1C4DBA8E body=4h:CE24E532 tail=0
## messages
## result
parse=0 (Success)
"""
LEAF = '0.0.0.0.0.1'
PACKED_BUILD = ['[%s] Body replaced' % LEAF, '[0.0.0.0.0] Packed again, as [%s] changed' % LEAF,
                '[0.0.0.0] File data checksum: 55h, was 44h, as [%s] changed' % LEAF,
                '[0.0.0] Packed again, as [%s] changed' % LEAF,
                '[0.0] File data checksum: 66h, was 33h, as [%s] changed' % LEAF]
PACKED_DATA = ['[0.0.0.0.0] data', '13h+1h', '[0.0.0] data', '11h+1h', '20h+30h', '51h+2Fh']
PACKED = {'replaced': ['[%s] last byte of the body, in the data of [0.0.0.0.0]' % LEAF], 'build': PACKED_BUILD,
          'changed': ['51h+1h', '60h+3h', '65h+5Bh'], 'data': PACKED_DATA, 'effects': [], 'items': [],
          'wrong tails': [], 'parsed': ['parse=0']}
UNTOUCHED = {'replaced': [], 'build': [], 'changed': [], 'effects': [], 'items': [], 'wrong tails': [], 'back': [],
             'parsed': ['parse=0'], 'own': []}


# A file with a compressed BIOS binary in a section: a header of 100h bytes and a stream of 60h, which has a raw
# section in its data. The header states the size of the stream, so nothing fills that up to the size it had
BIOS_TREE = """# uefitool_snapshot v1
## tree
[0] Image / AMD | image
  offset=0h base=0h compressed=0
  header=0 body=400h:1C4DBA8E tail=0
[0.0] File / Freeform | outer
  offset=40h base=40h compressed=0
  header=18h:1C4DBA8E body=178h:CE24E532 tail=0
  | Header checksum: 33h, valid
[0.0.0] Section / GUID defined | around
  offset=18h base=58h compressed=0
  header=18h:1C4DBA8E body=160h:CE24E532 tail=0
[0.0.0.0] PSP file / BIOS directory | binary
  offset=18h base=70h compressed=1
  header=0 body=160h:CE24E532 tail=0 uncompressed=80h:1C45ECFA
[0.0.0.0.0] Section / Raw | leaf
  offset=0h base=- compressed=1
  header=4h:1C4DBA8E body=8h:CE24E532 tail=0
## messages
## result
parse=0 (Success)
"""
# One that lies in no file
LOOSE_BIOS_TREE = """# uefitool_snapshot v1
## tree
[0] Image / AMD | image
  offset=0h base=0h compressed=0
  header=0 body=400h:1C4DBA8E tail=0
[0.0] PSP file / BIOS directory | binary
  offset=70h base=70h compressed=1
  header=0 body=160h:CE24E532 tail=0 uncompressed=80h:1C45ECFA
[0.0.0] Section / Raw | leaf
  offset=0h base=- compressed=1
  header=4h:1C4DBA8E body=8h:CE24E532 tail=0
## messages
## result
parse=0 (Success)
"""
BIOS_LEAF = '0.0.0.0.0'
BIOS_FIELDS = [('0.0.0.0', 'Compressed size', 0x60), ('0.0.0', 'Section size', 0x178), ('0.0', 'File size', 0x190)]
BIOS_CHANGED = ['50h+1h', '54h+2h', '58h+2h', '84h+1h']


def bios_build(grown):
    """The log of a binary whose stream got so many bytes more"""
    end = ', as [%s] changed' % BIOS_LEAF
    return (['[%s] Body replaced' % BIOS_LEAF, '[0.0.0.0] Packed again' + end]
            + ['[%s] %s: %Xh, was %Xh%s' % (path, field, size + grown, size, end)
               for path, field, size in BIOS_FIELDS]
            + ['[0.0] File header checksum: 44h, was 33h' + end])


# A file system of coreboot, whose first file has a hash and packed data, with an empty file behind the second one.
# The third item has the hash over the headers
CBFS_HASH = 'integrity mechanism=cbfs-file-hash algorithm=Bh result=%s group=1 range=%Xh+%Xh'
CONFIG_HASH = CBFS_HASH.replace('group=1', 'group=3')
CBFS_STORED = 'stored-hash group=1 offset=20h algorithm=Bh form=4'
HEADERS_HASH = 'integrity mechanism=cbfs-headers-hash algorithm=Bh result=%s group=2 range=%Xh+%Xh'
CBFS_TREE = """# uefitool_snapshot v1
## tree
[0] Image / Raw | image
  offset=0h base=0h compressed=0
  header=0 body=2000h:1C4DBA8E tail=0
[0.0] CBFS /  | CBFS | COREBOOT
  offset=1000h base=1000h compressed=0
  header=0 body=800h:1C4DBA8E tail=0
[0.0.0] CBFS file / FSP | CBFS file | fspm.bin
  offset=0h base=1000h compressed=1
  header=40h:1C4DBA8E body=130h:CE24E532 tail=10h:0 uncompressed=80h:1C45ECFA
  record: """ + CBFS_HASH % ('valid', 0x1040, 0x130) + """
  record: """ + CBFS_STORED + """
[0.0.0.0] Section / Raw | leaf
  offset=40h base=- compressed=1
  header=4h:1C4DBA8E body=7Ch:CE24E532 tail=0
[0.0.1] CBFS file / Raw | CBFS file | config
  offset=180h base=1180h compressed=0
  header=40h:1C4DBA8E body=40h:CE24E532 tail=0
  record: """ + CONFIG_HASH % ('valid', 0x11C0, 0x40) + """
  record: """ + CBFS_STORED.replace('group=1', 'group=3') + """
[0.0.2] CBFS file / Empty | CBFS file
  offset=200h base=1200h compressed=0
  header=1Ch:1C4DBA8E body=5E4h:CE24E532 tail=0
[0.1] Padding / Non-empty | Padding
  offset=1800h base=1800h compressed=0
  header=0 body=800h:CE24E532 tail=0
  record: """ + HEADERS_HASH % ('valid', 0x1000, 0x40) + """
  record: """ + HEADERS_HASH % ('valid', 0x1180, 0x40) + """
  record: stored-hash group=2 offset=10h algorithm=Bh form=3
## messages
## result
parse=0 (Success)
"""
CBFS_CAUSE = ', as [0.0.0.0] changed'
NEW_HASHES = ['[0.0.0] CBFS file hash: calculated anew, 11111111..., was 22222222...' + CBFS_CAUSE,
              '[0.1] CBFS headers hash: calculated anew, 33333333..., was 44444444...' + CBFS_CAUSE]
CBFS_BUILD = ['[0.0.0.0] Body replaced', '[0.0.0] Packed again' + CBFS_CAUSE] + NEW_HASHES
# After a build that replaces the item with the hash over the headers, too, which stays as it is then
OTHER_CBFS = CBFS_TREE.replace('cbfs-headers-hash algorithm=Bh result=valid',
                               'cbfs-headers-hash algorithm=Bh result=invalid').split('\n')[2:-4]
BROKEN = 'breaks-hash [0.1] group=2 CBFS headers hash covers the change at 11A0h'


class UnexplainedInCoreboot(unittest.TestCase):
    """A packed file that gets another size in its place, and one that moves"""
    def check(self, expected, lines, changed, files):
        """The files are the place and size of the packed one's data, and where the headers are"""
        (start, size), headers = files
        after = ['[0.0.1] CBFS file / FSP | CBFS file | fspm.bin',
                 '  offset=0h base=%Xh compressed=1' % (start - 0x40),
                 '  header=40h body=%Xh tail=0' % size, '  record: ' + CBFS_HASH % ('valid', start, size),
                 '[0.1] Padding / Non-empty | Padding', '  offset=1800h base=1800h compressed=0']
        after += ['  record: ' + HEADERS_HASH % ('valid', place, 0x40) for place in headers]
        after += ['[0.0.2] CBFS file / Raw | CBFS file | config', '  offset=180h base=1180h compressed=0',
                  '  record: ' + CONFIG_HASH % ('valid', 0x11C0, 0x40)]
        packed = {'replaced': ['[0.0.0.0] last byte of the body, in the data of [0.0.0]'],
                  'build': CBFS_BUILD + lines, 'changed': changed, 'data': ['[0.0.0] data', '7Fh+1h'],
                  'effects': [], 'items': after, 'wrong tails': [], 'parsed': ['parse=0']}
        replaced = ['[0.0.1] byte at 11FFh', '[0.0.2] byte at 17FFh', '[0.1] byte at 1FFFh']
        # The other build changes the file that isn't packed, whose own hash follows
        build = ['[%s] Body replaced' % r[1:].split(']')[0] for r in replaced]
        build += ['[0.0.1] CBFS file hash: calculated anew, 55555555..., was 66666666..., as [0.0.1] changed']
        parts = dict(UNTOUCHED, replaced=replaced, build=build, items=OTHER_CBFS, effects=[BROKEN],
                     changed=['11A0h+20h', '11FFh+1h', '17FFh+1h', '1FFFh+1h'])
        parts['packed too large'] = []
        parts.update({'packed ' + name: section for name, section in packed.items()}, result=['done'])
        log = ''.join('## %s\n%s' % (name, ''.join(l + '\n' for l in section)) for name, section in parts.items())
        self.assertEqual(replacecheck.unexplained(CBFS_TREE, log), expected)

    def test_a_file_that_gets_smaller_is_explained(self):
        lines = ['[0.0.0] Data size: 100h, was 130h' + CBFS_CAUSE,
                 '[0.0] Has an empty file of 40h bytes at 140h now' + CBFS_CAUSE]
        changed = ['100Bh+1h', '1020h+20h', '1040h+F8h', '1140h+3Fh', '1810h+20h']
        self.check([], lines, changed, ((0x1040, 0x100), (0x1000, 0x1180)))
        self.check(['changed: 1018h+8h', 'changed: 1190h+4h'], lines, changed + ['1018h+8h', '1190h+4h'],
                   ((0x1040, 0x100), (0x1000, 0x1180)))

    def test_a_file_that_moves_is_explained(self):
        lines = ['[0.0.0] Data size: 160h, was 130h' + CBFS_CAUSE, '[0.0.0] Moved from 0h to 200h' + CBFS_CAUSE,
                 '[0.0] Has an empty file of 180h bytes at 0h now' + CBFS_CAUSE,
                 '[0.0] Has an empty file of 440h bytes at 3C0h now' + CBFS_CAUSE]
        changed = ['1000h+180h', '1200h+600h', '1810h+20h']
        self.check([], lines, changed, ((0x1240, 0x160), (0x1180, 0x1200)))

    def test_files_that_make_up_no_file_system_are_found(self):
        lines = ['[0.0.0] Data size: 100h, was 130h' + CBFS_CAUSE]
        self.check(['[0.0] nothing is in the 40h bytes at 140h now'], lines,
                   ['100Bh+1h', '1020h+20h', '1040h+F8h', '1810h+20h'], ((0x1040, 0x100), (0x1000, 0x1180)))


class UnexplainedInPackedData(unittest.TestCase):
    def check(self, expected, image=PACKED_TREE, too_large=(), untouched=(), **sections):
        """The items of the other build, in which nothing changes, are those untouched"""
        parts = dict(UNTOUCHED, items=untouched)
        parts['packed too large'] = too_large
        parts.update({'packed ' + name: lines for name, lines in dict(PACKED, **sections).items()})
        parts['result'] = ['done']
        self.log = ''.join('## %s\n%s' % (name, ''.join(l + '\n' for l in lines))
                           for name, lines in parts.items() if lines is not None)
        self.assertEqual(replacecheck.unexplained(image, self.log), expected)

    def test_a_change_with_the_fields_over_it_in_each_data_is_explained(self):
        self.check([])

    def test_no_change_in_packed_data_is_explained(self):
        self.check([], **{name: None for name in PACKED})

    def test_a_part_that_is_missing_is_found(self):
        self.check(['the log has no section packed data, packed parsed'], data=None, parsed=None)

    def test_an_error_of_the_builder_is_found(self):
        self.check(['packed error 5 at [0.0.0]'], too_large=['packed error 5 at [0.0.0]'],
                   **{name: None for name in PACKED})

    def test_data_without_room_is_no_fault_and_listed(self):
        line = '[%s] needs 3h more in [0.0.0]' % LEAF
        self.check([], too_large=[line])
        self.assertEqual(replacecheck.too_large(self.log), [line])
        for reason in ("can't be packed", 'gets another size'):
            line = '[%s] %s in [0.0.0]' % (LEAF, reason)
            self.check([], too_large=[line])
            self.assertEqual(replacecheck.too_large(self.log), [line])
        self.check(['something else'], too_large=['something else'])
        self.assertEqual(replacecheck.too_large(self.log), [])

    def test_bytes_that_change_elsewhere_in_the_data_are_found(self):
        self.check(['changed in [0.0.0.0.0]: 12h+2h'], data=['[0.0.0.0.0] data', '12h+2h'] + PACKED_DATA[2:])
        self.check(['changed in [0.0.0]: 10h+2h'], data=PACKED_DATA[:3] + ['10h+2h'] + PACKED_DATA[4:])
        self.check(['changed in [0.0.0]: 1Fh+1h'], data=PACKED_DATA + ['1Fh+1h'])
        self.check(['changed in [0.0.0]: size 81h, was 80h'], data=PACKED_DATA + ['size 81h, was 80h'])
        # A place in the data isn't one in the image
        self.check(['changed: 20h+30h'], changed=['20h+30h', '51h+1h', '60h+60h'])
        # The packed bytes end where the body does
        self.check(['changed: 60h+61h'], changed=['51h+1h', '60h+61h'])

    def test_packed_bytes_can_go_on_at_another_place(self):
        outer = '  header=18h:1C4DBA8E body=68h:CE24E532 tail=0\n'
        image = PACKED_TREE.replace(outer, outer + '  record: split-item firstSize=40h restBase=120h\n', 1)
        # 60h to C0h is cut at 80h
        self.check([], image=image, changed=['51h+1h', '60h+20h', '120h+40h'])
        self.check(['changed: 80h+1h', 'changed: 160h+1h'], image=image, changed=['51h+1h', '80h+1h', '160h+1h'])

    def test_a_byte_that_stays_in_the_data_is_found(self):
        self.check(['[%s] the byte at 13h is the same' % LEAF], data=PACKED_DATA[:1] + PACKED_DATA[2:])

    def test_data_that_is_gone_is_found(self):
        self.check(['changed in [0.0.0.0.0]: 11h+1h', 'changed in [0.0.0.0.0]: 20h+30h',
                    'changed in [0.0.0.0.0]: 51h+2Fh', 'the data of [0.0.0] is missing'],
                   data=PACKED_DATA[:2] + PACKED_DATA[3:])
        self.check(['changed in [0.0.0.0.0]: [0.0.0] data gone', 'the data of [0.0.0] is missing'],
                   data=PACKED_DATA[:2] + ['[0.0.0] data gone'])

    def test_every_packed_item_around_the_change_is_packed_again(self):
        self.check(['[0.0.0] was not packed again'], build=PACKED_BUILD[:3] + PACKED_BUILD[4:])
        other = '[0.0] Packed again, as [%s] changed' % LEAF
        self.check([other], build=PACKED_BUILD + [other])
        other = '[0.0.0] Packed again, as [0.0.0.0.0.0] changed'
        self.check([other], build=PACKED_BUILD + [other])

    def test_a_field_in_packed_data_that_is_wrong_after_the_change_is_found(self):
        item = PACKED_TREE[PACKED_TREE.index('[0.0.0.0] '):PACKED_TREE.index('[0.0.0.0.0] ')]
        item = item.replace('44h, valid', '44h, invalid, should be 55h')
        self.check(['[0.0.0.0] File data checksum: 44h is wrong after the change'], items=item.split('\n')[:-1])

    def test_a_hash_over_packed_bytes_that_changed_has_to_be_named(self):
        outer = PACKED_TREE[PACKED_TREE.index('[0.0] '):PACKED_TREE.index('[0.0.0] ')]
        found = 'the ami-v3 hash of [0.0] has a change, and the effect is '
        effect = 'breaks-hash [0.0] group=1 AMI v3 protected range hash covers the change at 62h'

        def with_hash(size, result):
            return outer + '  record: %s\n' % integrity(0x62, size, result)

        def check(expected, size, result, effects):
            valid = with_hash(size, 'valid')
            self.check(expected, image=PACKED_TREE.replace(outer, valid), untouched=valid.split('\n')[:-1],
                       items=with_hash(size, result).split('\n')[:-1], effects=effects)

        check([], 2, 'invalid', [effect])
        check([found + 'None '], 2, 'invalid', [])
        # The packed bytes don't all change
        check([found + 'breaks-hash AMI v3 protected range hash covers the change at 63h'], 2, 'invalid',
              [effect.replace('62h', '63h')])

    def check_bios(self, expected, grown, build=None, stream=None):
        changed = BIOS_CHANGED + [stream or '170h+%Xh' % (0x60 + max(grown, 0))]
        self.check(expected, image=BIOS_TREE, build=build or bios_build(grown), changed=changed,
                   replaced=['[%s] last byte of the body, in the data of [0.0.0.0]' % BIOS_LEAF],
                   data=['[0.0.0.0] data', 'Bh+1h'])

    def test_the_items_around_a_binary_of_another_size_get_that_size_too(self):
        for grown in (0x10, -0x10):
            self.check_bios([], grown)

    def test_a_size_that_differs_by_something_else_is_found(self):
        build = bios_build(0x10)
        other = build[3].replace('188h', '189h')
        self.check_bios([other], 0x10, build=build[:3] + [other] + build[4:])
        # Nothing explains other sizes when the binary has the one it had
        self.check_bios(build[3:5], 0, build=build[:2] + build[3:])

    def test_bytes_behind_a_binary_of_another_size_are_found(self):
        self.check_bios(['changed: 170h+71h'], 0x10, stream='170h+71h')
        self.check_bios(['changed: 170h+61h'], -0x10, stream='170h+61h')

    def check_loose(self, expected, grown, text):
        """The same for a binary that lies in no file, and a line about the bytes behind it"""
        end = ', as [0.0.0] changed'
        build = ['[0.0.0] Body replaced', '[0.0] Packed again' + end,
                 '[0.0] Compressed size: %Xh, was 60h%s' % (0x60 + grown, end)]
        build += ['[0.0] %s%s' % (text, end)] if text else []
        self.check([line.replace('LINE', build[-1]) for line in expected], image=LOOSE_BIOS_TREE, build=build,
                   changed=['84h+1h', '170h+%Xh' % (0x60 + max(grown, 0))],
                   replaced=['[0.0.0] last byte of the body, in the data of [0.0]'],
                   data=['[0.0] data', 'Bh+1h'])

    def test_the_bytes_behind_a_binary_in_no_file_are_named(self):
        grown = 'Grown into the empty padding behind it, %s of its 230h bytes'
        leaves = 'Leaves %s more empty bytes behind it'
        self.check_loose([], 0x10, grown % '10h')
        self.check_loose([], -0x10, leaves % '10h')
        self.check_loose(['LINE'], 0x10, grown % '11h')
        self.check_loose(['LINE'], 0x10, leaves % '10h')
        self.check_loose(['LINE'], -0x10, leaves % 'Fh')
        self.check_loose(['LINE'], -0x10, grown % '10h')
        self.check_loose(['LINE'], 0x10, 'Grown into the empty padding behind it, 10h of its Fh bytes')
        for size in (0x10, -0x10):
            self.check_loose(['[0.0] has another size, and the log has no line for the bytes behind it'], size, '')
        # A section around a binary gets that size itself
        line = '[0.0.0.0] %s, as [%s] changed' % (grown % '10h', BIOS_LEAF)
        self.check_bios([line], 0x10, build=bios_build(0x10) + [line])

    def test_each_of_two_binaries_names_the_change_in_it(self):
        start, end = LOOSE_BIOS_TREE.index('[0.0] '), LOOSE_BIOS_TREE.index('## messages')
        second = LOOSE_BIOS_TREE[start:end].replace('[0.0', '[0.1').replace('=70h', '=250h')
        image = LOOSE_BIOS_TREE[:end] + second + LOOSE_BIOS_TREE[end:]

        def lines(path, cause):
            return ['[%s.0] Body replaced' % path, '[%s] Packed again, as [%s.0] changed' % (path, path),
                    '[%s] Compressed size: 70h, was 60h, as [%s.0] changed' % (path, path),
                    '[%s] Grown into the empty padding behind it, 10h of its 80h bytes, as [%s.0] changed'
                    % (path, cause)]

        def check(expected, build):
            self.check(expected, image=image, build=build, data=['[0.0] data', 'Bh+1h', '[0.1] data', 'Bh+1h'],
                       changed=['84h+1h', '170h+70h', '264h+1h', '350h+70h'],
                       replaced=['[%s.0] last byte of the body, in the data of [%s]' % (path, path)
                                 for path in ('0.0', '0.1')])

        check([], lines('0.0', '0.0') + lines('0.1', '0.1'))
        wrong = lines('0.0', '0.0') + lines('0.1', '0.0')
        check([wrong[-1]], wrong)


if __name__ == '__main__':
    unittest.main()
