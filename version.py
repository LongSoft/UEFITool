#!/usr/bin/env python3
"""Prints the release name, such as A77, made from PROGRAM_VERSION in version.h, and checks the release history
in appstream/appdata.xml against it.

version.h is the one place the version is written down: meson.build takes the project version from this script.
  version.py          print the release name
  version.py check    fail when the newest release in appdata.xml is not the one version.h names
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
VERSION_H = os.path.join(ROOT, 'version.h')
APPDATA = os.path.join(ROOT, 'appstream', 'appdata.xml')

# The version scheme lives in VERSION and these two functions, so a new scheme changes only them
VERSION = re.compile(r'(#define\s+PROGRAM_VERSION\s+)"NE alpha (\d+)"')


def read_version(text):
    match = VERSION.search(text)
    if not match:
        sys.exit('version.py: no PROGRAM_VERSION "NE alpha N" in ' + VERSION_H)
    return int(match.group(2))


def release_name(version):
    return 'A%d' % version


def read(path):
    with open(path, newline='') as f:
        return f.read()


def newest_release(appdata):
    """The first <release> line of appdata.xml, which lists releases newest first, as a regex match"""
    match = re.search(r'^([ \t]*)<release\s+version="([^"]*)"', appdata, re.M)
    if not match:
        sys.exit('version.py: no <release> in ' + APPDATA)
    return match


def check():
    name = release_name(read_version(read(VERSION_H)))
    newest = newest_release(read(APPDATA)).group(2)
    if newest != name:
        sys.exit('version.py: version.h names %s, but the newest release in %s is %s' % (name, APPDATA, newest))
    return name


commands = {'check': check}
if len(sys.argv) > 2 or (len(sys.argv) == 2 and sys.argv[1] not in commands):
    sys.exit(__doc__.strip())
print(commands[sys.argv[1]]() if len(sys.argv) == 2 else release_name(read_version(read(VERSION_H))))
