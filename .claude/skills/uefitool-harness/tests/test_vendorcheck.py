"""Tests of vendorcheck.py. Run: harness.py selftest. Those with an emulated module need UEFIEMULATOR"""
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import types
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import bootcode  # noqa: E402
import hashimages  # noqa: E402
import vendorcheck  # noqa: E402
import vendorrun  # noqa: E402
import verifier  # noqa: E402

SIZE, PART, HASHES = 0x4000, 0x1000, 0x3000
MODULE = b'MZ, the code of a module'
FOUR_GB = 1 << 32
AMI = vendorcheck.VENDORS['ami']
OTHER = '11111111-0000-0000-0000-000000000001'
SERIAL_PORT = 0x3F8
# Runs a PE file in the emulator as a module, and prints what it writes to the serial port. A second run with more
# time would write it again, so the first one gets enough
RUN_DRIVER = '''
import sys
sys.path.insert(0, sys.argv[1])
from uefiemulator import machine, pei
machine.FIRST_TRY = 60
with open(sys.argv[2], 'rb') as image, open(sys.argv[3], 'rb') as module:
    text = []
    options = pei.Options(ports={%d: lambda value: text.append(chr(value)) if value is not None else 0})
    result = pei.Pei(image.read(), options, lambda line: None).run(module.read())
print(result.ending.kind, ''.join(text))
''' % SERIAL_PORT


def item(path, kind, name='', **fields):
    type_, _, subtype = kind.partition('/')
    out = dict(path=path, type=type_, subtype=subtype, name=name, offset=0, base=None, header=0, body=0, tail=0,
               uncompressed=None, compressed=0, records=[], info=[], messages=[])
    out.update(fields)
    return out


class Tree:
    """Two volumes with a driver each, a file with one or more hashes for each of them, and the module behind it"""
    def __init__(self, mechanism='ami-v2', result='valid', copies=1):
        parts = [bytes([n + 1]) * PART for n in range(2)]
        hashes = b''.join(hashlib.sha256(part).digest() for part in parts) * copies
        self.image = (b''.join(parts) + bytes(PART) + hashes + MODULE).ljust(SIZE, b'\xff')
        self.items = [item('0', 'Image')]
        for n in range(2):
            self.items += [
                item('0.%d' % n, 'Volume/FFSv2', base=n * PART, body=PART),
                item('0.%d.0' % n, 'File/DXE driver', '22222222-0000-0000-0000-00000000000%d | Driver' % n,
                     base=n * PART + 0x100, header=24, body=0x100)]
        records = ['integrity mechanism=%s algorithm=Bh result=%s group=%d range=%Xh+%Xh'
                   % (mechanism, result, n + 1, n * PART, PART) for n in range(2)]
        records += ['stored-hash group=%d offset=%Xh algorithm=Bh form=1' % (n % 2 + 1, n * 32)
                    for n in range(2 * copies)]
        self.items.append(item('0.2', 'File/Freeform', OTHER, base=HASHES, body=64 * copies, records=records))


def with_hashes(image):
    """The image with a new hash of each volume"""
    hashes = b''.join(hashlib.sha256(image[n * PART:(n + 1) * PART]).digest() for n in range(2))
    return hashimages.with_bytes(image, HASHES, hashes)


def changed(image, place):
    return hashimages.with_bytes(image, place, bytes([image[place] ^ 0xFF]))


def ending(kind='returned', statuses=()):
    return {'ending': [kind, 0], 'statuses': list(statuses)}


def judge_of(*volumes):
    """A module that checks these volumes, and reports a wrong one before it returns"""
    def judge(image):
        wrong = [n for n in volumes if hashlib.sha256(image[n * PART:(n + 1) * PART]).digest()
                 != image[HASHES + n * 32:HASHES + n * 32 + 32]]
        return ending(statuses=wrong)
    return judge


