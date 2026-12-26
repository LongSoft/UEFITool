"""Tests of scripts/elfread.py and scripts/elfsigned.py. Run: python3 tests/test_elfread.py"""
import functools
import hashlib
import os
import secrets
import struct
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import elfread  # noqa: E402
from elfimages import certificate, der, elf, number, signed_image  # noqa: E402
import elfsigned  # noqa: E402
import snapread  # noqa: E402

OID_P384, OID_EC_KEY = bytes.fromhex('2B81040022'), bytes.fromhex('2A8648CE3D0201')
OID_ECDSA_SHA384, OID_RSA = bytes.fromhex('2A8648CE3D040303'), bytes.fromhex('2A864886F70D010101')
OID_PSS, OID_PKCS1_SHA256 = bytes.fromhex('2A864886F70D01010A'), bytes.fromhex('2A864886F70D01010B')

BOTH = {'qualcomm': ('Chip', True, True), 'vendor': ('Signer', True, True)}


class CurveKey:
    """A key made for one run"""
    scheme = der(0x30, der(6, OID_ECDSA_SHA384))

    def __init__(self):
        self.secret = secrets.randbelow(elfsigned.ORDER - 1) + 1
        point = elfsigned.times(self.secret, elfsigned.BASE)
        self.info = der(0x30, der(0x30, der(6, OID_EC_KEY), der(6, OID_P384)),
                        der(3, b'\0\4', *(n.to_bytes(48, 'big') for n in point)))

    def sign(self, data):
        once = secrets.randbelow(elfsigned.ORDER - 1) + 1
        r = elfsigned.times(once, elfsigned.BASE)[0] % elfsigned.ORDER
        z = int.from_bytes(hashlib.sha384(data).digest(), 'big')
        s = pow(once, -1, elfsigned.ORDER) * (z + r * self.secret) % elfsigned.ORDER
        return der(0x30, number(r), number(s))


def is_prime(n):
    if any(n % p == 0 for p in (3, 5, 7, 11, 13, 17, 19, 23)):
        return False
    return all(pow(a, n - 1, n) == 1 for a in (2, 3, 5, 7))


def prime(bits):
    while True:
        n = secrets.randbits(bits) | 3 << bits - 2 | 1
        if is_prime(n) and (n - 1) % 65537:
            return n


class RsaKey:
    """One for RSASSA-PSS, or for a bare hash with the IDs in it"""
    def __init__(self, is_pss):
        p, q = prime(512), prime(512)
        self.modulus, self.secret = p * q, pow(65537, -1, (p - 1) * (q - 1))
        self.is_pss = is_pss
        self.scheme = der(0x30, der(6, OID_PSS if is_pss else OID_PKCS1_SHA256))
        self.info = der(0x30, der(0x30, der(6, OID_RSA), der(5)),
                        der(3, b'\0', der(0x30, number(self.modulus), number(65537))))

    def power(self, padded):
        return pow(int.from_bytes(padded, 'big'), self.secret, self.modulus).to_bytes(128, 'big')

    def sign(self, data):
        digest = hashlib.sha256(data).digest()
        if not self.is_pss:  # Of a certificate
            name = der(0x30, der(6, bytes.fromhex('608648016503040201')), der(5))
            return self.power(self.pkcs1(der(0x30, name, der(4, digest))))
        salt = secrets.token_bytes(32)
        inner = hashlib.sha256(bytes(8) + digest + salt).digest()
        block = bytes(128 - 32 - 32 - 2) + b'\1' + salt
        mask = elfsigned.mask_of(inner, len(block), 'sha256')
        masked = bytes(a ^ b for a, b in zip(block, mask))
        return self.power(bytes([masked[0] & 0x7F]) + masked[1:] + inner + b'\xBC')

    @staticmethod
    def pkcs1(value):
        return b'\0\1' + b'\xFF' * (128 - 3 - len(value)) + b'\0' + value

    def sign_with_ids(self, data, software, hardware):
        digest = hashlib.sha256(data).digest()
        for value, mask in ((software, 0x36), (hardware, 0x5C)):
            digest = hashlib.sha256(bytes(b ^ mask for b in value.to_bytes(8, 'big')) + digest).digest()
        return self.power(self.pkcs1(digest))


