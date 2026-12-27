"""The shape of changed code: the rules of AGENTS.md that make a function easy to read. lint.py calls this.

- ternary: one plain choice as the whole right side of an assignment or a return, on one line, is fine. Found are
  ternaries over several lines, inside of another one, and inside of a call or a longer expression.
- condition: more than 4 parts joined with && and ||. A part of it gets a name in a bool above.
- step: ++ or -- inside of a call, an index or a condition, where it is easily overlooked.
- text: a text of the engine with a line break in its middle. Info texts are built line by line, with ItemInfo.
- clang-tidy's checks for numbers without a name, functions with more than 8 parameters, several variables in one
  declaration, else behind a return, goto, and assignments in conditions. Where code goes more than 4 levels deep
  it gives a hint, which isn't a finding. A number that its place explains needs no name: the length of a field
  in a header, the size a structure is asserted to have, and an index inside an array whose declaration gives its
  length as a number. Test cases (*_tests.cpp) spell out the bytes they expect, so their numbers need no name; the
  helpers and tools of the tests are held to the rule. A level that one of doctest's macros opens isn't counted.
  Each source is checked with the compile commands of the first build that compiles it: root, plain, qt, fuzz.

Every rule looks at lines changed since the base revision only, so older code stays as it is until it is changed.
"""
import collections
import json
import os
import re
import shutil
import subprocess
from concurrent.futures import ThreadPoolExecutor

MAX_PARTS = 4
MAX_PARAMETERS = 8
MAX_LEVELS = 4

# The tree's order of an item's fields is known from all its calls, so this one keeps its twelve parameters
MANY_PARAMETERS = ('addItem',)

# The builds whose compile commands clang-tidy uses: the GUI and tools, then the tests, with and without Qt, and
# the fuzzers
BUILD_NAMES = 'root,plain,qt,fuzz'

INSIDE = 'a ternary inside of a call or an expression'
NESTED = 'one ternary inside of another'
SPREAD = 'a ternary over several lines'

HEAD = re.compile(r'\s*(?:else\s+)?(if|while|for|switch)\s*\(')
# The labels of a switch in front of a statement, whose values can name a scope (Types::Image)
LABEL = re.compile(r'\s*(?:case\b(?:[^:]|::)+:(?!:)|default\s*:)')
STRING_OR_COMMENT = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)


def blank_preprocessor(code):
    """The code without its preprocessor lines, line breaks kept"""
    return re.sub(r'^[ \t]*#(?:[^\n]*\\\n)*[^\n]*', lambda m: re.sub(r'[^\n]', ' ', m.group()), code, flags=re.M)


def statements(code):
    """(start, text) of the statements of code without comments and texts. Braces end a statement, and so does
    a semicolon outside of parentheses: the three parts of a for loop stay together"""
    out, start, depth, outer = [], 0, 0, []
    for pos, char in enumerate(code):
        if char in '([':
            depth += 1
        elif char in ')]':
            depth -= 1
        elif char in '{};' and (char != ';' or depth == 0):
            out.append((start, code[start:pos]))
            start = pos + 1
            if char == '{':
                outer.append(depth)
                depth = 0
            elif char == '}':
                depth = outer.pop() if outer else 0
    out.append((start, code[start:]))
    return [(begin, text) for begin, text in out if text.strip()]


def closing(text, start):
    """The position of the parenthesis that closes the one at start, or the end of the text"""
    depth = 0
    for pos in range(start, len(text)):
        depth += (text[pos] == '(') - (text[pos] == ')')
        if depth == 0:
            return pos
    return len(text)


def segments(text, start=0):
    """(start, text, whether it is a part of a for loop's head) of the expressions of a statement: what if, while,
    for and switch ask, and what follows them"""
    label = LABEL.match(text)
    while label:
        start += label.end()
        text = text[label.end():]
        label = LABEL.match(text)
    head = HEAD.match(text)
    if not head:
        return [(start, text, False)]
    end = closing(text, head.end() - 1)
    asked, begin = [], head.end()
    for part in text[head.end():end].split(';'):
        asked.append((start + begin, part, head.group(1) == 'for'))
        begin += len(part) + 1
    return asked + segments(text[end + 1:], start + end + 1)


def ternary(text):
    """(position, fault) of the ternary of an expression, or None. The one form that is fine is the whole right
    side of an assignment or a return"""
    mark = text.find('?')
    if mark < 0:
        return None
    begin, depth = None, 0
    for pos in range(mark):
        depth += (text[pos] in '([') - (text[pos] in ')]')
        assigns = text[pos] == '=' and text[pos - 1] not in '=!<>' and text[pos + 1] != '='
        if depth == 0 and assigns and begin is None:
            begin = pos + 1
    returns = re.match(r'(?:.*:)?\s*return\b', text, re.S)
    if begin is None and returns:
        begin = returns.end()
    if begin is None or depth != 0:
        return mark, INSIDE
    if '?' in text[mark + 1:]:
        return mark, NESTED
    if '\n' in text[begin:].strip():
        return mark, SPREAD
    return None


