"""Checks of the project's own sources that a review would otherwise do by eye. harness.py calls these.

- c-cast: a C-style pointer cast, or a C-style conversion to a string or byte array class, which a search can't
  tell from any other cast. Write reinterpret_cast, or static_cast for void pointers, downcasts and conversion
  operators. Qualifiers and macros such as z_const may stand before the type.
- bits-ternary: a ?: whose two results are LittleEndianBits fields. MSVC finds no common type of two bit fields
  of different shifts or widths and stops (C2446), and GCC and Clang don't mind, so cast both results.
- aligned-read: a reinterpret_cast to a pointer of a multi-byte type that isn't packed, then dereferenced,
  indexed or used with ->. Image data has no alignment, and UBSan doesn't report a misaligned copy of a whole
  structure, so image bytes are read through ByteReader, a packed type, or readUnaligned for plain integers.
- long-line: a line added since the base revision that is longer than 115 columns, unless its text was
  already in a line that long at the base, as an old string a reformat can't split. It reads the sources, the
  Python scripts, the CMake and Meson build files, and the texts for agents (tables and front matter left out).
- spelling: an added line holding a term in a spelling the project doesn't use, such as brute-force without
  its dash, matched across a line break and the comment or string marks around it.
- message-number: a number of a message (common/messages.h and the headers of formats) that two messages
  have, that the code doesn't use in exactly one place, or that the .md files of common/ don't list exactly once
- host-integer: a field of a packed structure in a header that keeps the host's byte order, a plain integer of
  two bytes or more or a named C++ bit field. Images are little-endian and a host may be big-endian, so such a
  field has an LE_ type, and some bits of an integer are LittleEndianBits members of a union
  (common/littleendian.h). Unnamed bit fields are padding and stay as they are.
- source-list: the lists of sources of the build systems don't agree, a program builds tests, or a format lacks
  its header, its .md file or its tests (sourcelists.py)
- label: an added line of common/ with an info label that isn't written as words (info_audit.label_fault), such
  as "NumBlocks" or "Region id", or such a label given to a call of ItemInfo, tests left out. Labels that come
  from the image show only in a check's brute-force run.
- shape: changed lines that break the rules for code that is easy to read (shape.py)
- structure: a structure that two sources define outside of an anonymous namespace. The linker takes the code of
  one for both, and what that breaks shows far away from them
- qt-word: a name in common/ that is a macro of Qt, such as slots, so the GUI doesn't build with it
- whitespace: what git diff --check finds in the added lines, in the copies of libraries too
- empty-lines: a second empty line added behind another one, which clang-format sees only when it formats both
- page: a page of a skill with a heading right below a text, or that names a page or a section that isn't there
- format: lines changed since the base revision, or new files, that clang-format would change with the
  repository's .clang-format. Older lines keep their style; format_changed formats only what changed.
- format-unstable: a changed file that clang-format lays out differently on a second pass, as it does with
  some declarations followed by an overlong comment. No pass leaves it alone, so builds and diffs never show it.
- gui-keys (reported as menu and shortcut): an entry of a menu of UEFITool/uefitool.ui without an access key (the
  letter after &) or without a shortcut in the form and the code, two entries of one menu with the same access key,
  one shortcut held by two actions, as Qt then picks one without a word, or a shortcut that a system keeps for
  itself. A menu that the code puts together from the entries of others is judged as a whole.
- submenu: an action that is given a submenu in the code, as Qt on macOS leaves the old entry in the menu once the
  action loses it again
- menu-entry: an entry that the code adds to a menu without an access key, or with the one of another entry there
- unpacked: a structure that a header with packed ones declares outside of its packing, which works only as long
  as its fields happen to be aligned
- host-copy: memcpy of image bytes into a plain integer of two bytes or more, tests included. It gives the value on
  a little-endian host only: copy into an LE_ type, or read with readUnaligned
- zero-byte: a source that holds a real zero byte, as a script writes one for \\0. It compiles without a word
- qt-varargs: usprintf given toLocal8Bit(), a QByteArray in Qt builds, which can't go through varargs
- local-text: a std::string made of toLocal8Bit(), which with Qt on Windows is the code page of the system, so
  letters of other languages become question marks in files and reports. No test on another system shows it
- unset-read: a variable without a start value whose first read throws the result away, so it stays unset when the
  data end too early, or an LE_ integer without one that a read fills. GCC 11 warns about some of these even when
  the result is checked, and clang doesn't
- two-draws: a statement of a test that draws two made-up numbers. Compilers call the arguments of a function in
  different orders, so the data differ between them
- qt-byte: a byte of a changeable UByteArray in a CHECK or REQUIRE by [], which gives an object that doctest can't
  print with Qt 5. Use at()
- test-namespace: a unit test source whose tests don't stand in one anonymous namespace, so local types of
  tests in two files get the same name and share one destructor

The cast rules skip C code (crypto, bounds_safety.h), which has no C++ casts.
"""
import collections
import os
import re
import shutil
import subprocess
import xml.etree.ElementTree as ET

import info_audit
import shape
import sourcelists

LIMIT = 115
DIRS = ('common', 'UEFITool', 'UEFIExtract', 'UEFIBuild', 'tests')
# Vendored code keeps its own style
SKIP = re.compile(r'(^|/)(common/third-party/|'
                  r'tests/third_party/|QHexView/|autogen/)')