@functools.lru_cache(None)
def rsa_key(is_pss, name):
    """One for all tests of a run, as it takes a while to make"""
    return RsaKey(is_pss)


def chain_of(key, names=('Signer', 'Root'), ids=None):
    """Certificates for the key, the root behind the first one"""
    root, out = CurveKey() if isinstance(key, CurveKey) else rsa_key(key.is_pss, 'root'), b''
    for name, own, issuer in ((names[0], key, root), (names[1], root, root)):
        units = ['01 %016X SW_ID' % ids[0], '02 %016X HW_ID' % ids[1]] if ids and own is key else []
        out += certificate(name, own.info, issuer.scheme, issuer.sign, units)
    return out


class Signer:
    def __init__(self, key, certificates, ids=None):
        self.key, self.certificates, self.ids = key, certificates, ids
        self.size = 128 if isinstance(key, RsaKey) else 104

    def sign(self, data):
        return self.key.sign_with_ids(data, *self.ids) if self.ids else self.key.sign(data)


class Files(unittest.TestCase):
    def test_both_classes_are_read(self):
        for is_64 in (False, True):
            image = b'\xFF' * 48 + signed_image(is_64=is_64) + b'\xFF' * 16
            files = elfread.files(image)
            self.assertEqual([f.place for f in files], [48])
            self.assertEqual(files[0].end, len(image) - 16)
            self.assertEqual([s.kind for s in files[0].segments], [7, 2, 0])

    def test_a_file_without_hashes_counts_only_in_front_of_one_with_them(self):
        plain = elf([(0, b'loader', None)])
        marked = signed_image()
        self.assertEqual([f.place for f in elfread.files(plain + marked)], [0, len(plain)])
        self.assertEqual([f.place for f in elfread.files(plain + b'\0' + marked)], [len(plain) + 1])
        self.assertEqual(elfread.files(plain), [])

    def test_a_cut_file_is_none(self):
        self.assertEqual(elfread.files(signed_image()[:-1]), [])

    def test_a_segment_in_the_headers_makes_it_none(self):
        self.assertEqual(elfread.files(signed_image(others=((0, b'a', 0x20),))), [])

    def test_overlapping_segments_are_one_item(self):
        image = signed_image(others=((0, b'a' * 32, 0x1000), (0, b'a' * 16, 0x1010), (0, b'b', None)))
        groups = elfread.files(image)[0].groups()
        self.assertEqual([(g.offset, g.size, g.numbers) for g in groups[1:]],
                         [(0x1000, 32, (2, 3)), (0x1020, 1, (4,))])

    def test_a_file_in_a_segment_is_found_too(self):
        inner = signed_image()
        image = signed_image(others=((5, inner, None),))
        self.assertEqual(len(elfread.files(image)), 2)

    def test_a_leftover_doesnt_hide_the_file_in_it(self):
        inner = signed_image()
        leftover = signed_image(others=((0, bytes(0x1000), 0x2000), (0, bytes(0x4000), 0x3000)))
        # Its end is overwritten, and a file lies where one of its segments ended
        rest = (leftover[:0x2F00] + inner).ljust(0x6000, b'\0')
        image = signed_image(others=((0, rest, None),)) + bytes(0x2000)
        self.assertEqual([f.place for f in elfread.files(image)], [0, image.index(inner)])


