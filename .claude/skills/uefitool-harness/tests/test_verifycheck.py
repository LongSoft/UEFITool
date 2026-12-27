"""Tests of scripts/verifycheck.py. Run: python3 tests/test_verifycheck.py"""
import os
import struct
import sys
import tempfile
import unittest
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import bootcode  # noqa: E402
import snapread  # noqa: E402
import verifycheck  # noqa: E402
from verifier import Verdict  # noqa: E402

TREE = '''## tree
[0] Image / UEFI | UEFI image
  offset=0h base=0h header=0h body=10000h tail=0h
[0.0] Section / Raw | Raw section
  offset=100h base=100h header=4h body=50h tail=0h compressed=0
  record: integrity mechanism=ami-v3 algorithm=Bh result=%s group=1 range=0h+20h
  record: integrity mechanism=ami-v3 algorithm=Bh result=%s group=1 range=1000h+800h
  record: stored-hash group=1 offset=4h algorithm=Bh form=1
'''
PACKED = '''[0.1] Section / Raw | Raw section
  offset=100h base=- header=4h body=50h tail=0h compressed=1
  record: integrity mechanism=ami-v3 algorithm=Bh result=valid group=2 range=0h+20h
  record: stored-hash group=2 offset=4h algorithm=Bh form=1
'''
DELL = '''[0.2] Dell volume hash table /  | Dell volume hash table
  offset=200h base=200h header=0h body=B4h tail=0h compressed=0
  record: integrity mechanism=dell-volume-hash algorithm=Bh result=valid group=3 range=1000h+800h
  record: integrity mechanism=dell-volume-hash algorithm=Bh result=valid group=4 range=2000h+800h
  record: stored-hash group=3 offset=8h algorithm=4h form=1
  record: stored-hash group=3 offset=1Ch algorithm=Bh form=1
  record: stored-hash group=4 offset=8h algorithm=4h form=1
  record: stored-hash group=4 offset=1Ch algorithm=Bh form=1
'''
MECHANISMS = ('ami-v3', 'dell-volume-hash')
RANGES = ((0, 0x20), (0x1000, 0x800))
RIGHT = Verdict('ami-v3', True, 0x104, RANGES)
WRONG = RIGHT._replace(is_right=False)


def recorded(result='valid', more=''):
    return verifycheck.recorded(snapread.parse(TREE % (result, result) + more), MECHANISMS)


class Records(unittest.TestCase):
    def test_ranges_of_one_hash(self):
        self.assertEqual(recorded(), ({('ami-v3', 0x104): ('valid', RANGES)}, {}))

    def test_volumes_with_the_same_hashes(self):
        """The place of an entry is that of its first hash"""
        found, _ = recorded(more=DELL)
        self.assertEqual(found['dell-volume-hash', 0x208], ('valid', ((0x1000, 0x800), (0x2000, 0x800))))
        self.assertEqual(len(found), 2)

    def test_packed_holder(self):
        found, packed = recorded(more=PACKED)
        self.assertEqual(len(found), 1)
        self.assertEqual(packed, {'ami-v3': 1})

    def test_other_mechanisms(self):
        found, _ = verifycheck.recorded(snapread.parse(TREE % ('valid', 'valid')), ('dell-volume-hash',))
        self.assertEqual(found, {})