C_CODE = re.compile(r'(\.c$|^common/crypto/|^common/bounds_safety\.h$)')
# The major version .clang-format was written against; other versions break some lines differently
CLANG_FORMAT_MAJOR = 23
C_CAST = re.compile(r'\((?:[A-Za-z_][A-Za-z_0-9]*\s+)*[A-Za-z_][A-Za-z_0-9:]*(?:\s+const)?\s*\*+\s*\)'
                    r'\s*(?=[&*(A-Za-z_])')
# A conversion to a class, which a declaration's unnamed parameter or a macro's argument only looks like
CLASS_CAST = re.compile(r'(?<![\w>)\]])\((?:const\s+)?(?:QString|QByteArray|UString|UByteArray|std::string)\)'
                        r'(?=\s*[A-Za-z_(])(?!\s*(?:const|override|noexcept)\b)')
CXX_CAST = re.compile(r'(\*\s*)?reinterpret_cast<\s*(?:const\s+)?([A-Za-z_][A-Za-z_0-9:]*)\s*\*\s*>\s*\(')
BIT_FIELD = re.compile(r'LittleEndianBits<\s*\w+\s*,\s*\d+\s*,\s*\d+\s*>\s*(\w+)\s*;')
TERNARY_RESULTS = re.compile(r'\?\s*([\w.\[\]>-]+?)\s*:\s*([\w.\[\]>-]+?)\s*[;,)]')
BYTE_TYPES = {'char', 'UINT8', 'INT8', 'CHAR8', 'BOOLEAN', 'uint8_t', 'int8_t', 'Bytef', 'void', 'VOID'}
PACKED = re.compile(r'#pragma\s+pack\s*\(\s*push\s*,\s*1\s*\)(.*?)#pragma\s+pack\s*\(\s*pop\s*\)', re.S)


def is_own_source(path):
    """Whether a repo-relative path is one of the project's own C and C++ sources"""
    return (path.startswith(tuple(d + '/' for d in DIRS)) and path.endswith(('.cpp', '.h', '.c'))
            and not SKIP.search(path))


def own_sources(repo):
    """Repo-relative paths of the project's own C and C++ sources"""
    out = []
    for d in DIRS:
        for root, _, files in os.walk(os.path.join(repo, d)):
            for f in files:
                path = os.path.relpath(os.path.join(root, f), repo)
                if is_own_source(path):
                    out.append(path)
    return sorted(out)


def skill_sources(repo):
    """Repo-relative paths of the C and C++ sources of the skills. They follow the style, but not the rules for the
    code of the programs"""
    top = os.path.join(repo, '.claude', 'skills')
    return sorted(os.path.relpath(os.path.join(root, f), repo) for root, _, files in os.walk(top) for f in files
                  if f.endswith(('.cpp', '.h', '.c')))


def packed_types(texts):
    """Names of the structures declared between #pragma pack(push, 1) and #pragma pack(pop)"""
    names = set()
    for text in texts:
        for region in PACKED.findall(text):
            names.update(re.findall(r'\}\s*([A-Za-z_]\w*)\s*;', region))
            names.update(re.findall(r'\bstruct\s+([A-Za-z_]\w*)\s*\{', region))
    return names


strip_code = shape.strip_code
# Structures of image data have names in capitals; the parser's own helper types don't
IMAGE_STRUCT = re.compile(r'\}\s*([A-Z][A-Z0-9]*_[A-Z0-9_]+)\s*;')


def unpacked_structs(text):
    """(line, name) of the structures a header with packed ones declares outside of its packing. They work as long
    as their fields happen to be aligned, so no test notices before one isn't"""
    if not PACKED.search(text):
        return []
    blank = PACKED.sub(lambda m: re.sub(r'[^\n]', ' ', m.group(0)), strip_code(text))
    return [(line_of(blank, m.start(1)), m.group(1)) for m in IMAGE_STRUCT.finditer(blank)
            if not re.search(r'\benum\b[^;{}]*\{[^{}]*$', blank[:m.start()])]


# A field of a packed structure that keeps the host's byte order: a plain integer of two bytes or more, or a
# named C++ bit field, whose bits compilers put at the other end on a big-endian host. Padding has no value
HOST_INTEGER = re.compile(r'^\s*(?:const\s+)?(?:U?INT(?:16|32|64)|CHAR16)\s+([A-Za-z_]\w*)'
                          r'\s*(?:\[[^\]]*\]\s*)*(?:;|\\|$)')
NAMED_BITS = re.compile(r'^\s*U?INT(?:8|16|32|64)\s+([A-Za-z_]\w*)\s*:\s*\w+\s*[;,\\]')


def host_integers(text):
    """(line, name) of the fields of packed structures that keep the host's byte order instead of the image's"""
    code = strip_code(text)
    found = []
    for region in PACKED.finditer(code):
        first = line_of(code, region.start(1))
        for offset, line in enumerate(region.group(1).split('\n')):
            match = HOST_INTEGER.match(line) or NAMED_BITS.match(line)
            if match:
                found.append((first + offset, match.group(1)))
    return found


COPY_INTO = re.compile(r'\bmemcpy\(\s*&(\w+)\s*,')
HOST_TYPE = re.compile(r'(?:U?INT(?:16|32|64)|CHAR16|u?int(?:16|32|64)_t|size_t)')


def host_copies(text):
    """(line, name) of every memcpy into a plain integer, by the last declaration of its name above"""
    code = strip_code(text)
    found = []
    for m in COPY_INTO.finditer(code):
        declared = re.findall(r'\b([A-Za-z_]\w*)\s+%s\s*[=;{,)]' % m.group(1), code[:m.start()])
        if declared and HOST_TYPE.fullmatch(declared[-1]):
            found.append((line_of(code, m.start()), m.group(1)))
    return found


