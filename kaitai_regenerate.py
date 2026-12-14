#!/usr/bin/env python3
"""Regenerates the Kaitai parsers in common/generated from the .ksy files in common/ksy, then adjusts the generated
C++ to this tree: local include paths, fixed enum types, and code that builds without warnings.

The files and classes get the prefix kaitai_, so the parsers written by hand can have the names of their formats.

Needs kaitai-struct-compiler on PATH. Run it from anywhere: python3 kaitai_regenerate.py
"""
import fnmatch
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.abspath(__file__))
GENERATED = os.path.join(ROOT, 'common', 'generated')
PREFIX = 'kaitai_'

# Each fix: the file name patterns it applies to, the lines it changes (None for every line), and what it
# replaces on them
FIXES = [
    # Replace global includes for kaitai with local ones (<> -> "")
    (('*.cpp', '*.h'), r'^#include <kaitai', r'[<>]', '"'),
    # Add .. to the include path for kaitai includes
    (('*.cpp', '*.h'), r'^#include "kaitai/', r'kaitai/', '../kaitai/'),
    # Suppress "p__root - unused parameter" warning
    (('*.cpp',), r'^    m__root = this;', r';', '; (void)p__root;'),
    # Add uint64_t to enum structure_ids_t
    (('*.h',), r'^    enum structure_ids_t \{', r'\{', ': uint64_t {'),
    # Add uint16_t to enum module_subtype_t, so ACMs of unknown subtypes hold a valid enum value
    (('*.h',), r'^    enum module_subtype_t \{', r'\{', ': uint16_t {'),
    # Suppress type downcast warnings in kaitai_ami_nvar.cpp and kaitai_edk2_vss2.cpp
    (('kaitai_ami_nvar.cpp',), None, r'_offset = _io\(\)->pos\(\);', '_offset = (int32_t)_io()->pos();'),
    (('kaitai_edk2_vss2.cpp',), None, r'_offset = _io\(\)->pos\(\);', '_offset = (int32_t)_io()->pos();'),
    (('kaitai_edk2_vss2.cpp',), None, r'_offset_auth = _io\(\)->pos\(\);',
     '_offset_auth = (int32_t)_io()->pos();'),
    # Read a length of a bit field, which is always 64 bits, as the type the stream takes, 32 bits on some targets
    (('kaitai_apple_sysf.cpp',), None, r'read_bytes\(len_name\(\)\)',
     'read_bytes(static_cast<std::streamsize>(len_name()))'),
    # Push new elements without std::move, which on a temporary only keeps the compiler from eliding the copy
    (('*.cpp',), r'push_back\(std::move\(std::unique_ptr<', r'push_back\(std::move\((.*)\);$', r'push_back(\1;'),
    # Mark the counters of repeat-until loops as used, since nothing reads them
    (('*.cpp',), None, r'^( *)int i = 0;$', r'\1int i = 0; (void)i;'),
]


def fix(path, text):
    name = os.path.basename(path)
    lines = text.split('\n')
    for patterns, where, old, new in FIXES:
        if not any(fnmatch.fnmatch(name, p) for p in patterns):
            continue
        for i, line in enumerate(lines):
            if where is None or re.search(where, line):
                lines[i] = re.sub(old, new, line)
    return '\n'.join(lines)


def prefixed(sources, folder):
    """Copies of the sources whose ids, which name the generated files and classes, have the prefix"""
    out = []
    for source in sources:
        with open(source, newline='') as f:
            text, count = re.subn(r'^(  id: )(\w+)', r'\g<1>%s\2' % PREFIX, f.read(), count=1, flags=re.M)
        if count != 1:
            sys.exit('kaitai_regenerate.py: %s has no id' % os.path.relpath(source, ROOT))
        out.append(os.path.join(folder, PREFIX + os.path.basename(source)))
        with open(out[-1], 'w', newline='') as f:
            f.write(text)
    return out


def main():
    compiler = shutil.which('kaitai-struct-compiler')
    if not compiler:
        sys.exit('kaitai_regenerate.py: kaitai-struct-compiler is not on PATH')
    sources = sorted(glob.glob(os.path.join(ROOT, 'common', 'ksy', '*.ksy')))
    print('Generating parsers from %d Kaitai KSY files...' % len(sources))
    with tempfile.TemporaryDirectory() as folder:
        subprocess.check_call([compiler, '--target', 'cpp_stl', '--cpp-standard', '11', '--outdir', GENERATED]
                              + prefixed(sources, folder))
    for path in sorted(glob.glob(os.path.join(GENERATED, '*.cpp')) + glob.glob(os.path.join(GENERATED, '*.h'))):
        with open(path, newline='') as f:
            text = f.read()
        fixed = fix(path, text)
        if fixed != text:
            with open(path, 'w', newline='') as f:
                f.write(fixed)
        print(os.path.relpath(path, ROOT))


main()