def parts(text):
    return 1 + len(re.findall(r'&&|\|\|', text))


def steps(text):
    """Positions of ++ and -- that aren't the whole statement"""
    found = [m.start() for m in re.finditer(r'\+\+|--', text)]
    whole = re.sub(r'^\s*else\b', '', text).strip()
    alone = whole.startswith(('++', '--')) or whole.endswith(('++', '--'))
    return [] if alone and len(found) == 1 and '(' not in whole else found


def line_of(code, pos):
    return code.count('\n', 0, pos) + 1


def faults(code):
    """(kind, line, last line, detail) of every fault in code without comments and texts"""
    code = blank_preprocessor(code)
    out = []
    for start, text in statements(code):
        statement = start + len(text) - len(text.lstrip())
        for begin, expression, in_for in segments(text, start):
            last = begin + len(expression.rstrip())
            found = ternary(expression)
            if found:
                out.append(('ternary', begin + found[0], last, found[1]))
            if parts(expression) > MAX_PARTS:
                out.append(('condition', statement, last, parts(expression)))
            if not in_for:
                out += [('step', begin + pos, last, None) for pos in steps(expression)]
    return [(kind, line_of(code, first), line_of(code, last), detail) for kind, first, last, detail in out]


def ternary_faults(code):
    return [(line, detail) for kind, line, _, detail in faults(code) if kind == 'ternary']


def condition_faults(code):
    return [(line, detail) for kind, line, _, detail in faults(code) if kind == 'condition']


def step_faults(code):
    return [line for kind, line, _, _ in faults(code) if kind == 'step']


def text_faults(source):
    """Lines with a text that has a line break in its middle, or that goes on in the text right behind it"""
    out, before = [], None
    for m in STRING_OR_COMMENT.finditer(source):
        if not m.group().startswith('"'):
            continue
        line = line_of(source, m.start())
        goes_on = before and not source[before.end():m.start()].strip() and before.group().endswith('\\n"')
        if goes_on and line_of(source, before.start()) not in out:
            out.append(line_of(source, before.start()))
        if re.search(r'\\n(?!"$)', m.group()) and line not in out:
            out.append(line)
        before = m
    return out


def strip_code(text):
    """The text with comments and string and character literals blanked, line breaks kept"""
    return STRING_OR_COMMENT.sub(lambda m: re.sub(r'[^\n]', ' ', m.group()), text)


def source_findings(texts, added):
    """Findings on the changed lines: texts by path, and the numbers of the lines added to each"""
    out = []
    words = {'condition': 'a condition with %d parts, at most ' + str(MAX_PARTS) + ' are allowed',
             'ternary': '%s', 'step': '++ or -- inside of a call, an index or a condition'}
    for path in sorted(added):
        if path not in texts:
            continue
        for kind, line, last, detail in faults(strip_code(texts[path])):
            if added[path].intersection(range(line, last + 1)):
                out.append('shape %s:%d: %s' % (path, line, words[kind] % detail if detail else words[kind]))
        if path.startswith('common/') and not path.endswith('_tests.cpp'):
            out += ['shape %s:%d: a text with several lines; add them one by one, with ItemInfo' % (path, line)
                    for line in text_faults(texts[path]) if line in added[path]]
    return out


CHECKS = ('readability-magic-numbers', 'readability-function-size', 'readability-isolate-declaration',
          'readability-else-after-return', 'cppcoreguidelines-avoid-goto', 'bugprone-assignment-in-if-condition')
OPTIONS = {
    'readability-magic-numbers.IgnoredIntegerValues': '1',
    'readability-magic-numbers.IgnorePowersOf2IntegerValues': 'true',
    'readability-magic-numbers.IgnoreBitFieldsWidths': 'true',
    'readability-function-size.LineThreshold': 'none',
    'readability-function-size.StatementThreshold': 'none',
    'readability-function-size.BranchThreshold': 'none',
    'readability-function-size.ParameterThreshold': str(MAX_PARAMETERS),
    'readability-function-size.NestingThreshold': str(MAX_LEVELS),
}
DIAGNOSTIC = re.compile(r'^(.+?):(\d+):(\d+): (warning|error|note): (.*?)(?: \[([\w.,-]+)\])?$')
NUMBER = r'0[xX][0-9A-Fa-f]+|\d+'
# An array with a number for its length, as a field, a variable or a parameter: its type, name and length. A
# statement such as "return table[5];" has a keyword where the type would be
ARRAY = re.compile(r'(?:^|[(,;{])[ \t]*(?:(?:const|static|struct|unsigned|signed)\s+)*([A-Za-z_][\w:<>]*)\s*[*&]?'
                   r'\s+(\w+)\s*\[\s*(%s)[uUlL]*\s*\]\s*(?=[;,)={\[])' % NUMBER, re.M)