def zero_bytes(text):
    """The lines that hold a real zero byte"""
    return [n for n, line in enumerate(text.split('\n'), 1) if '\0' in line]


def line_of(text, pos):
    return text.count('\n', 0, pos) + 1


def bit_field_names(headers):
    """Names of the LittleEndianBits members declared in the headers"""
    names = set()
    for text in headers:
        names.update(BIT_FIELD.findall(strip_code(text)))
    return names


def bits_ternaries(text, names):
    """(line, results) of every ?: whose two results are bit fields, by their member names"""
    code = strip_code(text)
    found = []
    for m in TERNARY_RESULTS.finditer(code):
        first, second = (re.split(r'\.|->', result)[-1] for result in m.groups())
        if first in names and second in names:
            found.append((line_of(code, m.start()), '%s : %s' % m.groups()))
    return found


def c_casts(text):
    """(line, cast) of every C-style pointer cast and conversion to a class"""
    code = strip_code(text)
    found = list(C_CAST.finditer(code)) + list(CLASS_CAST.finditer(code))
    return [(line_of(code, m.start()), m.group().strip()) for m in sorted(found, key=lambda m: m.start())]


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
WITHOUT_QT = ('common/ustring.cpp', 'common/filesystem.cpp')  # Such conversions there are for builds without Qt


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


def function_bodies(code):
    """(offset, text) of what stands in the braces of each function, which close in the first column"""
    return [(m.start(), m.group(0)) for m in re.finditer(r'^\{\n.*?^\}', code, re.M | re.S)]


def local_strings(text):
    """The lines where a std::string is made of toLocal8Bit(). With Qt on Windows that is the code page of the
    system, which has no letters of other languages, while the project's strings are UTF-8"""
    return [line_of(text, m.start()) for m in re.finditer(r'\bstd::string\b[^;{}]*?\btoLocal8Bit\(', text)]


def unset_reads(text):
    """(line, name) of the variables without a start value that a read fills, if they are LE_ integers or the
    result of the read is thrown away"""
    code, found = strip_code(text), []
    for start, body in function_bodies(code):
        for m in re.finditer(r'^ +(LE_U?INT\d+)?[A-Z0-9_]* (\w+);$', body, re.M):
            read = re.search(r'(\(void\)[^;\n]*)?\bread(?:Array)?\([^;]*?\b%s\)' % m.group(2), body[m.end():])
            if read and (m.group(1) or read.group(1)):
                found.append((line_of(code, start + m.start(2)), m.group(2)))
    return found


def doubled_draws(text):
    """Lines of the statements that draw two made-up numbers"""
    code = strip_code(text)
    return [line_of(code, m.start() + len(m.group(0)) - len(m.group(0).lstrip()))
            for m in re.finditer(r'[^;{}]+', code) if len(re.findall(r'\bnext\(', m.group(0))) > 1]


def changeable_bytes(text):
    """(line, name) of the checks that take a byte of a UByteArray that isn't const by []"""
    code, found = strip_code(text), []
    for start, body in function_bodies(code):
        for name in set(re.findall(r'^ +UByteArray (\w+)\b', body, re.M)):
            found += [(line_of(code, start + m.start()), name)
                      for m in re.finditer(r'\b(?:CHECK|REQUIRE)(?:_FALSE)?\([^;]*?\b%s\[' % name, body)]
    return sorted(found)


def git(repo, *args):
    return subprocess.run(['git', '-C', repo] + list(args), capture_output=True, text=True, check=True,
                          errors='surrogateescape').stdout


def added_lines(repo, base, paths=()):
    """(path, line number, text) of the lines added since base, in tracked changes and untracked files"""
    path, number = None, 0
    for line in git(repo, 'diff', '-U0', '--no-color', base, '--', *paths).split('\n'):
        if line.startswith('+++ '):
            path = line[6:] if line.startswith('+++ b/') else None
        elif line.startswith('@@'):
            number = int(re.match(r'@@ -\S+ \+(\d+)', line).group(1))
        elif line.startswith('+') and path:
            yield path, number, line[1:]
            number += 1
    for path in git(repo, 'ls-files', '--others', '--exclude-standard', '--', *paths).split('\n'):
        full = os.path.join(repo, path)
        if path and os.path.isfile(full) and os.path.getsize(full) < (1 << 20):
            with open(full, errors='surrogateescape') as f:
                for n, l in enumerate(f, 1):
                    yield path, n, l.rstrip('\n')


def squashed(text):
    return re.sub(r'\s+', '', text)


def long_lines(repo, base, paths):
    """(path, line, length) of lines added since base over LIMIT, leaving out a line whose text was already in
    a line over LIMIT at the base: a reformat re-indents old long strings and comments it can't split"""
    found, old = [], {}
    for path, number, text in added_lines(repo, base, paths):
        if len(text) <= LIMIT or (path.endswith('.md') and text.startswith(('|', 'description:'))):
            continue
        if path not in old:
            r = subprocess.run(['git', '-C', repo, 'show', '%s:%s' % (base, path)], capture_output=True,
                               text=True, errors='surrogateescape')
            old[path] = [squashed(l) for l in r.stdout.split('\n') if len(l) > LIMIT] if not r.returncode else []
        if not any(squashed(text) in l for l in old[path]):
            found.append((path, number, len(text)))
    return found


