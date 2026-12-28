#!/usr/bin/env python3
"""Firmware samples for the UEFITool corpus: unpacking, candidates, checks and adding to the corpus.

Run with python3 -I. UEFITOOL_CORPUS, UEFITOOL_BUILDS and UEFITOOL_CORPUS_TOOLS (BIOSUtilities/ and its venv/)
override the folders below; unpack.py and curate.py are next to this script. A sample directory is
ROOT/<source>-<number>-<label>/ with the downloads in dl/; unpacking writes x/ (innoextract, BIOSUtilities,
7zz, unar, and decoders of ThinkPad .FL1 and Dell $RBU images, HP signed BIOS packages, Surface capsules and
flash images behind controller firmware) and bu2/ (BIOSUtilities over what x/ holds).
  stage SOURCE... FOLDER               copy downloaded files into FOLDER/dl, and folders as stored zips,
                                       since unpack skips folders in dl/
  unpack ROOT...                       unpack every sample directory that has dl/ and no x/ yet
  collect ROOT... --out LIST [--exclude LIST...]   images not yet in the corpus, one path per line
  check LIST                           parse each with the plain, sanitizer and Qt builds of the harness;
                                       marks files the parser finds no firmware in and text files, which
                                       curate leaves out, lists leaked-key messages
                                       and the formats whose support waits for a real image (WANTED)
  pick LIST [--again]                  copy into the corpus downloads as <source>-<number>-<label>-<file>; a file
                                       that was excluded is named with the reason, and --again brings it back
  tag TAG DESCRIPTION                  add a source tag to the corpus's meta/projects.json
  curate                               rebuild the corpus images, keep every old name, record new baselines
  rehint                               recompute the hints in every manifest after a change of unpack.py's
                                       HINTS (curate rebuilds only the projects manifest); then run curate
"""
import argparse, collections, gzip, hashlib, json, lzma, os, re, shutil, struct, subprocess, sys, time, uuid
import zipfile
from concurrent.futures import ThreadPoolExecutor

HOME = os.path.expanduser('~')
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
CORPUS = os.environ.get('UEFITOOL_CORPUS', os.path.join(HOME, 'UEFITool-corpus'))
BUILDS = os.environ.get('UEFITOOL_BUILDS', os.path.join(HOME, 'UEFITool-builds'))
SCRIPTS = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.environ.get('UEFITOOL_CORPUS_TOOLS', os.path.join(HOME, 'UEFITool-corpus-tools'))
BU_DIR = os.path.join(TOOLS, 'BIOSUtilities')
BU_PYTHON = os.path.join(TOOLS, 'venv', 'bin', 'python')
HARNESS = os.path.join(REPO, '.claude', 'skills', 'uefitool-harness', 'scripts', 'harness.py')
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(HARNESS))
import snapread  # noqa: E402  (the harness skill's snapshot reader)
sys.path.insert(0, SCRIPTS)
import surface_capsule  # noqa: E402
import unpack  # noqa: E402
ARCHIVES = ('.zip', '.rar', '.7z', '.gz', '.tgz', '.tar', '.cab', '.bz2', '.xz')
# Formats whose support waits for a first real image (AGENTS.md, real samples first), found by what the
# parser writes about them today; check names each one an image holds, so the find reaches the user
WANTED = (('Boot Guard manifest signed with ECDSA', r'Unsupported type: scheme 0018h'),
          ('Boot Guard manifest signed with SM2', r'Unsupported type: scheme 001Bh'))
PICTURES = ('.png', '.jpg', '.jpeg', '.gif', '.bmp', '.webp', '.svg')
NOT_IMAGES = ('.txt', '.xml', '.pdf', '.htm', '.html', '.json', '.inf', '.cat', '.ini', '.log', '.md', '.sig',
              '.dll', '.sys', '.exe', '.efi', '.py', '.sh', '.bat', '.cmd', '.nsh', '.jcat', '.wav', '.mp3'
              ) + ARCHIVES + PICTURES
# Archive formats 7zz unpacks, by their first bytes: downloads are often saved without an extension
ARCHIVE_MAGIC = ((b'PK\x03\x04', 'zip'), (b'Rar!\x1a\x07', 'rar'), (b'7z\xbc\xaf\x27\x1c', '7z'),
                 (b'\x1f\x8b', 'gzip'), (b'MSCF', 'cab'), (b'BZh', 'bzip2'), (b'\xfd7zXZ\x00', 'xz'))
