"""Builds the verifier in verifier/, runs it as a program on images, and reads what it says about their hashes. It
knows the formats from their documents alone, so what it says about an image is a second opinion on the parser and
the builder."""
import collections
import os
import re
import shutil
import subprocess

import bootcode

SOURCES = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'verifier')
COMMON = ('verify.c', 'digests.c', 'volumes.c', 'hashfiles.c', 'signatures.c', 'bootguard.c')
WARNINGS = ('-std=c11', '-O2', '-Wall', '-Wextra')  # Errors in the tests alone, as each compiler has others
# A driver has no library, and its code can't use registers that firmware doesn't save
FREESTANDING = ('-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-mno-stack-arg-probe')
TARGETS = {bootcode.X64: ('x86_64-unknown-windows', 'x64', ()),
           bootcode.ARM64: ('aarch64-unknown-windows', 'arm64', ('-mgeneral-regs-only', '-mstrict-align'))}
LINKERS = ('/opt/homebrew/opt/lld/bin/lld-link', '/usr/local/opt/lld/bin/lld-link')  # Homebrew keeps it there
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


def linker():
    """The path of a linker for drivers, None without one"""
    return shutil.which('lld-link') or next(filter(os.path.exists, LINKERS), None)


def driver(machine, port, address, size, folder):
    """The PE file of a driver for a machine with its flash at this address, built in this folder. None without
    clang or the linker"""
    clang = shutil.which('clang')
    if not clang or not linker():
        return None
    target, name, options = TARGETS[machine]
    places = ['-DSTART=%#xULL' % address, '-DSIZE=%#xULL' % size, '-DPORT=%#xULL' % port]
    objects = []
    for source in (*COMMON, 'driver.c'):
        objects.append(os.path.join(folder, '%s-%s.obj' % (source, name)))
        subprocess.run([clang, '-target', target, *WARNINGS, *FREESTANDING, *options, *places, '-c',
                        os.path.join(SOURCES, source), '-o', objects[-1]], check=True)
    path = os.path.join(folder, 'verifier-%s.efi' % name)
    subprocess.run([linker(), '/subsystem:efi_boot_service_driver', '/driver', '/entry:entry', '/nodefaultlib',
                    '/machine:' + name, '/align:4096', '/filealign:512', '/out:' + path, *objects], check=True)
    with open(path, 'rb') as f:
        return f.read()


def verdicts(text):
    """All verdicts in what the verifier wrote, None unless it came to its end and nothing is missing"""
    end = END.search(text)
    found = [Verdict(name, WORDS[word], int(place, 16),
                     tuple((int(o, 16), int(s, 16)) for o, s in RANGE.findall(ranges)))
             for name, word, place, ranges in VERDICT.findall(text)]
    if not end or int(end.group(1), 16) != len(found):
        return None
    return found


def run(path, image, top, swap=0, seconds=None):
    """The verdicts on the bytes of an image in front of this offset, which is at 4 GB. With a size in swap, a top
    swap has exchanged the two blocks of this size there"""
    result = subprocess.run([path, image, '%x' % top, '%x' % swap], check=True, capture_output=True, text=True,
                            timeout=seconds)
    return verdicts(result.stdout)
