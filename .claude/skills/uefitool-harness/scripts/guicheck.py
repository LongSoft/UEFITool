"""Drives the window through scenarios without a screen, and compares what it shows with what it has to show.
harness.py gui-check builds the probe and runs them.

A scenario is text: a step on each line, and below it the lines that it has to print, each after a ">". A "*" in
such a line stands for any text. gui_steps.h has the steps. The files of a scenario are made here, so that nothing
depends on a corpus."""
import base64
import concurrent.futures
import hashlib
import json
import lzma
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import zlib

import buildertool
import make_crafted

RAW_FILE, FREEFORM_FILE, PAD_FILE = 0x01, 0x02, 0xF0
NAME = '%s%s%s%s%s%s%s%s-0000-0000-0000-000000000000'
# How lines begin that aren't what a step has to print, but tell what the scenarios reach
ACTION, USED, OFFERED, MADE, ASKED, REFUSED = 'has ', 'used ', 'offers ', 'made ', 'asked ', 'refused '
NO_ROOM = 'no room: '
ANSWERS = 'no', 'not allowed', 'yes'  # To a question: in the window, by UEFIBuild, and by both with the same image
LENOVO_DIGEST_FILE = 'F57757FC-2603-404F-AAE2-34C6232388E8'


def parse(text):
    """The steps of a scenario, each with the lines it has to print"""
    steps = []
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        if not line.startswith('>'):
            steps.append((line, []))
        elif steps:
            steps[-1][1].append(line[1:].strip())
        else:
            raise ValueError('no step prints "%s"' % line)
    return steps


def steps_file(steps):
    return ''.join(step + '\n' for step, _ in steps)


def fits(line, expected):
    return re.fullmatch('.*'.join(re.escape(part) for part in expected.split('*')), line) is not None


def compare(where, told, expected):
    """What one step printed against what it had to"""
    failures = [line for line in told if line.startswith('failed: ') and not any(fits(line, e) for e in expected)]
    found = ['%s: %s' % (where, line[len('failed: '):]) for line in failures]
    told = [line for line in told if line not in failures]
    for i in range(max(len(told), len(expected))):
        if i >= len(expected):
            found.append('%s: "%s" is too much' % (where, told[i]))
        elif i >= len(told):
            found.append('%s: nothing instead of "%s"' % (where, expected[i]))
        elif not fits(told[i], expected[i]):
            found.append('%s: "%s" instead of "%s"' % (where, told[i], expected[i]))
    return found


def told_lines(output):
    """What the probe printed, without the lines of Qt and of the system"""
    return [line[len('PROBE '):] for line in output.splitlines() if line.startswith('PROBE ')]


def kinds_in(header, name):
    """{number: name} of an enumeration in a header of the engine, without the one for its last number"""
    found = re.search(r'namespace %s \{\s*enum[^{]*\{(.*?)\}' % name, header, re.DOTALL)
    if not found:
        raise ValueError('there is no enumeration ' + name)
    kinds = {}
    for entry in re.sub(r'//.*', '', found.group(1)).split(','):
        kind, _, number = (word.strip() for word in entry.partition('='))
        if number.isdigit():
            kinds[int(number)] = kind
        elif kind not in ('', 'Last'):
            raise ValueError('the number of %s in %s isn\'t clear' % (kind, name))
    return kinds


def unused(outputs, changes, risks, refusals):
    """What none of the runs did: the actions of the window, the changes that an item was offered, and the
    questions and refusals of the engine. The last three are the kinds of each by their numbers"""
    told = [line for output in outputs for line in told_lines(output)]

    def all_with(begin):
        return list(dict.fromkeys(line[len(begin):] for line in told if line.startswith(begin)))

    used, made, asked, refused = (set(all_with(begin)) for begin in (USED, MADE, ASKED, REFUSED))
    missing = ['no scenario uses ' + name for name in (line.split(' | ')[0] for line in all_with(ACTION))
               if name not in used]
    for change in sorted(set(all_with(OFFERED)) - made):
        kind, item_type = change.split(' | ')
        missing.append('no scenario saves an image after %s of %s' % (changes[int(kind)], item_type))
    missing += ['no scenario has the question %s and its answer "%s"' % (risks[number], answer)
                for number in risks for answer in ANSWERS if '%d | %s' % (number, answer) not in asked]
    return missing + ['no scenario shows the refusal ' + refusals[number] for number in refusals
                      if str(number) not in refused]


def left_out(output):
    """Why the rest of a scenario wasn't run, or None if it was"""
    reasons = [line[len(NO_ROOM):] for line in told_lines(output) if line.startswith(NO_ROOM)]
    return reasons[0] if reasons else None


def findings(steps, output, code):
    """What is wrong in a run: its output, and its exit code, or None when it had to be stopped"""
    told, last = {}, 0
    found, ended = [], False
    for line in told_lines(output):
        if re.fullmatch(r'step \d+', line):
            last = int(line.split()[1])
        elif line == 'done':
            ended = True
        elif line.startswith((USED, OFFERED, MADE, ASKED, REFUSED)):
            continue
        elif line.startswith('left open: '):
            found.append('a dialog was left open: ' + line[len('left open: '):])
        else:
            told.setdefault(last, []).append(line)
    where = ['step %d, %s' % (i + 1, step) for i, (step, _) in enumerate(steps)]
    end = None
    if code is None:
        end = 'it was still running'
    elif code:
        end = 'it ended with exit code %d' % code
    elif not ended:
        end = 'it ended before it was done'
    elif left_out(output):
        return found
    elif last < len(steps):
        end = 'it ended with steps left to do'
    done = last if end is None else last - 1  # What the last step still had to print is no news then
    lines = [f for i in range(done) for f in compare(where[i], told.get(i + 1, []), steps[i][1])]
    if end:
        lines.append((where[last - 1] + ': ' if last else '') + end)
    return lines + found


def ffs(letter, body, ftype=FREEFORM_FILE):
    """A file whose GUID is made of a letter, with one raw section"""
    return make_crafted.ffs_file(NAME % ((letter,) * 8), ftype, make_crafted.raw_section(body))


def files_of_volume(size=0x2000):
    """An image with two files and free space, and files to change it with"""
    a, b = ffs('A', b'a' * 32), ffs('B', b'b' * 32)
    other = make_crafted.volume([ffs('C', b'c' * 16)])
    new = {letter.lower() + '.ffs': ffs(letter, letter.lower().encode() * 32) for letter in 'CDE'}
    new.update({'large.ffs': ffs('F', b'f' * size), 'text.ffs': b'This is no file of a volume. ' * 4,
                'body.bin': b'new data' * 6, 'section.sct': make_crafted.raw_section(b'section ' * 2)})
    new.update({'image.bin': make_crafted.volume([a, b], size), 'other.bin': other, 'a.ffs': a, 'b.ffs': b})
    return new


FOLDER, NAMED_VOLUME = 'l\u00e4nder \u0416', NAME % (('7',) * 8)
A, B, UNKNOWN = NAME % (('A',) * 8), NAME % (('B',) * 8), NAME % (('9',) * 8)


def files_with_many_warnings():
    """An image, and a file with more warnings about it than a message has lines"""
    files = files_of_volume(0x4000)
    volume = make_crafted.volume([files['b.ffs']] * 30, 0x2000)
    files['many.ffs'] = make_crafted.ffs_file(NAME % (('F',) * 8), 0x0B, make_crafted.section(0x17, volume))
    return files


def files_with_one_message():
    """An image with a file whose header has a wrong checksum"""
    wrong = bytearray(ffs('A', b'a' * 32))
    wrong[0x10] ^= 0xFF
    return {'image.bin': make_crafted.volume([bytes(wrong), ffs('B', b'b' * 32)])}


def files_of_copies():
    """An image with the same file in two volumes, and one of that name with other contents in a third"""
    files = files_of_volume()
    volumes = [[files['a.ffs'], files['b.ffs']], [files['a.ffs'], files['c.ffs']], [ffs('A', b'x' * 32)]]
    files['image.bin'] = b''.join(make_crafted.volume(v) for v in volumes)
    return files


def files_of_hashed_copies():
    """An image with the same volume twice, and a file with a hash that stands for both"""
    files = files_of_volume()
    volume = make_crafted.volume([files['a.ffs'], files['b.ffs']])
    digest = make_crafted.raw_section(hashlib.sha256(volume).digest())
    holder = make_crafted.volume([make_crafted.ffs_file(LENOVO_DIGEST_FILE, FREEFORM_FILE, digest)])
    files['image.bin'] = volume * 2 + holder
    return files


def files_of_lists():
    """An image, and lists of changes to it that are right, wrong, and of patches"""
    files = files_of_volume()
    files['b\u00e4r \u0416.ffs'] = files['c.ffs']
    files['wrong.txt'] = 'remove %s\nremove %s\nswap %s\n' % (A, UNKNOWN, B)
    files['unknown.txt'] = 'remove %s\nremove %s\n' % (A, UNKNOWN)
    files['patches.txt'] = '%s 19 P:61616161:78787878\n%s 10 P:00:01\n' % (A, UNKNOWN)
    files['nothing.txt'] = '%s 10 P:00:01\n%s 19 P:FFFF:0000\n' % (UNKNOWN, A)
    files['unfit.txt'] = 'keep %s\n%s 10 P:00:01\n' % (B, UNKNOWN)
    files['twice.txt'] = 'remove %s\n' % A
    files['names.csv'] = '%s,FirstFile\n' % A
    return {name: data.encode() if isinstance(data, str) else data for name, data in files.items()}


