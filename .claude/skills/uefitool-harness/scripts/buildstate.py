"""Which sources a build was made from, so that no step trusts the output of an older one.

harness.py build stamps each build folder with a hash of the sources it compiled. Steps that record or judge what
a build prints ask problem() first: a tool built before the last change answers for code that is gone, and its
baselines look like any others.
"""
import hashlib
import json
import os
import subprocess

STAMP = 'uefitool-sources.json'
# What the builds compile or read. The tests build takes common/ and tests/, the root build the programs as well,
# and each of them the version
FOLDERS = ('common', 'tests', 'UEFITool', 'UEFIExtract', 'UEFIFind', 'UEFIBuilder', 'version.h', 'CMakeLists.txt',
           'meson.build')


def all_files(repo, folders=()):
    """The tracked and the new files of the repository, or of some of its folders"""
    r = subprocess.run(['git', '-C', repo, 'ls-files', '-z', '-co', '--exclude-standard', '--'] + list(folders),
                       stdout=subprocess.PIPE, check=True)
    names = set(r.stdout.decode('utf-8', 'surrogateescape').split('\0'))
    return sorted(n for n in names if n and os.path.isfile(os.path.join(repo, n)))


def source_files(repo):
    """The files of the source folders, documents left out: no build reads those"""
    return [n for n in all_files(repo, FOLDERS) if not n.endswith('.md')]


def source_hash(repo):
    """One hash over the names and contents of the sources as they are on disk"""
    total = hashlib.sha256()
    for name in source_files(repo):
        with open(os.path.join(repo, name), 'rb') as f:
            content = hashlib.sha256(f.read()).hexdigest()
        total.update(('%s %s\n' % (content, name)).encode('utf-8', 'surrogateescape'))
    return total.hexdigest()


def source_hash_at(repo, ref):
    """The hash source_hash gives for a checkout of ref, or None when there is no such commit"""
    r = subprocess.run(['git', '-C', repo, 'ls-tree', '-r', '-z', ref, '--'] + list(FOLDERS),
                       stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    if r.returncode:
        return None
    blobs = {}
    for entry in r.stdout.decode('utf-8', 'surrogateescape').split('\0'):
        fields, _, name = entry.partition('\t')
        if name and not name.endswith('.md'):
            blobs[name] = fields.split()[2]
    r = subprocess.run(['git', '-C', repo, 'cat-file', '--batch'], stdout=subprocess.PIPE, check=True,
                       input=''.join(blobs[n] + '\n' for n in sorted(blobs)).encode())
    total, at = hashlib.sha256(), 0
    for name in sorted(blobs):
        # Each object comes as a line with its hash, type and size, its bytes, and an end of line
        start = r.stdout.index(b'\n', at) + 1
        end = start + int(r.stdout[at:start].split()[2])
        content = hashlib.sha256(r.stdout[start:end]).hexdigest()
        total.update(('%s %s\n' % (content, name)).encode('utf-8', 'surrogateescape'))
        at = end + 1
    return total.hexdigest()


def head(repo):
    r = subprocess.run(['git', '-C', repo, 'rev-parse', 'HEAD'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    return r.stdout.decode().strip()


def write(build, sources, commit):
    with open(os.path.join(build, STAMP), 'w') as f:
        json.dump({'sources': sources, 'commit': commit}, f)


def forget(build):
    """Takes a build's stamp away: from here on nobody knows what its files were made from"""
    path = os.path.join(build, STAMP)
    if os.path.exists(path):
        os.remove(path)


def common_sources(builds, kinds):
    """The hash of the sources all these builds were made from, or None when it isn't known or not the same"""
    found = set()
    for kind in kinds:
        try:
            with open(os.path.join(builds, kind, STAMP)) as f:
                found.add(json.load(f).get('sources'))
        except (OSError, ValueError):
            return None
    return found.pop() if len(found) == 1 else None


def problem(build, sources):
    """Why a build can't speak for these sources, or None when it was made from them"""
    try:
        with open(os.path.join(build, STAMP)) as f:
            stamp = json.load(f)
    except (OSError, ValueError):
        return 'not known what it was built from'
    if stamp.get('sources') == sources:
        return None
    return 'built from other sources, at commit %s' % (stamp.get('commit') or 'unknown')[:8]