# Build files and scripts follow the line limit too; vendored trees have none of them
OTHER_LINES = ('*.py', 'CMakeLists.txt', '*/CMakeLists.txt', '*.cmake', 'meson.build', '*/meson.build',
               '.claude/skills/*.h', '.claude/skills/*.c', '.claude/skills/*.cpp')
AGENT_TEXTS = ('AGENTS.md', '.claude/skills/*.md')

# One spelling per term: the pattern of the spelling the project doesn't use, and the one it does. The gap
# between the words takes a line break with the comment or string marks of the next line, and the snapshot
# section header '## brute force' keeps its old spelling
SPELLINGS = [
    (re.compile(r'(?<!## )\bbrute(?:[ \t]+|[ \t]*\n[\s#/*"\'|]*)force\b', re.I), 'brute-force'),
    # The companies behind firmware
    (re.compile(r'\bmakers?\b'), 'vendor" or "manufacturer'),
]


def misspelled(repo, base):
    """(path, line, preferred term) for each term spelled the way SPELLINGS rules out that starts or ends on a
    line added since base"""
    added = {}
    for path, number, _ in added_lines(repo, base):
        added.setdefault(path, set()).add(number)
    found = []
    for path, numbers in sorted(added.items()):
        full = os.path.join(repo, path)
        if SKIP.search(path) or not os.path.isfile(full):
            continue
        with open(full, errors='surrogateescape') as f:
            text = f.read()
        for rx, preferred in SPELLINGS:
            for m in rx.finditer(text):
                first, last = line_of(text, m.start()), line_of(text, m.end())
                if first in numbers or last in numbers:
                    found.append((path, first, preferred))
    return found


STRING = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
# A label starts a string or a line of it. One that starts in lower case goes on with the line of another string
STRING_LABEL = re.compile(r'(?:^|\\n|, )([A-Z](?:[^:"\\%,(]|\([^)"\\%]*\)){0,80})(?::(?=$| |\\n|%)| \($)')

MESSAGE_CALL = re.compile(r'\bmsg(?:Info|Warning|Error)\(')


# The label is the first argument of these, on the line of the call or alone on the next one
INFO_CALL = re.compile(r'\.(?:text|number|hex|size|range|yesNo|named|names|numbers|phrases|bits|bitsByMask|result|'
                       r'notVerified|checksum|hash|rows|addKey)\(\s*$')


def call_label(lines, number):
    """The label that a call of ItemInfo gets on this line, or None"""
    for m in STRING.finditer(lines[number - 1]):
        before = lines[number - 1][:m.start()]
        if INFO_CALL.search(before if before.strip() or number < 2 else lines[number - 2].rstrip()):
            return m.group(1)
    return None


def in_message(lines, number):
    """Whether the line is part of a call that adds a message, whose text is a sentence and has no labels"""
    statement = '\n'.join(lines[max(0, number - 8):number])
    call = list(MESSAGE_CALL.finditer(statement))
    return bool(call) and ';' not in statement[call[-1].end():statement.rfind('\n') + 1]


def wrong_labels(repo, base):
    """(path, line, label, word at fault) of the info labels on lines added since base not written as words"""
    found, sources = [], {}
    for path, number, text in added_lines(repo, base, ('common/*.cpp', 'common/*.h')):
        # The texts of a test are mostly bytes of an image it makes, such as what real firmware prints
        if SKIP.search(path) or path.endswith('_tests.cpp') or text.lstrip().startswith('//'):
            continue
        # The writers of JSON name fields of a format, with calls of the same names as ItemInfo's
        if path.startswith('common/utef/'):
            continue
        if path not in sources:
            with open(os.path.join(repo, path), encoding='utf-8', errors='replace') as f:
                sources[path] = f.read().split('\n')
        if in_message(sources[path], number):
            continue
        labels = [label for string in STRING.findall(text) for label in STRING_LABEL.findall(string)]
        given = call_label(sources[path], number)
        for label in labels + ([given] if given else []):
            word = info_audit.label_fault(label)
            if word:
                found.append((path, number, label, word))
    return sorted(found)


MESSAGE_FORMAT = re.compile(r'^\s*(\w+) = \d+ \* MESSAGES_PER_FORMAT,', re.M)
MESSAGE_LETTERS = re.compile(r'\{ MessageFormats::(\w+), "(\w+)" \}')
MESSAGE_NAMES = re.compile(r'^namespace (\w+Messages) \{(.*?)^\}', re.M | re.S)
MESSAGE_NUMBER = re.compile(r'^\s*(\w+) = MessageFormats::(\w+) \+ (\d+),', re.M)
# A place that compares a number or decides by it adds no message
MESSAGE_USE = re.compile(r'(?<![=!]= )(?<!\bcase )\b(\w+Messages::\w+)')
MESSAGE_LISTED = re.compile(r'^\| ([A-Z0-9]+-\d{3}) \| \w+ \| (Not used any more: )?', re.M)