class Checks(unittest.TestCase):
    def setUp(self):
        self.lines = []

    def build(self, make):
        """A builder that changes the volume of the driver it has to remove"""
        def build(task):
            self.lines.append(task.line)
            return make(int(task.line.split()[1][-1]) * PART + 0x150)
        return build

    def look(self, judge, make, tree=None):
        tree = tree or Tree()
        build = self.build(lambda place: make(changed(tree.image, place)))
        return vendorcheck.look(tree, AMI, MODULE, judge, build)

    def test_right(self):
        found = self.look(judge_of(0, 1), lambda image: (0, '', with_hashes(image)))
        self.assertEqual(found, ('right', ''))
        self.assertEqual(self.lines, ['remove 22222222-0000-0000-0000-000000000000'])

    def test_wrong(self):
        word, reason = self.look(judge_of(0, 1), lambda image: (0, '', image))
        self.assertEqual(word, 'finding')
        self.assertIn('statuses: [0] instead of []', reason)

    def test_image_that_stays(self):
        """The module can say nothing against it, and it shows nothing"""
        word, reason = self.look(judge_of(0, 1), lambda _: (0, '', Tree().image))
        self.assertEqual(word, 'finding')
        self.assertIn('nothing changed', reason)

    def test_hash_that_the_module_does_not_read(self):
        """Another copy of the hash that it reads, or one of another volume, can still be the old one"""
        word, reason = self.look(judge_of(0, 1), lambda image: (0, '', with_hashes(image)), Tree(copies=2))
        self.assertEqual((word, reason), ('finding', 'the hash at 3040h is the old one'))

        def make(image):
            both = changed(image, PART + 0x700)
            return 0, '', hashimages.with_bytes(both, HASHES, with_hashes(both)[HASHES:HASHES + 32])
        self.assertEqual(self.look(judge_of(0), make), ('finding', 'the hash at 3020h is the old one'))

    def test_module_that_sees_only_the_second_volume(self):
        """The driver to remove comes from there then"""
        self.assertEqual(self.look(judge_of(1), lambda image: (0, '', with_hashes(image)))[0], 'right')
        self.assertEqual(self.lines, ['remove 22222222-0000-0000-0000-000000000001'])

    def test_module_that_passes_the_hash_on(self):
        """What it calculated is another one then, which is right if it is the one in the image"""
        def judge(image):
            hashes = [hashlib.sha256(image[n * PART:(n + 1) * PART]).hexdigest() for n in range(2)]
            return dict(ending(), hobs=[[4, 'ab' * 20 + hashes[0]], [4, hashes[1]]])
        self.assertEqual(self.look(judge, lambda image: (0, '', with_hashes(image))), ('right', ''))
        word, reason = self.look(judge, lambda image: (0, '', image))
        self.assertEqual(word, 'finding')
        self.assertIn('hobs: ', reason)

    def test_original_that_the_module_rejects(self):
        word, reason = self.look(lambda _: ending('loop'), None)
        self.assertEqual((word, self.lines), ('unused', []))
        self.assertIn('loop', reason)

    def test_module_that_notices_nothing(self):
        word, reason = self.look(judge_of(), None)
        self.assertEqual((word, self.lines), ('unused', []))
        self.assertIn('no changed byte', reason)

    def test_hashes_that_cannot_follow(self):
        """One of another vendor, or a wrong one"""
        for tree in (Tree('phoenix'), Tree(result='invalid')):
            word, reason = self.look(judge_of(0, 1), None, tree)
            self.assertEqual(word, 'unused')
            self.assertIn('no driver', reason)

    def test_refused(self):
        word, reason = self.look(judge_of(0, 1), lambda image: (4, 'Question broken-hash: The hash', None))
        self.assertEqual(word, 'refused')
        self.assertIn('broken-hash', reason)
        word, reason = self.look(judge_of(0, 1), lambda image: (3, 'Refused: the volume 5 is full', None))
        self.assertEqual((word, reason), ('refused', 'the volume * is full'))

    def test_program_that_fails(self):
        for code in (1, -11, 6):
            self.assertEqual(self.look(judge_of(0, 1), lambda image, code=code: (code, '', None))[0], 'finding')

    def test_driver_that_is_added(self):
        """With a DXE core in the first volume, a new driver goes there after the first change was right"""
        tree = Tree()
        tree.items.insert(3, item('0.0.1', 'File/DXE core', '33333333-0000-0000-0000-000000000000 | Core',
                                  base=0x400, header=24, body=0x100))
        tree.whole = lambda i: tree.image[i['base']:i['base'] + i['header'] + i['body']]

        def look(added):
            def build(task):
                self.lines.append(task.line.split('\n')[-1].split()[0])
                if not task.files:
                    return 0, '', with_hashes(changed(tree.image, 0x150))
                return added(changed(tree.image, 0x800))
            self.lines = []
            return vendorcheck.look(tree, AMI, MODULE, judge_of(0, 1), build)
        self.assertEqual(look(lambda image: (0, '', with_hashes(image))), ('right', vendorcheck.ALSO_ADDED))
        self.assertEqual(self.lines, ['remove', 'insert'])
        word, reason = look(lambda image: (0, '', image))
        self.assertEqual(word, 'finding')
        self.assertIn('with a driver added: the module rejects', reason)
        self.assertEqual(look(lambda _: (3, 'Refused: the volume is full', None)), ('right', ''))
        self.assertEqual(look(lambda _: (0, '', tree.image)), ('right', ''))
        self.assertEqual(look(lambda _: (1, '', None))[0], 'finding')

    def test_module_that_changed(self):
        """Then its verdict says nothing about the hashes"""
        def make(image):
            return 0, '', changed(with_hashes(image), image.index(MODULE))
        word, reason = self.look(judge_of(0, 1), make)
        self.assertEqual(word, 'finding')
        self.assertIn('module', reason)


