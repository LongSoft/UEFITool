"""Checks of the project's own sources that a review would otherwise do by eye. harness.py calls these.

- c-cast: a C-style pointer cast, which a search can't tell from any other cast. Write reinterpret_cast, or
  static_cast for void pointers, downcasts and conversion operators.
- aligned-read: a reinterpret_cast to a pointer of a multi-byte type that isn't packed, then dereferenced,
  indexed or used with ->. Image data has no alignment, and UBSan doesn't report a misaligned copy of a whole
  structure, so image bytes are read through ByteReader, a packed type, or readUnaligned for plain integers.
- long-line: a line added since the base revision that is longer than 115 columns.
- format: lines changed since the base revision, or new files, that clang-format would change with the
  repository's .clang-format. Older lines keep their style; format_changed formats only what changed.

The cast rules skip C code (crypto, digests, bounds_safety.h), which has no C++ casts.
"""
import os
import re
import shutil
import subprocess

LIMIT = 115
DIRS = ('common', 'UEFITool', 'UEFIExtract', 'UEFIFind', 'tests', 'fuzzing')
# Vendored and generated code keeps its own style
SKIP = re.compile(r'(^|/)(common/(bstrlib|LZMA|Tiano|zlib|brotli|kaitai|generated)/|'
                  r'tests/third_party/|QHexView/|autogen/)')
C_CODE = re.compile(r'(\.c$|^common/(crypto|digest)/|^common/bounds_safety\.h$)')
# The major version .clang-format was written against; other versions break some lines differently
CLANG_FORMAT_MAJOR = 23
C_CAST = re.compile(r'\((?:const\s+)?[A-Za-z_][A-Za-z_0-9:]*(?:\s+const)?\s*\*+\s*\)\s*(?=[&*(A-Za-z_])')
CXX_CAST = re.compile(r'(\*\s*)?reinterpret_cast<\s*(?:const\s+)?([A-Za-z_][A-Za-z_0-9:]*)\s*\*\s*>\s*\(')
BYTE_TYPES = {'char', 'UINT8', 'INT8', 'CHAR8', 'BOOLEAN', 'uint8_t', 'int8_t', 'Bytef', 'void', 'VOID'}
PACKED = re.compile(r'#pragma\s+pack\s*\(\s*push\s*,\s*1\s*\)(.*?)#pragma\s+pack\s*\(\s*pop\s*\)', re.S)


def own_sources(repo):
    """Repo-relative paths of the project's own C and C++ sources"""
    out = []
    for d in DIRS:
        for root, _, files in os.walk(os.path.join(repo, d)):
            for f in files:
                path = os.path.relpath(os.path.join(root, f), repo)
                if f.endswith(('.cpp', '.h', '.c')) and not SKIP.search(path):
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


# Folders built with Qt in some build: a QByteArray from toLocal8Bit() can't go through usprintf's varargs
QT_FOLDERS = ('common/', 'UEFITool/')


def qt_varargs(text):
    """Lines of usprintf calls that pass toLocal8Bit(). Non-Qt builds take its const char*, but in Qt builds
    it is a QByteArray, which can't go through varargs (-Wnon-pod-varargs): concatenate UStrings instead."""
    code, found = strip_code(text), []
    for m in re.finditer(r'\busprintf\s*\(', code):
        depth, i = 1, m.end()
        while i < len(code) and depth:
            depth += {'(': 1, ')': -1}.get(code[i], 0)
            i += 1
        if '.toLocal8Bit()' in code[m.end():i]:
            found.append(line_of(code, m.start()))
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