def message_number_faults(repo):
    """What is wrong with the numbers of messages. Programs act on them, so each stands for one place in the code
    and is listed once, in common/messages.md or the document of its format"""
    sources = {}
    for folder, _, names in os.walk(os.path.join(repo, 'common')):
        for name in names:
            if name.endswith(('.h', '.cpp', '.md')) and not name.endswith('_tests.cpp'):
                with open(os.path.join(folder, name), encoding='utf-8', errors='replace') as f:
                    sources[os.path.relpath(os.path.join(folder, name), repo)] = f.read()
    found = []
    letters = {}
    for name, text in MESSAGE_LETTERS.findall(sources.get('common/messages.cpp', '')):
        twins = [n for n, t in letters.items() if t == text]
        if twins:
            found.append('the letters %s stand for %s and %s' % (text, twins[0], name))
        letters[name] = text
    for name in MESSAGE_FORMAT.findall(sources.get('common/messages.h', '')):
        if name not in letters:
            found.append('%s has no letters in messages.cpp' % name)

    numbers = {}
    for path in sorted(sources):
        if not path.endswith('.h'):
            continue
        for space, body in MESSAGE_NAMES.findall(sources[path]):
            for name, format_, number in MESSAGE_NUMBER.findall(body):
                name = '%s::%s' % (space, name)
                if space != format_ + 'Messages':
                    found.append('%s has a number of %s' % (name, format_))
                numbers.setdefault('%s-%03d' % (letters.get(format_, format_), int(number)), []).append(name)

    used = collections.Counter(u for p, s in sources.items() if p.endswith('.cpp') for u in MESSAGE_USE.findall(s))
    listed = collections.Counter()
    removed = set()
    for path, text in sources.items():
        if path.endswith('.md'):
            for number, gone in MESSAGE_LISTED.findall(text):
                listed[number] += 1
                if gone:
                    removed.add(number)
    for number, names in sorted(numbers.items()):
        if len(names) > 1:
            found.append('%s is both %s' % (number, ' and '.join(names)))
            continue
        if used[names[0]] != 1:
            found.append('%s %s is used in %d places of the code, not in one'
                         % (number, names[0], used[names[0]]))
        if listed[number] != 1:
            found.append('%s %s is listed %d times in the .md files, not once'
                         % (number, names[0], listed[number]))
    found += ['%s is listed, but no number in the code' % n for n in sorted(set(listed) - set(numbers) - removed)]
    return found


# MSVC 2017 (v141, which builds the 32-bit Windows release) names a local type of a static function after the
# function alone, without anything of its file. doctest makes every test a static function DOCTEST_ANON_FUNC_<n>,
# and n starts again in every file, so local types of tests in two files get the same name: the linker keeps one
# destructor for all of them, and the tests crash. An anonymous namespace around a test file's content gives the
# names something of their own file
TEST_NAMESPACE = re.compile(r'^namespace \{$', re.M)
TEST_START = re.compile(r'^(TEST_SUITE_BEGIN|TEST_CASE)\b', re.M)
# Comments and literals, whose braces don't count
CODE_NOISE = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)


def closing_brace(text, opening):
    """Where the block whose brace is at the offset ends, or -1"""
    code = CODE_NOISE.sub(lambda m: ' ' * len(m.group(0)), text)
    depth = 0
    for pos in range(opening, len(code)):
        if code[pos] == '{':
            depth += 1
        elif code[pos] == '}':
            depth -= 1
            if depth == 0:
                return pos
    return -1


def outside_test_namespace(text):
    """Whether a unit test source has tests that don't stand in an anonymous namespace, which has to open
    before the first test and close at the end of the file"""
    first = TEST_START.search(text)
    if first is None:
        return False
    opening = TEST_NAMESPACE.search(text)
    if opening is None or first.start() < opening.start():
        return True
    # The comment that often stands behind the last brace counts as nothing
    code = CODE_NOISE.sub(lambda m: ' ' * len(m.group(0)), text)
    return closing_brace(text, opening.end() - 1) != len(code.rstrip()) - 1


ANONYMOUS = re.compile(r'^namespace\s*\{', re.M)
STRUCTURE = re.compile(r'^(?:struct|class)\s+(\w+)\b(?!::)[^;{}()]*\{', re.M)


def shared_code(text):
    """The code of a source with its anonymous namespaces blanked: what the linker sees of it"""
    code = strip_code(text)
    for m in reversed(list(ANONYMOUS.finditer(code))):
        end = closing_brace(code, m.end() - 1)
        if end > 0:
            code = code[:m.start()] + re.sub(r'[^\n]', ' ', code[m.start():end + 1]) + code[end + 1:]
    return code


def doubled_structures(texts):
    """(path, line, name, the other places) of each structure that several of the texts define for the linker. A
    header can have one for each kind of build"""
    places = collections.defaultdict(list)
    for path in sorted(texts):
        code = shared_code(texts[path])
        for m in STRUCTURE.finditer(code):
            places[m.group(1)].append((path, line_of(code, m.start())))
    return [(path, line, name, ', '.join('%s:%d' % p for p in found if p[0] != path))
            for name, found in places.items() for path, line in found if any(p[0] != path for p in found)]


# "emit changed();" is what the macro is for, and builds without Qt define an empty one
QT_WORD = re.compile(r'(?<!define )\b(slots|signals|emit|foreach|forever)\b(?!\s+\w+\()')


def qt_words(text):
    """(line, word) of the names that are macros where a source is built with Qt's headers"""
    code = strip_code(text)
    return [(line_of(code, m.start()), m.group(1)) for m in QT_WORD.finditer(code)]


def double_empty_lines(repo, base, paths):
    """(path, line) of the empty lines added behind another empty one"""
    found = []
    for path, number, text in added_lines(repo, base, paths):
        if text.strip() or number < 2:
            continue
        with open(os.path.join(repo, path), errors='surrogateescape') as f:
            if not f.read().split('\n')[number - 2].strip():
                found.append((path, number))
    return found


