#!/usr/bin/env python3
"""Prints the release name, such as A77, made from PROGRAM_VERSION in version.h, and keeps the release history
in appstream/appdata.xml in step with it.

version.h is the one place the version is written down: meson.build takes the project version from this script.
  version.py          print the release name
  version.py check    fail when the newest release in appdata.xml is not the one version.h names
  version.py bump     raise the version in version.h, and add its release, dated today in UTC, at the top of
                      the releases in appdata.xml
"""
import os
import re
import sys
import time

ROOT = os.path.dirname(os.path.abspath(__file__))
VERSION_H = os.path.join(ROOT, 'version.h')
APPDATA = os.path.join(ROOT, 'appstream', 'appdata.xml')

# The version scheme lives in VERSION and these three functions, so a new scheme changes only them
VERSION = re.compile(r'(#define\s+PROGRAM_VERSION\s+)"NE alpha (\d+)"')


def read_version(text):
    match = VERSION.search(text)
    if not match:
        sys.exit('version.py: no PROGRAM_VERSION "NE alpha N" in ' + VERSION_H)
    return int(match.group(2))


def release_name(version):
    return 'A%d' % version


def write_version(text, version):
    return VERSION.sub(lambda m: '%s"NE alpha %d"' % (m.group(1), version), text, count=1)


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
    name = release_name(read_version(read(VERSION_H)))
    newest = newest_release(read(APPDATA)).group(2)
    if newest != name:
        sys.exit('version.py: version.h names %s, but the newest release in %s is %s' % (name, APPDATA, newest))
    return name


def bump():
    check()
    header, appdata = read(VERSION_H), read(APPDATA)
    version = read_version(header) + 1
    name = release_name(version)
    newest = newest_release(appdata)
    date = time.strftime('%Y-%m-%d', time.gmtime())
    newline = '\r\n' if '\r\n' in appdata else '\n'
    line = '%s<release version="%s" date="%s" />%s' % (newest.group(1), name, date, newline)
    write(VERSION_H, write_version(header, version))
    write(APPDATA, appdata[:newest.start()] + line + appdata[newest.start():])
    return name


commands = {'check': check, 'bump': bump}
if len(sys.argv) > 2 or (len(sys.argv) == 2 and sys.argv[1] not in commands):
    sys.exit(__doc__.strip())
print(commands[sys.argv[1]]() if len(sys.argv) == 2 else release_name(read_version(read(VERSION_H))))
