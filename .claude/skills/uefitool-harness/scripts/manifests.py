"""Makes the manifests of Intel Boot Guard and a FIT that leads to them, for boottest.py and the tests of the
verifier. They are signed with keys of our own, which are made for each run and never leave its folder."""
import contextlib
import hashlib
import os
import shutil
import struct
import subprocess
import tempfile


KEY_MANIFEST, BOOT_POLICY = 0x0B, 0x0C  # The types of their entries in a FIT
RSASSA, RSAPSS = 0x14, 0x16
ALGORITHMS = {4: 'sha1', 0xB: 'sha256', 0xC: 'sha384', 0xD: 'sha512'}
SHA1, SHA256, SHA384 = 4, 0xB, 0xC
PADDINGS = {RSASSA: ('pkcs1',), RSAPSS: ('pss', '-sigopt', 'rsa_pss_saltlen:digest')}
VERSION_2 = 0x20
KEY_MANIFEST_SVN = 18  # Where a key manifest of version 2 states its security version
EXPONENT = 65537
FIT_POINTER = 0x40  # From the end of the flash
FIT_ENTRY_SIZE = 16
RESET_VECTOR = 0xFFFFFFF0
IBB_SETTINGS = bytes(44)
NO_HASH = struct.pack('<2H', 0x10, 0)


def openssl(*arguments):
    return subprocess.run(['openssl', *arguments], check=True, capture_output=True).stdout


def has_openssl():
    return shutil.which('openssl') is not None


class TestKey:
    """A private key of our own in a folder that is deleted after the run"""
    __test__ = False  # Not a class of tests, whatever its name says to test runners

    def __init__(self, folder, name='key', bits=3072, exponent=EXPONENT):
        self.folder, self.bits = folder, bits
        self.path = os.path.join(folder, name + '.pem')
        openssl('genpkey', '-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:%d' % bits,
                '-pkeyopt', 'rsa_keygen_pubexp:%d' % exponent, '-out', self.path)
        text = openssl('rsa', '-in', self.path, '-noout', '-modulus').decode().strip()
        self.modulus = bytes.fromhex(text.partition('=')[2])[::-1]  # Little-endian, as in the manifests

    def signature(self, data, scheme=RSAPSS, algorithm=SHA384):
        """Big-endian, as in the manifests"""
        path = os.path.join(self.folder, 'signed')
        with open(path, 'wb') as f:
            f.write(data)
        padding, *options = PADDINGS[scheme]
        return openssl('dgst', '-' + ALGORITHMS[algorithm], '-sign', self.path, '-sigopt',
                       'rsa_padding_mode:' + padding, *options, path)


@contextlib.contextmanager
def new_key(work):
    """A key of our own, of which nothing is left in this folder after its use"""
    with tempfile.TemporaryDirectory(dir=work) as folder:
        yield TestKey(folder)


def key_signature(data, key, scheme, algorithm):
    """What ends a manifest: the key and its signature of these bytes. It states the usual exponent for any key"""
    return (struct.pack('<BHBHI', 0x10, 1, 0x10, key.bits, EXPONENT) + key.modulus
            + struct.pack('<HBHH', scheme, 0x10, key.bits, algorithm) + key.signature(data, scheme, algorithm))


def with_header(algorithm, data):
    digest = hashlib.new(ALGORITHMS[algorithm], data).digest()
    return struct.pack('<2H', algorithm, len(digest)) + digest


def key_manifest(version, key, policy_key, scheme=RSAPSS, algorithm=SHA384, svn=0):
    """With the hash of the key that signs the boot policy"""
    key_hash = with_header(algorithm, policy_key.modulus)
    if version < VERSION_2:
        content = b'__KEYM__' + struct.pack('<4B', version, 0x10, svn, 1) + key_hash
    else:
        hashes = struct.pack('<Q', 1) + key_hash
        numbers = version, 0, 0, 24 + len(hashes), 1, svn, 1, algorithm, 1
        content = b'__KEYM__' + struct.pack('<2B2H3x3B2H', *numbers) + hashes
    return content + key_signature(content, key, scheme, algorithm)


def ibb_segments(segments, address):
    return bytes([len(segments)]) + b''.join(
        struct.pack('<2H2I', 0, flags, address + offset, size) for offset, size, flags in segments)


def boot_policy(version, image, segments, address, key, scheme=RSAPSS, algorithm=SHA384):
    """With the hashes of the (offset, size, flags) of an image at this address. Only those with the flags 0 are
    hashed"""
    data = b''.join(image[offset:offset + size] for offset, size, flags in segments if flags == 0)
    if version < VERSION_2:
        element = (b'__IBBS__' + bytes([version, 0, 0, 0]) + IBB_SETTINGS
                   + struct.pack('<2H', SHA256, 32) + bytes(32)
                   + struct.pack('<I', RESET_VECTOR) + with_header(SHA256, data) + ibb_segments(segments, address))
        signed = b'__ACBP__' + struct.pack('<6BH', version, 0, 1, 0, 0, 0, 0x40) + element
        content = signed + b'__PMSG__' + bytes([version])
    else:
        hashes = b''.join(with_header(a, data) for a in (SHA1, SHA256, SHA384))
        body = (struct.pack('<4B', 0, 0, 0, 0xF) + IBB_SETTINGS + NO_HASH
                + struct.pack('<I2H', RESET_VECTOR, len(hashes) + 4, 3) + hashes + NO_HASH
                + bytes(3) + ibb_segments(segments, address))
        elements = b'__IBBS__' + struct.pack('<2BH', version, 0, 12 + len(body)) + body
        elements += b'__PMSG__' + struct.pack('<2BH', version, 0, 0)
        numbers = version, 0, 20, 20 + len(elements), 1, 0, 0, 0, 0x40
        signed = content = b'__ACBP__' + struct.pack('<2B2H4BH', *numbers) + elements
    return content + key_signature(signed, key, scheme, algorithm)


def fit(entries, count=None):
    """A table with entries of (type, address)"""
    head = struct.pack('<8sIHBB', b'_FIT_   ', count or 1 + len(entries), 0x100, 0, 0)
    table = head + b''.join(struct.pack('<QIHBB', address, 0, 0x100, kind, 0) for kind, address in entries)
    return table[:15] + bytes([-sum(table) & 0xff]) + table[16:]
