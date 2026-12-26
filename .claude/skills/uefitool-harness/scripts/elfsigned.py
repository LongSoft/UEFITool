"""Verifies the signatures in the images of Qualcomm boards with nothing but whole numbers: RSA with PSS or with
IDs in the hash, and ECDSA on the curve P-384. For elfread.py, which reads the images. Only for checks: the time it
takes depends on the numbers, which would give a secret key away.
"""
import collections
import hashlib
import re

PRIME = 2 ** 384 - 2 ** 128 - 2 ** 96 + 2 ** 32 - 1
ORDER = int('FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF'
            'C7634D81F4372DDF581A0DB248B0A77AECEC196ACCC52973', 16)
BASE = (int('AA87CA22BE8B05378EB1C71EF320AD746E1D3B628BA79B98'
            '59F741E082542A385502F25DBF55296C3A545E3872760AB7', 16),
        int('3617DE4A96262C6F5D9E98BF9292DC29F8F41DBD289A147C'
            'E9DA3113B5F0B8C00A60B1CE1D7E819D7A431D7C90EA0E5F', 16))
POINT_SIZE = 48
OID_P384, OID_RSA = bytes.fromhex('2B81040022'), bytes.fromhex('2A864886F70D010101')
OID_PSS, OID_COMMON_NAME = bytes.fromhex('2A864886F70D01010A'), bytes.fromhex('550403')
SEQUENCE, INTEGER, BIT_STRING, OID = 0x30, 2, 3, 6
INNER, OUTER = 0x36, 0x5C  # What the bytes of the software and hardware ID are combined with

# key is (modulus, exponent) or a point, and is_pss tells how the certificate itself is signed
Certificate = collections.namedtuple('Certificate', 'data body signature key is_rsa is_pss name ids')


def plus(p, q):
    """The sum of two points of the curve, None being the one at infinity"""
    if p is None or q is None:
        return q if p is None else p
    if p[0] == q[0]:
        if (p[1] + q[1]) % PRIME == 0:
            return None
        slope = 3 * (p[0] * p[0] - 1) * pow(2 * p[1], -1, PRIME)
    else:
        slope = (q[1] - p[1]) * pow(q[0] - p[0], -1, PRIME)
    x = (slope * slope - p[0] - q[0]) % PRIME
    return x, (slope * (p[0] - x) - p[1]) % PRIME


def times(factor, point):
    result = None
    while factor:
        if factor & 1:
            result = plus(result, point)
        point = plus(point, point)
        factor >>= 1
    return result


def elements(data):
    """(tag, value, whole element) of the DER elements that lie one behind the other"""
    at = 0
    while at + 2 <= len(data):
        size, start = data[at + 1], at + 2
        if size & 0x80:
            digits = size & 0x7F
            size, start = int.from_bytes(data[start:start + digits], 'big'), start + digits
        if start + size > len(data):
            return
        yield data[at], data[start:start + size], data[at:start + size]
        at = start + size


def key_of(info):
    """(key, whether it is one of RSA) of a certificate's key, or None"""
    (_, algorithm, _), (_, bits, _) = list(elements(info))[:2]
    oids = [value for tag, value, _ in elements(algorithm) if tag == OID]
    if OID_RSA in oids:
        numbers = [int.from_bytes(v, 'big') for _, v, _ in elements(next(elements(bits[1:]))[1])]
        return (numbers[0], numbers[1]), True
    if OID_P384 in oids and len(bits) == 2 + 2 * POINT_SIZE:
        return (int.from_bytes(bits[2:2 + POINT_SIZE], 'big'), int.from_bytes(bits[2 + POINT_SIZE:], 'big')), False
    return None


def name_of(subject):
    """The common name in the owner's name, or an empty text"""
    for _, part, _ in elements(subject):
        for _, attribute, _ in elements(part):
            fields = list(elements(attribute))
            if fields[0][1] == OID_COMMON_NAME:
                return fields[1][1].decode('latin-1')
    return ''


