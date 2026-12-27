"""What the usage texts of UEFIExtract and UEFIBuild allow, and which of it a set of commands tries. harness.py cli
fails when something that a usage text names has no case.

Everything is a pair of a kind and a word, such as ('option', '--count') or ('exit code', '3').
"""
import re

GUID = re.compile(r'[0-9A-Fa-f]{8}(-[0-9A-Fa-f]{4}){3}-[0-9A-Fa-f]{12}$')
OPTION = re.compile(r'(?<![\w"-])--?[a-z][a-z-]*')
VALUED = ('-o', '--output', '--allow')  # Options of UEFIBuild with a value
CHANGES = ('replace', 'insert', 'remove')
ITEMS = ('volume', 'region', 'microcode', 'at', 'item')


def pairs(kind, words):
    return {(kind, word) for word in words}


def listed(text):
    """The words of a list such as "one, two or three" """
    return [word for word in re.split(r'[\s,|]+', text) if word and word != 'or']


def between(text, start, end):
    """The text behind the start, up to the end. Both have to be there, or the usage has another form now"""
    found = re.search(re.escape(start) + '(.*?)' + re.escape(end), text, re.S)
    if not found:
        raise ValueError('the usage has no "%s ... %s"' % (start, end))
    return found.group(1)


def of_extract(usage):
    """What the usage of UEFIExtract allows. The mode without a word is the plain call with an image"""
    modes = re.findall(r'UEFIExtract imagefile(?: +([a-z]+)| +-)', usage)
    scopes = listed(between(usage, 'find {', '}')) + re.findall(r'imagefile find ([a-z]+) [A-Z]', usage)
    return (pairs('option', OPTION.findall(usage)) | pairs('mode', modes) | pairs('scope', scopes)
            | pairs('dump mode', listed(between(usage, 'Mode is one of: ', '.'))))


def tried_extract(words):
    """What a command of UEFIExtract tries. The words come without the name of the program"""
    tried = pairs('option', [word for word in words if OPTION.match(word)])
    if '-m' in words:
        for word in words[words.index('-m') + 1:]:
            if OPTION.match(word):
                break
            tried.add(('dump mode', word))
    plain = [word for word in words if not OPTION.match(word)]
    if len(plain) == 1 and len(words) - len(plain) <= words.count('--brute-force') and words[0] == plain[0]:
        tried.add(('mode', ''))
    elif len(plain) > 1 and re.match(r'[a-z]+$', plain[1]) and words[1] not in ('-i', '-o', '-m', '-t', '-p'):
        tried.add(('mode', plain[1]))
        if plain[1] == 'find' and len(plain) > 2:
            tried.add(('scope', plain[2]))
    return tried


def of_build(usage):
    """What the usage of UEFIBuild allows"""
    options = usage[usage.index('\nOptions:'):]
    changes = between(usage, 'CHANGE is one of\n', 'An ITEM is one of\n')
    items = between(usage, 'An ITEM is one of\n', '\nOptions:')
    out = pairs('change', ['LIST'] + re.findall(r'\b([A-Z]:)[A-Z]+:', changes))
    for line in changes.splitlines():
        words = line.split()
        if words[0] == 'insert':
            out |= pairs('change', ['insert ' + place for place in [words[1]] + re.findall(r'"([a-z]+)"', line)])
        elif words[0] in CHANGES:
            out.add(('change', ' '.join(words[:3:2] if words[2:3] == ['body'] else words[:1])))
    out |= pairs('item', re.findall(r'\b([a-z]+) [A-Z]{2,}\b', items))
    out |= pairs('item', re.findall(r'GUID \[([a-z]+)\]', items) + re.findall(r'GUID (TYPE)', items) + ['GUID'])
    out |= pairs('item', re.findall(r'\b\d/\d\b', items) + re.findall(r'"([a-z]+)" every', items))
    out |= pairs('option', OPTION.findall(usage) + re.findall(r'^ +(--) ', options, re.M))
    out |= pairs('risk', listed(between(options, 'with yes: ', '.')))
    return out | pairs('exit code', re.findall(r'\b(\d) ', between(usage, 'Exit codes: ', 'With')))


def tried_build(words, code):
    """What a command of UEFIBuild tries that ends with the exit code. The words come without the name of the
    program"""
    tried, plain, rest = {('exit code', str(code))}, [], list(words)
    while rest:
        word = rest.pop(0)
        if word == '--':
            tried.add(('option', word))
            plain += rest
            break
        if not OPTION.match(word):
            plain.append(word)
            continue
        tried.add(('option', word))
        if word in VALUED and rest:
            value = rest.pop(0)
            tried |= {('risk', value)} if word == '--allow' else set()
    change = plain[1:]
    if not change:
        return tried
    if len(change) == 1:
        return tried | {('change', 'LIST')}
    item = change
    if change[0] in CHANGES:
        used = 2 if change[0] == 'insert' else 1
        item = change[used:]
        has_body = change[0] == 'replace' and 'body' in item[:-1]
        tried.add(('change', ' '.join(change[:used] + ['body'] * has_body)))
    else:
        tried |= pairs('change', re.findall(r'(?:^|\s)([A-Z]:)', ' '.join(change)))
    return tried | item_words(item)


def item_words(words):
    """How a command names its item"""
    tried = pairs('item', [word for word in words[:1] if word in ITEMS])
    if words and GUID.match(words[0]):
        tried.add(('item', 'GUID'))
        if re.match(r'[0-9A-Fa-f]{2}$', ''.join(words[1:2])):
            tried.add(('item', 'TYPE'))
    tried |= pairs('item', [word for word in words if word in ('file', 'all')])
    return tried | pairs('item', ['2/3' for word in words if re.match(r'\d+/\d+$', word)])


def untried(wanted, tried, exceptions=frozenset()):
    """What has no case, for a person to read. An exception for something that is no longer in the usage is told
    too"""
    missing = ['%s %s' % pair if pair[1] else pair[0] + ' without a word' for pair in wanted - tried - exceptions]
    return sorted(missing) + sorted('%s %s, only an exception' % pair for pair in exceptions - wanted)
