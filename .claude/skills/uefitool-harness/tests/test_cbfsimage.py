"""Tests of cbfsimage.py: the file systems of coreboot in the bytes of an image. Run: harness.py selftest"""
import hashlib
import lzma
import os
import random
import struct
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import cbfsimage  # noqa: E402

RAW, PAYLOAD, OLD_STAGE = 0x50, 0x20, 0x10
# With noise at its end, and with less of it, which packs better
NOISE = hashlib.shake_128(b'noise').digest(0x200)
LONG_DATA = bytes(range(256)) * 14 + NOISE
NEW_DATA = bytes(range(256)) * 14 + NOISE[:0x100] + bytes(0x100)
ROOM = 0x400


def pack(data, lc=3, lp=0):
    return lzma.compress(data, format=lzma.FORMAT_ALONE,
                         filters=[{'id': lzma.FILTER_LZMA1, 'lc': lc, 'lp': lp, 'dict_size': 0x10000}])


def attribute(tag, data):
    return struct.pack('>4sI', tag, 8 + len(data)) + data


def packed(size):
    return attribute(b'BCZL', struct.pack('>II', 1, size))


def hashed(data):
    return attribute(b'hsaH', struct.pack('>I', 2) + hashlib.sha256(data).digest())


def file(name, data, kind=RAW, attributes=b''):
    """A file with the bytes up to the next one"""
    name = name.encode().ljust(16, b'\0')
    first = 24 + len(name)
    header = struct.pack('>8sIIII', b'LARCHIVE', len(data), kind, first if attributes else 0,
                         first + len(attributes)) + name + attributes
    whole = header + data
    return whole + b'\xff' * (-len(whole) % 64)


def empty(size):
    return struct.pack('>8sIIII', b'LARCHIVE', size - 28, 0xFFFFFFFF, 0, 28) + bytes(4) + b'\xff' * (size - 28)


def packed_file(data=LONG_DATA, name='module', **options):
    stream = pack(data, **options)
    return file(name, stream, attributes=packed(len(data)) + hashed(stream))


def in_place(new):
    """A file in the place of the one with the long data, with an empty one behind it"""
    left = len(packed_file()) - len(new)
    return new + (empty(left) if left else b'')


def anchor(*headers):
    return b'\xadMdtHsh\x15' + struct.pack('>I', 2) + hashlib.sha256(b''.join(headers)).digest()


def header_of(whole):
    return whole[:struct.unpack_from('>I', whole, 20)[0]]


def with_headers_hash(*files):
    """A file system that ends with a file for the hash over the headers of all"""
    holder = file('holder', b'code' + anchor())
    headers = [header_of(f) for f in (*files, holder) if f[12:16] != b'\xff' * 4]
    return b''.join(files) + file('holder', b'code' + anchor(*headers))


def flash_map(size, *areas):
    """With the (start, size, name) of each area"""
    header = struct.pack('<8sBBQI32sH', b'__FMAP__', 1, 1, 0, size, b'FLASH', len(areas))
    return header + b''.join(struct.pack('<II32sH', *area, 0) for area in areas)


FRONT = b'\xff' * 0x100
OTHER = file('config', b'text')