def files_of_items():
    """Images, and a list for each way to name an item, for patches, and for a file of coreboot"""
    block = 0x1000
    files = files_of_microcode()
    files['fit.bin'] = files.pop('image.bin')
    volume = make_crafted.named_volume(NAMED_VOLUME, [make_crafted.filled(ffs('A', b'abcd' * 8)),
                                                      ffs('B', b'b' * 32)], 2 * block)
    image = bytes(make_crafted.descriptor({1: (2, 3), 3: (1, 1)})) + b'network ' * (block // 8) + volume
    coreboot = make_crafted.coreboot_adjoining_areas()
    files.update({'image.bin': image, 'coreboot.bin': coreboot, 'region.bin': b'new data'.ljust(block, b'.'),
                  'x.bin': b'x' * 16, 'e.ffs': ffs('E', b'e' * 32), 'config.bin': b'CONFIG_VENDOR_OTHER=y\n'})
    of_image, of_coreboot = ('image %s\n' % hashlib.sha256(data).hexdigest() for data in (image, coreboot))
    lists = {'file': 'replace %s e.ffs' % A, 'section': 'replace %s 19 body x.bin' % A,
             'volume': 'insert into volume %s e.ffs' % NAMED_VOLUME, 'region': 'replace region GbE region.bin',
             'microcode': 'replace microcode %X larger.bin' % make_crafted.MICROCODE_CPUS[0],
             'address': of_image + 'remove at 2060', 'path': of_image + 'insert before item 0.2.0.1 e.ffs',
             'pattern': '%s 19 P:61.26364:78.87978' % A, 'offset': '%s 19 O:4:01020304 O:1E:FF' % A,
             'coreboot': of_coreboot + 'replace item 0.3.0 body config.bin',
             FOLDER + '/the list': 'replace %s new \u00e4.ffs\ninsert after %s "at 1.ffs"' % (A, B)}
    files.update({name + '.txt': (text + '\n').encode() for name, text in lists.items()})
    files.update({FOLDER + '/new \u00e4.ffs': ffs('C', b'c' * 32), FOLDER + '/at 1.ffs': ffs('D', b'd' * 32),
                  'saved lists/other.txt': b''})
    return files


def files_of_packed(size=6 << 20):
    """An image whose volume is packed, and so large that packing it again takes a while"""
    noise = random.Random(1).getrandbits(8 * size).to_bytes(size, 'little')
    files = files_of_volume()
    inner = make_crafted.volume([files['a.ffs'], ffs('B', noise)], size + 0x2000)
    packed = make_crafted.guided(make_crafted.LZMA_GUID, 0x01, b'', b'', ext=True)
    body = packed[8:] + make_crafted.lzma_alone(make_crafted.ext_section(0x17, inner))
    image_file = make_crafted.large_ffs_file(NAME % (('F',) * 8), 0x0B, make_crafted.ext_section(0x02, body))
    room = (len(image_file) + 0x20000) // 0x1000 * 0x1000
    files['image.bin'] = make_crafted.volume([image_file], room, make_crafted.FFS3_GUID)
    return files


OTHER_CPU = 0x906ED  # That no update in the image is for


def files_of_microcode():
    """An image with three microcode updates that a FIT leads to and room behind them, and other updates"""
    first, second = make_crafted.MICROCODE_CPUS[:2]
    return {'image.bin': make_crafted.volume_with_updates(make_crafted.updates() + b'\xff' * 0x800,
                                                          [0, 0x400, 0x800]),
            'larger.bin': make_crafted.plain_update(first, 0x800),
            'other.bin': make_crafted.plain_update(OTHER_CPU, 0x400),
            'huge.bin': make_crafted.plain_update(second, 0x4000)}


def amd_update(filler):
    """A microcode update of AMD for one processor, with data of one byte"""
    header = struct.pack('<HBBIHBBIHHHHHBBBBBB', 0x2020, 0x01, 0x01, 0x08701021, 0x8004, 0x20, *[0] * 6, 0x7110,
                         *[0] * 6)
    return header + filler * (0x3C0 - len(header))


def noise(size, seed):
    """Bytes that no compression makes smaller"""
    return random.Random(seed).getrandbits(8 * size).to_bytes(size, 'little')


def packed_with_window(data, window):
    """LZMA data like make_crafted's, whose decoder has to keep so many bytes"""
    packed = bytearray(lzma.compress(data, format=lzma.FORMAT_ALONE,
                                     filters=[{'id': lzma.FILTER_LZMA1, 'dict_size': window}]))
    packed[5:13] = struct.pack('<Q', len(data))
    return bytes(packed)


def volume_around_packed(files, size, window):
    """A volume with a file that holds another volume in packed data, and a file behind it"""
    inner = make_crafted.section(0x17, make_crafted.volume(files, size))
    packed = make_crafted.guided(make_crafted.LZMA_GUID, 0x01, b'', packed_with_window(inner, window))
    holder = make_crafted.ffs_file(NAME % (('E',) * 8), 0x0B, packed)
    return make_crafted.volume([holder, ffs('F', b'f' * 0x100)], (len(holder) + 0x1400) // 0x1000 * 0x1000)


def files_of_questions():
    """Images, and data that leads to each question of the engine when it gets into them"""
    files = files_of_microcode()
    files['fit.bin'] = files.pop('image.bin')
    a, table = ffs('A', b'a' * 32), make_crafted.acpi_table(b'SSDT', b'SCENARIO', b'\x10\x0a' * 8)
    files.update({
        'x.bin': b'x' * 64, 'half.bin': b'x' * 32, 'key.bin': b'x' * len(make_crafted.km_v1(0x14)), 'a.ffs': a,
        'hash.bin': make_crafted.hash_under_an_unknown_one(),
        'policy.bin': make_crafted.volume_with_pmda([make_crafted.filled(a)], 0x48 + 24,
                                                    make_crafted.raw_section(b'a' * 32),
                                                    make_crafted.UNKNOWN_HASHES),
        'target.bin': make_crafted.fit_volume([(0x0B, make_crafted.km_v1(0x14))]),
        'acpi.bin': make_crafted.volume([
            make_crafted.ffs_file(A, FREEFORM_FILE, make_crafted.raw_section(table))]),
        'sum.sct': make_crafted.raw_section(make_crafted.acpi_table(b'SSDT', b'SCENARIO', b'\x10\x0b' * 8,
                                                                    valid=False)),
        'plain.bin': make_crafted.volume([a])})

    # Drivers that LZMA can only pack well with a window that reaches from one to the next but one
    drivers = [make_crafted.ffs_file(NAME % ((letter,) * 8), 0x07, make_crafted.raw_section(
        noise(0x1000, i % 2) + noise(0x100, 10 + i))) for i, letter in enumerate('ABCD')]
    files['order.bin'] = volume_around_packed(drivers, 0x8000, 0x1800)
    files['driver.ffs'] = make_crafted.ffs_file(NAME % (('9',) * 8), 0x07,
                                                make_crafted.raw_section(noise(0x1000, 99)))
    same = noise(0x4000, 1)
    files['window.bin'] = volume_around_packed([ffs('A', same), ffs('B', same)], 0xE000, 0x1000)
    files['same.ffs'] = ffs('C', same)

    # Cores that name the newer file system, and a volume of the older one that gets a file only the newer can hold
    cores = [make_crafted.ffs_file(NAME % ((letter,) * 8), ftype, make_crafted.section(
        0x10, b'code ' + make_crafted.FFS3_GUID + b' code')) for letter, ftype in (('E', 0x04), ('F', 0x05))]
    files['version.bin'] = make_crafted.volume(cores) + make_crafted.volume([a], 0x1010000)
    files['large.ffs'] = make_crafted.large_ffs_file(NAME % (('D',) * 8), RAW_FILE, b'x' * 0x1000000)
    return files


def code_file(letter, address):
    """A PEI module with a TE image that has no relocations and is linked for an address"""
    stripped = 0x1B8
    header = struct.pack('<HHBBHIIQIIII', 0x5A56, 0x014C, 0, 0x0B, stripped, 0x50, 0x50,
                         address + 0x28 - stripped, 0, 0, 0, 0)
    return make_crafted.ffs_file(NAME % ((letter,) * 8), 0x06, make_crafted.section(0x12, header + b'\xc3' * 0x40))


def pfr_block(kind, content):
    """A signed block of Intel PFR without its signatures"""
    header = struct.pack('<IIII32s48s', 0xB6EAFD19, len(content), kind, 0, b'', hashlib.sha384(content).digest())
    return (header.ljust(0x80, b'\0') + struct.pack('<I', 0xF27F28D7)).ljust(0x400, b'\0') + content


def update_capsule(volume):
    """An update capsule of Intel PFR for eight pages of flash, which begin with a volume"""
    page, pages = 0x1000, 8
    manifest = pfr_block(1, struct.pack('<II', 0x02B3CE1D, 0x21020003) + b'\xff' * 0xF8)
    header = struct.pack('<7I', 0x5F504243, 2, page, 1, 0xFF, pages, len(volume)).ljust(0x80, b'\0')
    stored = 0xFF00 >> len(volume) // page & 0xFF
    return pfr_block(2, manifest.ljust(page, b'\xff') + header + bytes([0xFF, stored]) + volume)


def files_of_refusals():
    """Images, and data for changes that the engine refuses for each of its reasons"""
    a = ffs('A', b'a' * 32)
    code_base = 0x820000 + 0x48 + 24 + 4  # Behind the headers of the volume, the first file and its section
    code = code_file('A', code_base)
    behind = code_file('B', code_base + len(make_crafted.filled(code)))
    inner = make_crafted.section(0x17, make_crafted.volume([a], 0x1000))
    top = make_crafted.section(0x17, make_crafted.top_volume([make_crafted.filled(a)], 0xFFFFFFFF))
    regions = make_crafted.descriptor({0: (0, 3), 2: (4, 4), 1: (5, 5)}, v2=True)
    copies = (regions * 2).ljust(0x4000, b'\xff')
    capsule = make_crafted.guid_bytes('3B6686BD-0D76-4030-B70E-B5519E2FC5A0')
    return {'room.bin': make_crafted.volume([a]), 'stores.bin': make_crafted.volume([a]),
            'large.ffs': ffs('F', b'f' * 0x2000),
            'capsule.bin': capsule.ljust(0x2000, b'\0'),
            'nested.bin': make_crafted.volume([make_crafted.ffs_file(B, 0x0B, inner)]), 'x.bin': b'x' * 0x1000,
            'copies.bin': copies.ljust(0x5000, b'\xff') + make_crafted.volume([], 0x1000),
            'region.bin': regions + regions[:0xF00] + b'\0' + regions[0xF01:] + copies[0x2000:],
            'code.bin': make_crafted.volume([code, behind, ffs('C', b'c' * 32)]),
            'code.ffs': code_file('D', 0x1000),
            'top.bin': make_crafted.volume([make_crafted.ffs_file(B, 0x0B, top)], 0x12000),
            'update.bin': update_capsule(make_crafted.volume([a]))}


def files_of_types():
    """An image with items of most types that a user can change, and new data for some"""
    block = 0x1000
    image = bytearray(make_crafted.descriptor({1: (2, 5), 3: (1, 1)}))
    image += b'network ' * (block // 8)
    image += make_crafted.volume([ffs('A', b'a' * 32)], 2 * block) + b'padding ' * (block // 8)
    image += amd_update(b'1') + b'the end ' * ((block - len(amd_update(b'1'))) // 8)
    return {'image.bin': bytes(image), 'region.bin': b'new region data '.ljust(block, b'.'),
            'padding.bin': b'new data'.ljust(block, b'.'), 'amd.bin': amd_update(b'2')}


def files_of_nested():
    """An image whose second file has a volume in it, and new items and bodies for both of them"""
    files = files_of_volume()
    inner = make_crafted.volume([files['d.ffs']], 0x1000)
    holder = make_crafted.ffs_file(B, 0x0B, make_crafted.section(0x17, inner))
    other = make_crafted.volume([files['e.ffs']], 0x1000)
    files.update({'image.bin': make_crafted.volume([files['a.ffs'], holder, files['c.ffs']], 0x3000),
                  'inner.bin': inner, 'volume.bin': other, 'volume.vbd': other[0x48:],
                  'larger.ffs': ffs('A', b'a' * 0x100), 'file.fbd': make_crafted.sections(
                      make_crafted.raw_section(b'one'), make_crafted.raw_section(b'two'))})
    return files


def files_of_packed_sections():
    """An image whose second file has two sections in one that is packed"""
    files = files_of_volume()
    first, second = (make_crafted.raw_section(word * 60) for word in (b'first ', b'second '))
    packed = make_crafted.guided(make_crafted.LZMA_GUID, 0x01, b'',
                                 make_crafted.lzma_alone(make_crafted.sections(first, second)))
    files['image.bin'] = make_crafted.volume([files['a.ffs'], make_crafted.ffs_file(B, FREEFORM_FILE, packed)])
    files.update({'first.sct': first, 'second.sct': second, 'larger.ffs': ffs('A', b'a' * 0x100)})
    return files


# A gray picture of 19 x 13 pixels, whose first one is black
JPEG = base64.b64decode(
    '/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNS'
    'Mj5aYVpQYEpRUk//wAALCAANABMBAREA/8QAFgABAQEAAAAAAAAAAAAAAAAABgQF/8QAIxAAAAQFBAMAAAAAAAAAAAAAAAQFEgECAyIx'
    'BhMhURQVI//aAAgBAQAAPwAuRS8WhERS8WjbkS7IWiMiTp8BGRJ0+Ae1DrqmgrZhM9Rv7Dfp5DXOlhNhse+x/9k=')
# A lossless one of 19 x 13 pixels, whose first one is #14283C
WEBP = base64.b64decode(
    'UklGRlQAAABXRUJQVlA4TEgAAAAvEgADEB8gEEj8LYYYIUiBaONfxznCwE5LLCAoes70KDh7oJC2tqaJsCWKZiL8ai2EP6QAIoggov9F'
    'APlAqttVPDudgI2i/2w=')
# Two pictures as an animation
ANIMATED_WEBP = base64.b64decode(
    'UklGRqIAAABXRUJQVlA4WAoAAAACAAAAEgAADAAAQU5JTQYAAAD/////AABBTk1GOAAAAAAAAAAAABIAAAwAAGQAAAJWUDhMHwAAAC8S'
    'AAMAuYzof+yi6NH/gJCA8MH/v5o6DYMcE4AUyiIAQU5NRjYAAAAAAAAAAAASAAAMAABkAAAAVlA4TB4AAAAvEgADALmM6H/sIgrS/4CQ'
    'gOD/cU3t/xzEBBChFgE=')
JPEG_SCAN = JPEG.index(b'\xff\xda') + 10  # Where the coded data begin


def png(width, height, pixels):
    """A PNG picture of red, green, blue and alpha, whose header can claim another size than it has"""
    chunks = ((b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)), (b'IDAT', zlib.compress(pixels)),
              (b'IEND', b''))
    return b'\x89PNG\r\n\x1a\n' + b''.join(
        struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))
        for name, data in chunks)


def bmp(width, height, pixel):
    """A BMP picture of one color, in blue, green and red"""
    rows = (pixel * width + bytes(-3 * width % 4)) * height
    return struct.pack('<2sIIIIiiHHIIiiII', b'BM', 54 + len(rows), 0, 54, 40, width, height, 1, 24, 0, len(rows),
                       0, 0, 0, 0) + rows


def files_of_all_parts():
    """An image with packed sections, one with regions, microcode and a FIT, and one with files that have a tail"""
    return dict(files_of_packed_sections(), **{'parts.bin': buildertool.image_with_parts(),
                                               'tails.bin': make_crafted.volume_with_wrong_fields(1)})


def files_of_compressed():
    """An image with a section packed with LZMA, and what is in it"""
    inner = make_crafted.raw_section(b'section ' * 200)
    packed = make_crafted.guided(make_crafted.LZMA_GUID, 0x01, b'', make_crafted.lzma_alone(inner))
    return {'image.bin': make_crafted.volume([make_crafted.ffs_file(A, FREEFORM_FILE, packed)]),
            'section.sct': inner}


def files_of_odd_size():
    """An image with a section that has five bytes of data"""
    return {'image.bin': make_crafted.volume([ffs('A', b'abcde')])}


def files_of_names():
    """An image with a file whose name has letters outside of Latin, and one with a key that a FIT leads to"""
    ui_section = make_crafted.section(0x15, 'Тест'.encode('utf-16-le') + bytes(2))
    named = make_crafted.ffs_file(A, FREEFORM_FILE, make_crafted.sections(make_crafted.raw_section(b'a' * 32),
                                                                          ui_section))
    return {'image.bin': make_crafted.volume([named]),
            'key.bin': make_crafted.fit_volume([(0x0B, make_crafted.km_v1(0x14))]),
            'nameless.bin': make_crafted.volume([ffs('B', b'b' * 32)]), 'locked.txt': b'kept',
            'keys.txt': b'A key\n-----BEGIN PUBLIC KEY-----\nMIGd\n-----END PUBLIC KEY-----\n'}


def files_of_references():
    """An image whose last file leads to a FIT, and one where it leads to the volume to start from as well"""
    image = make_crafted.volume_with_updates(make_crafted.updates() + b'\xff' * 0x800, [0, 0x400, 0x800])
    volume_address = (0x100000000 - len(image)).to_bytes(4, 'little')
    return {'one.bin': image, 'two.bin': image[:-4] + volume_address}


def files_of_pictures():
    """An image with a picture of each kind, a damaged one, one that claims to be larger than any screen, and a BMP
    with a marker in its header"""
    row = b'\0' + b'\x10\x20\x30\xff' * 5
    plain = bmp(6, 3, b'\x30\x20\x10')
    pictures = [png(5, 2, row * 2), plain, JPEG, JPEG[:JPEG_SCAN] + b'\x12\xff\xd9', png(0xFFFF, 0xFFFF, row),
                plain[:0x1D] + b'IMA' + plain[0x20:], WEBP, ANIMATED_WEBP]
    files = [ffs(letter, picture) for letter, picture in zip('ABCDEF98', pictures)]
    return {'image.bin': make_crafted.volume(files), 'image.jpg': JPEG}


def proven(name, risks=()):
    """The steps that save the changes to image.bin as a list and, with a yes to the question for each of these
    risks, as an image. UEFIBuild has to make the same of the list"""
    return '''
        settle
        do actionSaveChanges
        file %s-list.txt
        do actionSaveImageFile
        %s
        file %s-image.bin
        answer No
        same-as-list image.bin %s-list.txt %s-image.bin %s
          > same-as-list: same
        ''' % (name, 'answer Yes\n' * len(risks), name, name, name, ' '.join(risks))


def saved(name, change, risks=()):
    """The steps that make a change to image.bin, prove what is saved, and open the new image"""
    return 'open image.bin\n' + change + proven(name, risks) + 'open %s-image.bin\n' % name


def holds(path, name, data, action='actionExtract'):
    """The steps that extract the item at a path into a file, and compare it with another one"""
    return '''
        select %s
        do %s
        file %s-item.bin
        compare %s-item.bin %s
          > compare: same
        ''' % (path, action, name, name, data)


def asked(image, path, action, data, risks):
    """The steps that change the item at a path with a file, which leads to these questions. A no to any of them
    saves nothing and keeps the change, and UEFIBuild asks the same. A yes to all saves what UEFIBuild makes with
    the risks allowed, and the new image holds the file"""
    name = image.split('.')[0]
    place = path
    if action == 'actionInsertAfter':
        parent, row = path.rsplit('.', 1)
        place = '%s.%d' % (parent, int(row) + 1)
    refusals = ['''
        do actionSaveImageFile
        %s
        answer No
        tell dialog
          > dialog: none
        ''' % ('answer Yes\n' * answered) for answered in range(len(risks))]
    return '''
        open %s
        select %s
        do %s
        file %s
        settle
        do actionSaveChanges
        file %s-list.txt
        ''' % (image, path, action, data, name) + ''.join(refusals) + '''
        compare %s-new.bin %s
          > compare: %s-new.bin isn't there
        refused-as-list %s %s-list.txt
          > refused-as-list: asked, the same words
        do actionSaveImageFile
        %s
        file %s-new.bin
        answer No
        same-as-list %s %s-list.txt %s-new.bin %s
          > same-as-list: same
        open %s-new.bin
        ''' % (name, image, name, image, name, 'answer Yes\n' * len(risks), name, image, name, name,
               ' '.join(risks), name) + holds(
        place, name, data, 'actionExtractBody' if action == 'actionReplaceBody' else 'actionExtract')


def loaded(image, name, change, risks=(), folder='.'):
    """The steps that load a list, which has to make this change. The window saves an image and the list again, and
    UEFIBuild has to make the same image of both lists"""
    made = os.path.basename(name).split(' ')[-1]
    steps = '''
        open %s
        do actionLoadChanges
        file %s.txt
        settle
        tell tab
          > tab: in front | Can be saved*
          > tab: Changes
          %s
        do actionSaveImageFile
        %s
        file %s-new.bin
        answer No
        same-as-list %s "%s.txt" %s-new.bin %s
          > same-as-list: same
        do actionSaveChanges
        file %s/%s-again.txt
        same-as-list %s "%s/%s-again.txt" %s-new.bin %s
          > same-as-list: same
        '''
    lines = '\n'.join('> tab: ' + line for line in change)
    allowed = ' '.join(risks)
    return steps % (image, name, lines, 'answer Yes\n' * len(risks), made, image, name, made, allowed,
                    folder, made, image, folder, made, made, allowed)


def refused(image, change, why, lines):
    """The steps that make a change that is refused with these words, by UEFIBuild too. The Builder tab has these
    lines below them, and nothing can be saved"""
    name = image.split('.')[0]
    return '''
        open %s
        %s
        settle
        tell tab
          > tab: in front | Can't be saved: %s | [Save image...] gray [Log]
          > tab: What is in the way
          > tab: - Refused | %s
          %s
        do actionSaveImageFile
        tell dialog
          > dialog: none
        do actionSaveChanges
        file %s-list.txt
        refused-as-list %s %s-list.txt
          > refused-as-list: refused, the same words
        ''' % (image, change, why, why, '\n'.join('> tab: ' + line for line in lines), name, image, name)


# Name -> (the files it needs, its steps)
SCENARIOS = {
    'open and extract': (files_of_volume, '''
        tell docks
          > docks: gray *Builder*
        open image.bin
        select 0.0.1
        tell tree
          > tree: current 0.0.1 | BBBBBBBB-0000-0000-0000-000000000000 | File
        do actionBodyHexView
        tell dialog
          > dialog: Body hex view: BBBBBBBB-* | *
        answer close
        do actionExtract
        tell dialog
          > dialog: Save FFS file to file | FFS files (*.ffs *.bin);;All files (*)
        file out.ffs
        compare out.ffs b.ffs
          > compare: same
        compare out.ffs a.ffs
          > compare: different
        open other.bin
        tell tree
          > tree: current 0 | UEFI image | Image
        select 0.0.0
        tell tree
          > tree: current 0.0.0 | CCCCCCCC-0000-0000-0000-000000000000 | File
        '''),
    'about': (files_of_volume, '''
        do actionAbout
        tell dialog
          > dialog: About UEFITool | OK
        answer OK
        tell dialog
          > dialog: none
        '''),
    'pictures': (files_of_pictures, '''
        tell action actionViewPicture
          > action: View picture... gray
        open image.bin
        select 0.0.0
        tell action actionViewPicture
          > action: View picture... gray
        # The body of this section is the picture
        select 0.0.0.0
        do actionViewPicture
        tell dialog
          > dialog: Picture: * | 5 x 2, first pixel #102030 | *
        answer close
        select 0.0.0.0.0
        tell action actionViewPicture
          > action: View picture...
        do actionViewPicture
        tell dialog
          > dialog: Picture: PNG picture | 5 x 2 | 5 x 2, first pixel #102030 | *
        answer close
        select 0.0.1.0.0
        do actionViewPicture
        tell dialog
          > dialog: Picture: BMP picture | 6 x 3 | 6 x 3, first pixel #102030 | *
        answer close
        select 0.0.2.0.0
        do actionViewPicture
        tell dialog
          > dialog: Picture: JPEG picture | 19 x 13 | 19 x 13, first pixel #0*0*0* | *
        answer close
        do actionExtract
        tell dialog
          > dialog: Save picture to file | Picture files (*.png *.bmp *.jpg *.gif *.pcx *.tga *.webp);;*
        file out.jpg
        compare out.jpg image.jpg
          > compare: same
        select 0.0.3.0.0
        do actionViewPicture
        tell dialog
          > dialog: message | The picture can't be shown / Its data are damaged, or of a kind that * | OK*
        answer OK
        select 0.0.4.0.0
        do actionViewPicture
        tell dialog
          > dialog: message | The picture can't be shown / It has more pixels than UEFITool reads | OK*
        answer OK
        select 0.0.5.0.0
        do actionViewPicture
        tell dialog
          > dialog: Picture: BMP picture | 6 x 3 | 6 x 3, first pixel #102030 | *
        answer close
        select 0.0.6.0.0
        do actionViewPicture
        tell dialog
          > dialog: Picture: WebP picture | 19 x 13 | 19 x 13, first pixel #14283c | *
        answer close
        select 0.0.7.0.0
        do actionViewPicture
        tell dialog
          > dialog: message | The picture can't be shown / It is an animation, or * | OK*
        answer OK
        '''),
    'search in the hex view': (files_of_volume, '''
        open image.bin
        select 0.0.1
        do actionBodyHexView
        find 19 .. 62
        tell hex
          > hex: Find bytes, .. is any byte | at 5h 19 62 62 |
          > hex fields: aligned
          > hex buttons: aligned
        find .9 6. 6
        tell hex
          > hex: * | at 5h 19 62 62 | Not whole hex bytes
          > hex fields: aligned
          > hex buttons: aligned
        find .9 6.
        tell hex
          > hex: * | at 4h 19 62 |
          > hex fields: aligned
          > hex buttons: aligned
        find 19 ?? 62
        tell hex
          > hex: * | at 4h 19 62 | Not whole hex bytes
          > hex fields: aligned
          > hex buttons: aligned
        find 19 .. 63
        tell hex
          > hex: * | at 4h 19 62 | Not found
          > hex fields: aligned
          > hex buttons: aligned
        go-to 1000
        tell hex
          > hex: * | at 4h 19 62 | Not found Last offset is 23h
          > hex fields: aligned
          > hex buttons: aligned
        go-to 10
        tell hex
          > hex: * | at 10h | Not found
          > hex fields: aligned
          > hex buttons: aligned
        find 62
        answer Go
        tell hex
          > hex: * | at 10h |
          > hex fields: aligned
          > hex buttons: aligned
        answer close
        select 0.0.0
        find 61 .. 61
        tell hex
          > hex: Find bytes, .. is any byte | at 1Eh 61 61 61 |
          > hex fields: aligned
          > hex buttons: aligned
        '''),
    'room for types and subtypes': (files_of_volume, '''
        open image.bin
        tell room Type AMI ROM layout entry
          > room: AMI ROM layout entry fits
        tell room Subtype PEI dependency
          > room: PEI dependency fits
        font 16
        tell room Type AMI ROM layout entry
          > room: AMI ROM layout entry is cut
        '''),
    'width of the hex view': (files_of_volume, '''
        open image.bin
        select 0.0.1
        font 6
        do actionBodyHexView
        tell hex width
          > hex width: fits
        answer close
        font 9
        do actionBodyHexView
        tell hex width
          > hex width: fits
        answer close
        font 14
        do actionBodyHexView
        tell hex width
          > hex width: fits
        answer close
        select 0
        do actionBodyHexView
        tell hex width
          > hex width: fits
        answer close
        '''),
    'menu of each type': (files_of_types, '''
        open image.bin
        select 0.0
        menu
          > menu: *, Extract body..., *
        select 0.1
        menu
          > menu: *, Extract body..., Replace as is...*
        select 0.2.0
        menu
          > menu: *, Insert into..., Replace as is..., Replace body..., Keep in place
        select 0.2.0.0
        menu
          > menu: *Insert into..., Insert before..., Insert after..., Replace as is..., Replace body..., Remove, *
        select 0.2.0.0.0
        menu
          > menu: *, Insert before..., Insert after..., Replace as is..., Replace body..., Remove, Keep in place
        select 0.2.0.1
        menu
          > failed: no menu opens
        select 0.2.1
        menu
          > menu: *, Extract body..., Replace as is...
        select 0.2.2
        menu
          > menu: *, Extract body..., Replace as is...
        '''),
    'each change of a region, padding and AMD microcode, saved': (files_of_types, saved('region', '''
        select 0.1
        do actionReplace
        tell dialog
          > dialog: Select region file to replace selected object | Region files (*.rgn *.bin);;All files (*)
        file region.bin
        ''') + holds('0.1', 'region', 'region.bin') + saved('padding', '''
        select 0.2.1
        do actionReplace
        tell dialog
          > dialog: Select padding file to replace selected object | Padding files (*.pad *.bin);;All files (*)
        file padding.bin
        ''') + holds('0.2.1', 'padding', 'padding.bin') + saved('amd', '''
        select 0.2.2
        do actionReplace
        tell dialog
          > dialog: Select file to replace selected object | Binary files (*.bin);;All files (*)
        file amd.bin
        ''') + holds('0.2.2', 'amd', 'amd.bin')),
    'each change of a volume, saved': (files_of_nested, saved('replace', '''
        select 0.0.1.0.0
        do actionReplace
        tell dialog
          > dialog: Select volume file to replace selected object | Volume files (*.vol *.bin);;All files (*)
        file volume.bin
        ''') + holds('0.0.1.0.0', 'replace', 'volume.bin') + saved('body', '''
        select 0.0.1.0.0
        do actionReplaceBody
        tell dialog
          > dialog: Select volume body file to replace body | Volume body files (*.vbd *.bin);;All files (*)
        file volume.vbd
        ''') + holds('0.0.1.0.0', 'body', 'volume.bin') + saved('into', '''
        select 0.0.1.0.0
        do actionInsertInto
        file e.ffs
        ''') + holds('0.0.1.0.0.1', 'into', 'e.ffs') + saved('keep', '''
        select 0.0.1.0.0
        do actionKeepInPlace
        select 0.0.0
        do actionReplace
        file larger.ffs
        ''') + holds('0.0.1.0.0', 'keep', 'inner.bin') + '''
        tell info
          > info: Base: A4h
        ''' + holds('0.0.2', 'larger', 'larger.ffs')),
    'each change of a file, saved': (files_of_nested, saved('replace', '''
        select 0.0.0
        do actionReplace
        file larger.ffs
        ''') + holds('0.0.0', 'replace', 'larger.ffs') + saved('body', '''
        select 0.0.0
        do actionReplaceBody
        tell dialog
          > dialog: Select FFS file body to replace body | FFS file body files (*.fbd *.bin);;All files (*)
        file file.fbd
        ''') + holds('0.0.0', 'body', 'file.fbd', 'actionExtractBody') + saved('before', '''
        select 0.0.1
        do actionInsertBefore
        file e.ffs
        ''') + holds('0.0.1', 'before', 'e.ffs') + saved('after', '''
        select 0.0.1
        do actionInsertAfter
        file e.ffs
        ''') + holds('0.0.2', 'after', 'e.ffs') + saved('into', '''
        select 0.0.1
        do actionInsertInto
        file section.sct
        ''') + holds('0.0.1.1', 'into', 'section.sct') + saved('remove', '''
        select 0.0.1
        do actionRemove
        ''') + holds('0.0.2', 'remove', 'c.ffs') + saved('keep', '''
        select 0.0.1
        do actionKeepInPlace
        select 0.0.0
        do actionReplace
        file larger.ffs
        select 0.0.1
        ''') + holds('0.0.2', 'keep', 'larger.ffs') + '''
        select 0.0.1
        tell tree
          > tree: current 0.0.1 | BBBBBBBB-0000-0000-0000-000000000000 | File
        tell info
          > info: Base: 88h
        '''),
    'each change of a section in packed data, saved': (files_of_packed_sections, saved('replace', '''
        select 0.0.1.0.0
        do actionReplace
        tell dialog
          > dialog: Select section file to replace selected object | Section files (*.sct *.bin);;All files (*)
        file section.sct
        ''') + holds('0.0.1.0.0', 'replace', 'section.sct') + saved('body', '''
        select 0.0.1.0.0
        do actionReplaceBody
        file body.bin
        ''') + holds('0.0.1.0.0', 'body', 'body.bin', 'actionExtractBody') + saved('before', '''
        select 0.0.1.0.1
        do actionInsertBefore
        file section.sct
        ''') + holds('0.0.1.0.1', 'before', 'section.sct') + saved('after', '''
        select 0.0.1.0.0
        do actionInsertAfter
        file section.sct
        ''') + holds('0.0.1.0.1', 'after', 'section.sct') + saved('into', '''
        select 0.0.1.0
        do actionInsertInto
        file section.sct
        ''') + holds('0.0.1.0.2', 'into', 'section.sct') + saved('remove', '''
        select 0.0.1.0.0
        do actionRemove
        ''') + holds('0.0.1.0.0', 'remove', 'second.sct') + saved('keep', '''
        select 0.0.1.0
        do actionKeepInPlace
        select 0.0.0
        do actionReplace
        file larger.ffs
        ''') + holds('0.0.1.0.0', 'keep', 'first.sct') + '''
        select 0.0.1.0
        tell info
          > info: Base: A0h
        '''),
    'questions about hashes and checksums': (
        files_of_questions,
        asked('hash.bin', '0.0.0.0', 'actionReplaceBody', 'x.bin', ['broken-hash'])
        + asked('policy.bin', '0.0.0.0', 'actionReplaceBody', 'half.bin', ['unverified-hash', 'recovery'])
        + asked('acpi.bin', '0.0.0.0', 'actionReplace', 'sum.sct', ['wrong-checksum'])),
    'questions about what the machine starts': (
        files_of_questions,
        asked('fit.bin', '0.0.1.0', 'actionReplace', 'larger.bin', ['recovery'])
        + asked('target.bin', '0.0.0', 'actionReplaceBody', 'key.bin', ['recovery', 'moved-target', 'own-file'])
        + asked('order.bin', '0.0.0.0.0.0.3', 'actionInsertAfter', 'driver.ffs', ['start-order'])),
    'questions about files and packed data': (
        files_of_questions,
        asked('plain.bin', '0.0.0', 'actionInsertAfter', 'a.ffs', ['own-file'])
        + asked('version.bin', '0.1.0', 'actionInsertAfter', 'large.ffs', ['volume-version'])
        + asked('window.bin', '0.0.0.0.0.0.1', 'actionInsertAfter', 'same.ffs', ['larger-window'])),
    'changes that are refused': (files_of_refusals, refused('room.bin', '''
        select 0.0.0
        do actionInsertAfter
        file large.ffs
        ''', 'EfiFirmwareFileSystem2Guid lacks A8h bytes', [
            "- - In the way | It can't grow, as the image keeps its size",
            '- - Way out | Remove a file from it, or use a smaller one', 'Changes',
            '- Insert | large.ffs after %s (0.0.0 at 48h)' % A]) + refused('stores.bin', '''
        select 0.0
        do actionReplace
        file capsule.bin
        ''', 'Reading the changed image fails with the error "No known firmware found"', [
            "- - Way out | Take back the change that the image can't be read with", 'Changes',
            '- Replace | EfiFirmwareFileSystem2Guid with capsule.bin (0.0 at 0h)']) + refused('nested.bin', '''
        select 0.0.0.0.0
        do actionReplace
        file x.bin
        ''', 'EfiFirmwareFileSystem2Guid has another body, at 64h', [
            "- - In the way | The new data doesn't read as such an item",
            '- - Way out | Use an item of the same kind with its header, or replace only the body', 'Changes',
            '- Replace | EfiFirmwareFileSystem2Guid with x.bin (0.0.0.0.0 at 64h)']) + refused('copies.bin', '''
        select 0.0
        do actionReplace
        file region.bin
        ''', 'error IFD-012 at 0h: Descriptor backup copy at 1000h differs from the descriptor', [
            "- - In the way | The image doesn't have this without the changes",
            '- - Way out | Make the same change in the descriptor at 0h', 'Changes',
            '- Replace | Descriptor region with region.bin (0.0 at 0h)', 'What this leads to',
            '- Asks on saving | *', '- - | Flash descriptor on the recovery path changed at 1F00h'
        ]) + refused('code.bin', '''
        select 0.0.2
        do actionInsertAfter
        file code.ffs
        ''', "Code at 1Ch of the new bytes: would run at 8201B4h, but can't be linked for it", [
            '- - In the way | Nothing in it lists its addresses, and it is linked for another place',
            '- - Way out | Use a module with relocations, or one that is linked for this place', 'Changes',
            '- Insert | code.ffs after CCCCCCCC-0000-0000-0000-000000000000 (0.0.2 at 158h)'
        ]) + refused('top.bin', '''
        select 0.0.0.0.0.0
        do actionRemove
        ''', "The image isn't what a flash chip holds, but only holds such an image", [
            '- - In the way | %s holds the flash image' % B,
            '- - Way out | Open the flash image itself, and change that', 'Changes',
            '- Remove | %s (0.0.0.0.0.0 at ACh)' % A]) + refused('update.bin', '''
        select 0.0.2.0.0.0
        do actionRemove
        ''', A + ' lies in an update capsule', [
            '- - In the way | The capsule is signed as a whole, and only its vendor can sign it again',
            '- - Way out | Open the flash image itself, and change that', 'Changes',
            '- Remove | %s (0.0.2.0.0.0 in packed data)' % A])),
    'replace a file': (files_of_volume, '''
        open image.bin
        tell tab
          > tab: gray
        select 0.0.0
        tell action actionTakeBackLast
          > action: Take back the last change gray
        do actionReplace
        tell dialog
          > dialog: Select FFS file to replace selected object | FFS files (*.ffs *.bin);;All files (*)
        file c.ffs
        settle
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Replace | File
        tell tab
          > tab: in front | Can be saved*
          > tab: Changes
          > tab: - Replace | AAAAAAAA-0000-0000-0000-000000000000 with c.ffs (0.0.0 at 48h)
        picture tree
        do actionReplace
        file d.ffs
        tell dialog
          > dialog: message | AAAAAAAA-*can't be replaced, as AAAAAAAA-* is replaced already | OK*
        answer OK
        menu Take back this change
          > menu: *, Keep in place, Take back this change, Take back the last change
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
        tell tab
          > tab: gray
        menu
          > menu: *, Remove, Keep in place
        '''),
    'changes of all kinds': (files_of_volume, '''
        open image.bin
        select 0.0.1.0
        menu Replace body...
          > menu: *
        tell dialog
          > dialog: Select raw file to replace body | Raw files (*.raw *.bin);;All files (*)
        file body.bin
        select 0.0.0
        do actionInsertBefore
        tell dialog
          > dialog: Select FFS file to insert | FFS files (*.ffs *.bin);;All files (*)
        file c.ffs
        tell tree
          > tree: current 0.0.1 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | c.ffs | Insert | File
          > tree: 0.0.2.0 | Raw section | Replace | Section
        select 0.0.2
        do actionInsertAfter
        file d.ffs
        do actionInsertInto
        tell dialog
          > dialog: Select section file to insert | Section files (*.sct *.bin);;All files (*)
        file section.sct
        select 0.0
        do actionInsertInto
        file e.ffs
        select 0.0.1
        do actionKeepInPlace
        settle
        # The new file in front of it has no place there now
        tell tab
          > tab: in front | Can't be saved: EfiFirmwareFileSystem2Guid lacks 40h bytes*
          > *
          > tab: - Refused | *
          > tab: - - In the way | *
          > tab: - - Way out | Let go of the item that is kept in place*
          > tab: Changes
          > *
          > *
          > *
          > *
          > *
          > tab: - Keep | AAAAAAAA-0000-0000-0000-000000000000 in place (0.0.0 at 48h)
        tell action actionKeepInPlace
          > action: Keep in place [x]
        tell tree
          > tree: current 0.0.1 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | c.ffs | Insert | File
          > tree: 0.0.1 | AAAAAAAA-0000-0000-0000-000000000000 | Keep | File
          > tree: 0.0.2.0 | Raw section | Replace | Section
          > tree: 0.0.2.1 | section.sct | Insert | Section
          > tree: 0.0.3 | d.ffs | Insert | File
          > tree: 0.0.4 | e.ffs | Insert | File
        do actionKeepInPlace
        tell action actionKeepInPlace
          > action: Keep in place
        do actionRemove
        settle
        tell tab
          > tab: in front | Can be saved*
          > tab: Changes
          > tab: - Replace | the body of Raw section of BBBBBBBB-* with body.bin (0.0.1.0 at A0h)
          > tab: - Insert | c.ffs before AAAAAAAA-0000-0000-0000-000000000000 (0.0.0 at 48h)
          > tab: - Insert | d.ffs after BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
          > tab: - Insert | section.sct into BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
          > tab: - Insert | e.ffs into EfiFirmwareFileSystem2Guid (0.0 at 0h)
          > tab: - Remove | AAAAAAAA-0000-0000-0000-000000000000 (0.0.0 at 48h)
        picture tree
        do actionTakeBackLast
        do actionTakeBackLast
        tell tree
          > tree: current 0.0.1 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | c.ffs | Insert | File
          > tree: 0.0.2.0 | Raw section | Replace | Section
          > tree: 0.0.2.1 | section.sct | Insert | Section
          > tree: 0.0.3 | d.ffs | Insert | File
        '''),
    'an inserted line': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionInsertAfter
        file c.ffs
        settle
        select 0.0.1
        tell tree
          > tree: current 0.0.1 | c.ffs | File
          > tree: 0.0.1 | c.ffs | Insert | File
        tell info
          > info: empty
        menu
          > menu: Take back this change, Take back the last change
        tell action actionCopyItemName
          > action: Copy item name gray
        tell action actionKeepInPlace
          > action: Keep in place gray
        select 0.0.2
        tell info
          > info: Base: 88h
        double-click-line Insert
        tell tree
          > tree: current 0.0.1 | c.ffs | File
          > tree: 0.0.1 | c.ffs | Insert | File
        do actionGoBack
        tell info
          > info: Base: 88h
        select 0.0.1
        menu Take back this change
          > menu: Take back this change, Take back the last change
        tell tree
          > tree: current *
        tell tab
          > tab: gray
        '''),
    'changes taken back': (files_of_nested, '''
        open image.bin
        select 0.0.0
        do actionReplace
        file larger.ffs
        select 0.0.2
        do actionInsertBefore
        file e.ffs
        select 0.0.3
        do actionInsertBefore
        file e.ffs
        select 0.0.1.0.0
        do actionKeepInPlace
        select 0.0.1.0.0.0.0
        do actionReplaceBody
        file body.bin
        select 0.0.4
        do actionRemove
        settle
        tell tab
          > tab: in front | Can be saved after 1 question | [Save image...] [Log]
          > tab: Changes
          > tab: - Replace | AAAAAAAA-0000-0000-0000-000000000000 with larger.ffs (0.0.0 at 48h)
          > tab: - Insert | e.ffs before CCCCCCCC-0000-0000-0000-000000000000 (0.0.2 at 10A8h)
          > tab: - Insert | e.ffs before CCCCCCCC-0000-0000-0000-000000000000 (0.0.2 at 10A8h)
          > tab: - Keep | EfiFirmwareFileSystem2Guid in place (0.0.1.0.0 at A4h)
          > tab: - Replace | the body of Raw section of DDDDDDDD-* with body.bin (0.0.1.0.0.0.0 at 104h)
          > tab: - Remove | CCCCCCCC-0000-0000-0000-000000000000 (0.0.2 at 10A8h)
          > tab: What this leads to
          > tab: - Asks on saving | *
          > tab: - - | *
          > tab: - Note | Moved behind BBBBBBBB-0000-0000-0000-000000000000, which has to stay, *
        ''' + proven('all', ['own-file']) + '''
        # One from the middle, which is there twice
        select 0.0.2
        do actionTakeBack
        ''' + proven('middle') + '''
        # One that another change lies in, which stays. Without it the volume moves
        select 0.0.1.0.0
        do actionTakeBack
        ''' + proven('around') + '''
        tell tree
          > tree: current 0.0.1.0.0 | EfiFirmwareFileSystem2Guid | Volume
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Replace | File
          > tree: 0.0.1.0.0.0.0 | Raw section | Replace | Section
          > tree: 0.0.2 | e.ffs | Insert | File
          > tree: 0.0.3 | CCCCCCCC-0000-0000-0000-000000000000 | Remove | File
        do actionTakeBackLast
        ''' + proven('last') + '''
        do actionTakeBackLast
        do actionTakeBackLast
        do actionTakeBackLast
        tell tab
          > tab: gray
        tell tree
          > tree: current *
        tell action actionSaveImageFile
          > action: * gray
        tell action actionTakeBackLast
          > action: * gray
        open all-image.bin
        ''' + holds('0.0.1.0.0.0.0', 'all', 'body.bin', 'actionExtractBody') + '''
        select 0.0.1.0.0
        tell info
          > info: Base: A4h
        open around-image.bin
        select 0.0.1.0.0
        tell info
          > info: Base: 184h
        open last-image.bin
        ''' + holds('0.0.3', 'last', 'c.ffs')),
    'no whole file': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionReplace
        file text.ffs
        tell dialog
          > dialog: message | The new data isn't a whole file with a valid header.* | OK*
        answer OK
        lock c.ffs
        do actionReplace
        file c.ffs
        tell dialog
          > dialog: message | *c.ffs can't be read | OK*
        answer OK
        do actionReplace
        answer Cancel
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
        tell tab
          > tab: gray
        '''),
    'no room': (files_of_volume, '''
        open image.bin
        select 0.0.1
        do actionRemove
        settle
        tell tab
          > tab: in front | Can be saved*
          > tab: Changes
          > tab: - Remove | BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
        select 0.0.0
        do actionInsertAfter
        file large.ffs
        settle
        tell tab
          > tab: in front | Can't be saved: *lacks *h bytes*
          > tab: What is in the way
          > tab: - Refused | *lacks *h bytes
          > tab: - - In the way | It can't grow, as the image keeps its size
          > tab: - - Way out | Remove a file from it, or use a smaller one
          > tab: Changes
          > tab: - Remove | BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
          > tab: - Insert | large.ffs after AAAAAAAA-0000-0000-0000-000000000000 (0.0.0 at 48h)
        picture refused
        select-line Refused
        line-menu
          > line-menu: Copy, Copy all
        double-click-line Remove |
        dark
        picture dark
        tell tree
          > tree: current 0.0.2 | BBBBBBBB-0000-0000-0000-000000000000 | File
          > tree: 0.0.1 | large.ffs | Insert | File
          > tree: 0.0.2 | BBBBBBBB-0000-0000-0000-000000000000 | Remove | File
        select-line large.ffs after
        line-menu Copy
          > line-menu: Take back this change, Copy, Copy all
        tell clipboard
          > clipboard: Insert*large.ffs after AAAAAAAA-0000-0000-0000-000000000000 (0.0.0 at 48h)
        select-line large.ffs after
        line-menu Take back this change
          > line-menu: Take back this change, Copy, Copy all
        settle
        tell tab
          > tab: in front | Can be saved*
          > tab: Changes
          > tab: - Remove | BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
        '''),
    'another image after changes': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionRemove
        open other.bin
        answer Discard changes
        tell tree
          > tree: current 0 | UEFI image | Image
        tell tab
          > tab: gray
        tell action actionTakeBackLast
          > action: Take back the last change gray
        select 0.0.0
        do actionRemove
        settle
        tell tree
          > tree: current 0.0.0 | CCCCCCCC-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | CCCCCCCC-0000-0000-0000-000000000000 | Remove | File
        '''),
    'copies of a file': (files_of_copies, '''
        open image.bin
        select 0.0.0
        do actionRemove
        tell dialog
          > dialog: message | AAAAAAAA-*(the one you chose) /   0.1.0 at 2048h / 1 file with*4048h | Both*
        picture question
        answer Cancel
        tell tab
          > tab: gray
        do actionRemove
        tell dialog
          > dialog: message | * | Both of them, Cancel, Only this one*
        answer Only this one
        tell tree
          > tree: current 0.0.0 | *
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Remove | File
        do actionTakeBackLast
        do actionReplace
        file c.ffs
        answer Both of them
        settle
        tell tree
          > tree: current 0.0.0 | *
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Replace | File
          > tree: 0.1.0 | AAAAAAAA-0000-0000-0000-000000000000 | Replace | File
        do actionTakeBackLast
        tell tab
          > tab: gray
        do actionInsertAfter
        file d.ffs
        answer Both of them
        settle
        tell tree
          > tree: current 0.0.0 | *
          > tree: 0.0.1 | d.ffs | Insert | File
          > tree: 0.1.1 | d.ffs | Insert | File
        do actionTakeBackLast
        do actionKeepInPlace
        tell dialog
          > dialog: none
        '''),
    'a hash that follows a change in both copies': (files_of_hashed_copies, '''
        open image.bin
        select 0.0.0
        do actionRemove
        answer Only this one
        settle
        tell tab
          > tab: in front | Can be saved after 1 question | [Save image...] [Log]
          > tab: Changes
          > tab: - Remove | AAAAAAAA-0000-0000-0000-000000000000 (0.0.0 at 48h)
          > tab: What this leads to
          > tab: - Asks on saving | Hashes or signatures that are right won't be any more*
          > tab: - - | Lenovo OBB digest covers the change at 48h. It stands for the volume at 2000h too, which *
        do actionTakeBackLast
        do actionRemove
        answer Both of them
        settle
        tell tab
          > tab: in front | Can be saved | [Save image...] [Log]
          > tab: Changes
          > tab: - Remove | AAAAAAAA-0000-0000-0000-000000000000 (0.0.0 at 48h)
          > tab: - Remove | AAAAAAAA-0000-0000-0000-000000000000 (0.1.0 at 2048h)
          > tab: What this leads to
          > tab: - Note | 1 hash calculated anew: Lenovo OBB digest over 0h to 2000h
        do actionSaveChanges
        file list.txt
        do actionSaveImageFile
        file new.bin
        answer Yes
        select 0.1.0
        tell tree
          > tree: current 0.1.0 | Padding file | File
        same-as-list image.bin list.txt new.bin
          > same-as-list: same
        '''),
    'a list of changes': (files_of_lists, '''
        tell action actionLoadChanges
          > action: Load list of changes... gray
        open image.bin
        tell action actionSaveChanges
          > action: Save list of changes... gray
        select 0.0.0
        do actionReplace
        file b\u00e4r \u0416.ffs
        select 0.0.1
        do actionInsertAfter
        file d.ffs
        do actionKeepInPlace
        do actionSaveChanges
        tell dialog
          > dialog: Save list of changes | Lists of changes (*.txt);;UEFITool Exchange Format (*.utef);;*
        file d.ffs
        answer Yes
        tell dialog
          > dialog: message | *d.ffs* | OK*
        answer OK
        do actionSaveChanges
        file list.txt
        do actionTakeBackLast
        do actionTakeBackLast
        do actionTakeBackLast
        tell tab
          > tab: gray
        do actionLoadChanges
        tell dialog
          > dialog: Load list of changes | Lists of changes (*.txt *.utef);;All files (*)
        file list.txt
        settle
        tell tree
          > tree: current 0.0.1 | BBBBBBBB-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Replace | File
          > tree: 0.0.1 | BBBBBBBB-0000-0000-0000-000000000000 | Keep | File
          > tree: 0.0.2 | d.ffs | Insert | File
        tell tab
          > tab: in front | Can be saved*
          > tab: Changes
          > tab: - Replace | AAAAAAAA-0000-0000-0000-000000000000 with b\u00e4r \u0416.ffs (0.0.0 at 48h)
          > tab: - Insert | d.ffs after BBBBBBBB-0000-0000-0000-000000000000 (0.0.1 at 88h)
          > tab: - Keep | BBBBBBBB-0000-0000-0000-000000000000 in place (0.0.1 at 88h)
        do actionSaveChanges
        file again.txt
        compare list.txt again.txt
          > compare: same
        do actionSaveImageFile
        file new.bin
        answer No
        same-as-list image.bin list.txt new.bin
          > same-as-list: same
        do actionLoadChanges
        file twice.txt
        tell dialog
          > dialog: message | AAAAAAAA-*can't be removed, as AAAAAAAA-* is replaced already | OK*
        answer OK
        do actionTakeBackLast
        tell tab
          > tab: gray
        '''),
    'lists that name items in each way': (files_of_items, loaded('image.bin', 'file', [
        '- Replace | %s with e.ffs (0.2.0.0 at 2060h)' % A
    ]) + loaded('image.bin', 'section', [
        '- Replace | the body of Raw section of %s with x.bin (0.2.0.0.0 at 2078h)' % A, 'What this leads to',
        '- Note | 1 file moved from A0h to 90h'
    ]) + loaded('image.bin', 'volume', [
        '- Insert | e.ffs into %s (0.2.0 at 2000h)' % NAMED_VOLUME
    ]) + loaded('image.bin', 'region', [
        '- Replace | GbE region with region.bin (0.1 at 1000h)'
    ]) + loaded('image.bin', 'address', [
        '- Remove | %s (0.2.0.0 at 2060h)' % A
    ]) + loaded('image.bin', 'path', [
        '- Insert | e.ffs before %s (0.2.0.1 at 20A0h)' % B, 'What this leads to',
        '- Note | 1 file moved from A0h to E0h'
    ]) + loaded('fit.bin', 'microcode', [
        '- Replace | Intel microcode with larger.bin (0.0.1.0 at 1000h)', 'What this leads to',
        '- Asks on saving | *', '- - | *', '- - | *',
        '- Note | 2 microcode updates moved, the first one from 418h to 818h'
    ], ['recovery'])),
    'lists that only a list can hold': (files_of_items, loaded('image.bin', 'pattern', [
        '- Patch | Raw section of %s (0.2.0.0.0 at 2078h)' % A
    ]) + '''
        open pattern-new.bin
        select 0.2.0.0.0
        do actionExtractBody
        file pattern-item.bin
        write pattern-right.bin xhyxxhyxxhyxxhyxxhyxxhyxxhyxxhyx
        compare pattern-item.bin pattern-right.bin
          > compare: same
        ''' + loaded('image.bin', 'offset', [
        '- Patch | Raw section of %s (0.2.0.0.0 at 2078h)' % A
    ]) + loaded('coreboot.bin', 'coreboot', [
        '- Replace | the body of CBFS file config with config.bin (0.3.0 at 580h)', 'What this leads to',
        '- Note | 1 hash calculated anew: CBFS headers hash over 580h to 5A8h and 2 more ranges'
    ])),
    'a list and its files in another folder': (files_of_items, loaded('image.bin', FOLDER + '/the list', [
        '- Replace | %s with new \u00e4.ffs (0.2.0.0 at 2060h)' % A,
        '- Insert | at 1.ffs after %s (0.2.0.1 at 20A0h)' % B
    ], folder='saved lists')),
    'wrong lists': (files_of_lists, '''
        open image.bin
        do actionLoadChanges
        file wrong.txt
        tell dialog
          > dialog: message | *wrong.txt changes nothing, as* / Line 3: * | OK*
        answer OK
        do actionLoadChanges
        file unknown.txt
        tell dialog
          > dialog: message | *unknown.txt changes nothing, as* / Line 2: * | OK*
        answer OK
        lock twice.txt
        do actionLoadChanges
        file twice.txt
        tell dialog
          > dialog: message | *twice.txt can't be read | OK*
        answer OK
        tell tab
          > tab: gray
        '''),
    'a list that fits nowhere': (files_of_lists, '''
        open image.bin
        do actionLoadChanges
        file nothing.txt
        tell dialog
          > dialog: message | nothing.txt changes nothing in this image: / Line 1: * / Line 2: * | OK*
        answer OK
        tell tab
          > tab: gray
        '''),
    'where the changes came from': (files_of_lists, '''
        open image.bin
        do actionLoadChanges
        file twice.txt
        do actionLoadChanges
        file unfit.txt
        answer OK
        settle
        # The new image can't take the place of a list, but a list can be saved again
        do actionSaveImageFile
        file twice.txt
        answer Yes
        tell dialog
          > dialog: message | *twice.txt is a file that the changes come from, which stays as it is | OK*
        answer OK
        answer Cancel
        press Log
        answer Save...
        file unfit.txt
        answer Yes
        tell dialog
          > dialog: message | *unfit.txt is a file that the changes come from, which stays as it is | OK*
        answer OK
        answer Copy
        tell clipboard
          > clipboard: * / Not applied /   unfit.txt /     Line 2: * / Changes / *
        answer close
        do actionTakeBackLast
        settle
        press Log
        answer Copy
        tell clipboard
          > clipboard: UEFITool * / Image SHA-256: * / New image SHA-256: * /  / Changes / *
        answer close
        do actionSaveChanges
        file twice.txt
        answer Yes
        tell dialog
          > dialog: none
        '''),
    'a list of patches': (files_of_lists, '''
        open image.bin
        do actionLoadChanges
        file patches.txt
        tell dialog
          > dialog: message | *patches.txt did nothing: / Line 2: * | OK*
        answer OK
        settle
        tell tab
          > tab: in front | Can be saved*
          > tab: Changes
          > tab: - Patch | Raw section of AAAAAAAA-0000-0000-0000-000000000000 (0.0.0.0 at 60h)
        do actionSaveChanges
        file list.txt
        do actionTakeBackLast
        do actionLoadChanges
        file list.txt
        settle
        tell tab
          > tab: in front | Can be saved*
          > tab: Changes
          > tab: - Replace | the body of Raw section of AAAAAAAA-* with list.txt.1.bin (0.0.0.0 at 60h)
        '''),
    'another database': (files_of_lists, '''
        do actionUnloadGuidDatabase
        tell dialog
          > dialog: none
        tell tab
          > tab: gray
        open image.bin
        select 0.0.0
        do actionRemove
        do actionLoadGuidDatabase
        file names.csv
        tell dialog
          > dialog: message | The changes to image.bin aren't saved. | Cancel*, Discard changes, Save image...
        answer Cancel
        tell dialog
          > dialog: none
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Remove | File
        do actionLoadGuidDatabase
        file names.csv
        answer Discard changes
        tell dialog
          > dialog: message | Apply new GUID database on the opened file? / The tree position will be lost. | *Yes*
        answer No
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
        tell tab
          > tab: in front | Another database was loaded. Open the image again to change it. |*
        tell action actionRemove
          > action: Remove gray
        tell action actionLoadChanges
          > action: Load list of changes... gray
        do actionUnloadKeyDatabase
        answer Yes
        tell tab
          > tab: gray
        select 0.0.0
        tell tree
          > tree: current 0.0.0 | FirstFile | File
        tell action actionRemove
          > action: Remove
        '''),
    'clicks in any column': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionRemove
        do actionSaveChanges
        file by-name.txt
        do actionTakeBackLast
        select 0.0.0 4
        do actionRemove
        tell dialog
          > dialog: none
        do actionSaveChanges
        file by-text.txt
        compare by-name.txt by-text.txt
          > compare: same
        do actionTakeBackLast
        select 0.0.0 2
        do actionKeepInPlace
        tell action actionKeepInPlace
          > action: Keep in place [x]
        select 0.0.1
        select 0.0.0
        tell action actionKeepInPlace
          > action: Keep in place [x]
        select 0.0.0 4
        do actionKeepInPlace
        tell tab
          > tab: gray
        '''),
    'save an image': (files_of_volume, '''
        open image.bin
        tell action actionSaveImageFile
          > action: Save image file... gray
        select 0.0.0
        do actionReplace
        file c.ffs
        settle
        tell tab
          > tab: in front | Can be saved | [Save image...] [Log]
          > *
          > *
        do actionSaveChanges
        file list.txt
        press Save image...
        tell dialog
          > dialog: Save BIOS image file | BIOS image files (*);;All files (*)
        file image.bin
        answer Yes
        tell dialog
          > dialog: message | *image.bin is the image the changes are for, which stays as it is | OK*
        answer OK
        link image.bin link.bin
        file link.bin
        answer Yes
        tell dialog
          > dialog: message | *link.bin is the image the changes are for, which stays as it is | OK*
        answer OK
        file new.bin
        tell dialog
          > dialog: message | Image saved. Open the modified image? | No, Yes*
        answer No
        same-as-list image.bin list.txt new.bin
          > same-as-list: same
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Replace | File
        do actionSaveImageFile
        file new.bin
        answer Yes
        answer Yes
        tell tab
          > tab: gray
        select 0.0.0
        tell tree
          > tree: current 0.0.0 | CCCCCCCC-0000-0000-0000-000000000000 | File
        '''),
    'a saved image that was damaged': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionReplace
        file c.ffs
        settle
        do actionSaveChanges
        file list.txt
        do actionSaveImageFile
        file new.bin
        answer No
        same-as-list image.bin list.txt new.bin
          > same-as-list: same
        damage new.bin 1234
        same-as-list image.bin list.txt new.bin
          > same-as-list: differs at 1234h
        write new.bin
        same-as-list image.bin list.txt new.bin
          > same-as-list: differs at 0h
        same-as-list image.bin list.txt missing.bin
          > failed: missing.bin isn't there
        '''),
    'replace a microcode update by a larger one': (files_of_microcode, '''
        open image.bin
        select 0.0.1.0
        do actionReplace
        file larger.bin
        settle
        tell tab
          > tab: in front | Can be saved after 1 question | [Save image...] [Log]
          > tab: Changes
          > tab: - Replace | Intel microcode with larger.bin (0.0.1.0 at 1000h)
          > tab: What this leads to
          > tab: - Asks on saving | Something changes that the machine needs to start or to recover from *
          > tab: - - | Volume with the reset vector on the recovery path changed at 1011h
          > tab: - - | FIT on the recovery path changed at *
          > tab: - Note | 2 microcode updates moved, the first one from 418h to 818h
        press Log
        answer Copy
        tell clipboard
          > clipboard: * Moved from 418h to 818h, *Moved from 818h to C18h, * Address: 00000000FFFF1800h, was *
        answer close
        do actionSaveChanges
        file list.txt
        do actionSaveImageFile
        tell dialog
          > dialog: message | Something changes that the machine needs * / Save the image anyway? | No*, Yes
        answer Yes
        file new.bin
        tell dialog
          > dialog: message | Image saved. Open the modified image? | No, Yes*
        same-as-list image.bin list.txt new.bin recovery
          > same-as-list: same
        answer Yes
        select 0.0.1.1
        tell info
          > info: Base: 1800h
        do actionReplace
        file huge.bin
        settle
        tell tab
          > tab: in front | Can't be saved: * lacks 2800h bytes | [Save image...] gray [Log]
          > tab: What is in the way
          > tab: - Refused | * lacks 2800h bytes
          > tab: - - In the way | *
          > tab: - - Way out | Use a smaller update
          > tab: Changes
          > tab: - Replace | Intel microcode with huge.bin (0.0.1.1 at 1800h)
        '''),
    'add and remove a microcode update': (files_of_microcode, '''
        open image.bin
        select 0.0.1.0
        do actionInsertAfter
        tell dialog
          > dialog: Select microcode update to insert | Microcode updates (*.bin);;All files (*)
        file other.bin
        settle
        tell tab
          > tab: in front | Can't be saved: FIT lacks 10h bytes | [Save image...] gray [Log]
          > tab: What is in the way
          > tab: - Refused | FIT lacks 10h bytes
          > tab: - - In the way | Nothing is behind it that could give it room, and the FIT has no unused entry
          > tab: - - Way out | Replace an update that the FIT leads to instead
          > tab: Changes
          > tab: - Insert | other.bin after Intel microcode (0.0.1.0 at 1000h)
        select 0.0.1.2
        do actionRemove
        settle
        tell tab
          > tab: in front | Can be saved after 1 question | [Save image...] [Log]
          > tab: Changes
          > tab: - Insert | other.bin after Intel microcode (0.0.1.0 at 1000h)
          > tab: - Remove | Intel microcode (0.0.1.* at 1*00h)
          > tab: What this leads to
          > tab: - Asks on saving | Something changes that the machine needs to start or to recover from *
          > tab: - - | Volume with the reset vector on the recovery path changed at 140Ch
          > tab: - Note | New microcode update for CPU 906ED
          > tab: - Note | The microcode update for CPU 906EB is gone. That CPU gets none from the image
        do actionSaveChanges
        file list.txt
        do actionSaveImageFile
        answer Yes
        file new.bin
        same-as-list image.bin list.txt new.bin recovery
          > same-as-list: same
        answer Yes
        select 0.0.1.1
        tell info
          > info: Base: 1400h
        ''' + saved('before', '''
        select 0.0.1.1
        do actionRemove
        select 0.0.1.2
        do actionInsertBefore
        file other.bin
        ''', ['recovery']) + holds('0.0.1.1', 'before', 'other.bin')),
    # The FIT keeps its bytes here, as the new update has the size of the one that goes
    'a microcode update before one that stays, for one behind it': (files_of_microcode, saved('swapped', '''
        select 0.0.1.2
        do actionRemove
        select 0.0.1.1
        do actionInsertBefore
        file other.bin
        ''', ['recovery']) + holds('0.0.1.1', 'swapped', 'other.bin')),
    'save before the check has ended': (files_of_packed, '''
        open image.bin
        select 0.0.0.0.0.0.0
        tell tree
          > tree: current * | AAAAAAAA-0000-0000-0000-000000000000 | File
        do actionReplace
        file c.ffs
        do actionSaveImageFile
        tell dialog
          > dialog: message | Checking the changes... | Cancel*
        answer Cancel
        tell dialog
          > dialog: none
        tell tab
          > tab: in front | Checking... | [Save image...] [Log] gray
          > *
          > *
        do actionSaveImageFile
        settle
        tell dialog
          > dialog: Save BIOS image file | *
        file new.bin
        answer No
        do actionSaveChanges
        file list.txt
        same-as-list image.bin list.txt new.bin
          > same-as-list: same
        '''),
    'close while the changes are checked': (files_of_packed, '''
        open image.bin
        select 0.0.0.0.0.0.0
        do actionReplace
        file c.ffs
        close
        answer Discard changes
        tell window
          > window: closed
        '''),
    'save over the file to open': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionReplace
        file c.ffs
        do actionSaveImageFile
        file new.bin
        answer No
        select 0.0.1
        do actionReplace
        file d.ffs
        open new.bin
        answer Save image...
        file new.bin
        answer Yes
        select 0.0.1
        tell tree
          > tree: current 0.0.1 | DDDDDDDD-0000-0000-0000-000000000000 | File
        '''),
    'quit twice': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionRemove
        quit
        tell dialog
          > dialog: message | The changes to image.bin aren't saved. | Cancel*, Discard changes, Save image...
        quit
        tell dialog
          > dialog: message | The changes to image.bin aren't saved. | Cancel*, Discard changes, Save image...
        answer Cancel
        tell window
          > window: open
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Remove | File
        '''),
    'the Builder tab is closed': (files_of_volume, '''
        open image.bin
        do actionLockDocks
        select 0.0.0
        hide builderMessagesDock
        do actionInsertAfter
        file large.ffs
        settle
        tell tab
          > tab: in front | Can't be saved: * | [Save image...] gray [Log]
          > *
          > *
          > *
          > *
          > *
          > *
        hide builderMessagesDock
        do actionSaveImageFile
        tell tab
          > tab: in front | Can't be saved: * | [Save image...] gray [Log]
          > *
          > *
          > *
          > *
          > *
          > *
        '''),
    'a question about many items': (files_with_many_warnings, '''
        open image.bin
        select 0.0.1
        do actionInsertAfter
        file many.ffs
        settle
        do actionSaveImageFile
        tell dialog
          > dialog: message | * more lines / The Builder tab shows them all. / Save the image anyway? | No*, Yes
        answer No
        '''),
    'a question before saving': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionInsertAfter
        file b.ffs
        settle
        tell tab
          > tab: in front | Can be saved after 1 question | [Save image...] [Log]
          > *
          > *
          > tab: What this leads to
          > tab: - Asks on saving | *
          > *
          > *
        do actionSaveImageFile
        tell dialog
          > dialog: message | * / Save the image anyway? | No*, Yes
        picture question
        answer No
        tell dialog
          > dialog: none
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.1 | b.ffs | Insert | File
        do actionSaveImageFile
        answer Yes
        file new.bin
        answer No
        do actionSaveChanges
        file list.txt
        same-as-list image.bin list.txt new.bin own-file
          > same-as-list: same
        '''),
    'a change brings the Builder tab to the front': (files_of_volume, '''
        open image.bin
        select 0.0.0
        tell layout
          > layout: *, in front: Information, Parser, Structure
        do actionRemove
        tell layout
          > layout: *, in front: Builder, Information, Structure
        raise parserMessagesDock
        select 0.0.1
        tell layout
          > layout: *, in front: Information, Parser, Structure
        do actionKeepInPlace
        tell layout
          > layout: *, in front: Builder, Information, Structure
        settle
        do actionSaveChanges
        file list.txt
        raise parserMessagesDock
        do actionTakeBackLast
        settle
        tell layout
          > layout: *, in front: Information, Parser, Structure
        do actionTakeBackLast
        settle
        do actionLoadChanges
        file list.txt
        settle
        tell layout
          > layout: *, in front: Builder, Information, Structure
        '''),
    'what is refused is not saved': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionInsertAfter
        file large.ffs
        settle
        tell tab
          > tab: in front | Can't be saved: * | [Save image...] gray [Log]
          > *
          > *
          > *
          > *
          > *
          > *
        raise parserMessagesDock
        do actionSaveImageFile
        tell dialog
          > dialog: none
        tell docks
          > docks: * [Parser, *, *Builder]
        press Log
        tell dialog
          > dialog: Builder log | Close*, Copy, Save...
        picture log
        answer Copy
        tell clipboard
          > clipboard: UEFITool * / Image SHA-256: * / New image: none / *Insert large.ffs after *Refused: *
        answer Save...
        file log.txt
        answer close
        tell dialog
          > dialog: none
        do actionTakeBackLast
        do actionReplace
        file a.ffs
        settle
        tell tab
          > tab: in front | Nothing to save, as the changes leave the image as it was | [Save image...] gray [Log]
          > *
          > *
        '''),
    'unsaved changes are asked about': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionRemove
        settle
        open other.bin
        tell dialog
          > dialog: message | The changes to image.bin aren't saved. | Cancel*, Discard changes, Save image...
        # A file that is dropped while a question is open would take the image away under it
        drop other.bin
        answer Cancel
        tell dialog
          > dialog: none
        drop other.bin
        answer Cancel
        do actionBruteForce
        answer Cancel
        close
        answer Cancel
        do actionQuit
        answer Save image...
        answer Cancel
        tell dialog
          > dialog: none
        tell window
          > window: open
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Remove | File
        drop other.bin
        answer Save image...
        file new.bin
        tell dialog
          > dialog: none
        select 0.0.0
        tell tree
          > tree: current 0.0.0 | CCCCCCCC-0000-0000-0000-000000000000 | File
        open new.bin
        select 0.0.1
        tell tree
          > tree: current 0.0.1 | BBBBBBBB-0000-0000-0000-000000000000 | File
        do actionRemove
        do actionBruteForce
        answer Discard changes
        tell tab
          > tab: behind | Changes need the image without the items of the brute-force search. *
        open image.bin
        select 0.0.0
        do actionRemove
        # A list that is saved has the changes, too
        do actionSaveChanges
        file list.txt
        do actionQuit
        tell window
          > window: closed
        '''),
    'after a brute-force search': (files_of_lists, '''
        open image.bin
        do actionBruteForce
        tell tab
          > tab: behind | Changes need the image without the items of the brute-force search. Open it again*
        select 0.0.0
        tell action actionRemove
          > action: Remove gray
        open image.bin
        tell tab
          > tab: gray
        select 0.0.0
        tell action actionRemove
          > action: Remove
        '''),
    'open by dialog, key and in a new window': (files_of_volume, '''
        tell recent
          > recent: none
        do actionOpenImageFile
        tell dialog
          > dialog: Open BIOS image file | BIOS image files (*.rom *.bin *.cap *.scap *.bio *.fd *.wph *.dec)*
        answer close
        tell tree
          > tree: current none
        do actionOpenImageFile
        file image.bin
        tell tree
          > tree: current 0 | UEFI image | Image
        program-extract
        do actionOpenImageFileInNewWindow
        tell dialog
          > dialog: Open BIOS image file in new window | BIOS image files (*.rom *.bin *.cap *.scap *.bio *.f*
        file image.bin
        await image.bin.report.txt
        open other.bin
        open missing.bin
        tell tree
          > tree: current 0 | UEFI image | Image
        tell recent
          > recent: other.bin Alt+1, image.bin Alt+2
        key Alt+2
        tell recent
          > recent: image.bin Alt+1, other.bin Alt+2
        do actionClearRecentlyOpenedFilesList
        tell recent
          > recent: none
        tell action actionClearRecentlyOpenedFilesList
          > action: Clear recently opened files list gray
        '''),
    'copy without a chosen message': (files_with_one_message, '''
        open image.bin
        copy precious
        hover parserMessagesListWidget 0
        tell action actionMessagesCopy
          > action: Copy gray
        key Ctrl+Shift+C
        empty-menu parserMessagesListWidget
          > empty-menu: Copy all, Clear
        tell clipboard
          > clipboard: precious
        '''),
    'messages by key and from the Action menu': (files_with_one_message, '''
        open image.bin
        copy precious
        list-menu parserMessagesListWidget 0
          > list-menu: Copy, Copy all, Clear
        do actionMessagesCopy
        tell clipboard
          > clipboard: *FILE-009: *
        copy precious
        key Ctrl+Alt+C
        tell clipboard
          > clipboard: *FILE-009: * /*
        key Ctrl+Backspace
        tell list parserMessagesListWidget
          > list: empty
        tell action actionMessagesCopyAll
          > action: Copy all gray
        do actionSearch
        page Hex pattern
        type hexEdit AAAA
        answer OK
        hover finderMessagesListWidget 0
        key Ctrl+Alt+C
        tell clipboard
          > clipboard: Hex pattern*
        '''),
    'a program that is gone': (files_of_volume, '''
        program gone
        do actionOpenImageFileInNewWindow
        file image.bin
        tell dialog
          > dialog: message | Can't start *gone | OK*
        answer OK
        '''),
    'a file without firmware after an image': (files_of_volume, '''
        open image.bin
        write text.txt no firmware
        write empty.bin
        open empty.bin
        tell dialog
          > dialog: message | The file is empty | OK*
        answer OK
        select 0.0.0
        tell action actionGenerateReport
          > action: Generate report...
        open text.txt
        tell dialog
          > dialog: message | No known firmware found | OK*
        answer OK
        tell action actionGenerateReport
          > action: Generate report... gray
        tell action actionExportDiscoveredGuids
          > action: Export discovered GUIDs... gray
        do actionUnloadGuidDatabase
        tell dialog
          > dialog: message | Show the opened file without its names?* | No**
        answer Yes
        tell dialog
          > dialog: message | No known firmware found | OK*
        answer OK
        '''),
    'a file too large for an image': (files_of_volume, '''
        open image.bin
        write large.bin x
        enlarge large.bin 2147483648
        open large.bin
        tell dialog
          > dialog: message | The file is too large for an image | OK*
        answer OK
        select 0.0.0
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
        '''),
    'extract over the opened image': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionExtract
        file image.bin
        answer Yes
        tell dialog
          > dialog: message | */image.bin is the image the changes are for, which stays as it is | OK*
        answer OK
        do actionExtract
        file file.ffs
        tell status
          > status: Opened: image.bin
        '''),
    'extract to a full disk': (files_of_volume, '''
        open image.bin
        write older.bin kept
        select 0
        disk-room 4096
        do actionExtract
        file older.bin
        answer Yes
        tell dialog
          > dialog: message | Can't write */older.bin | OK*
        answer OK
        disk-room
        tell file older.bin
          > file: kept
        '''),
    'report': (files_of_names, '''
        open image.bin
        do actionGenerateReport
        tell dialog
          > dialog: Save report to text file | Text files (*.txt);;All files (*)
        file report.txt
        tell file report.txt
          > file:         Type         |        Subtype        |   Base   |   Size   |  CRC32   |           C*
          > file:  Image               | UEFI                  | 00000000 | 00002000 | 77444514 |*
          > file:  Volume              | FFSv2                 | 00000000 | 00002000 | 77444514 |*
          > file:  File                | Freeform              | 00000048 | 0000004A | FD8B55E3 |*
          > file:  Section             | Raw                   | 00000060 | 00000024 | 1B7278F9 |*
          > file:  Section             | UI                    | 00000084 | 0000000E | ED37F846 |*
          > file:  Free space          |                       | 00000098 | 00001F68 | E4D242B3 |*
        lock locked.txt
        do actionGenerateReport
        file locked.txt
        answer Yes
        tell dialog
          > dialog: message | Can't write */locked.txt | OK*
        answer OK
        '''),
    'export of the tree': (files_of_packed_sections, '''
        tell action actionExportTree
          > action: Export tree... gray
        open image.bin
        do actionExportTree
        tell dialog
          > dialog: Export tree | UEFITool Exchange Format (*.utef);;All files (*)
        file tree.utef
        same-as-extract image.bin tree.utef
          > same-as-extract: same
        do actionExportTree
        file tree.utef
        answer Yes
        tell dialog
          > dialog: message | */tree.utef.data is already there. Replace it? | No*, Yes
        answer No
        do actionExportTree
        file tree.utef
        answer Yes
        answer Yes
        same-as-extract image.bin tree.utef
          > same-as-extract: same
        do actionExportTree
        file image.bin
        answer Yes
        tell dialog
          > dialog: message | */image.bin is the opened image, which stays as it is | OK*
        answer OK
        lock text.ffs
        do actionExportTree
        file text.ffs
        answer Yes
        tell dialog
          > dialog: message | */text.ffs is write-protected, so it stays as it is | OK*
        answer OK
        '''),
    'extracted items are those of a dump': (files_of_all_parts, '''
        open image.bin
        extracts-as-dump image.bin
          > extracts-as-dump: 19 files compared
        open parts.bin
        extracts-as-dump parts.bin
          > extracts-as-dump: 53 files compared
        open tails.bin
        extracts-as-dump tails.bin
          > extracts-as-dump: 40 files compared
        '''),
    'export of the tree of the opened image, whatever is to be changed': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionRemove
        settle
        do actionExportTree
        file changed.utef
        same-as-extract image.bin changed.utef
          > same-as-extract: same
        '''),
    'list of changes in the exchange format': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionInsertAfter
        file c.ffs
        settle
        do actionSaveChanges
        tell dialog
          > dialog: Save list of changes | Lists of changes (*.txt);;UEFITool Exchange Format (*.utef);;*
        file list.utef
        tell file list.utef
          > file: {"kind":"start","format":"utef","version":1,"content":"changes","program":"UEFITool",*}
          > file: {"kind":"change","do":"insert","position":"after","item":{"guid":"*"},"file":"c.ffs"}
          > file: {"kind":"end"}
        do actionSaveImageFile
        file new.bin
        same-as-list image.bin list.utef new.bin
          > same-as-list: same
        answer No
        do actionTakeBackLast
        do actionLoadChanges
        tell dialog
          > dialog: Load list of changes | Lists of changes (*.txt *.utef);;All files (*)
        file list.utef
        settle
        tell tab
          > tab: in front | Can be saved | [Save image...] [Log]
          > tab: Changes
          > tab: - Insert | c.ffs after *
          > tab: What this leads to
          > tab: - Note | 1 file moved from 88h to C8h
        '''),
    'export of GUIDs and keys': (files_of_names, '''
        open nameless.bin
        tell action actionExportDiscoveredGuids
          > action: Export discovered GUIDs... gray
        tell action actionExportDiscoveredKeys
          > action: Export discovered public keys... gray
        open image.bin
        tell action actionExportDiscoveredGuids
          > action: Export discovered GUIDs...
        do actionExportDiscoveredGuids
        tell dialog
          > dialog: Save parsed GUIDs to database | Comma-separated values files (*.csv);;All files (*)
        file guids.csv
        tell file guids.csv
          > file: AAAAAAAA-0000-0000-0000-000000000000,Тест
        lock locked.txt
        do actionExportDiscoveredGuids
        file locked.txt
        answer Yes
        tell dialog
          > dialog: message | Can't write */locked.txt | OK*
        answer OK
        open key.bin
        do actionExportDiscoveredKeys
        tell dialog
          > dialog: Save discovered public keys | PEM files (*.pem);;All files (*)
        file keys.pem
        tell file keys.pem
          > file: # Public keys, each as a PEM block after a line that says what the key is
          > *
          > file: Key Manifest key from key.bin
          > file: -----BEGIN PUBLIC KEY-----
          > file: MIIBITANBgkqhkiG9w0BAQEFAAOCAQ4AMIIBCQKCAQARERERERERERERERERERER
          > file: ERERERERERERERERERERERERERERERERERERERERERERERERERERERERERERERER
          > file: ERERERERERERERERERERERERERERERERERERERERERERERERERERERERERERERER
          > file: ERERERERERERERERERERERERERERERERERERERERERERERERERERERERERERERER
          > file: ERERERERERERERERERERERERERERERERERERERERERERERERERERERERERERERER
          > file: ERERERERERERERERERERERERERERERERERERERERERERERERERERERERERERERER
          > file: AgMBAAE=
          > file: -----END PUBLIC KEY-----
        do actionExportDiscoveredKeys
        file locked.txt
        answer Yes
        tell dialog
          > dialog: message | Can't write */locked.txt | OK*
        answer OK
        '''),
    'search': (files_of_volume, '''
        open image.bin
        do actionSearch
        tell dialog
          > dialog: Search | Body only, Cancel, Header and body, Header only, OK
        page Hex pattern
        type hexEdit AA zz AAAA
        answer Header only
        answer OK
        tell list finderMessagesListWidget
          > list: Hex pattern "AAAAAA" found as "AAAAAA" in AAAAAAAA-0000-0000-0000-000000000000 at header-of*
          > list: Hex pattern "AAAAAA" found as "AAAAAA" in AAAAAAAA-0000-0000-0000-000000000000 at header-of*
        do actionSearch
        answer Body only
        answer OK
        tell list finderMessagesListWidget
          > list: Hex pattern "AAAAAA" found as "AAAAAA" in AAAAAAAA-0000-0000-0000-000000000000 at header-of*
          > list: Hex pattern "AAAAAA" found as "AAAAAA" in AAAAAAAA-0000-0000-0000-000000000000 at header-of*
          > list: Hex pattern "AAAAAA" could not be found
        double-click-list finderMessagesListWidget 0
        tell tree
          > tree: current 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | File
        list-menu finderMessagesListWidget 0 Clear
          > list-menu: Copy, Copy all, Clear
        tell list finderMessagesListWidget
          > list: empty
        do actionSearch
        page GUID
        type guidEdit BBBBBBBB-0000-0000-0000-000000000000
        answer OK
        tell list finderMessagesListWidget
          > list: GUID pattern "BBBBBBBB-0000-0000-0000-000000000000" found as "BBBBBBBB000000000000000000000*
        do actionSearch
        page Text
        type textEdit AAAAAAAA-0000
        answer Name and information only
        answer OK
        tell list finderMessagesListWidget
          > list: GUID pattern "BBBBBBBB-0000-0000-0000-000000000000" found as "BBBBBBBB000000000000000000000*
          > list: Text "AAAAAAAA-0000" found in the name of AAAAAAAA-0000-0000-0000-000000000000
          > list: Text "AAAAAAAA-0000" found in the information of AAAAAAAA-0000-0000-0000-000000000000
        do actionSearch
        type textEdit
        answer OK
        tell list finderMessagesListWidget
          > list: GUID pattern "BBBBBBBB-0000-0000-0000-000000000000" found as "BBBBBBBB000000000000000000000*
          > list: Text "AAAAAAAA-0000" found in the name of AAAAAAAA-0000-0000-0000-000000000000
          > list: Text "AAAAAAAA-0000" found in the information of AAAAAAAA-0000-0000-0000-000000000000
        list-menu finderMessagesListWidget 0
          > list-menu: Copy, Copy all, Clear
        list-menu finderMessagesListWidget 1 Copy
          > list-menu: Copy, Copy all, Clear
        tell clipboard
          > clipboard: Text "AAAAAAAA-0000" found in the name of AAAAAAAA-0000-0000-0000-000000000000
        list-menu finderMessagesListWidget 0 Copy all
          > list-menu: Copy, Copy all, Clear
        tell clipboard
          > clipboard: GUID pattern "BBBBBBBB-0000-0000-0000-000000000000" found as "BBBBBBBB0000000000000000*
        '''),
    'hex and GUID fields': (files_of_volume, '''
        open image.bin
        do actionSearch
        page GUID
        type guidEdit AAAAAAAA-0000-0000-0000-000000000000
        key End
        key Del
        key Backspace
        tell field guidEdit
          > field: AAAAAAAA-0000-0000-0000-00000000000.
        key Home
        key Backspace
        key Del
        tell field guidEdit
          > field: .AAAAAAA-0000-0000-0000-00000000000.
        key Ctrl+A
        key Backspace
        tell field guidEdit
          > field: ........-....-....-....-............
        copy {BBBBBBBB-0000-0000-0000-00000000000.}
        key Ctrl+A
        key Ctrl+V
        tell field guidEdit
          > field: BBBBBBBB-0000-0000-0000-00000000000.
        tell clipboard
          > clipboard: {BBBBBBBB-0000-0000-0000-00000000000.}
        page Hex pattern
        copy 0xAA, 0xBB .. CC
        key Ctrl+V
        tell field hexEdit
          > field: AABB..CC
        answer Cancel
        '''),
    'go to a base': (files_of_volume, '''
        open image.bin
        do actionGoToBase
        tell dialog
          > dialog: Select item at base | Cancel, OK
        type hexSpinBox 90
        answer OK
        tell tree
          > tree: current 0.0.1 | BBBBBBBB-0000-0000-0000-000000000000 | File
        do actionGoToBase
        type hexSpinBox FFFFFF
        answer OK
        tell tree
          > tree: current 0.0.1 | BBBBBBBB-0000-0000-0000-000000000000 | File
        tell status
          > status: No item at base FFFFFFh
        do actionGoToBase
        type hexSpinBox 1000
        answer OK
        tell tree
          > tree: current 0.0.2 | Volume free space | Free space
        do actionGoBack
        tell tree
          > tree: current 0.0.1 | BBBBBBBB-0000-0000-0000-000000000000 | File
        do actionGoForward
        tell tree
          > tree: current 0.0.2 | Volume free space | Free space
        tell action actionGoForward
          > action: Go forward gray
        '''),
    'go to an address': (files_of_microcode, '''
        open image.bin
        do actionGoToAddress
        tell dialog
          > dialog: Select item at address | Cancel, OK
        type hexSpinBox FFFF1410
        answer OK
        tell tree
          > tree: current 0.0.1.1 | Intel microcode | Intel microcode
        do actionGoToAddress
        type hexSpinBox 10
        answer OK
        tell tree
          > tree: current 0.0.1.1 | Intel microcode | Intel microcode
        tell status
          > status: No item at address 10h
        '''),
    'go to a referenced item': (files_of_references, '''
        open one.bin
        select 0.0.5
        do actionSelectReferencedItem
        tell tree
          > tree: current 0.0.3.0 | FIT | FIT
        open two.bin
        select 0.0.5
        menu
          > menu: Hex view..., Body hex view..., Hashes..., Boot volume: EfiFirmwareFileSystem2Guid, FIT pointer: FIT, E*
        menu FIT pointer: FIT
          > menu: Hex view..., Body hex view..., Hashes..., Boot volume: EfiFirmwareFileSystem2Guid, FIT pointer: FIT, E*
        tell tree
          > tree: current 0.0.3.0 | FIT | FIT
        select 0.0.5
        do actionSelectReferencedItem
        tell popup
          > popup: Boot volume: EfiFirmwareFileSystem2Guid, FIT pointer: FIT
        '''),
    'hashes of data with an odd size': (files_of_odd_size, '''
        open image.bin
        select 0.0.0.0
        do actionHashes
        type data Body, 5h bytes
        tell hashes
          > hash: CRC32 8587D865
          > hash: Fletcher32 F04FC729
          > hash: SHA1 03DE6C570BFE24BFC328CCD7CA46B76EADAF4334
          > hash: SHA2-256 36BBE50ED96841D10443BCB670D6554F0A34B761BE67EC9C4A8AD2C0C44CA42C
          > hash: SHA2-384 *
          > hash: SHA2-512 *
          > hash: SM3 *
        answer Close
        '''),
    'views, hashes and name of an item': (files_of_volume, '''
        open image.bin
        select 0.0.0.0
        do actionHexView
        tell dialog
          > dialog: Hex view: Raw section | Aa, Go
        answer close
        do actionExtractBody
        tell dialog
          > dialog: Save object body to file | Binary files (*.bin);;All files (*)
        file body.out
        tell file body.out
          > file: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa
        do actionHashes
        tell dialog
          > dialog: Hashes: Raw section | Close, Copy hash
        answer Copy hash
        tell clipboard
          > clipboard: 1B7278F9
        answer Close
        tell action actionUncompressedHexView
          > action: Uncompressed hex view... gray
        tell action actionExtractUncompressed
          > action: Extract uncompressed... gray
        select 0.0.0
        do actionCopyItemName
        tell clipboard
          > clipboard: AAAAAAAA-0000-0000-0000-000000000000
        select 0
        tell expanded
          > expanded: 0, 0.0, 0.0.0
        do actionCollapseItemRecursively
        tell expanded
          > expanded: none
        do actionExpandItemRecursively
        tell expanded
          > expanded: 0, 0.0, 0.0.0, 0.0.1
        '''),
    'uncompressed data of an item': (files_of_compressed, '''
        open image.bin
        select 0.0.0.0
        do actionUncompressedHexView
        tell dialog
          > dialog: Uncompressed hex view: LzmaCustomDecompressGuid | Aa, Go
        answer close
        do actionExtractUncompressed
        tell dialog
          > dialog: Save object to file | Binary files (*.bin);;All files (*)
        file unpacked.bin
        compare unpacked.bin section.sct
          > compare: same
        '''),
    'databases': (files_of_names, '''
        write guids.csv BBBBBBBB-0000-0000-0000-000000000000,OurOwnName
        do actionLoadGuidDatabase
        tell dialog
          > dialog: Select GUID database file to load | Comma-separated values files (*.csv);;All files (*)
        file guids.csv
        tell dialog
          > dialog: none
        open nameless.bin
        select 0.0.0
        tell tree
          > tree: current 0.0.0 | OurOwnName | File
        do actionUnloadGuidDatabase
        tell dialog
          > dialog: message | Show the opened file without its names? / The tree position will be lost. | No**
        answer Yes
        select 0.0.0
        tell tree
          > tree: current 0.0.0 | BBBBBBBB-0000-0000-0000-000000000000 | File
        do actionLoadDefaultGuidDatabase
        tell dialog
          > dialog: message | Apply default GUID database on the opened file? / The tree position will be los*
        answer No
        do actionUnloadKeyDatabase
        tell dialog
          > dialog: message | Check the opened file without its keys? / The tree position will be lost. | No**
        answer Yes
        do actionLoadKeyDatabase
        tell dialog
          > dialog: Select leaked key database file to load | PEM files (*.pem);;All files (*)
        file keys.txt
        tell dialog
          > dialog: message | Apply new leaked key database on the opened file? / The tree position will be l*
        answer No
        do actionLoadDefaultKeyDatabase
        tell dialog
          > dialog: message | Apply default leaked key database on the opened file? / The tree position will*
        answer Yes
        '''),
    'files without a database': (files_of_names, '''
        write guids.csv BBBBBBBB-0000-0000-0000-000000000000,OurOwnName
        do actionLoadGuidDatabase
        file guids.csv
        open nameless.bin
        do actionLoadGuidDatabase
        file keys.txt
        tell dialog
          > dialog: message | No named GUIDs found in */keys.txt / The database stays as it was. | OK*
        answer OK
        do actionLoadKeyDatabase
        file guids.csv
        tell dialog
          > dialog: message | No leaked keys found in */guids.csv / The database stays as it was. | OK*
        answer OK
        select 0.0.0
        tell action actionRemove
          > action: Remove
        open nameless.bin
        select 0.0.0
        tell tree
          > tree: current 0.0.0 | OurOwnName | File
        '''),
    'the last change is taken back while free space is selected': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionRemove
        settle
        select 0.0.2
        tell tree
          > tree: current 0.0.2 | Volume free space | Free space
          > tree: 0.0.0 | AAAAAAAA-0000-0000-0000-000000000000 | Remove | File
        key Ctrl+Z
        settle
        tell tree
          > tree: current 0.0.2 | Volume free space | Free space
        '''),
    'layout of a first start and after a reset': (files_of_volume, '''
        needs-screen 1200 800
        tell layout
          > layout: window 1200 x 800, tree 75 %, in front: Information, Parser, Structure
        picture first
        open image.bin
        tell layout
          > layout: window 1200 x 800, tree 75 %, in front: Information, Parser, Structure
        raise hexViewDock
        raise finderMessagesDock
        tell layout
          > layout: window 1200 x 800, tree 75 %, in front: Hex view, Search, Structure
        do actionResetDocks
        tell layout
          > layout: window 1200 x 800, tree 75 %, in front: Information, Parser, Structure
        '''),
    'docks are reset': (files_of_volume, '''
        do actionLockDocks
        hide infoDock
        hide parserMessagesDock
        raise finderMessagesDock
        tell docks
          > docks: gray Brute-force, *Verification, [*Hex view] [Security, *Search, Brute-force, Builder]
        do actionResetDocks
        tell docks
          > docks: gray Brute-force, Builder, *Verification, [*Information, Hex view] [*Parser, Security, *Builder]
        do actionLockDocks
        tell action actionLockDocks
          > action: Lock docks layout [x]
        do actionResetDocks
        tell docks
          > docks: gray Brute-force, Builder, *Verification, [*Information, Hex view] [*Parser, Security, *Builder]
        '''),
    'help': (files_of_volume, '''
        do actionAboutQt
        tell dialog
          > dialog: message | <h3>About Qt</h3>* | OK*
        answer OK
        key F1
        tell dialog
          > dialog: About UEFITool | OK
        answer OK
        '''),
    'all actions while nothing is open': (files_of_volume, '''
        sweep
          > gray: InsertAfter, InsertBefore, Replace, Extract, ExtractBody
          > gray: Remove, InsertInto, SaveImageFile, LoadChanges, SaveChanges
          > gray: KeepInPlace, TakeBack, TakeBackLast, Search, MessagesClear
          > gray: ReplaceBody, MessagesCopy, MessagesCopyAll, ExtractUncompressed, GoBack
          > gray: GoForward, SelectReferencedItem, HexView, GoToBase, BodyHexView
          > gray: UncompressedHexView, ViewPicture, GoToAddress, BruteForce, GenerateReport
          > gray: ExportTree, ExportDiscoveredGuids, ExportDiscoveredKeys, CopyItemName, ExpandItemRecursively
          > gray: CollapseItemRecursively, ClearRecentlyOpenedFilesList, Hashes
        tell dialog
          > dialog: none
        '''),
    'all keys while nothing is open': (files_of_volume, '''
        sweep keys
          > gray: InsertAfter, InsertBefore, Replace, Extract, ExtractBody
          > gray: Remove, InsertInto, SaveImageFile, LoadChanges, SaveChanges
          > gray: KeepInPlace, TakeBack, TakeBackLast, Search, MessagesClear
          > gray: ReplaceBody, MessagesCopy, MessagesCopyAll, ExtractUncompressed, GoBack
          > gray: GoForward, SelectReferencedItem, HexView, GoToBase, BodyHexView
          > gray: UncompressedHexView, ViewPicture, GoToAddress, BruteForce, GenerateReport
          > gray: ExportTree, ExportDiscoveredGuids, ExportDiscoveredKeys, CopyItemName, ExpandItemRecursively
          > gray: CollapseItemRecursively, ClearRecentlyOpenedFilesList, Hashes
        tell dialog
          > dialog: none
        '''),
    'all actions while a file is selected': (files_of_volume, '''
        open image.bin
        select 0.0.0
        sweep
          > gray: SaveImageFile, SaveChanges, TakeBack, TakeBackLast, MessagesClear
          > gray: MessagesCopy, MessagesCopyAll, ExtractUncompressed, GoBack, GoForward
          > gray: SelectReferencedItem, UncompressedHexView, ViewPicture, GoToAddress, ExportDiscoveredGuids
          > gray: ExportDiscoveredKeys
        tell dialog
          > dialog: none
        '''),
    'all keys while a file is selected': (files_of_volume, '''
        open image.bin
        select 0.0.0
        sweep keys
          > gray: SaveImageFile, SaveChanges, TakeBack, TakeBackLast, MessagesClear
          > gray: MessagesCopy, MessagesCopyAll, ExtractUncompressed, GoBack, GoForward
          > gray: SelectReferencedItem, UncompressedHexView, ViewPicture, GoToAddress, ExportDiscoveredGuids
          > gray: ExportDiscoveredKeys
        tell dialog
          > dialog: none
        '''),
    'all actions while a section is selected': (files_of_volume, '''
        open image.bin
        select 0.0.0.0
        sweep
          > gray: InsertInto, SaveImageFile, SaveChanges, TakeBack, TakeBackLast
          > gray: MessagesClear, MessagesCopy, MessagesCopyAll, ExtractUncompressed, GoBack
          > gray: GoForward, SelectReferencedItem, UncompressedHexView, ViewPicture, GoToAddress
          > gray: ExportDiscoveredGuids, ExportDiscoveredKeys, ExpandItemRecursively, CollapseItemRecursively
        tell dialog
          > dialog: none
        '''),
    'all keys while a section is selected': (files_of_volume, '''
        open image.bin
        select 0.0.0.0
        sweep keys
          > gray: InsertInto, SaveImageFile, SaveChanges, TakeBack, TakeBackLast
          > gray: MessagesClear, MessagesCopy, MessagesCopyAll, ExtractUncompressed, GoBack
          > gray: GoForward, SelectReferencedItem, UncompressedHexView, ViewPicture, GoToAddress
          > gray: ExportDiscoveredGuids, ExportDiscoveredKeys, ExpandItemRecursively, CollapseItemRecursively
        tell dialog
          > dialog: none
        '''),
    'all actions while the image is selected': (files_of_volume, '''
        open image.bin
        select 0
        sweep
          > gray: InsertAfter, InsertBefore, Replace, Remove, InsertInto
          > gray: SaveImageFile, SaveChanges, KeepInPlace, TakeBack, TakeBackLast
          > gray: MessagesClear, ReplaceBody, MessagesCopy, MessagesCopyAll, ExtractUncompressed
          > gray: GoBack, GoForward, SelectReferencedItem, UncompressedHexView, ViewPicture
          > gray: GoToAddress, ExportDiscoveredGuids, ExportDiscoveredKeys
        tell dialog
          > dialog: none
        '''),
    'all keys while the image is selected': (files_of_volume, '''
        open image.bin
        select 0
        sweep keys
          > gray: InsertAfter, InsertBefore, Replace, Remove, InsertInto
          > gray: SaveImageFile, SaveChanges, KeepInPlace, TakeBack, TakeBackLast
          > gray: MessagesClear, ReplaceBody, MessagesCopy, MessagesCopyAll, ExtractUncompressed
          > gray: GoBack, GoForward, SelectReferencedItem, UncompressedHexView, ViewPicture
          > gray: GoToAddress, ExportDiscoveredGuids, ExportDiscoveredKeys
        tell dialog
          > dialog: none
        '''),
    'all actions while something is marked': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionRemove
        settle
        sweep
          > gray: MessagesClear, MessagesCopy, MessagesCopyAll, ExtractUncompressed, GoBack
          > gray: GoForward, SelectReferencedItem, UncompressedHexView, ViewPicture, GoToAddress
          > gray: ExportDiscoveredGuids, ExportDiscoveredKeys
          > sweep: actionTakeBackLast became gray
        tell dialog
          > dialog: none
        '''),
    'all keys while something is marked': (files_of_volume, '''
        open image.bin
        select 0.0.0
        do actionRemove
        settle
        sweep keys
          > gray: MessagesClear, MessagesCopy, MessagesCopyAll, ExtractUncompressed, GoBack
          > gray: GoForward, SelectReferencedItem, UncompressedHexView, ViewPicture, GoToAddress
          > gray: ExportDiscoveredGuids, ExportDiscoveredKeys
          > sweep: actionTakeBackLast became gray
        tell dialog
          > dialog: none
        '''),
    'all actions after a brute-force search': (files_of_volume, '''
        open image.bin
        do actionBruteForce
        select 0.0.0
        sweep
          > gray: InsertAfter, InsertBefore, Replace, Remove, InsertInto
          > gray: SaveImageFile, LoadChanges, SaveChanges, KeepInPlace, TakeBack
          > gray: TakeBackLast, MessagesClear, ReplaceBody, MessagesCopy, MessagesCopyAll
          > gray: ExtractUncompressed, GoBack, GoForward, SelectReferencedItem, UncompressedHexView
          > gray: ViewPicture, GoToAddress, BruteForce, ExportDiscoveredGuids, ExportDiscoveredKeys
        tell dialog
          > dialog: none
        '''),
    'all keys after a brute-force search': (files_of_volume, '''
        open image.bin
        do actionBruteForce
        select 0.0.0
        sweep keys
          > gray: InsertAfter, InsertBefore, Replace, Remove, InsertInto
          > gray: SaveImageFile, LoadChanges, SaveChanges, KeepInPlace, TakeBack
          > gray: TakeBackLast, MessagesClear, ReplaceBody, MessagesCopy, MessagesCopyAll
          > gray: ExtractUncompressed, GoBack, GoForward, SelectReferencedItem, UncompressedHexView
          > gray: ViewPicture, GoToAddress, BruteForce, ExportDiscoveredGuids, ExportDiscoveredKeys
        tell dialog
          > dialog: none
        '''),
}


def screen_file(out, size):
    """Writes the file that gives Qt's offscreen platform a screen of this size, such as 1366x768"""
    m = re.fullmatch(r'([1-9][0-9]*)x([1-9][0-9]*)', size)
    if not m:
        sys.exit('--screen takes a size such as 1366x768, not ' + size)
    path = os.path.join(out, 'screen.json')
    with open(path, 'w') as f:
        json.dump({'screens': [{'name': size, 'x': 0, 'y': 0, 'width': int(m[1]), 'height': int(m[2]),
                                'logicalDpi': 96, 'logicalBaseDpi': 96, 'dpr': 1}]}, f)
    return path


SCREEN = '1920x1080'  # Without a size it is a small one, which a dialog or the window can fill


def run_scenario(probe, tools, name, out, timeout):
    """Runs one scenario in an empty folder of its own, and returns what is wrong, and what the probe printed.
    The tools are the console programs that steps run, by the names of the variables that say where they are"""
    folder = os.path.join(out, name.replace(' ', '-'))
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    make_files, text = SCENARIOS[name]
    for file_name, data in make_files().items():
        os.makedirs(os.path.dirname(os.path.join(folder, file_name)), exist_ok=True)
        with open(os.path.join(folder, file_name), 'wb') as f:
            f.write(data)
    steps = parse(text)
    with open(os.path.join(folder, 'steps.txt'), 'w') as f:
        f.write(steps_file(steps))
    platform = 'offscreen:configfile=' + screen_file(folder, SCREEN)
    env = dict(os.environ, QT_QPA_PLATFORM=platform, **tools)
    try:
        r = subprocess.run([probe, folder, '--steps', 'steps.txt'], cwd=folder, env=env, capture_output=True,
                           text=True, errors='replace', timeout=timeout)
        output, code = r.stderr, r.returncode
    except subprocess.TimeoutExpired as e:
        output, code = (e.stderr or b'').decode('utf-8', 'replace'), None
    with open(os.path.join(folder, 'output.txt'), 'w') as f:
        f.write(output)
    return findings(steps, output, code), output


def check(probe, tools, names, out, jobs, timeout):
    """Yields the name of each scenario with what is wrong in it, and what the probe printed. The clipboard of
    Windows is one for all programs, so the scenarios run one after another there"""
    jobs = 1 if os.name == 'nt' else jobs
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        runs = [(name, pool.submit(run_scenario, probe, tools, name, out, timeout)) for name in names]
        for name, future in runs:
            yield (name,) + future.result()
