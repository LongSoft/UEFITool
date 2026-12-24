"""Builds the verifier in verifier/, runs it as a program on images, and reads what it says about their hashes. It
knows the formats from their documents alone, so what it says about an image is a second opinion on the parser and
the builder."""
import collections
import os
import re
import shutil
import subprocess

SOURCES = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'verifier')
COMMON = ('verify.c', 'digests.c', 'hashfiles.c')
WARNINGS = ('-std=c11', '-O2', '-Wall', '-Wextra', '-Werror')
SANITIZERS = ('-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all')

VERDICT = re.compile(r'\[verify (\S+) (right|wrong|unused) ([0-9A-F]+)h (\S+)\]')
END = re.compile(r'\[verify done ([0-9A-F]+)\]')
RANGE = re.compile(r'([0-9A-F]+)h\+([0-9A-F]+)h')

WORDS = {'right': True, 'wrong': False, 'unused': None}

# What the verifier says about one hash or signature: where it lies, and the (offset, size) of each range it
# covers. is_right is None for a wrong hash that nothing relies on
Verdict = collections.namedtuple('Verdict', 'mechanism is_right place ranges')


def compiler():
    """The path of a C compiler for programs of this computer, None without one"""
    return shutil.which('clang') or shutil.which('cc')


def program(folder, sanitized=False):
    """The path of the program, built in this folder. None without a compiler"""
    if not compiler():
        return None
    path = os.path.join(folder, 'verifier')
    sources = [os.path.join(SOURCES, name) for name in (*COMMON, 'program.c')]
    options = WARNINGS + (SANITIZERS if sanitized else ())
    subprocess.run([compiler(), *options, '-o', path, *sources], check=True)
    return path


def verdicts(text):
    """All verdicts in what the verifier wrote, None unless it came to its end and nothing is missing"""
    end = END.search(text)
    found = [Verdict(name, WORDS[word], int(place, 16),
                     tuple((int(o, 16), int(s, 16)) for o, s in RANGE.findall(ranges)))
             for name, word, place, ranges in VERDICT.findall(text)]
    if not end or int(end.group(1), 16) != len(found):
        return None
    return found


def run(path, image, top, seconds=None):
    """The verdicts on the bytes of an image in front of this offset, which is at 4 GB"""
    result = subprocess.run([path, image, '%x' % top], check=True, capture_output=True, text=True, timeout=seconds)
    return verdicts(result.stdout)