PICTURE_MAGIC = (b'\x89PNG', b'\xff\xd8\xff', b'GIF8')
TAR_MAGIC = (0x101, b'ustar')  # in the first header block, not at the start
FL1_HEADER = 0x52  # the Phoenix BCPVPD header before the packed image of a ThinkPad .FL1 file
RBUT_HEADER = 0x54  # the Dell $RBUT header before the LZMA stream in a PowerEdge BIOS capsule
RBUT_RECORD = b'Append:'  # the start of a record's name, of 16 bytes, behind the first flash image
RBUT_RECORD_HEADER = 0x14  # the name and the size of the whole record
RBUT_RECORD_END = 0xC  # padding and a checksum behind the data of a record
RBUT_CHECKSUM = 8  # between the first flash image and the first record
HP_PREAMBLE = 0x200  # the part count and zeros before the first part of an HP signed BIOS package
HP_PART_HEADER = 0x120  # a part's type GUID, sizes, version and RSA signature in an HP package
NESTING = 8  # levels of archives inside archives that unpack opens
# Collect keeps files of flash image sizes. A descriptor maps up to 128 MB over two chips, and capsule headers and
# programmer dumps add bytes beyond that; a larger file is a disk image or a package, not flash
MIN_IMAGE = 0x10000
MAX_IMAGE = 0x10000000
DESCRIPTOR = b'\x5a\xa5\xf0\x0f'
MISSING = set()


def read_json(path):
    with open(path) as f:
        return json.load(f)


def write_json(path, value):
    os.makedirs(os.path.dirname(path) or '.', exist_ok=True)
    with open(path, 'w') as f:
        json.dump(value, f, indent=1)


def read_list(path):
    """A list file: one path per line, since paths can contain spaces"""
    with open(path) as f:
        return [p for p in f.read().split('\n') if p]


def write_list(path, items):
    with open(path, 'w') as f:
        f.write(''.join(i + '\n' for i in items))


def run(cmd, cwd=None, timeout=1800):
    """The finished process, or None when it timed out or its program isn't installed (said once)"""
    try:
        return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, errors='replace', timeout=timeout,
                              stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        return None
    except FileNotFoundError:
        if cmd[0] not in MISSING:
            MISSING.add(cmd[0])
            print('not installed, skipped: ' + cmd[0], file=sys.stderr)
        return None


def cmd_stage(a):
    """Copies downloads into FOLDER/dl: files as they are, folders as zips with stored entries, which unpack
    opens like any archive"""
    dl = os.path.join(a.folder, 'dl')
    os.makedirs(dl, exist_ok=True)
    for source in a.sources:
        name = os.path.basename(os.path.normpath(source))
        if os.path.isdir(source):
            target = os.path.join(dl, name + '.zip')
            with zipfile.ZipFile(target, 'w', zipfile.ZIP_STORED) as z:
                for d, dirs, files in os.walk(source):
                    dirs.sort()
                    for f in sorted(files):
                        path = os.path.join(d, f)
                        z.write(path, os.path.relpath(path, os.path.dirname(os.path.normpath(source))))
        else:
            target = os.path.join(dl, name)
            shutil.copy2(source, target)
        print('staged ' + target)


def cmd_tag(a):
    """Adds a source tag; it names where picked images came from, and starts their sample folders"""
    if not re.match(r'^[a-z]+$', a.tag):
        sys.exit('a tag is lowercase letters only: ' + a.tag)
    path = os.path.join(CORPUS, 'meta', 'projects.json')
    projects = read_json(path) if os.path.exists(path) else {}
    if projects.get(a.tag, a.description) != a.description:
        sys.exit('%s is already the tag of "%s"' % (a.tag, projects[a.tag]))
    projects[a.tag] = a.description
    write_json(path, dict(sorted(projects.items())))
    print('%s: %s' % (a.tag, a.description))


def biosutilities(source, out):
    os.makedirs(out, exist_ok=True)  # BIOSUtilities writes somewhere else when -o does not exist yet
    if not os.path.isdir(BU_DIR):
        run([BU_PYTHON])  # says once that it is missing
        return
    run([BU_PYTHON, os.path.join(BU_DIR, 'main.py'), '-e', '-o', out, source], cwd=BU_DIR)


def sevenzip(source, out):
    os.makedirs(out, exist_ok=True)
    run(['7zz', 'x', '-y', '-bso0', '-bsp0', '-o' + out, source])


def unar(source, out):
    os.makedirs(out, exist_ok=True)
    run(['unar', '-q', '-f', '-D', '-o', out, source])