class Images(unittest.TestCase):
    def test_modules(self):
        """The first one that isn't packed, with the header of its section left out"""
        code = item('0.3.0', 'Section/PE32 image', base=0x100, header=4, body=len(MODULE))
        packed = item('0.1', 'File/PEI module', AMI.guid + ' | Name', compressed=1, base=0)
        file = item('0.3', 'File/PEI module', AMI.guid + ' | Name', base=0xE8)
        image = bytes(0x104) + MODULE + bytes(16)
        self.assertEqual(vendorcheck.module_of([packed, file, code], AMI, image), MODULE)
        self.assertIsNone(vendorcheck.module_of([packed, dict(code, path='0.1.0', compressed=1)], AMI, image))

    def test_pointers_to_tables(self):
        """Without them the firmware interface table is nowhere, and all else stays"""
        table = bootcode_table()
        image = bytes(0x800) + table + bytes(0x800 - len(table) - 0x40) \
            + struct.pack('<I', FOUR_GB - 0x800) + bytes(0x3C)
        without = vendorcheck.without_tables(image)
        self.assertEqual(without, image[:0xFC0] + b'\xff' * 4 + image[0xFC4:])
        self.assertEqual(vendorcheck.without_tables(bytes(0x1000)), bytes(0x1000))

    def test_summary_of_added_drivers(self):
        results = [vendorcheck.Result('a', 'ami', 'x', 'right', vendorcheck.ALSO_ADDED),
                   vendorcheck.Result('b', 'ami', 'x', 'right', '')]
        self.assertIn('     2  right, with 1 versions, 1 also with a driver added', vendorcheck.summary(results))

    def test_summary(self):
        results = [vendorcheck.Result(*fields) for fields in (
            ('a', 'ami', 'v1', 'right', ''), ('b', 'ami', 'v1', 'right', ''), ('c', 'ami', 'v2', 'unused', 'x'),
            ('d', 'ami', 'v3', 'unused', 'x'), ('e', 'insyde', 'v4', 'finding', 'y'))]
        self.assertEqual(vendorcheck.summary(results), [
            'ami        4 images,   3 versions of the module', '     2  right, with 1 versions',
            '     2  unused: x, such as c',
            'insyde     1 images,   1 versions of the module', '     1  finding: y, such as e'])

    def test_check_that_shows_nothing(self):
        """No image came out right, although one could have or there were many"""
        def without(*words):
            return vendorcheck.without_right([vendorcheck.Result('a', 'ami', 'v', word, '') for word in words])
        self.assertEqual(without('unused', 'refused'), ['ami'])
        self.assertEqual(without(*['unused'] * vendorcheck.ENOUGH_IMAGES), ['ami'])
        self.assertEqual(without('unused', 'unused'), [])
        self.assertEqual(without('refused', 'right'), [])

    def test_timer(self):
        """Modules wait until it is some way further"""
        options = vendorrun.options_for(types.SimpleNamespace(Options=types.SimpleNamespace), 'ami', b'')
        values = [options.ports[vendorrun.TIMER](None) for _ in range(3)]
        self.assertTrue(values[0] < values[1] < values[2])


def bootcode_table():
    return struct.pack('<8sI2BBB', b'_FIT_   ', 2, 0, 1, 0, 0) + struct.pack('<QI2BBB', 0, 0, 0, 1, 7, 0)


@unittest.skipUnless(vendorcheck.emulator() and shutil.which('clang') and verifier.linker(),
                     'no emulator, clang or linker')
class Emulated(unittest.TestCase):
    """With code that really runs"""
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = folder.name

    def file(self, name, data):
        path = os.path.join(self.folder, name)
        with open(path, 'wb') as f:
            f.write(data)
        return path

    def test_our_own_verifier(self):
        """As a module it says the same as the program, about an image as it was made and about a damaged one"""
        size, covered = 0x40000, (0x10000, 0x20000)
        base = b''.join(hashlib.sha512(struct.pack('<I', i)).digest() for i in range(size // 64))
        start, length = covered
        base = hashimages.with_bytes(base, start, hashimages.volume_with([], length))
        files = [file.content for file in hashimages.hash_files(base, covered, FOUR_GB - size)]
        image = hashimages.with_bytes(base, 0, hashimages.volume_with(files, 0x10000))
        module = verifier.driver(bootcode.X64, 0, FOUR_GB - size, size, self.folder)
        module = self.file('module.efi', module)
        program = verifier.program(self.folder)
        for data, words in ((image, {True}), (changed(image, start + 0x5000), {True, False})):
            path = self.file('image.bin', data)
            emulator = vendorcheck.emulator()
            command = [vendorcheck.python_of(emulator), '-I', '-c', RUN_DRIVER, emulator, path, module]
            ran = subprocess.run(command, check=True, capture_output=True, text=True)
            kind, _, text = ran.stdout.partition(' ')
            found = verifier.verdicts(text)
            self.assertEqual(kind, 'returned')
            self.assertEqual(found, verifier.run(program, path, size))
            self.assertGreaterEqual({v.is_right for v in found}, words)

    def test_run_of_a_module(self):
        """A module that isn't one is an error, and what the script prints is what the check compares"""
        image = self.file('image.bin', bytes(0x10000))
        module = verifier.driver(bootcode.X64, 0, FOUR_GB - 0x1000, 0x1000, self.folder)
        result = vendorcheck.run_module('ami', image, self.file('module.efi', module))
        self.assertEqual(result['ending'][0], 'returned')
        self.assertEqual(json.loads(json.dumps(result)), result)
        with self.assertRaises(RuntimeError):
            vendorcheck.run_module('ami', image, self.file('module.efi', b'MZ'))


if __name__ == '__main__':
    unittest.main()