def certificate(data):
    """The certificate that is this element, or None if its key is of another kind"""
    (_, body, whole), (_, scheme, _), (_, bits, _) = list(elements(next(elements(data))[1]))[:3]
    fields = [e for e in elements(body) if e[0] != 0xA0]  # Without the version
    subject, key = fields[4], key_of(fields[5][1])
    if key is None:
        return None
    ids = [re.search(rb'%02d ([0-9A-F]{16}) %s' % pair, subject[1]) for pair in ((1, b'SW_ID'), (2, b'HW_ID'))]
    return Certificate(data, whole, bits[1:], *key, OID_PSS in scheme, name_of(subject[1]),
                       [int(m.group(1), 16) for m in ids] if all(ids) else None)


def certificates(data):
    """Those that lie one behind the other, up to what is none"""
    found = []
    for tag, _, whole in elements(data):
        try:
            one = certificate(whole) if tag == SEQUENCE else None
        except (ValueError, IndexError, StopIteration):
            one = None
        if one is None:
            break
        found.append(one)
    return found


def mask_of(seed, size, algorithm):
    blocks = range(-(-size // hashlib.new(algorithm).digest_size))
    return b''.join(hashlib.new(algorithm, seed + n.to_bytes(4, 'big')).digest() for n in blocks)[:size]


def opened(key, signature):
    """What an RSA signature holds, in the size of the key"""
    size = (key[0].bit_length() + 7) // 8
    return pow(int.from_bytes(signature, 'big'), key[1], key[0]).to_bytes(size, 'big')


def is_pss_right(key, signature, data):
    block, size = opened(key, signature), hashlib.sha256().digest_size
    masked, inner = block[:-size - 1], block[-size - 1:-1]
    plain = bytes(a ^ b for a, b in zip(masked, mask_of(inner, len(masked), 'sha256')))
    zeros, _, salt = (bytes([plain[0] & 0x7F]) + plain[1:]).partition(b'\1')
    digest = hashlib.sha256(bytes(8) + hashlib.sha256(data).digest() + salt).digest()
    return block[-1] == 0xBC and not any(zeros) and digest == inner


def is_padded(block, value):
    """Whether a value fills an RSA block in the way of PKCS#1"""
    return block == b'\0\1' + b'\xFF' * (len(block) - 3 - len(value)) + b'\0' + value


def is_pkcs1_right(key, signature, data):
    name = bytes.fromhex('3031300D060960864801650304020105000420')
    return is_padded(opened(key, signature), name + hashlib.sha256(data).digest())


def is_right_with_ids(key, signature, data, ids):
    digest = hashlib.sha256(data).digest()
    for value, mask in zip(ids, (INNER, OUTER)):
        digest = hashlib.sha256(bytes(b ^ mask for b in value.to_bytes(8, 'big')) + digest).digest()
    return is_padded(opened(key, signature), digest)


def is_curve_right(key, signature, data):
    pair = next(elements(signature), None)
    numbers = [int.from_bytes(v, 'big') for _, v, _ in elements(pair[1])] if pair else []
    if len(numbers) != 2 or not all(0 < n < ORDER for n in numbers):
        return False
    inverse = pow(numbers[1], -1, ORDER)
    digest = int.from_bytes(hashlib.sha384(data).digest(), 'big')
    point = plus(times(digest * inverse % ORDER, BASE), times(numbers[0] * inverse % ORDER, key))
    return point is not None and point[0] % ORDER == numbers[0]


def is_signed(first, signature, data):
    """Whether the data is signed with the key of a certificate. How follows from the certificate itself"""
    if not first.is_rsa:
        return is_curve_right(first.key, signature, data)
    if first.is_pss:
        return is_pss_right(first.key, signature, data)
    return first.ids is not None and is_right_with_ids(first.key, signature, data, first.ids)


def is_chained(chain):
    """Whether each certificate is signed by the next one"""
    for one, issuer in zip(chain, chain[1:]):
        if not issuer.is_rsa:
            is_right = is_curve_right(issuer.key, one.signature, one.body)
        else:
            is_right = (is_pss_right if one.is_pss else is_pkcs1_right)(issuer.key, one.signature, one.body)
        if not is_right:
            return False
    return True