def extract(source, out):
    # Homebrew's 7zz lists RAR archives but has no decoder for them: it says "Unsupported Method" and leaves an
    # empty file per entry, so RAR goes to unar
    (unar if archive_kind(source) == 'rar' else sevenzip)(source, out)


def head(path, size=8):
    with open(path, 'rb') as f:
        return f.read(size)


def archive_kind(path):
    """The archive format of a file by its name or, when the name says nothing, its first bytes"""
    low = path.lower()
    for ext in ARCHIVES:
        if low.endswith(ext):
            return ext[1:]
    start = head(path, TAR_MAGIC[0] + len(TAR_MAGIC[1]))
    kind = next((kind for magic, kind in ARCHIVE_MAGIC if start.startswith(magic)), None)
    return kind or ('tar' if start[TAR_MAGIC[0]:] == TAR_MAGIC[1] else None)


def is_picture(path):
    return path.lower().endswith(PICTURES) or head(path).startswith(PICTURE_MAGIC)


def lzss(data, pos=0):
    """Okumura's LZSS: a 4 KB ring, flag bits of 1 for a literal byte, otherwise two bytes of a 12-bit ring
    position and a 4-bit length less 3"""
    ring, r, out, flags = bytearray(4096), 4096 - 18, bytearray(), 0
    while True:
        flags >>= 1
        if not flags & 0x100:
            if pos >= len(data):
                break
            flags, pos = data[pos] | 0xff00, pos + 1
        if flags & 1:
            if pos >= len(data):
                break
            at, length, pos = None, 1, pos + 1
        else:
            if pos + 1 >= len(data):
                break
            at, length, pos = data[pos] | (data[pos + 1] & 0xf0) << 4, (data[pos + 1] & 0x0f) + 3, pos + 2
        for k in range(length):
            c = data[pos - 1] if at is None else ring[(at + k) & 0xfff]
            out.append(c)
            ring[r], r = c, (r + 1) & 0xfff
    return out


def descriptor_regions(image):
    """[(base, end)] of the first five regions of an Intel descriptor image (descriptor, BIOS, ME, GbE, PDR), with
    None for an unused one, or None; the signature is at 0 before the 5 series chipsets and at 10h after"""
    at = 0 if image[:4] == DESCRIPTOR else 0x10 if image[0x10:0x14] == DESCRIPTOR else None
    if at is None or len(image) < at + 8:
        return None
    frba = (image[at + 6] << 4)
    if frba + 4 * 5 > len(image):
        return None
    regions = []
    for i in range(5):
        reg = int.from_bytes(image[frba + 4 * i:frba + 4 * i + 4], 'little')
        base, limit = (reg & 0x7fff) << 12, ((reg >> 16) & 0x7fff) << 12 | 0xfff
        regions.append((base, limit + 1) if base <= limit else None)
    return regions


def descriptor_end(image):
    """Where the last region of an Intel descriptor image ends, or None"""
    regions = descriptor_regions(image)
    return max([end for _, end in filter(None, regions)], default=0) if regions else None


def thinkpad_fl1(path, out):
    # Older ThinkPad BIOS updates ($01xxxxx.FL1): a Phoenix BCPVPD header, the whole flash image
    # packed with LZSS, then the flash tool's settings, packed too; the image ends with its last region
    with open(path, 'rb') as f:
        data = f.read()
    image = lzss(data, FL1_HEADER)
    end = descriptor_end(image)
    if not end or end > len(image):
        print('%s: no whole Intel image after the BCPVPD header, skipped' % path, file=sys.stderr)
        return
    bios_id = re.search(rb'[0-9A-Z]{4}[0-9]{2}WW', data[:FL1_HEADER])
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, (bios_id.group().decode() if bios_id else os.path.basename(path)) + '.bin'),
              'wb') as f:
        f.write(image[:end])


def dell_flash_images(blob, header):
    """The flash images in the data of a Dell update for a machine without an Intel descriptor. The first is behind
    the header, and each other one is a record of its own"""
    first = blob.find(RBUT_RECORD, header)
    while first >= 0 and (first - RBUT_CHECKSUM - header) % MIN_IMAGE:
        first = blob.find(RBUT_RECORD, first + 1)
    if first < 0:
        return []
    images, pos = [blob[header:first - RBUT_CHECKSUM]], first
    while blob.startswith(RBUT_RECORD, pos) and pos + RBUT_RECORD_HEADER + RBUT_RECORD_END <= len(blob):
        name, size = struct.unpack_from('<16sI', blob, pos)
        if size < RBUT_RECORD_HEADER + RBUT_RECORD_END or pos + size > len(blob):
            break
        if name.startswith(b'Append:BlobRBio'):
            images.append(blob[pos + RBUT_RECORD_HEADER:pos + size - RBUT_RECORD_END])
        pos += size
    return images


