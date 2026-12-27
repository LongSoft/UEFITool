"""The lists of sources of the build systems against each other and against the files that are there.
harness.py lint calls this.

CMake builds share common/sources.cmake. Meson (common/meson.build) and qmake (UEFITool/uefitool.pro) can't read it
and have lists of their own, which nobody notices to be short until that build runs.
"""
import os
import re

SOURCES = 'common/sources.cmake'
MESON = 'common/meson.build'
QMAKE = 'UEFITool/uefitool.pro'
TESTS = 'tests/CMakeLists.txt'
PROGRAMS = (SOURCES, MESON, QMAKE, 'UEFITool/CMakeLists.txt', 'UEFIExtract/CMakeLists.txt',
            'UEFIFind/CMakeLists.txt', 'UEFIBuilder/CMakeLists.txt')
SET = re.compile(r'^SET\((COMMON_\w+)\n(.*?)^\)', re.M | re.S)
# Meson takes zlib from the system, and only what it needs of the LZMA SDK
MESON_LEAVES_OUT = ('third-party/zlib/', 'third-party/LZMA/SDK/')


def read(repo, path):
    try:
        with open(os.path.join(repo, path), encoding='utf-8') as f:
            return f.read()
    except OSError:
        return ''


def cmake_lists(repo):
    return {name: body.split() for name, body in SET.findall(read(repo, SOURCES))}


def difference(wanted, got, where, reference):
    out = ['%s lacks %s' % (where, f) for f in sorted(set(wanted) - set(got))]
    out += ['%s has %s, which is not in %s' % (where, f, reference) for f in sorted(set(got) - set(wanted))]
    out += ['%s has %s twice' % (where, f) for f in sorted(set(got)) if got.count(f) > 1]
    return out


def format_faults(repo, qmake, tests):
    """Each format has its parser, header, description and tests next to each other, named alike"""
    out = []
    for folder, _, names in sorted(os.walk(os.path.join(repo, 'common', 'formats'))):
        path = os.path.relpath(folder, os.path.join(repo, 'common'))
        if path == 'formats':
            continue # What all formats share
        for name in sorted(n[:-4] for n in names if n.endswith('.cpp') and not n.endswith('_tests.cpp')):
            if name.endswith('_names') and name[:-len('_names')] + '.cpp' in names:
                continue # A table that belongs to the format it is named after
            out += ['common/%s/%s.cpp has no %s%s next to it' % (path, name, name, suffix)
                    for suffix in ('.h', '.md', '_tests.cpp') if name + suffix not in names]
        out += ['%s lacks common/%s/%s' % (QMAKE, path, n) for n in sorted(names)
                if n.endswith('.h') and '../common/%s/%s' % (path, n) not in qmake]
        out += ['%s lacks common/%s/%s' % (TESTS, path, n) for n in sorted(names)
                if n.endswith('_tests.cpp') and '/%s/%s' % (path, n) not in tests]
    return out


def faults(repo):
    lists = cmake_lists(repo)
    if not lists:
        return []
    shared, builder = lists.get('COMMON_SOURCES', []), lists.get('COMMON_BUILDER_SOURCES', [])
    without_qt = lists.get('COMMON_NONQT_SOURCES', [])
    webp = lists.get('COMMON_WEBP_SOURCES', [])  # For the GUI alone, which Meson doesn't build
    out = []
    for name, files in sorted(lists.items()):
        out += ['%s names %s, which is not there' % (name, f) for f in files
                if not os.path.exists(os.path.join(repo, 'common', f))]

    meson = re.findall(r"'([^']+\.(?:c|cpp))'", read(repo, MESON))
    wanted = [f for f in shared + without_qt + builder if not f.startswith(MESON_LEAVES_OUT) or f in meson]
    out += difference(wanted, meson, MESON, SOURCES)
    qmake = read(repo, QMAKE)
    out += difference(shared + builder + webp, re.findall(r'\.\./common/(\S+\.(?:c|cpp))(?=\s)', qmake), QMAKE,
                      SOURCES)

    own = set(shared + builder + without_qt)
    for folder, _, names in sorted(os.walk(os.path.join(repo, 'common', 'formats'))):
        for name in sorted(names):
            path = os.path.relpath(os.path.join(folder, name), os.path.join(repo, 'common'))
            if name.endswith('.cpp') and not name.endswith('_tests.cpp') and path not in own:
                out.append('%s lacks %s' % (SOURCES, path))
    for path in PROGRAMS:
        tests = re.findall(r'[\w./]+_tests\.cpp', read(repo, path))
        out += ['%s builds %s into a program' % (path, f) for f in tests]
    return out + format_faults(repo, qmake, read(repo, TESTS))