def whitespace_faults(repo, base):
    """'path:line: what' for what git refuses in the lines added since base, copied files included, such as a
    license that ends in an empty line"""
    new = git(repo, 'ls-files', '--others', '--exclude-standard').splitlines()
    out = []
    for what in [[base]] + [['--no-index', os.devnull, path] for path in new]:
        r = subprocess.run(['git', '-C', repo, 'diff', '--check'] + what, capture_output=True, text=True,
                           errors='surrogateescape')
        out += [line for line in r.stdout.splitlines() if re.match(r'[^+\- ].*:\d+: ', line)]
    return sorted(out)


PAGES = '.claude/skills'
HEADING = re.compile(r'^#{1,6} +(.*?)\s*$')
PAGE_NAMED = re.compile(r'`(references/[\w-]+\.md)`(?:,\s+([A-Z][^).,;`|]*))?')


def headings(lines):
    """[(line, title)] of a page, without the comments in its blocks of code"""
    found, in_code = [], False
    for n, line in enumerate(lines, 1):
        if line.lstrip().startswith('```'):
            in_code = not in_code
        title = None if in_code else HEADING.match(line)
        if title:
            found.append((n, title.group(1)))
    return found


def page_faults(repo):
    """(path, line, what is wrong) of the skills' pages. Whoever follows a pointer to a section that has moved
    finds nothing, and takes the rule for gone"""
    pages = {}
    for folder, _, names in os.walk(os.path.join(repo, PAGES)):
        for name in names:
            if name.endswith('.md'):
                with open(os.path.join(folder, name), encoding='utf-8') as f:
                    pages[os.path.relpath(os.path.join(folder, name), repo)] = f.read()
    found = []
    for path, text in sorted(pages.items()):
        lines = text.split('\n')
        found += [(path, n, 'no empty line above the heading "%s"' % title) for n, title in headings(lines)
                  if n > 1 and lines[n - 2].strip()]
        root = path.split('/references/')[0] if '/references/' in path else os.path.dirname(path)
        for m in PAGE_NAMED.finditer(text):
            line = line_of(text, m.start())
            # A page of this skill, or else one of another that the text names
            named = [root + '/' + m.group(1)] + [p for p in sorted(pages) if p.endswith('/' + m.group(1))]
            page = next((pages[p] for p in named if p in pages), None)
            if page is None:
                found.append((path, line, 'no page ' + m.group(1)))
                continue
            titles = [title for _, title in headings(page.split('\n'))]
            for name in re.split(r'\s+and\s+', ' '.join((m.group(2) or '').split())):
                if name and not any(title.startswith(name) for title in titles):
                    found.append((path, line, '%s has no section "%s"' % (m.group(1), name)))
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
    paths = own_sources(repo) + skill_sources(repo)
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


def access_key(text):
    """The letter after a single & in a menu text, lower case; && is a literal ampersand"""
    m = re.search(r'(?<!&)&([^&\s])', text.replace('&&', ''))
    return m.group(1).lower() if m else None


# Shortcuts that don't reach the program, or do something else in all of them. Ctrl is the Command key on macOS
SYSTEM_KEYS = {
    'Ctrl+Alt+D': 'macOS shows or hides the Dock with it, and GNOME the desktop',
    'Ctrl+Alt+L': 'some Linux desktops lock the screen with it',
    'Ctrl+Alt+T': 'some Linux desktops open a terminal with it',
    'Ctrl+H': 'macOS hides the program with it',
    'Ctrl+Alt+H': 'macOS hides the other programs with it',
    'Ctrl+M': 'macOS minimizes the window with it',
    'Ctrl+Alt+M': 'macOS minimizes all windows with it',
    'Ctrl+Shift+Q': 'macOS logs the user out with it',
    'Ctrl+Space': 'macOS opens its search with it',
    'Ctrl+Alt+Space': 'macOS opens a search window with it',
    'Ctrl+Tab': 'macOS switches between programs with it',
    'Ctrl+Shift+3': 'macOS takes a picture of the screen with it',
    'Ctrl+Shift+4': 'macOS takes a picture of the screen with it',
    'Ctrl+Shift+5': 'macOS takes a picture of the screen with it',
    'Ctrl+Alt+Esc': 'macOS lists programs to stop with it',
    'Ctrl+Alt+Del': 'Windows keeps it for itself',
    'Ctrl+Shift+Esc': 'Windows opens the Task Manager with it',
    'Ctrl+Esc': 'Windows opens the Start menu with it',
    'Alt+Tab': 'Windows switches between programs with it',
    'Alt+Esc': 'Windows switches between programs with it',
    'Alt+Space': 'Windows opens the menu of the window with it',
    'Alt+F4': 'Windows closes the window with it',
}


def shared_letters(texts):
    """(letter, names) of each access key that several entries of a menu have, given as {name: text}"""
    holders = {}
    for name, text in texts.items():
        holders.setdefault(access_key(text), []).append(name)
    return [(key, names) for key, names in sorted(holders.items(), key=lambda h: h[0] or '')
            if key and len(names) > 1]


def menu_entry_faults(code):
    """(line, what) of each entry with a fixed text that the code adds to a menu without a letter of its own"""
    out = []
    for start, body in function_bodies(code):
        seen = {}
        for m in re.finditer(r'(\w+)(?:\.|->)addAction\(tr\("([^"]*)"', body):
            menu, text, key = m.group(1), m.group(2), access_key(m.group(2))
            line = line_of(code, start + m.start())
            if not key:
                out.append((line, '"%s" has no access key' % text))
            elif (menu, key) in seen:
                out.append((line, '"%s" shares &%s with "%s"' % (text, key, seen[menu, key])))
            else:
                seen[menu, key] = text
    return out


