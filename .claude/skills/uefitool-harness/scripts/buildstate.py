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
# What the builds compile or read. The tests build takes common/ and tests/, the root build the programs as well
FOLDERS = ('common', 'tests', 'UEFITool', 'UEFIExtract', 'UEFIFind')


def source_files(repo):
    """The tracked and the new files of the source folders, documents left out: no build reads those"""
    r = subprocess.run(['git', '-C', repo, 'ls-files', '-z', '-co', '--exclude-standard', '--'] + list(FOLDERS),
                       stdout=subprocess.PIPE, check=True)
    names = set(r.stdout.decode('utf-8', 'surrogateescape').split('\0'))
    return sorted(n for n in names if n and not n.endswith('.md') and os.path.isfile(os.path.join(repo, n)))


def source_hash(repo):
    """One hash over the names and contents of the sources as they are on disk"""
    total = hashlib.sha256()
    for name in source_files(repo):
        with open(os.path.join(repo, name), 'rb') as f:
            content = hashlib.sha256(f.read()).hexdigest()
        total.update(('%s %s\n' % (content, name)).encode('utf-8', 'surrogateescape'))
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