class Hashes(unittest.TestCase):
    def test_right_and_wrong_ones(self):
        for version in (3, 5, 6, 7, 8):
            image = bytearray(signed_image(version))
            hashes = elfread.files(image)[0].hashes(image)
            self.assertEqual(hashes.version, version)
            self.assertEqual({n: ok for n, ok in hashes.results.items()}, {0: True, 2: True}, version)
            image[-1] ^= 1
            hashes = elfread.files(image)[0].hashes(image)
            self.assertEqual(hashes.results, {0: True, 2: False})

    def test_the_places_of_the_hashes(self):
        for version in (3, 8):
            metadata = (b'', b'', b'') if version == 3 else (b'a', b'b', b'c')
            image = bytes(16) + signed_image(version, metadata=metadata)
            file = elfread.files(image)[0]
            hashes = file.hashes(image)
            self.assertEqual(list(hashes.places), [0, 2])
            for number, (start, end) in hashes.places.items():
                segment = file.segments[number]
                data = image[file.place + segment.offset:file.place + segment.offset + segment.size]
                self.assertEqual(image[start:end], hashlib.new(hashes.algorithm, data).digest())

    def test_an_empty_segment_has_no_result(self):
        image = signed_image(others=((0, b'', None), (0, b'x', None)))
        self.assertEqual(elfread.files(image)[0].hashes(image).results, {0: True, 3: True})

    def test_the_software_id(self):
        common = struct.pack('<6I', 0, 0, 0x25, 0, 3, 0)
        image = signed_image(7, metadata=(common, b'', b''))
        self.assertEqual(elfread.files(image)[0].hashes(image).software, 0x25)
        own = struct.pack('<3I', 0, 0, 9).ljust(0x78, b'\0')
        image = signed_image(6, metadata=(b'', b'', own))
        self.assertEqual(elfread.files(image)[0].hashes(image).software, 9)

    def test_no_table(self):
        image = elf([(2, struct.pack('<2I', 0, 9) + bytes(80), None), (0, b'x', None)])
        self.assertIsNone(elfread.files(image)[0].hashes(image))


class Signatures(unittest.TestCase):
    def results(self, image):
        return elfread.files(image)[0].hashes(image).signers

    def test_one_signer(self):
        key = CurveKey()
        image = signed_image(7, {'vendor': Signer(key, chain_of(key))})
        self.assertEqual(self.results(image), {'vendor': ('Signer', True, True)})

    def test_two_signers_see_the_other_one_as_zeros(self):
        metadata = (bytes(24), b'q' * 0xE0, b'v' * 0xE0)
        keys = CurveKey(), CurveKey()
        signers = {'qualcomm': Signer(keys[0], chain_of(keys[0], ('Chip', 'Root'))),
                   'vendor': Signer(keys[1], chain_of(keys[1]))}
        for version in (6, 7, 8):
            image = signed_image(version, signers, (b'' if version == 6 else metadata[0], *metadata[1:]))
            self.assertEqual(self.results(image), BOTH)

    def test_pss_and_the_order_of_version_5(self):
        keys = rsa_key(True, 'chip'), rsa_key(True, 'signer')
        image = signed_image(5, {'qualcomm': Signer(keys[0], chain_of(keys[0], ('Chip', 'Root'))),
                                 'vendor': Signer(keys[1], chain_of(keys[1]))})
        self.assertEqual(self.results(image), BOTH)

    def test_ids(self):
        key, ids = rsa_key(False, 'signer'), (9, 0x11223344)
        image = signed_image(3, {'vendor': Signer(key, chain_of(key, ids=ids), ids)})
        self.assertEqual(self.results(image), {'vendor': ('Signer', True, True)})
        self.assertEqual(elfread.files(image)[0].hashes(image).software, 9)

    def test_a_wrong_signature_and_a_wrong_chain(self):
        key = CurveKey()
        image = signed_image(7, {'vendor': Signer(key, chain_of(key))})
        place = image.index(b'Signer')
        broken = image[:place] + b'signer' + image[place + 6:]
        self.assertEqual(self.results(broken), {'vendor': ('signer', True, False)})
        other = CurveKey()
        image = signed_image(7, {'vendor': Signer(other, chain_of(key))})
        self.assertEqual(self.results(image), {'vendor': ('Signer', False, True)})


def text_of(image, change=lambda lines: lines):
    """The snapshot of a right parser of the first file of an image, with a change"""
    file = elfread.files(image)[0]
    hashes = file.hashes(image)
    lines = ['[0] Image / UEFI | UEFI image', '  offset=0h base=0h header=0h body=%Xh tail=0h' % len(image),
             '[0.0] Qualcomm image /  | Qualcomm image',
             '  offset=%Xh base=%Xh header=0h body=%Xh tail=0h' % (file.place, file.place, file.end - file.place),
             '[0.0.0] ELF headers /  | ELF headers',
             '  offset=0h base=%Xh header=0h body=%Xh tail=0h' % (file.place, file.headers_size)]
    for i, group in enumerate(file.groups()):
        kind = 'Hash segment' if group.is_hashes else 'ELF segment'
        lines += ['[0.0.%d] %s /  | %s' % (i + 1, kind, elfread.name_of(group.numbers)),
                  '  offset=%Xh base=%Xh header=0h body=%Xh tail=0h'
                  % (group.offset, file.place + group.offset, group.size)]
        if not group.is_hashes:
            continue
        lines += ['  | Version: %d' % hashes.version, '  | Hash algorithm: SHA-384']
        for who, (name, is_right, is_chained) in hashes.signers.items():
            label = who.capitalize() + "'s "
            words = {True: 'valid', False: 'invalid'}
            lines += ['  | %ssignature: %s' % (label, words[is_right]), '  | %ssigner: %s' % (label, name),
                      '  | %scertificates: %s' % (label, words[is_chained])]
        for n, (number_, is_right) in enumerate(hashes.results.items()):
            s = file.segments[number_]
            lines.append('  record: integrity mechanism=qualcomm-segment-hash algorithm=Ch result=%s group=%d '
                         'range=%Xh+%Xh' % (elfread.WORDS[is_right], n + 1, file.place + s.offset, s.size))
    return '## tree\n' + '\n'.join(change(lines))