class FileSystems(unittest.TestCase):
    def test_files_go_on_at_the_next_boundary_until_there_is_none(self):
        image = FRONT + OTHER + packed_file() + empty(ROOM) + b'\xff' * 0x100
        system, = cbfsimage.file_systems(image)
        self.assertEqual((system.start, system.end), (0x100, len(image) - 0x100))
        self.assertEqual([(f.name, f.type) for f in system.files],
                         [('config', RAW), ('module', RAW), ('', 0xFFFFFFFF)])
        self.assertEqual(image[system.files[0].data:system.files[0].end], b'text')
        self.assertEqual(sorted(system.files[1].attributes), [b'BCZL', b'hsaH'])

    def test_one_file_alone_is_a_file_system_as_well(self):
        self.assertEqual(len(cbfsimage.file_systems(FRONT + OTHER)), 1)
        self.assertEqual(cbfsimage.file_systems(FRONT + b'LARCHIVE'), [])

    def test_a_file_system_ends_with_its_area_of_the_flash_map(self):
        def places(*areas):
            image = flash_map(0x1000, (0, 0x400, b'FMAP'), *areas).ljust(0x400, b'\xff')
            image += file('one', b'1' * (0x400 - 40)) + OTHER + file('two', b'2')
            return [(s.start, s.end, [f.name for f in s.files])
                    for s in cbfsimage.file_systems(image.ljust(0x1000, b'\xff'))]
        whole = [(0x400, 0x880, ['one', 'config', 'two'])]
        self.assertEqual(places(), whole)
        self.assertEqual(places((0x400, 0xC00, b'COREBOOT')), whole)
        first, second = (0x400, 0x400, b'BOOTSPLASH'), (0x800, 0x800, b'COREBOOT')
        apart = [(0x400, 0x800, ['one']), (0x800, 0x880, ['config', 'two'])]
        self.assertEqual(places(first, second), apart)
        # The innermost area counts, in any order
        self.assertEqual(places((0x400, 0xC00, b'RW'), first, second), apart)
        self.assertEqual(places(first, second, (0x400, 0xC00, b'RW')), apart)

    def test_a_stream_is_unpacked_wherever_a_file_has_it(self):
        stream = pack(LONG_DATA)
        stage = struct.pack('<IQQII', 1, 0, 0, len(stream), 0x2000) + stream
        payload = struct.pack('>4sIIQII', b'CODE', 1, 56, 0, len(stream), 0x2000)
        payload += struct.pack('>4sIIQII', b'ENTR', 0, 0, 0, 0, 0) + stream
        for whole in (packed_file(), file('s', stage, OLD_STAGE), file('p', payload, PAYLOAD)):
            system, = cbfsimage.file_systems(whole)
            self.assertEqual(cbfsimage.unpacked(whole, system.files[0]), ([LONG_DATA], []))

    def test_what_a_file_states_wrongly_is_found(self):
        def faults(whole):
            return cbfsimage.unpacked(whole, cbfsimage.file_systems(whole)[0].files[0])[1]
        stream = pack(LONG_DATA)
        self.assertEqual(faults(file('m', stream, attributes=packed(0x1001))),
                         ['m unpacks to 1000h bytes, not 1001h'])
        self.assertEqual(faults(file('m', stream[:-40], attributes=packed(0x1000))), ["m can't be unpacked"])
        self.assertEqual(faults(file('m', pack(LONG_DATA, 0, 4), attributes=packed(0x1000))),
                         ["m has a stream that coreboot doesn't unpack"])
        wrong = file('m', stream, attributes=packed(0x1000) + hashed(b'x'))
        self.assertEqual(faults(wrong), ['m has a wrong hash'])


