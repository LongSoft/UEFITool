#!/usr/bin/env python3
"""Build a flat, deduplicated corpus from unpack.py manifest(s).

Usage: python3 -I curate.py <corpus_root> <manifest.json> [<manifest.json> ...]
Creates <corpus_root>/images/<issue>-<name> as hardlinks to the extracted files, and writes
<corpus_root>/corpus.json (sha256, size, hints, the issue it came from and its title, the archive chain).
Images from other sources are named <source>-<number>-<name> (see PROJECTS); like local collections they need a
strong signature, and their records name the source and the number.
"""
import json, os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from unpack import is_text  # noqa: E402

root = sys.argv[1]
# The titles of UEFITool's issues, for images from there. A corpus without such images needs no list of them
ISSUES_FILE = os.path.join(root, 'meta', 'issues_all.json')
issues = {i['number']: i for i in json.load(open(ISSUES_FILE))} if os.path.exists(ISSUES_FILE) else {}
# The sources images were picked from; meta/projects/<tag>.json can hold the titles of a source's numbers
PROJECTS_FILE = os.path.join(root, 'meta', 'projects.json')
# The tag of each source with its description; the corpus keeps them
PROJECTS = json.load(open(PROJECTS_FILE)) if os.path.exists(PROJECTS_FILE) else {}
project_issues = {}
for tag in PROJECTS:
    path = os.path.join(root, 'meta', 'projects', tag + '.json')
    project_issues[tag] = {i['number']: i for i in json.load(open(path))} if os.path.exists(path) else {}
SKIP_EXT = {'.txt', '.patch', '.log', '.conf', '.bmp', '.bat', '.plist', '.icns', '.mm', '.h', '.c', '.cpp',
            '.png', '.jpg', '.md', '.html', '.xml', '.json', '.ini', '.cfg', '.strings', '.lproj', '.pdf', '.exe',
            '.efi_'}
# Explicit exclusions: sha256 -> reason. Used for files that pass the generic checks but aren't firmware images.
EXCLUDE_FILE = os.path.join(root, 'exclude.json')
EXCLUDED = json.load(open(EXCLUDE_FILE)) if os.path.exists(EXCLUDE_FILE) else {}

def is_excluded(path, sha):
    """Mach-O binaries, BOM files and text files never go in the corpus, even when they contain
    firmware signature strings (UEFITool's own binaries do). MZ and ELF are kept on purpose: vendor
    images ship wrapped in executables (e.g. #270 JFP30.bin), and Qualcomm XBL is an ELF (#291).
    Anything else goes through EXCLUDED."""
    if sha in EXCLUDED:
        return True
    with open(path, 'rb') as f:
        head = f.read(1 << 20)
    if head[:4] in (b'\xcf\xfa\xed\xfe', b'\xce\xfa\xed\xfe', b'\xca\xfe\xba\xbe') or head[:8] == b'BOMStore':
        return True
    return is_text(path)

# Fuzzer crash reproducers (Binarly PR #463, #477 PoC) are malformed on purpose: crash regressions, not real images
CRASH_ISSUES = {463, 477}

def classify(issue, base, has_fw):
    if ((issue in CRASH_ISSUES and not base.endswith(('.flash', '.bin', '.rom', '.cap')))
            or base.startswith(('crash-', 'id_', 'minimized-'))):
        return 'crash-regression'
    return 'firmware' if has_fw else 'unknown'

def project_of(origin):
    """(tag, number) of a file picked from a source, or None for the user's issues and local collections"""
    m = re.match(r'^([a-z]+)-(\d{1,6})-', origin)  # the numbers of some sources have six digits
    return (m.group(1), int(m.group(2))) if m and m.group(1) in PROJECTS else None


def tell_left_out(entry):
    """Names a file that somebody picked from a source, as nothing else shows that it isn't in the corpus"""
    if project_of(entry['origin']):
        reason = 'a Windows program' if entry['magic'] == 'pe' else 'no firmware signature'
        print('left out: %s (%s)' % (entry['path'], reason))


# An origin that starts with a known tag but doesn't match the project pattern would be named as a local
# collection, and corpus names never change: stop before naming anything
untagged = sorted({e['origin'] for mpath in sys.argv[2:] for e in json.load(open(mpath))['entries']
                   if re.match(r'^([a-z]+)-', e['origin']) and re.match(r'^([a-z]+)-', e['origin']).group(1)
                   in PROJECTS and not re.match(r'^([a-z]+)-(\d{1,6})-', e['origin'])})
