#!/usr/bin/env python3
"""Safely unpack downloaded issue attachments and build a corpus manifest.

Usage: python3 -I unpack.py <downloads_dir> <extracted_dir> <manifest.json>

Safety rules (inputs are untrusted):
  - each archive is unpacked into its own fresh directory
  - zip: names that are absolute or contain '..' are rejected; at most 4 GB unpacked per archive
  - rar/7z/other: done by bsdtar (libarchive), which refuses absolute paths and '..' unless -P is given
  - nested archives are unpacked up to depth 3; nothing is ever executed
"""
import hashlib, json, os, shutil, subprocess, sys, zipfile

MAX_ARCHIVE_BYTES = 4 << 30
MAX_DEPTH = 3

def magic(path):
    with open(path, 'rb') as f:
        h = f.read(8)
    if h.startswith(b'PK\x03\x04') or h.startswith(b'PK\x05\x06'): return 'zip'
    if h.startswith(b'Rar!\x1a\x07'): return 'rar'
    if h.startswith(b'7z\xbc\xaf\x27\x1c'): return '7z'
    if h.startswith(b'\x1f\x8b'): return 'gzip'
    if h.startswith(b'MZ'): return 'pe'
    return None

def safe_zip(path, dest):
    with zipfile.ZipFile(path) as z:
        total = 0
        for zi in z.infolist():
            name = zi.filename
            if name.startswith('/') or '..' in name.replace('\\', '/').split('/'):
                raise ValueError(f'unsafe member {name!r}')
            total += zi.file_size
            if total > MAX_ARCHIVE_BYTES:
                raise ValueError('archive too large')
        z.extractall(dest)

def bsdtar(path, dest):
    r = subprocess.run(['bsdtar', '-x', '-f', path, '-C', dest, '--no-same-owner', '--no-same-permissions'],
                       capture_output=True, text=True, timeout=600)
    if r.returncode != 0:
        raise RuntimeError(r.stderr.strip()[:300])

def check_contained(dest):
    real = os.path.realpath(dest)
    for root_, dirs_, files_ in os.walk(dest):
        for n in dirs_ + files_:
            p = os.path.join(root_, n)
            if os.path.islink(p) or not os.path.realpath(p).startswith(real + os.sep):
                raise RuntimeError(f'unpacker produced an unsafe path: {p}')

def unar(path, dest):
    # The Unarchiver CLI: RAR5, solid and multi-volume RAR, which a 7zz without the RAR codec (Homebrew's)
    # and libarchive can't do
    if not shutil.which('unar'):
        raise RuntimeError('unar not installed')
    r = subprocess.run(['unar', '-q', '-f', '-D', '-o', dest, path], capture_output=True, text=True, timeout=1200)
    check_contained(dest)
    if r.returncode != 0:
        raise RuntimeError('unar: ' + (r.stderr or r.stdout).strip()[-300:])

def sevenzip(path, dest):
    r = subprocess.run(['7zz', 'x', '-y', '-bso0', '-bsp0', '-snld', '-o' + dest, path],
                       capture_output=True, text=True, timeout=1200)
    real = os.path.realpath(dest)
    for root_, dirs_, files_ in os.walk(dest):
        for n in dirs_ + files_:
            p = os.path.join(root_, n)
            if os.path.islink(p) or not os.path.realpath(p).startswith(real + os.sep):
                raise RuntimeError(f'7zz produced an unsafe path: {p}')
    if r.returncode != 0:
        raise RuntimeError('7zz: ' + (r.stderr or r.stdout).strip()[-300:])

def unpack(path, dest, kind):
    """zip: zipfile with guards (bsdtar if zipfile can't). Others: bsdtar, then 7zz on failure
    (RAR5, multi-volume RAR, odd zips). Multi-volume RARs extract from .part1 and fail on later parts,
    which is fine."""
    os.makedirs(dest, exist_ok=False)
    try:
        try:
            if kind == 'zip':
                try:
                    safe_zip(path, dest)
                except (zipfile.BadZipFile, NotImplementedError):
                    bsdtar(path, dest)
            else:
                bsdtar(path, dest)
        except Exception as first:
            shutil.rmtree(dest, ignore_errors=True); os.makedirs(dest)
            try:
                sevenzip(path, dest)
            except Exception as second:
                shutil.rmtree(dest, ignore_errors=True); os.makedirs(dest)
                try:
                    unar(path, dest)
                except Exception as third:
                    raise RuntimeError(f'{first} | {second} | {third}')
    except Exception:
        shutil.rmtree(dest, ignore_errors=True)
        raise