def dell_rbut(path, out):
    # Dell PowerEdge BIOS capsules: the FMP capsule's image is a header and an LZMA stream, which unpacks to the
    # header again and the flash images one after another, the later ones after a short record naming them. The
    # header begins with $RBU, and the byte behind that is its size
    with open(path, 'rb') as f:
        data = f.read()
    at = data.find(b'$RBU')
    header = data[at + 4]
    try:
        blob = lzma.LZMADecompressor(lzma.FORMAT_ALONE).decompress(data[at + header:])
    except lzma.LZMAError as e:
        print('%s: no LZMA stream after the $RBU header (%s), skipped' % (path, e), file=sys.stderr)
        return
    pos, images = 0, []
    while True:
        sig = blob.find(DESCRIPTOR, pos + 0x10)
        if sig < 0:
            break
        start, end = sig - 0x10, descriptor_end(blob[sig - 0x10:sig + 0x1000])
        if not end:
            pos = sig + 1 - 0x10
            continue
        if start + end > len(blob):
            # Regions past the data are on a second chip the capsule doesn't hold; chips are a power of 2 in size
            end = 1 << ((len(blob) - start).bit_length() - 1)
        images.append(blob[start:start + end])
        pos = start + end
    images = images or dell_flash_images(blob, header)
    if not images:
        print('%s: no flash image in the $RBU data, skipped' % path, file=sys.stderr)
        return
    os.makedirs(out, exist_ok=True)
    for count, image in enumerate(images, 1):
        name = '%s-%d.bin' % (os.path.splitext(os.path.basename(path))[0], count)
        with open(os.path.join(out, name), 'wb') as f:
            f.write(image)


def flash_behind_firmware(path):
    """(offset, size) of a whole Intel flash image behind the controller firmware at the start of a BIOS update
    file, or None. A descriptor closer to the start is behind a capsule's header, which UEFITool opens itself"""
    start, size = head(path, 0x101000), os.path.getsize(path)
    if descriptor_regions(start):
        return None
    for at in range(0x10000, 0x100001, 0x1000):
        descriptor = start[at:at + 0x1000]
        regions = descriptor_regions(descriptor)
        if regions and regions[0] and regions[0][0] == 0 and regions[1] and regions[1][0] != 0:
            end = descriptor_end(descriptor)
            if at + end <= size:
                return at, end
    return None


def cut_flash(path, out):
    at, size = flash_behind_firmware(path)
    with open(path, 'rb') as f:
        f.seek(at)
        data = f.read(size)
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, os.path.splitext(os.path.basename(path))[0] + '-flash.bin'), 'wb') as f:
        f.write(data)


def is_surface_capsule(path):
    # Every FMP capsule starts alike, and only Microsoft's holds its data behind an "MSS1" header
    start = head(path, 0x10000)
    return start[:16] == surface_capsule.FMP and b'MSS1' in start


def unpack_surface_capsule(path, out):
    with open(path, 'rb') as f:
        data = f.read()
    try:
        found = surface_capsule.unpack(data)
    except (ValueError, IndexError, struct.error) as e:
        print('%s: the parts of the Surface capsule have no places (%s), skipped' % (path, e), file=sys.stderr)
        return
    if found:
        os.makedirs(out, exist_ok=True)
        stem = os.path.splitext(os.path.basename(path))[0]
        with open(os.path.join(out, '%s-%s' % (stem, found[0])), 'wb') as f:
            f.write(found[1])


def carries_archive(path):
    # Programs with an archive after their code, such as Intel's ME firmware update tool with the firmware in a 7z
    # archive: 7zz lists such a file as the archive, and a plain program as PE
    if head(path, 2) != b'MZ':
        return False
    listing = run(['7zz', 'l', '-slt', path])
    types = re.findall(r'^Type = (\S+)', listing.stdout, re.M) if listing else []
    return bool(types) and types[0] != 'PE'


def is_hp_package(path):
    # HP signed BIOS packages: a part count of 1 to FFh, zeros up to 200h, and the first part's header length
    data = head(path, HP_PREAMBLE + 0x18)
    if len(data) < HP_PREAMBLE + 0x18:
        return False
    count = struct.unpack_from('<I', data)[0]
    header_length, zero = struct.unpack_from('<II', data, HP_PREAMBLE + 0x10)
    return 0 < count < 0x100 and not data[4:HP_PREAMBLE].strip(b'\0') and header_length == HP_PART_HEADER \
        and zero == 0


