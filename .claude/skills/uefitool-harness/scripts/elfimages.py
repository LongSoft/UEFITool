"""Makes ELF files with the hashes of their segments, as the boards of Qualcomm start them: for the tests of the
programs that read them, and for the crafted images. A signature needs a signer, which the caller brings.
"""
import hashlib
import struct

import elfread

NO_METADATA = (b'', b'', b'')


def der(tag, *parts):
    value = b''.join(parts)
    size = len(value)
    length = bytes([size]) if size < 128 else bytes([0x82]) + size.to_bytes(2, 'big')
    return bytes([tag]) + length + value


def number(value):
    return der(2, value.to_bytes(value.bit_length() // 8 + 1, 'big'))


def certificate(name, key_info, scheme, sign, units=()):
    """One of an owner with this common name and these units. sign(data) makes its signature"""
    parts = [der(0x31, der(0x30, der(6, b'\x55\4\3'), der(12, name.encode())))]
    parts += [der(0x31, der(0x30, der(6, b'\x55\4\x0B'), der(12, unit.encode()))) for unit in units]
    dates = der(0x30, der(0x17, b'200101000000Z'), der(0x17, b'491231235959Z'))
    body = der(0x30, der(0xA0, number(2)), number(1), scheme, der(0x30), dates, der(0x30, *parts), key_info)
    return der(0x30, body, scheme, der(3, b'\0', sign(body)))


def elf(segments, is_64=True):
    """An ELF file with a segment for each (kind, data, place or None) or (kind, data, place, address), the first
    one being its headers"""
    count = len(segments) + 1
    at = size = 64 + 56 * count if is_64 else 52 + 32 * count
    table, body = [(7, 0, size, 0)], {}
    for kind, data, place, *address in segments:
        at = -(-at // 16) * 16 if place is None else place
        table.append((kind, at, len(data), address[0] if address else 0x1000 * at))
        body[at] = data
        at += len(data)
    if is_64:
        out = struct.pack('<4s5B7x2HI3QI6H', b'\x7fELF', 2, 1, 1, 0, 0, 2, 183, 1, 0, 64, 0, 0,
                          64, 56, count, 0, 0, 0)
        out += b''.join(struct.pack('<2I6Q', 1, k << 24, o, 0, a, n, n, 16) for k, o, n, a in table)
    else:
        out = struct.pack('<4s5B7x2H5I6H', b'\x7fELF', 1, 1, 1, 0, 0, 2, 40, 1, 0, 52, 0, 0,
                          52, 32, count, 0, 0, 0)
        out += b''.join(struct.pack('<8I', 1, o, 0, a, n, n, k << 24, 16) for k, o, n, a in table)
    for place, data in body.items():
        out = out.ljust(place, b'\0')
        out = out[:place] + data + out[place + len(data):]
    return out


def hash_segment(version, table, signers, metadata=NO_METADATA):
    """One with the signers {'vendor' or 'qualcomm': signer}. A signer has the size of its signatures, its
    certificates, and sign(data) for the bytes in which the other one's parts are zeros"""
    common, theirs, own = metadata
    sizes = {who: (signer.size, len(signer.certificates)) for who, signer in signers.items()}

    def header(seen):
        q, v = (sizes[w] if w in seen and w in sizes else (0, 0) for w in ('qualcomm', 'vendor'))
        if version < 7:
            words = [0, version, *q, 0, len(table), 0, v[0], 0, v[1]]
            return words + ([len(theirs), len(own)] if version == 6 else [])
        words = [0, version, len(common), len(theirs), len(own), len(table), *q]
        return words + ([0, 0] if version == 8 else []) + [*v] + ([0, 0] if version == 8 else [])

    def front(seen):
        words = header(seen)
        meta = common + (theirs if 'qualcomm' in seen else bytes(len(theirs)))
        meta += own if 'vendor' in seen else bytes(len(own))
        return struct.pack('<%dI' % len(words), *words) + meta + table
    out = front(('qualcomm', 'vendor'))
    for who in ('qualcomm', 'vendor'):
        if who in signers:
            seen = ('qualcomm', 'vendor') if version == 5 and who == 'vendor' else (who,)
            out += signers[who].sign(front(seen)).ljust(sizes[who][0], b'\0') + signers[who].certificates
    return out


def signed_image(version=7, signers=None, metadata=NO_METADATA, others=((0, b'data' * 40, None),), is_64=True):
    """An ELF file whose second segment has right hashes of all others"""
    hashing = hashlib.sha256 if version < 6 else hashlib.sha384
    count = len(others) + 2
    empty = bytes(hashing().digest_size)
    segment = hash_segment(version, empty * count, signers or {}, metadata)
    image = elf([(2, segment, None), *others], is_64)
    found = elfread.read(image, 0)
    table = b''.join(empty if s.kind == 2 or not s.size else hashing(image[s.offset:s.offset + s.size]).digest()
                     for s in found.segments)
    return elf([(2, hash_segment(version, table, signers or {}, metadata), None), *others], is_64)
