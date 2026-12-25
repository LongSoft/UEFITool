#!/usr/bin/env python3
"""Adds the GUIDs that the Linux Vendor Firmware Service (LVFS) has a name for to common/guids.csv.

A GUID that the list has already keeps its name, and one that only this list has stays. Every new GUID is printed,
so that the names can be looked over before they are committed.
  guids.py          download the list of the LVFS and add what is new in it
  guids.py FILE     add what is new in a list that is already here
  guids.py check    fail when a line of common/guids.csv isn't a GUID and a name, or is in the wrong place
"""
import os
import re
import sys
import urllib.request

GUIDS = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'common', 'guids.csv')
# The link in README.md. The server refuses the name that Python gives itself
LVFS = 'https://fwupd.org/lvfs/shards/export/csv'
CLIENT = 'guids.py'
TIMEOUT = 60  # Seconds
MAX_SIZE = 16 << 20  # Many times the size of the list, which has less than 1 MB

# A name has no comma, as the programs take the text between the first two, and no space or other odd character
LINE = re.compile(r'([0-9A-F]{8}(?:-[0-9A-F]{4}){3}-[0-9A-F]{12}),([!-+\--~]+)')


def mistakes(text):
    """What is wrong in a list, a text for each line"""
    found = []
    last = ''
    rows = text.split('\n')
    if rows.pop():
        found.append('no line end at the end')
        rows = text.split('\n')
    for number, row in enumerate(rows, 1):
        match = LINE.fullmatch(row)
        if not match:
            found.append('line %d: not a GUID in capital letters and a name' % number)
            continue
        guid = match.group(1)
        if guid == last:
            found.append('line %d: the GUID is there already' % number)
        elif guid < last:
            found.append('line %d: not in the order of the GUIDs' % number)
        last = max(guid, last)
    return found


def read_own():
    with open(GUIDS, newline='', encoding='utf-8') as f:
        text = f.read()
    found = mistakes(text)
    if found:
        sys.exit('guids.py: %s\n  %s' % (GUIDS, '\n  '.join(found)))
    return dict(row.split(',') for row in text.splitlines())


def download():
    request = urllib.request.Request(LVFS, headers={'User-Agent': CLIENT})
    try:
        with urllib.request.urlopen(request, timeout=TIMEOUT) as answer:
            data = answer.read(MAX_SIZE + 1)
    except OSError as error:
        sys.exit('guids.py: no list from %s: %s' % (LVFS, error))
    if len(data) > MAX_SIZE:
        sys.exit('guids.py: %s is larger than a list of GUIDs can be' % LVFS)
    return data


def read_other(data):
    """The names by GUID in the bytes of another list, whose GUIDs can have small letters and any order. Lines that
    are something else are printed"""
    names = {}
    left_out = []
    for row in data.decode('utf-8', 'replace').splitlines():
        guid, comma, name = row.partition(',')
        match = LINE.fullmatch(guid.upper() + comma + name)
        if match:
            names.setdefault(match.group(1), match.group(2))
        else:
            left_out.append(row)
    if not names:
        sys.exit('guids.py: no list of GUIDs')
    for row in left_out:
        print('left out: ' + ascii(row))
    return names


def merge(others):
    own = read_own()
    new = sorted(guid for guid in others if guid not in own)
    for guid in sorted(others):
        if guid in own and own[guid] != others[guid]:
            print('%s stays %s, the other list has %s' % (guid, own[guid], others[guid]))
    for guid in new:
        print('+ %s,%s' % (guid, others[guid]))
        own[guid] = others[guid]
    if new:
        with open(GUIDS, 'w', newline='', encoding='utf-8') as f:
            f.writelines('%s,%s\n' % (guid, own[guid]) for guid in sorted(own))
    print('%d new, %d in %s now' % (len(new), len(own), os.path.basename(GUIDS)))


def main(args):
    if args == ['check']:
        print('%d GUIDs' % len(read_own()))
    elif not args:
        merge(read_other(download()))
    elif len(args) == 1 and not args[0].startswith('-'):
        try:
            with open(args[0], 'rb') as f:
                data = f.read()
        except OSError as error:
            sys.exit('guids.py: %s' % error)
        merge(read_other(data))
    else:
        sys.exit(__doc__.strip())


if __name__ == '__main__':
    main(sys.argv[1:])