def hp_package_parts(data):
    # The parts follow the preamble back to back up to the end of the file, each a 120h header (type GUID,
    # header length, 0, part size with the header, version, 256-byte signature) and its payload. None when the
    # sizes don't add up to the file, as in a broken download
    count, offset, parts = struct.unpack_from('<I', data)[0], HP_PREAMBLE, []
    for _ in range(count):
        if offset + HP_PART_HEADER > len(data):
            return None
        header_length, zero, size = struct.unpack_from('<III', data, offset + 0x10)
        if header_length != HP_PART_HEADER or zero or size < HP_PART_HEADER or offset + size > len(data):
            return None
        guid = str(uuid.UUID(bytes_le=bytes(data[offset:offset + 16]))).upper()
        parts.append((guid, data[offset + HP_PART_HEADER:offset + size]))
        offset += size
    return parts if offset == len(data) else None


def hp_package(path, out):
    # Part 0 is the BIOS: the BIOS region of an Intel image, or a whole AMD image. Intel packages carry the ME
    # region and the GbE NVM as parts of their own, and no descriptor, so no whole Intel image can be made
    with open(path, 'rb') as f:
        data = f.read()
    parts = hp_package_parts(data)
    if parts is None:
        print("%s: the part sizes of the HP package don't add up to the file, skipped" % path, file=sys.stderr)
        return
    # Each part keeps the package's name, which holds the platform code and the release (T96_01250000)
    os.makedirs(out, exist_ok=True)
    stem = os.path.splitext(os.path.basename(path))[0]
    for i, (guid, payload) in enumerate(parts):
        with open(os.path.join(out, '%s-part%02d-%s.bin' % (stem, i, guid)), 'wb') as f:
            f.write(payload)


def cmd_unpack(a):
    for root in a.roots:
        for sample in sorted(os.listdir(root)):
            dl, x = os.path.join(root, sample, 'dl'), os.path.join(root, sample, 'x')
            if not os.path.isdir(dl) or (os.path.isdir(x) and os.listdir(x)):
                continue
            os.makedirs(x, exist_ok=True)
            for name in sorted(os.listdir(dl)):
                path, low = os.path.join(dl, name), name.lower()
                if os.path.isdir(path) and not os.path.islink(path):
                    # Download tools leave folders of their own here (megadl's Tools/); a download saved as
                    # a folder would be lost without a word
                    print('skipped folder %s: if it is a download, stage it as a zip (samples.py stage)' % path,
                          file=sys.stderr)
                    continue
                if not os.path.isfile(path) or os.path.islink(path):
                    continue
                if low.endswith('.exe') or low.endswith('_decompress'):
                    # Vendor installers and packages: try every unpacker, each into a directory of its own;
                    # unar opens the RAR self-extractors 7zz can't
                    run(['innoextract', '-s', '-e', '-d', os.path.join(x, 'inno'), path])
                    biosutilities(path, os.path.join(x, 'bu'))
                    sevenzip(path, os.path.join(x, '7z'))
                    unar(path, os.path.join(x, 'unar'))
                elif archive_kind(path):
                    extract(path, os.path.join(x, name + '.x'))
                elif head(path, 2) == b'#!':
                    # Shell scripts with an archive appended, such as Dell's Linux update packages (.BIN): 7zz
                    # finds the archive after the script
                    sevenzip(path, os.path.join(x, name + '.x'))
                else:
                    os.link(path, os.path.join(x, name))
            # Archives and packed images inside others: each round unpacks one level deeper
            tried = set()
            for _ in range(NESTING):
                todo = [os.path.join(d, f) for d, _, files in sorted(os.walk(x)) for f in sorted(files)]
                todo = [p for p in todo
                        if p not in tried and not os.path.islink(p) and not os.path.exists(p + '.x')]
                tried.update(todo)
                found = 0
                for p in todo:
                    unpacker = (extract if archive_kind(p) else thinkpad_fl1 if head(p, 6) == b'BCPVPD'
                                else dell_rbut if b'$RBU' in head(p, 0x100)
                                else hp_package if is_hp_package(p)
                                else unpack_surface_capsule if is_surface_capsule(p)
                                else cut_flash if flash_behind_firmware(p)
                                else sevenzip if carries_archive(p) else None)
                    if unpacker:
                        unpacker(p, p + '.x')
                        found += 1
                if not found:
                    break
            biosutilities(x, os.path.join(root, sample, 'bu2'))
            count = sum(len(f) for sub in ('x', 'bu2') for _, _, f in os.walk(os.path.join(root, sample, sub)))
            print('%-40s %5d files' % (sample[:40], count), flush=True)


