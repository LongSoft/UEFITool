#!/usr/bin/env python3
"""Firmware samples for the UEFITool corpus: issue links, unpacking, candidates, checks and adding to the corpus.

Run with python3 -I. UEFITOOL_CORPUS, UEFITOOL_BUILDS and UEFITOOL_CORPUS_TOOLS (BIOSUtilities/ and its venv/)
override the folders below; unpack.py and curate.py are next to this script. A sample directory is
ROOT/<project>-<issue>-<label>/ with the downloads in dl/; unpacking writes x/ (innoextract, BIOSUtilities,
7zz, unar, and decoders of ThinkPad .FL1 and Dell $RBUT images) and bu2/ (BIOSUtilities over what x/ holds).
  issues OWNER/REPO OUT.json           dump the issues and pull requests of a repo with their comments, through
                                       gh's paginated REST API (read only)
  links ISSUES.json... [--wide]        download links in issue texts, one per line: <file> #<issue> <url>;
                                       --wide keeps every link that isn't a picture or a repo page
  discourse TOPIC_URL [--links]        attachments of a Discourse forum topic, every page, one per
                                       line: <host>-<topic> #<post> <url> <file name>; --links lists the
                                       links to other sites instead, with the link's and the post's text
  stage SOURCE... FOLDER               copy downloaded files into FOLDER/dl, and folders as stored zips,
                                       since unpack skips folders in dl/
  unpack ROOT...                       unpack every sample directory that has dl/ and no x/ yet
  collect ROOT... --out LIST [--exclude LIST...]   images not yet in the corpus, one path per line
  check LIST                           parse each with the plain, sanitizer and Qt builds of the harness;
                                       marks files the parser finds no firmware in, lists leaked-key messages
  pick LIST                            copy into the corpus downloads as <project>-<issue>-<file>
  tag TAG DESCRIPTION                  add a project tag to the corpus's meta/projects.json
  curate                               rebuild the corpus images, keep every old name, record new baselines
  rehint                               recompute the hints in every manifest after a change of unpack.py's
                                       HINTS (curate rebuilds only the projects manifest); then run curate
"""
import argparse, gzip, hashlib, html, json, lzma, os, re, shutil, subprocess, sys, time, zipfile
import urllib.parse, urllib.request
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
ARCHIVES = ('.zip', '.rar', '.7z', '.gz', '.tgz', '.tar', '.cab', '.bz2', '.xz')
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
NESTING = 8  # levels of archives inside archives that unpack opens
DESCRIPTOR = b'\x5a\xa5\xf0\x0f'
LINK_EXT = re.compile(r'\.(zip|rom|bin|cap|fd|cab|7z|rar|tar\.gz|tgz|tar|img|exe|hdr|scap|efi|upd|wph)(\?|$)',
                      re.I)
# Repo pages, mail footers and pictures; GitHub's user-attachments/assets links are always pictures
LINK_SKIP = re.compile(r'github\.com/[^/]+/[^/]+/(blob|tree|pull|commit|compare|actions|wiki|releases/tag)'
                       r'|/issues/\d+#|notifications/unsubscribe|user-attachments/assets/'
                       r'|\.(png|jpg|jpeg|gif|svg|webp|txt|log|md|py|html?)$', re.I)
URL = re.compile(r'https?://[^\s<>"\'`\]]+')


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


def json_values(text):
    """The JSON values of gh api --paginate output, which prints one array per page back to back"""
    decoder, pos, values = json.JSONDecoder(), 0, []
    while True:
        while pos < len(text) and text[pos].isspace():
            pos += 1
        if pos >= len(text):
            return values
        value, pos = decoder.raw_decode(text, pos)
        values.append(value)


def gh_pages(path):
    """Every item of a paginated REST listing; gh issue list fails on big repos (unexpected end of JSON)"""
    r = run(['gh', 'api', '--paginate', path], timeout=3600)
    if r is None or r.returncode:
        sys.exit('gh failed on %s: %s' % (path, r.stderr if r else 'timeout'))
    return [item for page in json_values(r.stdout) for item in page]


def issues_with_comments(issues, comments):
    """Issues (pull requests too, they carry attachments as well) with their comments, oldest first"""
    by_number = {}
    for c in comments:
        number = int(c['issue_url'].rstrip('/').rsplit('/', 1)[1])
        by_number.setdefault(number, []).append(dict(body=c.get('body') or '', created_at=c.get('created_at')))
    out = []
    for i in sorted(issues, key=lambda i: i['number']):
        out.append(dict(number=i['number'], title=i.get('title'), state=(i.get('state') or '').upper(),
                        body=i.get('body') or '', pull_request='pull_request' in i,
                        comments=sorted(by_number.get(i['number'], []), key=lambda c: c['created_at'] or '')))
    return out