def changed_submenus(code):
    """The lines that give an action a submenu or take it away, for which Qt on macOS leaves the old entry"""
    return [line_of(code, m.start()) for m in re.finditer(r'^[^/\n]*[aA]ction\w*->setMenu\(', code, re.M)]


def gui_keys(ui_text, codes=None):
    """What is wrong with the access keys and the shortcuts of the menus of a Qt .ui file. codes are the sources
    that go with it, as {path: text}, which can set shortcuts and put menus together from the entries of others"""
    root = ET.fromstring(ui_text)
    codes = codes or {}

    def prop(element, name):
        found = element.find("property[@name='%s']/string" % name)
        return found.text or '' if found is not None else ''

    texts = {a.get('name'): prop(a, 'text') for a in root.iter('action')}
    shortcuts = {}
    for action in root.iter('action'):
        key = prop(action, 'shortcut')
        if key:
            shortcuts.setdefault(key, []).append(action.get('name'))
    set_in_code = {name for code in codes.values()
                   for name in re.findall(r'ui->(\w+)->setShortcuts?\(', code)}
    menus = {m.get('name'): m for m in root.iter('widget') if m.get('class') in ('QMenu', 'QMenuBar')}
    entries = {}
    for menu_name, menu in sorted(menus.items()):
        names = [e.get('name') for e in menu.findall('addaction') if e.get('name') != 'separator']
        entries[menu_name] = {n: texts[n] if n in texts else prop(menus[n], 'title') if n in menus else ''
                              for n in names}
    out = []
    for menu_name, menu in entries.items():
        out += ['menu %s: %s has no access key' % (menu_name, name) for name, text in menu.items()
                if not access_key(text)]
        out += ['menu %s: &%s in %s' % (menu_name, key, ', '.join(names)) for key, names in shared_letters(menu)]
    for path, code in sorted(codes.items()):
        for m in re.finditer(r'ui->(\w+)->actions\(\)(.*?QMenu::exec\([^;]*);', code, re.S):
            menu = {n: texts[n] for n in re.findall(r'ui->(\w+)', m.group(2)) if n in texts}
            menu.update(entries.get(m.group(1), {}))
            out += ['menu %s in %s: &%s in %s' % (m.group(1), path, key, ', '.join(sorted(names)))
                    for key, names in shared_letters(menu)]
    out += ['shortcut %s: %s' % (k, ', '.join(v)) for k, v in sorted(shortcuts.items()) if len(v) > 1]
    with_keys = {name for names in shortcuts.values() for name in names} | set_in_code
    in_menus = {name for menu in entries.values() for name in menu if name in texts}
    out += ['shortcut: %s has none' % name for name in sorted(in_menus - with_keys)]
    out += ['shortcut %s: %s never gets it, as %s' % (key, ', '.join(names), SYSTEM_KEYS[key])
            for key, names in sorted(shortcuts.items()) if key in SYSTEM_KEYS]
    return out


def unstable_layout(binary, repo, paths):
    """Paths whose clang-format output clang-format changes again: some layouts flip on every pass"""
    unstable = []
    for path in paths:
        full = os.path.join(repo, path)
        with open(full, 'rb') as f:
            text = f.read()
        once = subprocess.run([binary, '--style=file', '--assume-filename=' + full], input=text, cwd=repo,
                              capture_output=True, check=True).stdout
        twice = subprocess.run([binary, '--style=file', '--assume-filename=' + full], input=once, cwd=repo,
                               capture_output=True, check=True).stdout
        if once != twice:
            unstable.append(path)
    return unstable


def changed_sources(repo, base):
    """Own sources that differ from base or are untracked"""
    paths = own_sources(repo)
    changed = set(git(repo, 'diff', '--name-only', base, '--', *paths).split())
    changed |= set(git(repo, 'ls-files', '--others', '--exclude-standard', '--', *paths).split())
    return sorted(p for p in changed if os.path.exists(os.path.join(repo, p)))


def removed_test_lines(repo, base):
    """How often each line went away from a file of tests since base"""
    removed = collections.Counter()
    path = ''
    for line in git(repo, 'diff', '-U0', '--no-color', base, '--', '*_tests.cpp').split('\n'):
        if line.startswith('--- '):
            path = line
        elif line.startswith('-') and path:
            removed[line[1:].strip()] += 1
    return removed


def added_numbers(repo, base):
    """The numbers of the lines added since base to each C++ source of ours. Lines of tests that only moved to
    another file of tests keep the shape they have"""
    added = collections.defaultdict(set)
    removed = removed_test_lines(repo, base)
    for path, number, text in added_lines(repo, base, own_sources(repo)):
        if C_CODE.search(path):
            continue
        if path.endswith('_tests.cpp') and removed[text.strip()] > 0:
            removed[text.strip()] -= 1
            continue
        added[path].add(number)
    return dict(added)


def lint(repo, base='HEAD', check_shape=True):
    """Every finding, as 'rule path:line: detail' lines. A commit that only moves code leaves its shape for the
    next one, with check_shape off"""
    return text_findings(repo, base, check_shape) + layout_findings(repo, base)