def sha256(path):
    with open(path, 'rb') as f:
        return hashlib.sha256(f.read()).hexdigest()


def corpus_images():
    """The records of the images in the corpus, none for one that nothing was added to yet"""
    path = os.path.join(CORPUS, 'corpus.json')
    return read_json(path) if os.path.exists(path) else []


def cmd_collect(a):
    known = {c['sha256'] for c in corpus_images()}
    for lst in a.exclude:
        known |= {sha256(p) for p in read_list(lst) if os.path.exists(p)}
    out, seen = [], set()
    for root in a.roots:
        for sample in sorted(os.listdir(root)):
            for sub in ('x', 'bu2'):
                for d, dirs, files in os.walk(os.path.join(root, sample, sub)):
                    dirs.sort()  # the same order every run, so the first of two copies is always kept
                    for f in sorted(files):
                        p = os.path.join(d, f)
                        if f.lower().endswith(NOT_IMAGES) or os.path.islink(p) or is_picture(p) or archive_kind(p):
                            continue
                        if not MIN_IMAGE <= os.path.getsize(p) <= MAX_IMAGE:
                            continue
                        with open(p, 'rb') as fh:
                            data = fh.read()
                        h = hashlib.sha256(data).hexdigest()
                        if data[:2] == b'MZ' or h in known or h in seen:
                            continue
                        seen.add(h)
                        out.append(p)
    write_list(a.out, out)
    print(len(out), 'candidates')


def timed(cmd):
    t = time.time()
    r = run(cmd, timeout=900)
    return r, time.time() - t


def check_one(path):
    res = {}
    r, res['time'] = timed([os.path.join(BUILDS, 'plain', 'uefitool_treecheck'), path])
    m = re.search(r'parse=(\d+) violations=(\d+)', r.stdout if r else '')
    res['parse'], res['viol'] = (m.group(1), int(m.group(2))) if m else ('timeout' if r is None else 'crash', -1)
    r, _ = timed([os.path.join(BUILDS, 'san', 'uefitool_treecheck'), path])
    errors = [l.strip() for l in (r.stderr if r else '').splitlines() if 'ERROR' in l or 'runtime error' in l]
    res['asan'] = 'timeout' if r is None else ('ok' if r.returncode == 0 and not errors else (errors or ['rc'])[0])
    r, _ = timed([os.path.join(BUILDS, 'qt', 'uefitool_modeltest'), path])
    m = re.search(r'failures=(\d+)', r.stdout if r else '')
    res['qt'] = int(m.group(1)) if m else -1
    r, _ = timed([os.path.join(BUILDS, 'plain', 'uefitool_snapshot'), path])
    m = re.search(r'^\[0\] ([^|\n]+)', r.stdout if r else '', re.M)
    res['root'] = m.group(1).strip() if m else '-'
    res['nofw'], res['messages'], res['leaked'] = snapshot_facts(r.stdout if r else '')
    res['wanted'] = wanted_formats(r.stdout if r else '')
    res['text'] = unpack.is_text(path)
    return path, res


def snapshot_facts(text):
    """(no firmware found, message count, leaked-key messages) of a snapshot. A file with nothing but its root,
    padding and free space parses fine, yet holds no firmware the parser knows, such as a second SPI chip's
    dump."""
    items = snapread.parse(text)
    messages = [m for i in items for m in i['messages']]
    nofw = not any(i['type'] not in ('Image', 'Padding', 'Free space') for i in items)
    return nofw, len(messages), sorted(set(m for m in messages if 'leaked' in m))


def wanted_formats(text):
    """The WANTED formats a snapshot shows, by name."""
    return sorted(name for name, pattern in WANTED if re.search(pattern, text))