if untagged:
    sys.exit('origins with a source tag but no number of 1 to 6 digits: %s' % untagged[:5])

out = os.path.join(root, 'images')
os.makedirs(out, exist_ok=True)
import collections
corpus, seen = [], set()
skipped_local = collections.Counter()
ARCHIVES = ('zip', 'rar', '7z', 'gzip', 'cab', 'bzip2', 'xz')  # the kinds unpack.py's magic() names
archives = []
# Manifests in byte order, shells sort globs by locale (zsh puts manifest_local_exe before manifest_local),
# and the first manifest with a file names its image
for mpath in sorted(sys.argv[2:]):
    for e in json.load(open(mpath))['entries']:
        if e['sha256'] in seen:
            continue
        ext = os.path.splitext(e['path'])[1].lower()
        has_fw = bool(e['hints'])
        if is_excluded(os.path.join(root, e['path']), e['sha256']):
            continue
        if e['magic'] in ARCHIVES:
            # Firmware signatures in an archive's stored data are not an image: its members are
            archives.append(e['path'])
            continue
        if not has_fw and (ext in SKIP_EXT or e['size'] < 4096 or e['magic'] == 'pe'):
            tell_left_out(e)
            continue
        seen.add(e['sha256'])
        m = re.match(r'^(\d{1,4})-', e['origin'])  # issue numbers only; hash-prefixed names must not match
        issue = int(m.group(1)) if m else None
        project, project_issue = project_of(e['origin']) or (None, None)
        if issue is None and not any(not h.endswith('?') for h in e['hints']):  # weak hints ('?') don't count
            # Local collections are mostly legacy BIOS/EC dumps; keep only files with UEFI/Intel/AMD signatures
            skipped_local[os.path.splitext(e['path'])[1].lower() or '(none)'] += 1
            tell_left_out(e)
            continue
        if issue is None and e['magic'] == 'pe':
            # Local collections: executables are flashers/updaters (their payloads are unpacked separately)
            skipped_local['(executable)'] += 1
            tell_left_out(e)
            continue
        base = re.sub(r'[^A-Za-z0-9._+-]', '_', os.path.basename(e['path']))[:80]
        if project:
            name = re.sub(r'[^A-Za-z0-9._+-]+', '_', e['origin'])[:110]
        elif issue is None:
            # Local collection: named after the relative path with every run of other characters, slashes
            # too, made one '_', e.g. L-_Vendor_Model.zip_file.bin; corpus names must never change
            rel = e['origin'] + ('/' + '/'.join(e['chain']) if e['chain'] else '')
            name = 'L-' + re.sub(r'[^A-Za-z0-9._+-]+', '_',
                                 rel.replace('BIOS Files/', '', 1)).replace('/', '-')[-110:]
        else:
            name = base if base.startswith(f"{issue:03d}-") else f"{issue:03d}-{base}"
        if os.path.exists(os.path.join(out, name)):
            prefix = f"{issue:03d}-" if issue is not None else (f"{project}-{project_issue}-" if project else 'L-')
            name = prefix + f"{e['sha256'][:8]}-{base}"
        dst = os.path.join(out, name)
        if not os.path.exists(dst):
            os.link(os.path.join(root, e['path']), dst)
        corpus.append(dict(name=name, sha256=e['sha256'], size=e['size'], hints=e['hints'],
                           class_=classify(issue, base, has_fw), issue=issue,
                           issue_title=issues.get(issue, {}).get('title'),
                           issue_state=issues.get(issue, {}).get('state'),
                           origin=e['origin'], chain=e['chain'], project=PROJECTS.get(project),
                           project_issue=project_issue,
                           project_issue_title=project_issues.get(project, {}).get(project_issue, {})
                           .get('title')))
corpus.sort(key=lambda c: c['name'])
json.dump(corpus, open(os.path.join(root, 'corpus.json'), 'w'), indent=1)
if archives:
    print('archives, not included; unpack them with samples.py unpack first:', archives)
if skipped_local:
    print('local files without firmware signatures, not included:', sum(skipped_local.values()),
          dict(skipped_local.most_common(12)))
print(len(corpus), 'images;', dict(collections.Counter(c['class_'] for c in corpus)), ';',
      f"{sum(c['size'] for c in corpus)/1e9:.2f} GB;", len({c['issue'] for c in corpus}), 'distinct issues')