KEYWORDS = ('return', 'case', 'else', 'delete', 'throw', 'sizeof', 'new', 'goto')


def opened_by_doctest(diagnostic):
    """Whether a nesting level begins in a macro of doctest: clang-tidy names the macro in the note after it.
    CHECK and REQUIRE expand to blocks of their own, so a test with two loops would be counted five deep"""
    if not diagnostic or diagnostic.group(4) != 'note':
        return False
    if not diagnostic.group(5).startswith('expanded from macro'):
        return False
    return '/tests/third_party/doctest/' in os.path.normpath(diagnostic.group(1))


def read_tidy(repo, output):
    """(findings, hints) of clang-tidy's output, each (path, line, text), with every one listed once"""
    found, hints, function = [], [], None
    diagnostics = [m for m in map(DIAGNOSTIC.match, output.split('\n')) if m]
    for i, m in enumerate(diagnostics):
        if not m.group(1).startswith(repo + '/'):
            continue
        path, number, column = os.path.relpath(m.group(1), repo), int(m.group(2)), int(m.group(3))
        kind, text, check = m.groups()[3:]
        following = diagnostics[i + 1] if i + 1 < len(diagnostics) else None
        if check == 'readability-function-size':
            function = re.search(r"'([^']*)'", text).group(1)
        elif kind != 'note':
            found.append((path, number, text, column))
        elif re.match(r'\d+ parameters', text) and function not in MANY_PARAMETERS:
            found.append((path, number, "function '%s' has %s parameters, at most %d are allowed"
                          % (function, text.split()[0], MAX_PARAMETERS), column))
        elif text.startswith('nesting level') and not opened_by_doctest(following):
            hints.append((path, number, "function '%s' has more than %d levels here" % (function, MAX_LEVELS)))
    return sorted(set(found)), sorted(set(hints))


def is_field_size(path, line, text):
    """Whether the number clang-tidy found is the size of a field, which the structure around it explains: the
    length of an array, or the place and width of some bits of an integer (LittleEndianBits)"""
    number = re.match(r'(\S+) is a magic number', text)
    if not number or not path.endswith('.h'):
        return False
    value = re.escape(number.group(1))
    bits = re.match(r'\s*LittleEndianBits<\w+, (\d+), (\d+)>(\s+\w+;|\s*$)', line)
    field = re.match(r'\s*(\w+)\s+\w+\[%s\];' % value, line)
    return bool((field and field.group(1) not in KEYWORDS)
                or (bits and number.group(1) in bits.groups()))


def is_structure_size(line, text):
    """Whether the number clang-tidy found is the size that a static_assert says a structure has"""
    number = re.match(r'(\S+) is a magic number', text)
    return bool(number) and bool(re.match(r'\s*static_assert\(sizeof\(\w+\) == %s,' % re.escape(number.group(1)),
                                          line))


def integer(spelling):
    """The value of a number as C++ writes it, without the suffix"""
    digits = spelling.rstrip('uUlL')
    return int(digits, 16) if digits[:2] in ('0x', '0X') else int(digits)


def array_lengths(texts):
    """The lengths that declarations in the texts give arrays as numbers, by the arrays' names"""
    lengths = collections.defaultdict(list)
    for text in texts:
        for kind, name, length in ARRAY.findall(text):
            if kind not in KEYWORDS:
                lengths[name].append(integer(length))
    return dict(lengths)


def is_index_inside(line, column, text, in_file, in_headers):
    """Whether the number clang-tidy found at the column is an index inside an array of a fixed length, whose
    declaration explains it. A field of a structure behind its name may be declared in any header, another array
    only in the file itself, so that an array of another function elsewhere doesn't count"""
    number = re.match(r'(\S+) is a magic number', text)
    if not number or not re.fullmatch(NUMBER, number.group(1).rstrip('uUlL')):
        return False
    start, spelling = column - 1, number.group(1)
    before = re.search(r'(\.|->)?\s*(\w+)\s*\[\s*$', line[:start])
    if line[start:start + len(spelling)] != spelling or not before:
        return False
    if not re.match(r'\s*\]', line[start + len(spelling):]):
        return False
    lengths = list(in_file.get(before.group(2), []))
    if before.group(1):
        lengths += in_headers.get(before.group(2), [])
    return bool(lengths) and integer(spelling) < min(lengths)