def cmd_check(a):
    paths = read_list(a.list)
    bad = 0
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
    os.environ.update(env)
    nofw = wanted = texts = 0
    with ThreadPoolExecutor(a.jobs) as pool:
        for path, r in pool.map(check_one, paths):
            failed = r['viol'] != 0 or r['asan'] != 'ok' or r['qt'] != 0 or r['time'] > 30
            bad += failed
            nofw += r['nofw'] and not failed
            texts += r['text']
            state = 'BAD ' if failed else 'NOFW' if r['nofw'] else 'TEXT' if r['text'] else 'ok  '
            print('%s parse=%s viol=%d asan=%s qt=%d time=%.1f msgs=%d root=%-14s %s' % (
                state, r['parse'], r['viol'], r['asan'][:60],
                r['qt'], r['time'], r['messages'], r['root'][:14], path), flush=True)
            for message in r['leaked']:
                print('     ' + message[:200])
            for name in r['wanted']:
                print('     wanted: ' + name)
            wanted += bool(r['wanted'])
    print('%d checked, %d bad, %d with no firmware found (not to be picked)' % (len(paths), bad, nofw))
    if texts:
        print('text files, such as hex records, which curate leaves out: %d' % texts)
    if wanted:
        print('%d with a format whose support waits for a real image: tell the user' % wanted)


def short_name(name, limit=110):
    # Cut a long name in its stem and keep the extension: unpack finds archives by name as well as by first bytes
    if len(name) <= limit:
        return name
    stem, ext = os.path.splitext(name)
    return stem[:limit - len(ext)] + ext if 0 < len(ext) <= 10 else name[:limit]


def sample_of(path, tags):
    """(sample folder, source tag, number) of a file: the first folder of its path named after a known source"""
    for part in path.split(os.sep):
        m = re.match(r'^([a-z]+)-(\d+)-', part)
        if m and m.group(1) in tags:
            return part, m.group(1), m.group(2)
    sys.exit('no folder of this path is named <source>-<number>-<label> after a source in meta/projects.json; add '
             'the source with samples.py tag, as names never change: ' + path)


def cmd_pick(a):
    """The sample directory name gives the source tag and the number, ROOT/<source>-<number>-<label>/... A file
    that exclude.json names is left out with its reason, or comes back with --again"""
    tags = read_json(os.path.join(CORPUS, 'meta', 'projects.json'))
    excluded_path = os.path.join(CORPUS, 'exclude.json')
    excluded = read_json(excluded_path) if os.path.exists(excluded_path) else {}
    paths = []
    for path in read_list(a.list):
        digest = sha256(path)
        if digest in excluded and not a.again:
            print('left out, %s: %s' % (excluded[digest], path))
            continue
        if head(path, 2) == b'MZ':
            print('left out, a Windows program: take the image out of it: ' + path)
            continue
        sample_of(path, tags)
        if excluded.pop(digest, None):
            write_json(excluded_path, excluded)
        paths.append((path, digest))
    dest = os.path.join(CORPUS, 'downloads', 'projects-picked')
    os.makedirs(dest, exist_ok=True)
    sources_path = os.path.join(CORPUS, 'meta', 'projects-picked-sources.json')
    sources = read_json(sources_path) if os.path.exists(sources_path) else []
    names = {n.lower() for n, _ in sources}  # Many disks take names that differ in case only for the same one
    # A list picked again, such as after a stop, would copy every file a second time under a hashed name
    copies = collections.defaultdict(list)
    for n, p in sources:
        copies[p].append(os.path.join(dest, n))
    for path, digest in paths:
        if any(os.path.exists(c) and sha256(c) == digest for c in copies[path]):
            print('already picked: ' + path)
            continue
        sample, tag, issue = sample_of(path, tags)
        # The sample folder's label goes into the name: unpackers name every output of a package alike
        prefix = re.sub(r'[^A-Za-z0-9._+-]+', '_', sample).strip('_')
        base = re.sub(r'[^A-Za-z0-9._+-]+', '_', os.path.basename(path)).strip('_')
        name = short_name('%s-%s' % (prefix, base))
        if name.lower() in names:
            name = short_name('%s-%s-%s-%s' % (tag, issue, sha256(path)[:8], base))
        shutil.copyfile(path, os.path.join(dest, name))
        names.add(name.lower())
        sources.append([name, path])
    write_json(sources_path, sources)
    print(len(sources), 'picked files in total')


def corpus_backends():
    """The backends the harness records the corpus set on"""
    import harness  # noqa: E402  (imported here: it reads its folders from the environment)
    return harness.SETS['corpus'][1]


def record_new(names, as_built=False):
    """Records the baselines of new images; a failure ends the command with the images left without them"""
    r = subprocess.run([sys.executable, '-I', HARNESS, 'record', '--set', 'corpus', '--backends',
                        ','.join(corpus_backends())] + ['--as-built'] * as_built + names)
    if r.returncode:
        sys.exit('record failed, so these images have no baselines yet: ' + ' '.join(names))


def newly_left_out(output, known):
    """The files that curate.py says it left out, but for those that were picked before this time"""
    found = re.findall(r'^left out: ((.*) \([^()]*\))$', output, re.M)
    return [line for line, path in found if path not in known]