def tree_of(image, change=lambda lines: lines):
    return snapread.parse(text_of(image, change))


class Comparison(unittest.TestCase):
    def setUp(self):
        key = CurveKey()
        self.image = b'\xFF' * 16 + signed_image(7, {'vendor': Signer(key, chain_of(key))},
                                                 others=((0, b'one', None), (0, b'two', None)))

    def findings(self, change=lambda lines: lines):
        return elfread.differences(self.image, tree_of(self.image, change))

    def test_the_same_tree_has_no_finding(self):
        self.assertEqual(self.findings(), [])

    def replaced(self, old, new):
        def change(lines):
            self.assertTrue(any(old in line for line in lines), old)
            return [line.replace(old, new) for line in lines]
        return self.findings(change)

    def test_a_wrong_result_of_a_hash(self):
        found = self.replaced('result=valid group=2', 'result=invalid group=2')
        self.assertEqual(len(found), 1)
        self.assertIn('hash of segment 2', found[0])

    def test_two_segments_with_the_same_bytes(self):
        others = ((0, b'one', 0x1000), (0, b'one', 0x1000))
        self.image = signed_image(others=others)
        self.assertEqual(self.findings(), [])
        found = self.findings(lambda lines: [line for line in lines if ' group=3 ' not in line])
        self.assertEqual(len(found), 1)

    def test_a_missing_segment(self):
        self.assertEqual(len(self.findings(lambda lines: lines[:-2])), 1)

    def test_a_wrong_signer(self):
        self.assertIn('signer', self.replaced('signer: Signer', 'signer: Another')[0])

    def test_a_wrong_result_of_a_signature(self):
        self.assertIn('signature', self.replaced("Vendor's signature: valid", "Vendor's signature: invalid")[0])
        self.assertIn('certificates', self.replaced("certificates: valid", "certificates: invalid")[0])

    def test_a_wrong_version(self):
        self.assertIn('version', self.replaced('Version: 7', 'Version: 6')[0])

    def test_a_missing_file_and_one_too_many(self):
        self.assertEqual(len(elfread.differences(self.image, tree_of(self.image)[:1])), 1)
        self.assertEqual(len(elfread.differences(b'\0' * len(self.image), tree_of(self.image))), 1)

    def test_files_are_compared_with_what_the_program_prints(self):
        with tempfile.TemporaryDirectory() as folder:
            path, script = os.path.join(folder, 'image'), os.path.join(folder, 'parser.py')
            with open(path, 'wb') as f:
                f.write(self.image)
            for change, count in (('valid', 0), ('invalid', 1)):
                text = text_of(self.image).replace('result=valid group=1 ', 'result=%s group=1 ' % change)
                with open(script, 'w') as f:
                    f.write('print(%r)' % text)
                result = elfread.check(([sys.executable, '-I', script], path))
                self.assertEqual((result.path, len(result.findings)), (path, count))
                self.assertEqual((result.counts['files'], result.counts['right hashes']), (1, 3))
            with open(script, 'w') as f:
                f.write('raise SystemExit(3)')
            self.assertEqual(len(elfread.check(([sys.executable, '-I', script], path)).findings), 1)
            with open(path, 'wb') as f:
                f.write(b'none')
            self.assertEqual(elfread.check((['no such program'], path)).findings, [])


if __name__ == '__main__':
    unittest.main()