class BootGuard(unittest.TestCase):
    """The parser records a signature with the place of its key, and one hash of an IBB element without a place"""
    ITEMS = '''## tree
[0] Boot Guard boot policy /  | Boot Guard boot policy
  offset=1000h base=1000h header=0h body=400h tail=0h compressed=0
  record: integrity mechanism=boot-policy-signature algorithm=Bh result=valid group=1 range=1000h+C5h
  record: signature-block group=1 range=10C5h+21Ah
  record: integrity mechanism=boot-guard-ibb algorithm=4h result=%s group=2 range=0h+20h
  record: integrity mechanism=boot-guard-ibb algorithm=4h result=%s group=2 range=800h+80h
'''
    SIGNATURE = Verdict('boot-policy-signature', True, 0x10c5, ((0x1000, 0xc5),))
    IBB = [Verdict('boot-guard-ibb', True, place, ((0, 0x20), (0x800, 0x80))) for place in (0x1080, 0x10a0)]

    def lines(self, verdicts, result='valid'):
        items = snapread.parse(self.ITEMS % (result, result))
        ours = verifycheck.best(verdicts)
        signatures = {k: v for k, v in ours.items() if k[0] in verifycheck.MECHANISMS}
        recorded_ones, _ = verifycheck.recorded(items, verifycheck.MECHANISMS)
        return verifycheck.differences(signatures, recorded_ones) + verifycheck.boot_guard_differences(ours, items)

    def test_equal(self):
        self.assertEqual(self.lines([self.SIGNATURE, *self.IBB]), [])
        wrong = [v._replace(is_right=False) for v in self.IBB]
        self.assertEqual(self.lines([self.SIGNATURE, *wrong], 'invalid'), [])

    def test_one_wrong_hash_of_several(self):
        """The policy can have old hashes of other algorithms beside a right one. The parser says invalid then"""
        for wrong in ((True, False), (False, True)):
            mixed = [v._replace(is_right=is_right) for v, is_right in zip(self.IBB, wrong)]
            self.assertEqual(self.lines([self.SIGNATURE, *mixed], 'invalid'), [])
            self.assertEqual(len(self.lines([self.SIGNATURE, *mixed], 'valid')), 1)

    def test_different(self):
        wrong = [v._replace(is_right=False) for v in self.IBB]
        other = [v._replace(ranges=v.ranges[:1]) for v in self.IBB]
        for verdicts, result in ((wrong, 'valid'), (self.IBB, 'invalid'), (other, 'valid'), ([], 'valid'),
                                 ([self.IBB[0], wrong[1]], 'valid')):
            with self.subTest(verdicts=verdicts, result=result):
                self.assertNotEqual(self.lines([self.SIGNATURE, *verdicts], result), [])

    def test_not_verified(self):
        self.assertEqual(self.lines([self.SIGNATURE], 'not-verified'), [])

    def test_wrong_signature_without_a_record(self):
        """One in a backup of the boot block is right, or something is wrong with it that the parser didn't see"""
        wrong = self.SIGNATURE._replace(place=self.SIGNATURE.place + 0x4000, is_right=False)
        self.assertEqual(len(self.lines([self.SIGNATURE, *self.IBB, wrong])), 1)

    def test_manifests_of_another_boot_block(self):
        """The parser verifies those of the last one alone. If it has none at all, it has missed them"""
        others = [v._replace(place=v.place + 0x4000) for v in (self.SIGNATURE, *self.IBB)]
        self.assertEqual(self.lines([self.SIGNATURE, *self.IBB, *others]), [])
        ours = verifycheck.best(others)
        self.assertEqual(len(verifycheck.boot_guard_differences(ours, [])), 2)
        signatures = {k: v for k, v in ours.items() if k[0] in verifycheck.SIGNATURES}
        self.assertEqual(len(verifycheck.differences(signatures, {})), 1)

    def test_key_of_the_policy(self):
        """The parser has no record of it, only a message when it is wrong"""
        key = Verdict('boot-policy-key', True, 0x3010, ())
        verdicts = [self.SIGNATURE, *self.IBB]
        self.assertEqual(self.lines([*verdicts, key]), [])
        self.assertEqual(len(self.lines([*verdicts, key._replace(is_right=False)])), 1)