def cmd_curate(a):
    # Stale builds would make record refuse after images/ changed, leaving the new images without baselines
    import harness  # noqa: E402
    harness.require_current(corpus_backends(), a.as_built)
    records = corpus_images()
    old = {c['name']: c['sha256'] for c in records}
    manifest = os.path.join(CORPUS, 'meta', 'manifest_projects.json')
    known = {e['path'] for e in read_json(manifest)['entries']} if os.path.exists(manifest) else set()
    r = run([sys.executable, '-I', os.path.join(SCRIPTS, 'unpack.py'), 'downloads/projects-picked',
             'extracted/projects-picked', 'meta/manifest_projects.json'], cwd=CORPUS, timeout=7200)
    if not r or r.returncode:
        sys.exit('unpack.py failed, so nothing was added:\n' + ((r.stdout + r.stderr).strip() if r else 'timeout'))
    print(r.stdout.strip().splitlines()[-1])
    images, backup = os.path.join(CORPUS, 'images'), os.path.join(CORPUS, 'images.bak')
    os.makedirs(images, exist_ok=True)
    os.rename(images, backup)
    manifests = sorted(os.path.join('meta', f) for f in os.listdir(os.path.join(CORPUS, 'meta'))
                       if f.startswith('manifest_') and f.endswith('.json'))
    r = run([sys.executable, '-I', os.path.join(SCRIPTS, 'curate.py'), CORPUS] + manifests, cwd=CORPUS)
    if not r or r.returncode:
        shutil.rmtree(images, ignore_errors=True)
        os.rename(backup, images)
        sys.exit('curate.py failed, images/ restored:\n' + ((r.stdout + r.stderr).strip() if r else 'timeout'))
    print(r.stdout.strip().splitlines()[-1])
    for line in newly_left_out(r.stdout, known):
        print('LEFT OUT: ' + line)
    new = {c['name']: c['sha256'] for c in corpus_images()}
    changed = [n for n in old if new.get(n) != old[n]]
    if changed:
        # An old image lost its name or file: put the old images and their list back, which the next curate
        # compares with, and stop
        shutil.rmtree(images)
        os.rename(backup, images)
        write_json(os.path.join(CORPUS, 'corpus.json'), records)
        sys.exit('old images renamed or changed, images/ and corpus.json restored: %s' % changed[:5])
    shutil.rmtree(backup)
    added = sorted(set(new) - set(old))
    print('%d images, %d new' % (len(new), len(added)))
    # Names never change once recorded, so read each new one, and the project it was given, now
    projects = {c['name']: c.get('project') for c in corpus_images()}
    for n in added:
        print('  %s  (%s)' % (n, projects.get(n) or 'no project'))
    if added:
        record_new(added, a.as_built)


def cmd_rehint(a):
    meta = os.path.join(CORPUS, 'meta')
    for name in sorted(f for f in os.listdir(meta) if f.startswith('manifest_') and f.endswith('.json')):
        manifest = read_json(os.path.join(meta, name))
        changed = 0
        for e in manifest['entries']:
            path = os.path.join(CORPUS, e['path'])  # an absolute path stays as it is
            if os.path.isfile(path) and e['size'] >= 1024:  # unpack.py gives smaller files no hints
                found = unpack.hints(path)
                if found != e['hints']:
                    e['hints'], changed = found, changed + 1
        if changed:
            write_json(os.path.join(meta, name), manifest)
        print('%-28s %5d entries, %4d changed' % (name, len(manifest['entries']), changed))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    s = sub.add_parser('stage'); s.add_argument('sources', nargs='+'); s.add_argument('folder')
    s = sub.add_parser('tag'); s.add_argument('tag'); s.add_argument('description')
    s = sub.add_parser('unpack'); s.add_argument('roots', nargs='+')
    s = sub.add_parser('collect'); s.add_argument('roots', nargs='+'); s.add_argument('--out', required=True)
    s.add_argument('--exclude', nargs='*', default=[])
    s = sub.add_parser('check'); s.add_argument('list'); s.add_argument('--jobs', type=int, default=4)
    s = sub.add_parser('pick'); s.add_argument('list'); s.add_argument('--again', action='store_true')
    s = sub.add_parser('curate')
    s.add_argument('--as-built', action='store_true', help='also with builds of other sources, such as copies')
    sub.add_parser('rehint')
    a = p.parse_args()
    globals()['cmd_' + a.cmd](a)


if __name__ == '__main__':
    main()