def cmd_issues(a):
    issues = gh_pages('repos/%s/issues?state=all&per_page=100' % a.repo)
    comments = gh_pages('repos/%s/issues/comments?per_page=100' % a.repo)
    out = issues_with_comments(issues, comments)
    write_json(a.out, out)
    print('%d issues and pull requests, %d comments' % (len(out), len(comments)))


def urls(text):
    """URLs in issue text. A URL keeps the parentheses it holds (vendor file names like A320M(3.40).zip) and
    loses a closing one that ends a Markdown link, and trailing punctuation."""
    found = []
    for url in URL.findall(text):
        url = url.rstrip('.,;:!?')
        while url.endswith(')') and url.count(')') > url.count('('):
            url = url[:-1].rstrip('.,;:!?')
        found.append(url)
    return found


def issue_links(issue, wide=False):
    comments = '\n'.join(c.get('body') or '' for c in issue.get('comments', []))
    found = []
    for url in urls((issue.get('body') or '') + '\n' + comments):
        if LINK_SKIP.search(url):
            continue
        if wide or '/files/' in url or 'user-attachments/files' in url or LINK_EXT.search(url):
            found.append(url)
    return found


def cmd_links(a):
    out = set()
    for path in a.files:
        for issue in read_json(path):
            for url in issue_links(issue, a.wide):
                out.add((os.path.basename(path), issue['number'], url))
    for name, number, url in sorted(out):
        print('%s #%d %s' % (name, number, url))  # full URLs, never shortened: they are used to download
    print(len(out), 'links', file=sys.stderr)


def discourse_attachments(page, base):
    """(file name, post number, full URL) of the attachments in one page of a Discourse topic's JSON
    (/t/<id>.json?page=N): relative /uploads/short-url/ links in the posts' HTML"""
    found = []
    for post in page.get('post_stream', {}).get('posts', []):
        for href, name in re.findall(r'<a class="attachment" href="([^"]+)">([^<]+)</a>', post.get('cooked', '')):
            url = urllib.parse.urljoin(base, html.unescape(href))
            found.append((html.unescape(name), post['post_number'], url))
    return found


def discourse_links(page, base):
    """(URL, post number, link text, the post's text) of the links to other sites in one page of a Discourse
    topic's JSON; downloads behind cloud drive links are often gone, and the post says what each one held"""
    host = urllib.parse.urlparse(base).netloc
    found = []
    for post in page.get('post_stream', {}).get('posts', []):
        cooked = post.get('cooked', '')
        text = re.sub(r'\s+', ' ', html.unescape(re.sub(r'<[^>]+>', ' ', cooked))).strip()
        for attrs, label in re.findall(r'<a ([^>]*)>(.*?)</a>', cooked, re.S):
            href = re.search(r'href="(https?://[^"]+)"', attrs)
            if not href or 'class="attachment"' in attrs or 'class="mention' in attrs:
                continue
            url = html.unescape(href.group(1))
            if urllib.parse.urlparse(url).netloc == host or is_picture_url(url):
                continue
            label = re.sub(r'\s+', ' ', html.unescape(re.sub(r'<[^>]+>', '', label))).strip()
            found.append((url, post['post_number'], label, text))
    return found


def is_picture_url(url):
    return urllib.parse.urlparse(url).path.lower().endswith(PICTURES)


def fetch(url):
    # A generic client name: nothing that identifies who runs it
    request = urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'})
    with urllib.request.urlopen(request, timeout=60) as r:
        return r.read().decode('utf-8', errors='replace')