def clang_format_tools():
    """(git-clang-format, clang-format), or None: UEFITOOL_CLANG_FORMAT names clang-format, otherwise PATH and
    Homebrew's LLVM, which isn't on PATH; git-clang-format is taken from beside clang-format, then from PATH"""
    named = os.environ.get('UEFITOOL_CLANG_FORMAT')
    candidates = [named] if named else [shutil.which('clang-format'), '/opt/homebrew/opt/llvm/bin/clang-format',
                                        '/usr/local/opt/llvm/bin/clang-format']
    for binary in candidates:
        if binary and os.access(binary, os.X_OK):
            script = os.path.join(os.path.dirname(binary), 'git-clang-format')
            script = script if os.access(script, os.X_OK) else shutil.which('git-clang-format')
            return (script, binary) if script else None
    return None


def clang_format_major(binary):
    found = re.search(r'version (\d+)', subprocess.run([binary, '--version'], capture_output=True,
                                                        text=True).stdout)
    return int(found.group(1)) if found else None


def format_changed(repo, base='HEAD', staged=False, check=False):
    """Formats the lines of the own sources changed since base, and untracked own sources whole; returns the
    files changed, or with check the files that would change. With staged it checks the staged lines only:
    git-clang-format won't write the index while the working tree holds other changes."""
    tools = clang_format_tools()
    if not tools:
        raise RuntimeError('clang-format not found: install LLVM or set UEFITOOL_CLANG_FORMAT')
    if staged and not check:
        raise ValueError('staged lines can only be checked')
    script, binary = tools
    paths = own_sources(repo)
    # --force writes files with unstaged changes: it formats the working tree's own version of them
    args = [script, '--binary', binary] + (['--staged'] if staged else []) + (['--diff'] if check else ['--force'])
    r = subprocess.run(args + [base, '--'] + paths, cwd=repo, capture_output=True, text=True,
                       errors='surrogateescape')
    if r.returncode not in (0, 1):
        raise RuntimeError('git-clang-format failed: ' + (r.stderr or r.stdout).strip())
    if check:
        files = re.findall(r'^diff --git a/(\S+) ', r.stdout, re.M)
    else:
        files = [l.strip() for l in r.stdout.split('changed files:', 1)[-1].split('\n')
                 if 'changed files:' in r.stdout and l.strip()]
    if not staged:
        for path in git(repo, 'ls-files', '--others', '--exclude-standard', '--', *paths).split('\n'):
            if not path:
                continue
            full = os.path.join(repo, path)
            with open(full, errors='surrogateescape') as f:
                old = f.read()
            new = subprocess.run([binary, '--style=file', '--assume-filename=' + full], input=old, cwd=repo,
                                 capture_output=True, text=True, errors='surrogateescape', check=True).stdout
            if new != old:
                files.append(path)
                if not check:
                    with open(full, 'w', errors='surrogateescape') as f:
                        f.write(new)
    return sorted(files)


def lint(repo, base='HEAD'):
    """Every finding, as 'rule path:line: detail' lines"""
    paths = own_sources(repo)
    texts = {p: open(os.path.join(repo, p), errors='surrogateescape').read() for p in paths}
    packed = packed_types(texts[p] for p in paths if p.endswith('.h'))
    out = []
    for p in paths:
        if C_CODE.search(p):
            continue
        out += ['c-cast %s:%d: %s' % (p, n, cast) for n, cast in c_casts(texts[p])]
        out += ['aligned-read %s:%d: %s %s' % (p, n, name, how)
                for n, name, how in aligned_reads(texts[p], packed)]
        if p.startswith(QT_FOLDERS):
            out += ['qt-varargs %s:%d: usprintf gets toLocal8Bit(), a QByteArray in Qt builds' % (p, n)
                    for n in qt_varargs(texts[p])]
    out += ['long-line %s:%d: %d columns' % f for f in long_lines(repo, base, paths)]
    if os.path.exists(os.path.join(repo, '.clang-format')):
        if clang_format_tools():
            out += ['format %s: changed lines clang-format would change (harness.py format)' % p
                    for p in format_changed(repo, base, check=True)]
        else:
            out.append('format: clang-format not found; install LLVM or set UEFITOOL_CLANG_FORMAT')
    return out