class Differences(unittest.TestCase):
    def lines(self, verdicts, result='valid'):
        return verifycheck.differences(verifycheck.best(verdicts), recorded(result)[0])

    def test_valid_only_for_the_parser(self):
        """A wrong hash of a whole volume has no ranges, and one that nothing relies on isn't right either"""
        for verdict in (WRONG._replace(ranges=()), WRONG._replace(is_right=None)):
            with self.subTest(verdict=verdict):
                self.assertEqual(len(self.lines([verdict])), 1)
                self.assertEqual(self.lines([verdict], 'not-verified'), [])
        self.assertEqual(self.lines([WRONG._replace(ranges=())], 'invalid'), [])

    def test_agreement(self):
        self.assertEqual(self.lines([RIGHT]), [])
        self.assertEqual(self.lines([WRONG], 'invalid'), [])

    def test_wrong_ones_can_differ_in_their_ranges(self):
        self.assertEqual(self.lines([WRONG._replace(ranges=((0, 0x20),))], 'invalid'), [])

    def test_other_verdict(self):
        self.assertEqual(self.lines([WRONG]),
                         ['ami-v3 at 104h: wrong over 0h+20h, 1000h+800h, but the parser says valid over 0h+20h, '
                          '1000h+800h'])
        self.assertEqual(self.lines([RIGHT], 'invalid'),
                         ['ami-v3 at 104h: right over 0h+20h, 1000h+800h, but the parser says invalid over '
                          '0h+20h, 1000h+800h'])

    def test_other_ranges(self):
        self.assertEqual(self.lines([RIGHT._replace(ranges=((0, 0x20),))]),
                         ['ami-v3 at 104h: right over 0h+20h, but the parser says valid over 0h+20h, 1000h+800h'])

    def test_only_ours(self):
        other = RIGHT._replace(place=0x300)
        self.assertEqual(self.lines([RIGHT, other]),
                         ['ami-v3 at 300h: right over 0h+20h, 1000h+800h, but the parser has no record of it'])

    def test_only_the_parser(self):
        self.assertEqual(self.lines([]),
                         ['ami-v3 at 104h: not found, but the parser says valid over 0h+20h, 1000h+800h'])

    def test_not_verified_by_the_parser(self):
        self.assertEqual(self.lines([], 'not-verified'), [])
        self.assertEqual(self.lines([WRONG], 'not-verified'), [])
        self.assertEqual(len(self.lines([RIGHT], 'not-verified')), 1)

    def test_hashes_that_no_volume_has(self):
        """The parser has no record of them, only a message"""
        self.assertEqual(self.lines([RIGHT, Verdict('dell-volume-hash', False, 0x208, ())]), [])

    def test_two_copies(self):
        """The same hash, read as if either copy ended at 4 GB"""
        other = WRONG._replace(ranges=((0x8000, 0x20), (0x9000, 0x800)))
        self.assertEqual(self.lines([other, RIGHT]), [])
        self.assertEqual(self.lines([RIGHT, other]), [])


    def test_right_for_two_ends(self):
        """The verdict with more ranges counts, as a lower end can hide a second volume with the same hash"""
        low, high = RIGHT._replace(ranges=((0, 0x20),)), RIGHT._replace(ranges=((0, 0x20), (0x400, 0x20)))
        for verdicts in ([low, high], [high, low]):
            self.assertEqual(list(verifycheck.best(verdicts).values()), [[high]])

    def test_end_that_the_parser_implies(self):
        """Its range lies 200h further on, so it takes an offset for 4 GB that is as much higher"""
        parsers = {('ami-v3', 0x104): ('valid', tuple((o + 0x200, s) for o, s in RANGES))}
        self.assertEqual(verifycheck.implied_tops({0x8000: [WRONG]}, parsers), {0x8200})
        for verdict, other in ((RIGHT, parsers), (WRONG, {}), (WRONG._replace(ranges=()), parsers),
                               (WRONG._replace(ranges=((0, 0x30), (0x1000, 0x800))), parsers)):
            self.assertEqual(verifycheck.implied_tops({0x8000: [verdict]}, other), set())

    def test_wrong_hash_without_a_record(self):
        lines = verifycheck.differences(verifycheck.best([WRONG]), {})
        self.assertEqual(len(lines), 1)
        self.assertTrue(lines[0].endswith('but the parser has no record of it'), lines[0])

    def test_two_equal_copies(self):
        """The same address leads to either of them, and the parser may name any"""
        first, second = (RIGHT._replace(place=0x300, ranges=((start, 0x20),)) for start in (0x400, 0x800))
        for named, count in ((first, 0), (second, 0), (RIGHT._replace(ranges=((0xc00, 0x20),)), 1)):
            parsers = {('ami-v3', 0x300): ('valid', named.ranges)}
            lines = verifycheck.differences(verifycheck.best([first, second]), parsers)
            self.assertEqual(len(lines), count, lines)

    def test_unused(self):
        """Read with the right top it says nothing, whatever it says with another one"""
        wrong = WRONG._replace(place=0x300)
        unused = wrong._replace(is_right=None)
        for verdicts in ([RIGHT, unused, wrong], [RIGHT, wrong, unused]):
            self.assertEqual(self.lines(verdicts), [])
        self.assertEqual(len(self.lines([RIGHT, unused, RIGHT._replace(place=0x300)])), 1)

    def test_wrong_hashes_that_are_no_error(self):
        """A capsule leaves blank pages out, so the addresses in it say nothing. And a layout can be newer than a
        hash over it"""
        items = snapread.parse(TREE % ('valid', 'valid') + """[0.1] PFR block / Intel PFR block
  offset=2000h base=2000h header=10h body=500h tail=0h compressed=0
[0.2] Section / Raw | Raw section
  offset=3000h base=3000h header=4h body=500h tail=0h compressed=0
[0.3] Section / Raw | Raw section
  offset=4000h base=4000h header=4h body=500h tail=0h compressed=0
  | only the hashed ROM layout in it differs
[0.4] Section / Raw | Raw section
  offset=5000h base=5000h header=4h body=500h tail=0h compressed=0
  | Boot block backup at FF880000h: not in the image
[0.5] Section / Raw | Raw section
  offset=6000h base=6000h header=4h body=500h tail=0h compressed=0
  | Boot block backup at FF850000h: hash invalid
[0.6] Section / Raw | Raw section
  offset=7000h base=7000h header=4h body=500h tail=0h compressed=0
  | Range hash: not verified, a range ends inside another volume
""")
        found = [WRONG._replace(place=place) for place in (0x2100, 0x3100, 0x4100, 0x5100, 0x6100, 0x7100)]
        self.assertEqual(verifycheck.without_expected([RIGHT, *found], items), [RIGHT, found[1], found[4]])
        unused = [v._replace(is_right=None) for v in found]
        self.assertEqual(verifycheck.without_expected(unused, items), unused)
        right = found[0]._replace(is_right=True)
        self.assertEqual(verifycheck.without_expected([right], items), [right])


    def test_hashes_in_update_capsules(self):
        """The parser shows the pages in a capsule as a whole, so it has no record of a manifest there"""
        items = snapread.parse(TREE % ('valid', 'valid') + """[0.1] PFR block / Intel PFR block
  offset=2000h base=2000h header=10h body=500h tail=0h compressed=0
""")
        inside, outside = ('boot-policy-signature', 0x2100), ('boot-policy-signature', 0x3100)
        ours = {inside: [RIGHT], outside: [RIGHT]}
        self.assertEqual(verifycheck.without_capsules(ours, {}, items), {outside: [RIGHT]})
        self.assertEqual(verifycheck.without_capsules(ours, {inside: ('invalid', ())}, items), ours)