def clang_tidy():
    """clang-tidy's path, or None: UEFITOOL_CLANG_TIDY names it, otherwise PATH and Homebrew's LLVM"""
    named = os.environ.get('UEFITOOL_CLANG_TIDY')
    candidates = [named] if named else [shutil.which('clang-tidy'), '/opt/homebrew/opt/llvm/bin/clang-tidy',
                                        '/usr/local/opt/llvm/bin/clang-tidy']
    return next((c for c in candidates if c and os.access(c, os.X_OK)), None)


def sources_to_check(added, compiled):
    """The compiled sources to run on: the changed ones, and for a changed header the source of its name"""
    stems = {os.path.splitext(path)[0] for path in added}
    return sorted(path for path in compiled if os.path.splitext(path)[0] in stems)


def unknown_sources(added, compiled):
    """The changed sources that none of the builds compiles, so nothing checks them"""
    return sorted(path for path in added if path.endswith(('.c', '.cpp')) and path not in compiled)


def first_builds(repo, builds):
    """Each source the builds compile, as a path in the repository, with the first of the builds that compiles it.
    A build without compile commands is passed over"""
    found = {}
    for build in builds:
        database = os.path.join(build, 'compile_commands.json')
        if not os.path.exists(database):
            continue
        with open(database) as f:
            for entry in json.load(f):
                path = os.path.relpath(os.path.join(entry['directory'], entry['file']), repo)
                found.setdefault(path, build)
    return found


def is_test_case(path):
    """Whether the source holds test cases, which spell out the bytes they expect"""
    return path.endswith('_tests.cpp')


def is_explained(path, line, column, text, in_file, in_headers):
    """Whether the place of a number explains it, so it needs no name. in_file and in_headers map the arrays of
    the source and of the headers to their lengths"""
    if is_test_case(path) and 'is a magic number' in text:
        return True
    return (is_field_size(path, line, text) or is_structure_size(line, text)
            or is_index_inside(line, column, text, in_file, in_headers))


def header_texts(repo):
    """The texts of the repository's headers, where the fields of its structures are declared"""
    listed = subprocess.run(['git', '-C', repo, 'ls-files', '--', '*.h'], capture_output=True, text=True).stdout
    texts = []
    for path in listed.split('\n'):
        if os.path.isfile(os.path.join(repo, path)):  # One that a change deletes is still listed
            with open(os.path.join(repo, path), errors='surrogateescape') as f:
                texts.append(f.read())
    return texts


def tidy_findings(repo, builds, added):
    """(findings, hints) of clang-tidy on the changed lines, as texts. builds are the folders of the builds whose
    compile commands are used, in this order: root, plain, qt, fuzz"""
    tool, compiled = clang_tidy(), first_builds(repo, builds)
    if not tool or not compiled:
        missing = 'clang-tidy not found'
        if tool:
            missing = 'no compile commands, run harness.py build --only %s' % BUILD_NAMES
        return [], ['shape: %s, so numbers, parameters and levels are not checked' % missing]
    command = [tool, '--quiet', '--checks=-*,' + ','.join(CHECKS), '--header-filter=' + repo + '/.*',
               '--config=' + json.dumps({'CheckOptions': OPTIONS})]
    if shutil.which('xcrun'):
        # Another clang than Apple's doesn't know where the system's headers are
        sdk = subprocess.run(['xcrun', '--show-sdk-path'], capture_output=True, text=True).stdout.strip()
        command += ['--extra-arg=-isysroot', '--extra-arg=' + sdk]
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        outputs = pool.map(lambda path: subprocess.run(command + ['-p', compiled[path], os.path.join(repo, path)],
                                                       capture_output=True, text=True).stdout,
                           sources_to_check(added, compiled))
        found, hints = read_tidy(repo, '\n'.join(outputs))
    texts = {}
    for path in added:
        with open(os.path.join(repo, path), errors='surrogateescape') as f:
            texts[path] = f.read()
    found = [f for f in found if f[1] in added.get(f[0], ())]
    in_headers = array_lengths(header_texts(repo)) if found else {}
    kept = set()
    for path, number, text, column in found:
        line = texts[path].split('\n')[number - 1]
        if not is_explained(path, line, column, text, array_lengths([texts[path]]), in_headers):
            kept.add((path, number, text))
    unknown = ['shape %s:1: no build compiles it, so its numbers, parameters and levels are not checked: run '
               'harness.py build --only %s, or set UEFITOOL_BUILDS, as these builds were looked at: %s'
               % (path, BUILD_NAMES, os.path.dirname(builds[0])) for path in unknown_sources(added, compiled)]
    return (unknown + ['shape %s:%d: %s' % f for f in sorted(kept)],
            ['hint %s:%d: %s' % h for h in hints if h[1] in added.get(h[0], ())])
