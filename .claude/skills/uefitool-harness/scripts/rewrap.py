"""Wraps the paragraphs and items of lists of a Markdown page that have a new line over the limit, and leaves all
others as they are. harness.py rewrap calls this."""
import re

ITEM = re.compile(r'( *)([-*]|\d+\.) +')
# A line that begins like this would be something else than the text it goes on
STARTS = re.compile(r'([-*+]|\d+[.)]|#+|>|\||```.*)$')
WORD = re.compile(r'(?:`[^`]*`|\S)+')


def wrapped(lines, limit):
    """The lines of one paragraph or item, wrapped anew"""
    item = ITEM.match(lines[0])
    first = item.group(0) if item else re.match(' *', lines[0]).group(0)
    rest = ' ' * len(first)
    words = WORD.findall(' '.join([lines[0][len(first):]] + [line.strip() for line in lines[1:]]))
    out, line = [], []
    for word in words:
        start = rest if out else first
        if line and len(start + ' '.join(line + [word])) > limit:
            keep = 1 if STARTS.match(word) and len(line) > 1 else 0
            out.append(start + ' '.join(line[:len(line) - keep]))
            line = line[len(line) - keep:]
        line.append(word)
    return out + [(rest if out else first) + ' '.join(line)]


def blocks(text):
    """(lines, whether they are a text that can be wrapped) of each part of a page"""
    fence = front = False
    part = []
    for number, line in enumerate(text.split('\n')):
        front = number == 0 and line == '---' or front and line != '---'
        is_fence = line.lstrip().startswith('```')
        fence ^= is_fence
        is_other = line in ('', '---') or line.lstrip().startswith(('|', '#', '>'))
        plain = not (fence or is_fence or front or is_other)
        # Four spaces without an item above are code
        is_code = not part and line.startswith('    ') and not ITEM.match(line)
        if part and (not plain or ITEM.match(line)):
            yield part, True
            part = []
        if not plain or is_code:
            yield [line], False
        else:
            part.append(line)
    if part:
        yield part, True


def rewrapped(text, limit, new=None):
    """new holds the numbers of the lines that count, all of them without it"""
    out, number = [], 1
    for lines, is_text in blocks(text):
        too_long = any(len(line) > limit and (new is None or n in new) for n, line in enumerate(lines, number))
        number += len(lines)
        is_broken = any(line.endswith('  ') for line in lines)
        out += wrapped(lines, limit) if is_text and too_long and not is_broken else lines
    return '\n'.join(out)