def text_findings(repo, base, check_shape=True):
    """What the texts of the sources show by themselves, within seconds"""
    paths = own_sources(repo)
    texts = {p: open(os.path.join(repo, p), errors='surrogateescape').read() for p in paths}
    packed = packed_types(texts[p] for p in paths if p.endswith('.h'))
    bit_fields = bit_field_names(texts[p] for p in paths if p.endswith('.h'))
    out = []
    for p in paths:
        out += ['zero-byte %s:%d: a real zero byte; write the escape' % (p, n) for n in zero_bytes(texts[p])]
        if C_CODE.search(p):
            continue
        out += ['host-copy %s:%d: %s gets its value on a little-endian host only; give it an LE_ type, or use '
                'readUnaligned' % (p, n, name) for n, name in host_copies(texts[p])]
        out += ['c-cast %s:%d: %s' % (p, n, cast) for n, cast in c_casts(texts[p])]
        out += ['bits-ternary %s:%d: %s; cast both results to their integer type' % (p, n, results)
                for n, results in bits_ternaries(texts[p], bit_fields)]
        out += ['aligned-read %s:%d: %s %s' % (p, n, name, how)
                for n, name, how in aligned_reads(texts[p], packed)]
        if p.endswith('.h'):
            out += ['unpacked %s:%d: %s is declared outside of #pragma pack(push, 1)' % (p, n, name)
                    for n, name in unpacked_structs(texts[p])]
            out += ['host-integer %s:%d: %s keeps the host\'s byte order; give it an LE_ type, or '
                    'LittleEndianBits in a union for some bits of an integer' % (p, n, name)
                    for n, name in host_integers(texts[p])]
        if p.startswith(QT_FOLDERS):
            out += ['qt-varargs %s:%d: usprintf gets toLocal8Bit(), a QByteArray in Qt builds' % (p, n)
                    for n in qt_varargs(texts[p])]
        if p.startswith(QT_FOLDERS) and p not in WITHOUT_QT:
            out += ['local-text %s:%d: a letter outside of the code page of Windows becomes a ? here; use uToUtf8'
                    % (p, n) for n in local_strings(texts[p])]
        out += ['unset-read %s:%d: %s has no value when the data end too early; give it = { }' % (p, n, name)
                for n, name in unset_reads(texts[p])]
        if p.endswith('_tests.cpp') or p.startswith('tests/'):
            out += ['two-draws %s:%d: draws two made-up numbers, in an order that is up to the compiler' % (p, n)
                    for n in doubled_draws(texts[p])]
            out += ['qt-byte %s:%d: %s[] can\'t be printed with Qt 5; use at()' % (p, n, name)
                    for n, name in changeable_bytes(texts[p])]
        if p.endswith('_tests.cpp') and outside_test_namespace(texts[p]):
            out.append('test-namespace %s: put everything behind the includes into one anonymous namespace, '
                       'or MSVC 2017 gives local types of tests in different files one name' % p)
    out += ['long-line %s:%d: %d columns' % f for f in long_lines(repo, base, paths)]
    out += ['long-line %s:%d: %d columns' % f for f in long_lines(repo, base, OTHER_LINES + AGENT_TEXTS)]
    out += ['spelling %s:%d: write "%s"' % f for f in misspelled(repo, base)]
    out += ['label %s:%d: "%s" is not written as words: %s' % f for f in wrong_labels(repo, base)]
    out += ['message-number ' + f for f in message_number_faults(repo)]
    out += ['source-list ' + f for f in sourcelists.faults(repo)]
    linked = {p: text for p, text in texts.items() if not C_CODE.search(p)}
    out += ['structure %s:%d: %s is defined in %s too; put it into an anonymous namespace' % f
            for f in doubled_structures(linked)]
    out += ['qt-word %s:%d: %s is a macro of Qt' % (p, n, word) for p in linked
            if p.startswith('common/') and not p.endswith('_tests.cpp') for n, word in qt_words(texts[p])]
    out += ['empty-lines %s:%d: a second empty line' % f for f in double_empty_lines(repo, base, paths)]
    out += ['whitespace ' + f for f in whitespace_faults(repo, base)]
    out += ['page %s:%d: %s' % f for f in page_faults(repo)]
    if check_shape:
        out += shape.source_findings(texts, added_numbers(repo, base))
    ui = os.path.join(repo, 'UEFITool', 'uefitool.ui')
    if os.path.exists(ui):
        with open(ui, encoding='utf-8') as f:
            form = f.read()
        codes = {p: texts[p] for p in paths if p.startswith('UEFITool/') and p.endswith('.cpp')}
        out += ['gui-keys UEFITool/uefitool.ui: ' + finding for finding in gui_keys(form, codes)]
        out += ['menu-entry %s:%d: %s' % (p, n, what) for p in codes for n, what in menu_entry_faults(codes[p])]
        out += ['submenu %s:%d: on macOS an action that loses its submenu leaves an old entry in the menu; put '
                'the menuAction() of the submenu into a menu instead' % (p, n)
                for p in codes for n in changed_submenus(codes[p])]
    return out


def layout_findings(repo, base):
    """What clang-format would change, which takes longer"""
    out = []
    if os.path.exists(os.path.join(repo, '.clang-format')):
        if clang_format_tools():
            out += ['format %s: changed lines clang-format would change (harness.py format)' % p
                    for p in format_changed(repo, base, check=True)]
            out += ['format-unstable %s: clang-format lays it out differently on each pass; move an overlong '
                    'trailing comment above its declaration' % p
                    for p in unstable_layout(clang_format_tools()[1], repo, changed_sources(repo, base))]
        else:
            out.append('format: clang-format not found; install LLVM or set UEFITOOL_CLANG_FORMAT')
    return out