def cmd_discourse(a):
    m = re.match(r'(https?://([^/.]+)[^/]*)/t/(?:[^/]+/)?(\d+)', a.url)
    if not m:
        sys.exit('not a Discourse topic URL: ' + a.url)
    base, host, topic = m.groups()
    found, page, pages = [], 1, 1
    while page <= pages:
        data = json.loads(fetch('%s/t/%s.json?page=%d' % (base, topic, page)))
        pages = max(1, -(-data.get('posts_count', 0) // data.get('chunk_size', 20)))
        found += discourse_links(data, base) if a.links else discourse_attachments(data, base)
        page += 1
    if a.links:
        # A post's links can come in another order than the files it names, so keep one link per download
        # folder and read the post before naming the folder
        for url, post, label, text in found:
            print('%s-%s #%d %s %s | %s' % (host, topic, post, url, label[:60], text[:120]))
        print(len(found), 'links to other sites', file=sys.stderr)
        return
    for name, post, url in found:
        print('%s-%s #%d %s %s' % (host, topic, post, url, name))  # full URLs, used to download
    print(len(found), 'attachments', file=sys.stderr)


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
    """Adds a project tag; a tag names where picked images came from, and starts their sample folders"""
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


def descriptor_end(image):
    """Where the last region of an Intel descriptor image ends, or None; the signature is at 0 before the
    5 series chipsets and at 10h after"""
    at = 0 if image[:4] == DESCRIPTOR else 0x10 if image[0x10:0x14] == DESCRIPTOR else None
    if at is None or len(image) < at + 8:
        return None
    frba = (image[at + 6] << 4)
    end = 0
    for i in range(5):  # descriptor, BIOS, ME, GbE, PDR
        if frba + 4 * i + 4 > len(image):
            return None
        reg = int.from_bytes(image[frba + 4 * i:frba + 4 * i + 4], 'little')
        base, limit = (reg & 0x7fff) << 12, ((reg >> 16) & 0x7fff) << 12 | 0xfff
        if base <= limit:
            end = max(end, limit + 1)
    return end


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


def dell_rbut(path, out):
    # Dell PowerEdge BIOS capsules: the FMP capsule's image is a $RBUT header and an LZMA stream, which unpacks to
    # the header again and the flash images one after another, the later ones after a short record naming them
    with open(path, 'rb') as f:
        data = f.read()
    try:
        blob = lzma.LZMADecompressor(lzma.FORMAT_ALONE).decompress(data[data.find(b'$RBUT') + RBUT_HEADER:])
    except lzma.LZMAError as e:
        print('%s: no LZMA stream after the $RBUT header (%s), skipped' % (path, e), file=sys.stderr)
        return
    pos, count = 0, 0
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
        count += 1
        os.makedirs(out, exist_ok=True)
        name = '%s-%d.bin' % (os.path.splitext(os.path.basename(path))[0], count)
        with open(os.path.join(out, name), 'wb') as f:
            f.write(blob[start:start + end])
        pos = start + end
    if not count:
        print('%s: no Intel image in the $RBUT data, skipped' % path, file=sys.stderr)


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
                                else dell_rbut if b'$RBUT' in head(p, 0x100) else None)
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


def cmd_collect(a):
    known = {c['sha256'] for c in read_json(os.path.join(CORPUS, 'corpus.json'))}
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
                        if not 0x10000 <= os.path.getsize(p) <= 0x4000000:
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
    return path, res


def snapshot_facts(text):
    """(no firmware found, message count, leaked-key messages) of a snapshot. A file with nothing but its root,
    padding and free space parses fine, yet holds no firmware the parser knows: a second SPI chip's dump, or
    an ME update image."""
    items = snapread.parse(text)
    messages = [m for i in items for m in i['messages']]
    nofw = not any(i['type'] not in ('Image', 'Padding', 'Free space') for i in items)
    return nofw, len(messages), sorted(set(m for m in messages if 'leaked' in m))


def cmd_check(a):
    paths = read_list(a.list)
    bad = 0
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
    os.environ.update(env)
    nofw = 0
    with ThreadPoolExecutor(a.jobs) as pool:
        for path, r in pool.map(check_one, paths):
            failed = r['viol'] != 0 or r['asan'] != 'ok' or r['qt'] != 0 or r['time'] > 30
            bad += failed
            nofw += r['nofw'] and not failed
            print('%s parse=%s viol=%d asan=%s qt=%d time=%.1f msgs=%d root=%-14s %s' % (
                'BAD ' if failed else 'NOFW' if r['nofw'] else 'ok  ', r['parse'], r['viol'], r['asan'][:60],
                r['qt'], r['time'], r['messages'], r['root'][:14], path), flush=True)
            for message in r['leaked']:
                print('     ' + message[:200])
    print('%d checked, %d bad, %d with no firmware found (not to be picked)' % (len(paths), bad, nofw))


def cmd_pick(a):
    """The sample directory name gives the project tag and the issue, ROOT/<project>-<issue>-<label>/..."""
    dest = os.path.join(CORPUS, 'downloads', 'projects-picked')
    os.makedirs(dest, exist_ok=True)
    sources_path = os.path.join(CORPUS, 'meta', 'projects-picked-sources.json')
    sources = read_json(sources_path) if os.path.exists(sources_path) else []
    names = {n for n, _ in sources}
    for path in read_list(a.list):
        sample = next(part for part in path.split(os.sep) if re.match(r'^[a-z]+-\d+-', part))
        tag, issue = re.match(r'^([a-z]+)-(\d+)-', sample).groups()
        # The sample folder's label goes into the name: unpackers name every output of a package alike
        prefix = re.sub(r'[^A-Za-z0-9._+-]+', '_', sample).strip('_')
        base = re.sub(r'[^A-Za-z0-9._+-]+', '_', os.path.basename(path)).strip('_')
        name = ('%s-%s' % (prefix, base))[:110]
        if name in names:
            name = ('%s-%s-%s-%s' % (tag, issue, sha256(path)[:8], base))[:110]
        shutil.copyfile(path, os.path.join(dest, name))
        names.add(name)
        sources.append([name, path])
    write_json(sources_path, sources)
    print(len(sources), 'picked files in total; add new project tags to meta/projects.json')


def cmd_curate(a):
    old = {c['name']: c['sha256'] for c in read_json(os.path.join(CORPUS, 'corpus.json'))}
    r = run([sys.executable, '-I', os.path.join(SCRIPTS, 'unpack.py'), 'downloads/projects-picked',
             'extracted/projects-picked', 'meta/manifest_projects.json'], cwd=CORPUS, timeout=7200)
    print(r.stdout.strip().splitlines()[-1] if r and r.stdout.strip() else 'unpack.py failed')
    images, backup = os.path.join(CORPUS, 'images'), os.path.join(CORPUS, 'images.bak')
    os.rename(images, backup)
    manifests = sorted(os.path.join('meta', f) for f in os.listdir(os.path.join(CORPUS, 'meta'))
                       if f.startswith('manifest_') and f.endswith('.json'))
    r = run([sys.executable, '-I', os.path.join(SCRIPTS, 'curate.py'), CORPUS] + manifests, cwd=CORPUS)
    if not r or r.returncode:
        shutil.rmtree(images, ignore_errors=True)
        os.rename(backup, images)
        sys.exit('curate.py failed, images/ restored:\n' + ((r.stdout + r.stderr).strip() if r else 'timeout'))
    print(r.stdout.strip().splitlines()[-1])
    new = {c['name']: c['sha256'] for c in read_json(os.path.join(CORPUS, 'corpus.json'))}
    changed = [n for n in old if new.get(n) != old[n]]
    if changed:
        # An old image lost its name or file: put the old images back and stop
        shutil.rmtree(images)
        os.rename(backup, images)
        sys.exit('old images renamed or changed, images/ restored (corpus.json is the new one): %s' % changed[:5])
    shutil.rmtree(backup)
    added = sorted(set(new) - set(old))
    print('%d images, %d new' % (len(new), len(added)))
    # Names never change once recorded, so read each new one, and the project it was given, now
    projects = {c['name']: c.get('project') for c in read_json(os.path.join(CORPUS, 'corpus.json'))}
    for n in added:
        print('  %s  (%s)' % (n, projects.get(n) or 'no project'))
    if added:
        subprocess.run([sys.executable, '-I', HARNESS, 'record', '--set', 'corpus', '--backends',
                        'nonqt,qt,treecheck-nonqt,treecheck-qt,modeltest-qt'] + added)


def cmd_rehint(a):
    sys.path.insert(0, SCRIPTS)
    import unpack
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
    s = sub.add_parser('issues'); s.add_argument('repo'); s.add_argument('out')
    s = sub.add_parser('links'); s.add_argument('files', nargs='+'); s.add_argument('--wide', action='store_true')
    s = sub.add_parser('discourse'); s.add_argument('url'); s.add_argument('--links', action='store_true')
    s = sub.add_parser('stage'); s.add_argument('sources', nargs='+'); s.add_argument('folder')
    s = sub.add_parser('tag'); s.add_argument('tag'); s.add_argument('description')
    s = sub.add_parser('unpack'); s.add_argument('roots', nargs='+')
    s = sub.add_parser('collect'); s.add_argument('roots', nargs='+'); s.add_argument('--out', required=True)
    s.add_argument('--exclude', nargs='*', default=[])
    s = sub.add_parser('check'); s.add_argument('list'); s.add_argument('--jobs', type=int, default=4)
    s = sub.add_parser('pick'); s.add_argument('list')
    sub.add_parser('curate')
    sub.add_parser('rehint')
    a = p.parse_args()
    globals()['cmd_' + a.cmd](a)


if __name__ == '__main__':
    main()
