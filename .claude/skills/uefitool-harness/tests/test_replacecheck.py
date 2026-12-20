"""Tests of replacecheck.py: logs of replaced items against the snapshot of the image. Run: harness.py selftest"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import replacecheck  # noqa: E402

# A file summed over a CRC32 section, which holds the raw section that is replaced, and a file beside it. Sizes:
# the sections have 1Ch and 4h bytes of header, the files 18h
ITEMS = (
    ('0', 'Image / UEFI', 0, 0, 0x200, (), ()),
    ('0.0', 'Volume / FFSv2', 0, 0x48, 0x1B8, ('Checksum: 1111h, valid',), ()),
    ('0.0.0', 'File / Freeform', 0x48, 0x18, 0x28,
     ('Header checksum: 22h, valid', 'Data checksum: 33h, valid'), ()),
    ('0.0.0.0', 'Section / GUID defined', 0x60, 0x1C, 0xC, ('Checksum: 44444444h, valid',), ()),
    ('0.0.0.0.0', 'Section / Raw', 0x7C, 4, 8, (), ()),
    ('0.0.1', 'File / Raw', 0x88, 0x18, 8, ('Header checksum: 55h, valid', 'Data checksum: AAh, valid'), ()),
)
REPLACED = ['[0.0.0.0.0] byte at 87h']
BUILD = ['[0.0.0.0.0] Body replaced',
         '[0.0.0.0] Section checksum: 99999999h, was 44444444h, as [0.0.0.0.0] changed',
         '[0.0.0] File data checksum: 77h, was 33h, as [0.0.0.0.0] changed']
CHANGED = ['59h+1h', '78h+4h', '87h+1h']
DEFAULT = dict(replaced=REPLACED, build=BUILD, changed=CHANGED, effects=[], hashes=[],
               back=['[0.0.0.0.0] put back'], parsed=['parse=0'], own=['[0.0.0] own bytes'], result=['done'])


def snapshot(items=ITEMS, result='parse=0 (Success)'):
    tree = ''
    for path, kind, base, header, body, info, records in items:
        unpacked = ' uncompressed=40h:1C45ECFA' if 'packed' in records else ''
        tree += '[%s] %s | item\n  offset=0h base=%Xh fixed=0 compressed=0\n' % (path, kind, base)
        tree += '  header=%Xh:1C4DBA8E body=%Xh:CE24E532 tail=0%s\n' % (header, body, unpacked)
        tree += ''.join('  record: %s\n' % r for r in records if r != 'packed')
        tree += ''.join('  | %s\n' % line for line in info)
    return '# uefitool_snapshot v1\n## tree\n%s## messages\n## result\n%s\n' % (tree, result)


def with_item(path, info=None, records=None):
    """The items with other info lines or records in one of them"""
    return tuple(i[:5] + (i[5] if info is None else info, i[6] if records is None else records)
                 if i[0] == path else i for i in ITEMS)


def integrity(start, size, result='valid'):
    return 'integrity mechanism=ami-v3 algorithm=Bh result=%s group=1 range=%Xh+%Xh' % (result, start, size)


class Unexplained(unittest.TestCase):
    def check(self, expected, items=ITEMS, image=None, **sections):
        parts = dict(DEFAULT, **sections)
        log = '# uefitool_snapshot replace log v1\n' + ''.join(
            '## %s\n%s' % (name, ''.join(l + '\n' for l in lines)) for name, lines in parts.items()
            if lines is not None)
        self.assertEqual(replacecheck.unexplained(image or snapshot(items), log), expected)

    def test_a_change_with_the_fields_over_it_is_explained(self):
        self.check([])

    def test_an_incomplete_log_is_found(self):
        self.check(['the log is incomplete'], result=None)
        self.check(['the log has no section back, parsed'], back=None, parsed=None)

    def test_an_error_of_the_builder_is_found(self):
        self.check(['replace error 5 at [0.0]'], replaced=REPLACED + ['replace error 5 at [0.0]'], changed=None,
                   effects=None, hashes=None, back=None, parsed=None)
        self.check(['own error 5 at [0.0.0]'], own=['[0.0.0] own bytes', 'own error 5 at [0.0.0]'])

    def test_bytes_that_change_elsewhere_are_found(self):
        self.check(['changed: 88h+1h'], changed=CHANGED + ['88h+1h'])
        self.check(['changed: 77h+5h'], changed=['59h+1h', '77h+5h', '87h+1h'])
        self.check(['changed: 3 more ranges'], changed=CHANGED + ['3 more ranges'])
        self.check(['changed: size 100h, was 200h'], changed=CHANGED + ['size 100h, was 200h'])

    def test_a_replaced_byte_that_stays_is_found(self):
        self.check(['[0.0.0.0.0] the byte at 87h is the same'], changed=CHANGED[:2])
        self.check(['[0.0.0.0.0] was not replaced'], build=BUILD[1:])

    def test_a_field_that_touches_the_replaced_byte_is_one_range_with_it(self):
        items = ITEMS[:5] + (('0.0.1', 'File / Raw', 0x88, 0x18, 8, (), ()),)
        self.check([], items=items, changed=['59h+1h', '78h+4h', '87h+1h'])

    def test_a_field_that_isnt_over_the_change_is_found(self):
        line = '[0.0.1] File data checksum: 12h, was AAh, as [0.0.0.0.0] changed'
        self.check([line], build=BUILD + [line], changed=CHANGED + ['99h+1h'])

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

    def test_a_field_the_parser_calls_wrong_after_the_change_is_found(self):
        text = 'new-message [0.0.0] error FILE-010 at 48h: Invalid file data checksum 33h, should be 77h'
        self.check([text], effects=[text])
        self.check([text], effects=[text, 'other-tree [0] 1 item differs'])
        # An item that wasn't there before has fields of its own
        self.check([], effects=[text.replace('at 48h', 'at 4Ah'), 'other-tree [0] 1 item differs'])
        self.check([], effects=['new-message [0.0.1] warning NVRAM-001 at 88h: Something else'])

    def test_a_hash_that_breaks_has_to_be_announced(self):
        items = with_item('0.0.1', records=(integrity(0x80, 8),))
        broken = ['[0.0.1] ami-v3: invalid']
        effect = '%s [0.0.1] AMI v3 protected range hash covers the change at 87h'
        self.check([], items=items, hashes=broken, effects=[effect % 'breaks-hash'])
        self.check([], items=items, hashes=broken, effects=[effect % 'may-break-hash'])
        self.check(['the hash of [0.0.1] is invalid now, and no effect says so'], items=items, hashes=broken)

    def test_a_hash_that_breaks_outside_of_its_ranges_has_its_value_among_the_changes(self):
        effects = ["breaks-hash [0.0.1] AMI v3 protected range hash isn't right any more"]
        hashes = ['[0.0.1] ami-v3: invalid']
        self.check([effects[0] + ', and none of its items changed'], effects=effects, hashes=hashes)
        for path in ('0.0.0.0.0', '0.0.0'):
            self.check([], effects=[e.replace('0.0.1', path) for e in effects],
                       hashes=[h.replace('0.0.1', path) for h in hashes])

    def test_a_signature_also_breaks_when_its_key_changes(self):
        image = snapshot().replace('Section / Raw | item', 'Section / Raw | AMD public key')
        for name, is_explained in (('PSP file signature', True), ('PSP file hash', False)):
            effect = "breaks-hash [0.0.1] %s isn't right any more" % name
            hashes = ['[0.0.1] psp: invalid']
            unexplained = [effect + ', and none of its items changed']
            self.check([] if is_explained else unexplained, image=image, effects=[effect], hashes=hashes)
            self.check(unexplained, effects=[effect], hashes=hashes)

    def test_a_wrong_field_that_doesnt_cover_the_change_stays(self):
        items = with_item('0.0.0', info=('Header checksum: 22h, invalid, should be 23h',))
        line = '[0.0.0] File header checksum: 23h, was 22h'
        self.check([line], items=items, build=BUILD + [line], changed=['58h+2h'] + CHANGED[1:])

    def test_a_hash_can_be_gone_with_its_item(self):
        gone = ['[0.0.1] ami-v3: gone']
        self.check(['the hash of [0.0.1] is gone now, and no effect says so'], hashes=gone)
        self.check([], hashes=gone, effects=['other-tree [0.0] 1 item differs'])
        self.check(['the hash of [0.0.1] is invalid now, and no effect says so'],
                   hashes=['[0.0.1] ami-v3: invalid'], effects=['other-tree [0.0] 1 item differs'])

    def test_a_hash_that_is_announced_as_broken_has_to_be_it(self):
        effects = ['breaks-hash [0.0.1] AMI v3 protected range hash covers the change at 87h']
        records = (integrity(0x80, 8),)
        self.check(['the hash of [0.0.1] is called broken, and is still valid'],
                   items=with_item('0.0.1', records=records), effects=effects)
        # A signature that is right for the other copy of the bytes isn't right for these any more
        self.check([], items=with_item('0.0.1', records=records), effects=effects,
                   hashes=['[0.0.1] ami-v3: moved'])
        # One of the unpacked data can stay right when a byte of the packed data changes
        items = tuple(i[:6] + (('packed',),) if i[0] == '0.0.0.0.0' else i
                      for i in with_item('0.0.1', records=records))
        self.check([], items=items, effects=effects)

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

    def test_the_changed_image_is_parsed_with_the_same_result(self):
        self.check(['the changed image is parsed with parse=39'], parsed=['parse=39'])
        self.check(['the changed image is parsed with parse=39'], parsed=['parse=39'],
                   effects=['other-tree [0.0] 1 item differs'])
        self.check([], parsed=['parse=39'], effects=['other-tree [0] 1 item differs'])
        self.check([], image=snapshot(result='parse=39 (Volumes not found)'), parsed=['parse=39'])


if __name__ == '__main__':
    unittest.main()
