"""Checks of the project's own C++ sources that a review would otherwise do by eye. harness.py calls these.

- c-cast: a C-style pointer cast, which a search can't tell from any other cast. Write reinterpret_cast, or
  static_cast for void pointers, downcasts and conversion operators.
- aligned-read: a reinterpret_cast to a pointer of a multi-byte type that isn't packed, then dereferenced,
  indexed or used with ->. Image data has no alignment, and UBSan doesn't report a misaligned copy of a whole
  structure, so image bytes are read through ByteReader, a packed type, or readUnaligned for plain integers.
- long-line: a line added since the base revision that is longer than 115 columns.
"""
import os
import re
import subprocess

LIMIT = 115
DIRS = ('common', 'UEFITool', 'UEFIExtract', 'UEFIFind', 'tests', 'fuzzing')
# Vendored and generated code keeps its own style, and C code (and the headers it includes) has no C++ casts
SKIP = re.compile(r'(^|/)(common/(bstrlib|LZMA|Tiano|zlib|brotli|digest|kaitai|generated|crypto)/|'
                  r'common/bounds_safety\.h$|tests/third_party/|QHexView/|autogen/)')
C_CAST = re.compile(r'\((?:const\s+)?[A-Za-z_][A-Za-z_0-9:]*(?:\s+const)?\s*\*+\s*\)\s*(?=[&*(A-Za-z_])')
CXX_CAST = re.compile(r'(\*\s*)?reinterpret_cast<\s*(?:const\s+)?([A-Za-z_][A-Za-z_0-9:]*)\s*\*\s*>\s*\(')
BYTE_TYPES = {'char', 'UINT8', 'INT8', 'CHAR8', 'BOOLEAN', 'uint8_t', 'int8_t', 'Bytef', 'void', 'VOID'}
PACKED = re.compile(r'#pragma\s+pack\s*\(\s*push\s*,\s*1\s*\)(.*?)#pragma\s+pack\s*\(\s*pop\s*\)', re.S)


def own_sources(repo):
    """Repo-relative paths of the C++ sources the rules apply to"""
    out = []
    for d in DIRS:
        for root, _, files in os.walk(os.path.join(repo, d)):
            for f in files:
                path = os.path.relpath(os.path.join(root, f), repo)
                if f.endswith(('.cpp', '.h')) and not SKIP.search(path):
                    out.append(path)
    return sorted(out)


def packed_types(texts):
    """Names of the structures declared between #pragma pack(push, 1) and #pragma pack(pop)"""
    names = set()
    for text in texts:
        for region in PACKED.findall(text):
            names.update(re.findall(r'\}\s*([A-Za-z_]\w*)\s*;', region))
            names.update(re.findall(r'\bstruct\s+([A-Za-z_]\w*)\s*\{', region))
    return names


def strip_code(text):
    """The text with comments and string and character literals blanked, line breaks kept"""
    def blank(m):
        return re.sub(r'[^\n]', ' ', m.group())
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', blank, text, flags=re.S)


def line_of(text, pos):
    return text.count('\n', 0, pos) + 1


def c_casts(text):
    """(line, cast) of every C-style pointer cast"""
    code = strip_code(text)
    return [(line_of(code, m.start()), m.group().strip()) for m in C_CAST.finditer(code)]


def aligned_reads(text, packed):
    """(line, type, how) of every reinterpret_cast to an unpacked multi-byte type that is read through"""
    code = strip_code(text)
    found = []
    for m in CXX_CAST.finditer(code):
        name = m.group(2)
        if name in BYTE_TYPES or name in packed:
            continue
        depth, i = 0, m.end() - 1
        while i < len(code):
            depth += code[i] == '('
            depth -= code[i] == ')'
            if depth == 0:
                break
            i += 1
        after = code[i + 1:].lstrip()
        how = ('dereferenced' if m.group(1) else 'indexed' if after.startswith('[')
               else 'member access' if after.startswith('->') else None)
        if how:
            found.append((line_of(code, m.start()), name, how))
    return found


def git(repo, *args):
    return subprocess.run(['git', '-C', repo] + list(args), capture_output=True, text=True, check=True,
                          errors='surrogateescape').stdout


def long_lines(repo, base, paths):
    """(path, line, length) of lines added since base, in tracked changes and untracked files, over LIMIT"""
    found, path, number = [], None, 0
    for line in git(repo, 'diff', '-U0', '--no-color', base, '--', *paths).split('\n'):
        if line.startswith('+++ '):
            path = line[6:] if line.startswith('+++ b/') else None
        elif line.startswith('@@'):
            number = int(re.match(r'@@ -\S+ \+(\d+)', line).group(1))
        elif line.startswith('+') and path:
            if len(line) - 1 > LIMIT:
                found.append((path, number, len(line) - 1))
            number += 1
    for path in git(repo, 'ls-files', '--others', '--exclude-standard', '--', *paths).split('\n'):
        if path:
            with open(os.path.join(repo, path), errors='surrogateescape') as f:
                lengths = [len(l.rstrip('\n')) for l in f]
            found += [(path, n, length) for n, length in enumerate(lengths, 1) if length > LIMIT]
    return found


def lint(repo, base='HEAD'):
    """Every finding, as 'rule path:line: detail' lines"""
    paths = own_sources(repo)
    texts = {p: open(os.path.join(repo, p), errors='surrogateescape').read() for p in paths}
    packed = packed_types(texts[p] for p in paths if p.endswith('.h'))
    out = []
    for p in paths:
        out += ['c-cast %s:%d: %s' % (p, n, cast) for n, cast in c_casts(texts[p])]
        out += ['aligned-read %s:%d: %s %s' % (p, n, name, how)
                for n, name, how in aligned_reads(texts[p], packed)]
    out += ['long-line %s:%d: %d columns' % f for f in long_lines(repo, base, paths)]
    return out