def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()

# Firmware hints: signatures UEFITool's parser recognizes
HINTS = {
    b'_FVH': 'fv', b'\x5a\xa5\xf0\x0f': 'ifd', b'$FPT': 'fpt', b'$BPDT': 'bpdt', b'\xaa\x55\xaa\x55': 'bpdt?',
    b'$CPD': 'cpd', b'$_IFLASH': 'iflash',
    b'\xbd\x86\x66\x3b\x76\x0d\x30\x40\xb7\x0e\xb5\x51\x9e\x2f\xc5\xa0': 'capsule',
    b'\x8b\xa6\x3c\x4a\x23\x77\xfb\x48\x80\x3d\x57\x8c\xc1\xfe\xc4\x4d': 'aptio_capsule',
    b'\x90\xbb\xee\x14\x0a\x89\xdb\x43\xae\xd1\x5d\x3c\x45\x88\xa4\x18': 'aptio_capsule_signed',
    b'$PSP': 'amd_psp', b'$BHD': 'amd_bhd', b'\xaa\x55\xaa\x55': 'amd_ef?', b'NVAR': 'nvar', b'$VSS': 'vss',
}

def hints(path):
    found = set()
    with open(path, 'rb') as f:
        data = f.read(64 << 20)
    for sig, name in HINTS.items():
        if sig in data:
            found.add(name)
    return sorted(found)

def main():
    downloads, extracted, manifest_path = sys.argv[1:4]
    os.makedirs(extracted, exist_ok=True)
    entries, errors = [], []

    def walk(path, origin, depth, chain):
        kind = magic(path)
        if kind in ('zip', 'rar', '7z', 'gzip') and depth < MAX_DEPTH:
            dest = path + '.x' if depth else os.path.join(extracted, os.path.basename(path))
            if os.path.exists(dest):
                shutil.rmtree(dest)
            try:
                unpack(path, dest, kind)
            except Exception as e:
                errors.append(dict(origin=origin, path=path, kind=kind, error=str(e)))
                entries.append(leaf(path, origin, chain, note=f'unpack failed: {e}'))
                return
            for root, _, files in os.walk(dest):
                for fn in sorted(files):
                    walk(os.path.join(root, fn), origin, depth + 1,
                         chain + [os.path.relpath(os.path.join(root, fn), dest)])
        else:
            entries.append(leaf(path, origin, chain))

    def walk_named(path, origin, dest_name):
        # Like walk() at depth 0, but the unpack directory is named after the relative path
        kind = magic(path)
        if kind in ('zip', 'rar', '7z', 'gzip'):
            dest = os.path.join(extracted, dest_name)
            if os.path.exists(dest):
                shutil.rmtree(dest)
            try:
                unpack(path, dest, kind)
            except Exception as e:
                errors.append(dict(origin=origin, path=path, kind=kind, error=str(e)))
                entries.append(leaf(path, origin, [], note=f'unpack failed: {e}'))
                return
            for root_, _, files_ in os.walk(dest):
                for fn_ in sorted(files_):
                    walk(os.path.join(root_, fn_), origin, 1, [os.path.relpath(os.path.join(root_, fn_), dest)])
        else:
            entries.append(leaf(path, origin, []))

    def leaf(path, origin, chain, note=None):
        st = os.stat(path)
        return dict(origin=origin, chain=chain, path=path, size=st.st_size, sha256=sha256(path),
                    magic=magic(path), hints=hints(path) if st.st_size >= 1024 else [], note=note)

    # Top-level files are named after their issue ("123-name"); a directory tree (e.g. a local
    # collection) is walked recursively and each file's origin is its path relative to downloads_dir.
    for dirpath, dirnames, files in os.walk(downloads):
        dirnames.sort()
        for fn in sorted(files):
            p = os.path.join(dirpath, fn)
            if fn.startswith('._') or fn == '.DS_Store' or os.path.islink(p):
                continue
            rel = os.path.relpath(p, downloads)
            if os.sep in rel:
                dest_name = 'L-' + rel.replace(os.sep, '__')
                walk_named(p, rel, dest_name)
            else:
                walk(p, fn, 0, [])
    json.dump(dict(entries=entries, errors=errors), open(manifest_path, 'w'), indent=1)
    print(f'{len(entries)} leaf files, {len(errors)} unpack errors')
    for e in errors:
        print('  ERR', e['origin'], e['kind'], e['error'][:150])

main()
