#!/usr/bin/env python3
"""Prints the release name, such as A77, made from PROGRAM_VERSION in version.h.

version.h is the one place the version is written down: meson.build takes the project version from this script,
so a release only changes version.h and adds its entry to appstream/appdata.xml.
"""
import os
import re
import sys

path = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'version.h')
with open(path) as f:
    match = re.search(r'#define\s+PROGRAM_VERSION\s+"NE alpha (\d+)"', f.read())
if not match:
    sys.exit('version.py: no PROGRAM_VERSION "NE alpha N" in ' + path)
print('A' + match.group(1))