class Tops(unittest.TestCase):
    def top_file(self, size):
        file = bootcode.ffs_file(0, bootcode.RAW_TYPE, b'\0' * size)
        return bootcode.finished(uuid.UUID('1BA0062E-C779-4582-8566-336AE8F78F09').bytes_le + file[16:])

    def test_top_files(self):
        file = self.top_file(0x28)
        image = b'\xff' * 0x100 + file + b'\xff' * 0x100 + file + b'\xff' * 0x10
        self.assertEqual(sorted(verifycheck.tops(image)), [0x140, 0x280, 0x290])

    def test_table_with_a_pointer(self):
        """The image ends behind what is at 4 GB, and has no volume top file"""
        image = bytearray(b'\xff' * 0x3000)
        image[0x100:0x110] = b'_FIT_   ' + struct.pack('<IHBB', 2, 0x100, 0, 0)
        struct.pack_into('<I', image, 0x2000 - 0x40, (1 << 32) - 0x2000 + 0x100)
        self.assertEqual(sorted(verifycheck.tops(bytes(image))), [0x2000, 0x3000])
        self.assertEqual(sorted(verifycheck.views(bytes(image))), [(0x2000, 0), (0x3000, 0)])

    def test_table_of_the_second_boot_block(self):
        """It lies in this block, or below both. Then its address is the same before and after a swap"""
        for second, address, more in ((0x10100, 0xffff0100, [(0x20000, 0)]), (0x8100, 0xfffd8100, [])):
            image = bytearray(b'\xff' * 0x30000)
            for top, table, pointer in ((0x30000, 0x20100, 0xffff0100), (0x20000, second, address)):
                image[table:table + 0x10] = b'_FIT_   ' + struct.pack('<IHBB', 2, 0x100, 0, 0)
                struct.pack_into('<I', image, top - 0x40, pointer)
            self.assertEqual(sorted(verifycheck.views(bytes(image))), [*more, (0x30000, 0), (0x30000, 0x10000)])


class Image(unittest.TestCase):
    def test_program_that_fails(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, 'image')
            with open(path, 'wb') as f:
                f.write(b'\xff' * 0x100)
            missing = verifycheck.check((os.path.join(folder, 'no-program'), path, path + '.snap.gz'))
            self.assertEqual(missing.findings, ['no baseline of it is recorded'])
            result = verifycheck.check((os.path.join(folder, 'no-program'), path, None))
            self.assertEqual(len(result.findings), 1)
            self.assertIn('verifier', result.findings[0])


if __name__ == '__main__':
    unittest.main()
