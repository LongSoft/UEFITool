#!/usr/bin/env python3
"""Prints the version, such as 0.40.0, from PROGRAM_VERSION in version.h, and adds it to the release history in
appstream/appdata.xml when it is released.

version.h is the one place the version is written down: meson.build takes the project version from this script.
Between releases it names the next one, which appdata.xml doesn't list yet.
  version.py              print the version
  version.py check        fail when appdata.xml lists a newer release than the version
  version.py bump [PART]  raise the major, minor (by default) or patch part of the version, for the next release
  version.py release      add the version, dated today in UTC, at the top of the releases in appdata.xml
"""
import os
import re
import sys
import time

ROOT = os.path.dirname(os.path.abspath(__file__))
VERSION_H = os.path.join(ROOT, 'version.h')
APPDATA = os.path.join(ROOT, 'appstream', 'appdata.xml')

# The version scheme lives in VERSION, PARTS and the functions that use them, so a new scheme changes only those
VERSION = re.compile(r'(#define\s+PROGRAM_VERSION\s+)"(\d+)\.(\d+)\.(\d+)"')
PARTS = ('major', 'minor', 'patch')


def read_version(text):
    match = VERSION.search(text)
    if not match:
        sys.exit('version.py: no PROGRAM_VERSION "MAJOR.MINOR.PATCH" in ' + VERSION_H)
    return tuple(int(number) for number in match.groups()[1:])


def release_name(version):
    return '%d.%d.%d' % version


def write_version(text, version):
    return VERSION.sub(lambda m: '%s"%s"' % (m.group(1), release_name(version)), text, count=1)


def raised(version, part):
    """The version with one part raised and those behind it at 0"""
    place = PARTS.index(part)
    return version[:place] + (version[place] + 1,) + (0,) * (len(PARTS) - place - 1)


def read(path):
    with open(path, newline='') as f:
        return f.read()


def write(path, text):
    with open(path, 'w', newline='') as f:
        f.write(text)


def newest_release(appdata):
    """The first <release> line of appdata.xml, which lists releases newest first, as a regex match"""
    match = re.search(r'^([ \t]*)<release\s+version="([^"]*)"', appdata, re.M)
    if not match:
        sys.exit('version.py: no <release> in ' + APPDATA)
    return match


def check():
    version = read_version(read(VERSION_H))
    newest = newest_release(read(APPDATA)).group(2)
    # Releases named A and a number are older than any version of three numbers that is still to come
    numbers = re.match(r'(\d+)\.(\d+)\.(\d+)$', newest)
    if numbers and tuple(int(number) for number in numbers.groups()) > version:
        sys.exit('version.py: version.h names %s, but %s already lists the release %s'
                 % (release_name(version), APPDATA, newest))
    return release_name(version)


def bump(part='minor'):
    check()
    header = read(VERSION_H)
    version = raised(read_version(header), part)
    write(VERSION_H, write_version(header, version))
    return release_name(version)


def release():
    name = check()
    appdata = read(APPDATA)
    newest = newest_release(appdata)
    if newest.group(2) == name:
        sys.exit('version.py: %s already lists the release %s' % (APPDATA, name))
    date = time.strftime('%Y-%m-%d', time.gmtime())
    newline = '\r\n' if '\r\n' in appdata else '\n'
    line = '%s<release version="%s" date="%s" />%s' % (newest.group(1), name, date, newline)
    write(APPDATA, appdata[:newest.start()] + line + appdata[newest.start():])
    return name


def main(args):
    if not args:
        return release_name(read_version(read(VERSION_H)))
    if args == ['check']:
        return check()
    if args == ['release']:
        return release()
    if args[0] == 'bump' and len(args) <= 2 and all(part in PARTS for part in args[1:]):
        return bump(*args[1:])
    sys.exit(__doc__.strip())


print(main(sys.argv[1:]))