def sequence(text, distance=0, match=4):
    """A text with a match behind it, or the last one of a block"""
    def more(length):
        return b'' if length < 15 else b'\xff' * ((length - 15) // 255) + bytes([(length - 15) % 255])
    token = min(len(text), 15) << 4 | (min(match - 4, 15) if distance else 0)
    out = bytes([token]) + more(len(text)) + text
    return out + struct.pack('<H', distance) + more(match - 4) if distance else out


def lz4_frame(*blocks, header=b'\x60\x40\x82', end=bytes(4)):
    """Bytes are a packed block, and a string is one that is stored"""
    out = b'\x04\x22\x4d\x18' + header
    for block in blocks:
        stored = isinstance(block, str)
        data = block.encode() if stored else block
        out += struct.pack('<I', len(data) | stored << 31) + data
    return out + end


class Lz4(unittest.TestCase):
    LAST = sequence(b'the last text')

    def check(self, frame, expected, memory=None):
        try:
            found = cbfsimage.unlz4(frame, memory)
        except ValueError as fault:
            found = str(fault)
        self.assertEqual(found, expected)

    def test_texts_and_matches(self):
        self.check(lz4_frame(self.LAST), b'the last text')
        self.check(lz4_frame(sequence(b'abcd', 4, 8) + self.LAST), b'abcd' * 3 + b'the last text')
        for text in (14, 15, 269, 270, 525):
            for match in (4, 18, 19, 273, 274, 529):
                with self.subTest(text=text, match=match):
                    self.check(lz4_frame(sequence(b'x' * (text - 1) + b'y', 1, match) + self.LAST),
                               b'x' * (text - 1) + b'y' * (match + 1) + b'the last text')

    def test_blocks_packed_and_stored(self):
        self.check(lz4_frame('stored', self.LAST, 'stored'), b'storedthe last textstored')
        self.check(lz4_frame(), b'')

    def test_a_damaged_frame(self):
        whole = lz4_frame(sequence(b'abcd', 4, 8) + self.LAST)
        for size in range(len(whole)):
            with self.subTest(size=size):
                self.assertRaises(ValueError, cbfsimage.unlz4, whole[:size])
        self.check(b'\x05' + whole[1:], 'has no signature of LZ4')
        self.check(whole + b'x', 'has 1 bytes behind its end')
        self.check(lz4_frame(self.LAST, header=b'\x60\x40\x83'), 'has a wrong header')
        self.check(lz4_frame(sequence(b'abcd', 5) + self.LAST), 'refers to bytes in front of its block')
        self.check(lz4_frame('abcd', sequence(b'', 4) + self.LAST), 'refers to bytes in front of its block')

    def test_what_coreboot_does_not_take(self):
        self.check(lz4_frame(self.LAST, header=b'\x40\x40\xC0'), 'has a wrong header')
        near = 'has a match too near to the end of a block'
        self.check(lz4_frame(sequence(b'abcd', 4, 8) + sequence(b'text')), near)
        self.check(lz4_frame(sequence(b'abcd', 4, 6) + sequence(b'texts')), near)
        self.check(lz4_frame(sequence(b'abcd', 4, 7) + sequence(b'texts')), b'abcd' * 2 + b'abctexts')
        self.check(lz4_frame('x' * 0x10001), 'has a block that is larger than its header says')

    def test_a_frame_that_is_unpacked_over_itself(self):
        frame = lz4_frame(sequence(b'a', 1, 100) + self.LAST)
        data = b'a' * 101 + b'the last text'
        # 8 bytes between the data in front of the last token and the token, and what follows it
        enough = 101 + 8 + len(self.LAST) + 4
        self.check(frame, data, enough)
        self.check(frame, 'overwrites itself in %Xh bytes of memory' % (enough - 1), enough - 1)
        self.check(frame, 'is larger than its memory', len(frame) - 1)

    def test_a_short_match_needs_as_much_room_as_one_of_eight_bytes(self):
        run = sequence(b'r', 1, 500)
        for match in range(4, 14):
            with self.subTest(match=match):
                frame = lz4_frame(run + sequence(b'0123456789abcdef', 16, match) + self.LAST)
                data = b'r' * 501 + b'0123456789abcdef' * 2
                data = data[:501 + 16 + match] + b'the last text'
                enough = 501 + 16 + max(match + 8, 16) + len(self.LAST) + 4
                self.check(frame, data, enough)
                self.check(frame, 'overwrites itself in %Xh bytes of memory' % (enough - 1), enough - 1)

    def test_blocks_that_are_stored_are_copied_over_themselves(self):
        noise = hashlib.shake_128(b'stored').digest(300).hex()
        frame = lz4_frame(noise, sequence(b'a', 1, 100) + self.LAST, noise)
        data = noise.encode() + b'a' * 101 + b'the last text' + noise.encode()
        self.check(frame, data, len(frame) + 100)
        self.check(frame, 'overwrites itself in %Xh bytes of memory' % len(frame), len(frame))


class Lz4Files(unittest.TestCase):
    STREAM = lz4_frame(sequence(b'a', 1, 100) + Lz4.LAST)
    DATA = b'a' * 101 + b'the last text'
    MEMORY = 101 + 8 + len(Lz4.LAST) + 4

    def unpacked(self, whole):
        return cbfsimage.unpacked(whole, cbfsimage.file_systems(whole)[0].files[0])

    def test_a_stream_is_unpacked_wherever_a_file_has_it(self):
        def compression(size):
            return attribute(b'BCZL', struct.pack('>II', 2, size))
        right = [self.DATA], []
        self.assertEqual(self.unpacked(file('m', self.STREAM, attributes=compression(len(self.DATA)))), right)
        self.assertEqual(self.unpacked(file('m', self.STREAM, attributes=compression(9)))[1],
                         ['m unpacks to %Xh bytes, not 9h' % len(self.DATA)])
        self.assertEqual(self.unpacked(file('m', self.STREAM[:-5], attributes=compression(9)))[1],
                         ['m ends in the middle'])
        payload = struct.pack('>4sIIQII', b'CODE', 2, 56, 0, len(self.STREAM), len(self.DATA))
        payload += struct.pack('>4sIIQII', b'ENTR', 0, 0, 0, 0, 0) + self.STREAM
        self.assertEqual(self.unpacked(file('p', payload, PAYLOAD)), right)

    def test_a_stage_needs_memory_to_be_unpacked_over_itself(self):
        def old(memory):
            return file('s', struct.pack('<IQQII', 2, 0, 0, len(self.STREAM), memory) + self.STREAM, OLD_STAGE)

        def new(memory):
            size = attribute(b'BCZL', struct.pack('>II', 2, len(self.DATA)))
            return file('s', self.STREAM, 0x11, size + attribute(b'StgH', struct.pack('>QII', 0, 0, memory)))
        for stage in old, new:
            self.assertEqual(self.unpacked(stage(self.MEMORY)), ([self.DATA], []))
            self.assertEqual(self.unpacked(stage(self.MEMORY - 1))[1],
                             ['s overwrites itself in %Xh bytes of memory' % (self.MEMORY - 1)])


class ZstandardFiles(unittest.TestCase):
    STREAM = bytes.fromhex(
        '28b52ffd04682d01002202070ce06d6052f626b8fbc00f022c4fbfc7a05a5ec087cdd787bcaea14601004b484d26c225'
        '3f05')
    DATA = b'a line that repeats, ' * 9 + b'the last text'

    def unpacked(self, stream, size):
        whole = file('m', stream, attributes=attribute(b'BCZL', struct.pack('>II', 3, size)))
        return cbfsimage.unpacked(whole, cbfsimage.file_systems(whole)[0].files[0])

    @unittest.skipIf(cbfsimage.zstd is None, 'Python 3.14 has the unpacker')
    def test_a_stream_is_unpacked_and_has_its_size(self):
        size = len(self.DATA)
        self.assertEqual(self.unpacked(self.STREAM, size), ([self.DATA], []))
        self.assertEqual(self.unpacked(self.STREAM, size + 1)[1],
                         ['m unpacks to %Xh bytes, not %Xh' % (size, size + 1)])
        for damaged in (self.STREAM[:-1], self.STREAM[:-1] + b'x', self.STREAM + b'x', b'no stream'):
            self.assertEqual(self.unpacked(damaged, size), ([], ["m can't be unpacked"]))

    def test_an_older_python_says_that_it_lacks_the_unpacker(self):
        with mock.patch.object(cbfsimage, 'zstd', None):
            self.assertEqual(self.unpacked(self.STREAM, 9), ([], ["m can't be checked before Python 3.14"]))


class After(unittest.TestCase):
    """What is wrong about an image after a change in a file"""
    OLD = FRONT + with_headers_hash(packed_file(), OTHER, empty(ROOM))

    def check(self, expected, new, old=OLD):
        self.assertEqual(len(old), len(new))
        self.assertEqual(cbfsimage.wrong_after(old, new, len(FRONT)), expected)

    def test_a_file_in_its_place_or_another_one_is_fine(self):
        new = packed_file(NEW_DATA)
        left = len(packed_file()) - len(new)
        self.assertGreater(left, 0)
        self.check([], FRONT + with_headers_hash(new, empty(left), OTHER, empty(ROOM)))
        self.check([], FRONT + with_headers_hash(empty(len(packed_file())), OTHER, new, empty(ROOM - len(new))))

    def test_the_same_file_as_before_has_no_change(self):
        self.check(["module hasn't changed"], self.OLD)

    def test_a_file_that_is_gone_or_there_twice_is_found(self):
        size = len(packed_file())
        self.check(['module is there 0 times'], FRONT + with_headers_hash(empty(size), OTHER, empty(ROOM)))
        self.check(['module is there 2 times'], FRONT + with_headers_hash(
            packed_file(), OTHER, packed_file(), empty(ROOM - size)))

    def test_another_file_has_to_stay_as_it_is(self):
        new = packed_file(NEW_DATA)
        self.check(["config isn't as it was"], FRONT + with_headers_hash(
            new, empty(len(packed_file()) - len(new)), file('config', b'next'), empty(ROOM)))

    def test_a_file_system_with_another_end_is_found(self):
        new = FRONT + packed_file(NEW_DATA)
        self.check(['the file systems have other places'], new.ljust(len(self.OLD), b'\xff'))

    def test_an_empty_file_has_to_be_blank(self):
        new = bytearray(FRONT + with_headers_hash(empty(len(packed_file())), OTHER,
                                                  packed_file(NEW_DATA),
                                                  empty(ROOM - len(packed_file(NEW_DATA)))))
        new[len(FRONT) + 0x40] = 0
        self.check(['the empty file at 100h holds data'], bytes(new))

    def test_data_of_another_size_are_found(self):
        new = packed_file(NEW_DATA + b'more')
        self.check(['module unpacks to other sizes'], FRONT + with_headers_hash(
            new, empty(len(packed_file()) - len(new)), OTHER, empty(ROOM)))

    def test_hashes_that_were_right_have_to_be_right_again(self):
        old, stream = packed_file(), pack(NEW_DATA)
        new = file('module', stream, attributes=packed(len(NEW_DATA)) + hashed(b'x'))
        self.check(['module has a wrong hash'], FRONT + with_headers_hash(
            new, empty(len(old) - len(new)), OTHER, empty(ROOM)))
        files = in_place(packed_file(NEW_DATA)) + OTHER + empty(ROOM)
        wrong = files + file('holder', b'code' + anchor(b'x'))
        self.check(['the hash over the headers is wrong now'], FRONT + wrong)
        # One that was wrong before stays
        self.check([], FRONT + wrong, FRONT + old + OTHER + empty(ROOM) + file('holder', b'code' + anchor(b'x')))


def prime(bits, numbers):
    while True:
        n = numbers.getrandbits(bits) | 1 | 3 << (bits - 2)
        if n % 65537 != 1 and all(n % p for p in (3, 5, 7, 11, 13)) and all(
                pow(numbers.randrange(2, n), n - 1, n) == 1 for _ in range(8)):
            return n


class Signatures(unittest.TestCase):
    """The key is made for each run"""
    @classmethod
    def setUpClass(cls):
        numbers = random.Random()
        p, q = prime(512, numbers), prime(512, numbers)
        cls.modulus, cls.secret = p * q, pow(65537, -1, (p - 1) * (q - 1))

    def sign(self, message):
        digest = bytes.fromhex('3031300d060960864801650304020105000420') + hashlib.sha256(message).digest()
        padded = b'\0\1' + b'\xff' * (128 - 3 - len(digest)) + b'\0' + digest
        return pow(int.from_bytes(padded, 'big'), self.secret, self.modulus).to_bytes(128, 'big')

    def image(self, main, signed=None):
        """A flash map at 0h, a key block at 400h, and the signed files at 1000h"""
        areas = [(0, 0x400, b'FMAP'), (0x400, 0xC00, b'VBLOCK_A'), (0x1000, 0x1000, b'FW_MAIN_A')]
        key = struct.pack('<II', 32, 0) + self.modulus.to_bytes(128, 'little') + bytes(128)
        # The data key lies behind the header of the key block, and its place counts from its own field
        key_block = struct.pack('<8sIIQ', b'CHROMEOS', 2, 1, 0x300) + bytes(24 + 24 + 8)
        key_block += struct.pack('<QQQQ', 32, len(key), 1, 1) + key
        signature = self.sign(main[:0x800] if signed is None else signed)
        preamble = bytes(40 + 8 + 32) + struct.pack('<QQQ', 24, 128, 0x800) + signature
        image = flash_map(0x2000, *areas).ljust(0x400, b'\xff') + key_block.ljust(0x300, b'\0') + preamble
        return image.ljust(0x1000, b'\xff') + main.ljust(0x1000, b'\xff')

    def test_a_right_signature_is_read_with_the_key_beside_it(self):
        main = packed_file() + empty(ROOM)
        self.assertEqual(cbfsimage.signed_places(self.image(main.ljust(0x1000, b'\xff'))), [(0x1000, 0x1800)])
        self.assertEqual(cbfsimage.signed_places(self.image(main, b'something else')), [])
        self.assertEqual(cbfsimage.signed_places(FRONT + main), [])

    def test_a_change_under_a_signature_needs_a_question(self):
        main = [(in_place(packed_file(data)) + empty(ROOM)).ljust(0x1000, b'\xff')
                for data in (LONG_DATA, NEW_DATA)]
        before = self.image(main[0])
        after = before[:0x1000] + main[1]
        def wrong(new, *places):
            return cbfsimage.wrong_signatures(before, new, 'Question broken-hash: Hashes\n' + ''.join(
                '    %s covers the change at %s\n' % line for line in places))
        unasked = ['the signature over 1000h to 1800h is wrong now, and nothing asked about it']
        signature = 'Verified boot signature'
        self.assertEqual(wrong(after, (signature, '1040h')), [])
        self.assertEqual(wrong(after, (signature, '20h'), (signature, '17FFh')), [])
        self.assertEqual(wrong(before), [])
        self.assertEqual(wrong(after), unasked)
        # A question about something else
        self.assertEqual(wrong(after, (signature, '1800h')), unasked)
        self.assertEqual(wrong(after, ('CBFS file hash', '1040h')), unasked)


if __name__ == '__main__':
    unittest.main()
