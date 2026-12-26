"""Compares what two versions of UEFIExtract write about an image: the report, the list of GUIDs, and the files and
folders of the whole dump. No check has baselines of these, so a change to them has to be read here. harness.py
extract-compare calls this.
"""
import hashlib
import os
import shutil
import subprocess
import tempfile

# UEFIExtract writes next to the image and follows links to it, so each version gets a copy of the image, and the
# same name for it, which the output holds
COPY = 'image.bin'
TEXTS = ('.txt', '.csv')


def written_by(tool, image, folder):
    """What a tool prints and writes about an image, in an empty folder: {name: SHA-256}"""
    copy = os.path.join(folder, COPY)
    shutil.copyfile(image, copy)
    r = subprocess.run([tool, COPY, 'all'], cwd=folder, capture_output=True, timeout=1800)
    found = {'exit code': str(r.returncode), 'stdout': hashlib.sha256(r.stdout).hexdigest(),
             'stderr': hashlib.sha256(r.stderr).hexdigest()}
    for place, folders, names in os.walk(folder):
        for name in folders:
            found[os.path.relpath(os.path.join(place, name), folder) + os.sep] = 'folder'
        for name in names:
            path = os.path.join(place, name)
            with open(path, 'rb') as f:
                found[os.path.relpath(path, folder)] = hashlib.sha256(f.read()).hexdigest()
    return found


def lines_of(path):
    with open(path, encoding='utf-8', errors='replace') as f:
        return f.read().splitlines()


def first_difference(old, new):
    """The first line that differs between two texts, as both have it"""
    before, after = lines_of(old), lines_of(new)
    for at in range(max(len(before), len(after))):
        pair = [lines[at].strip() if at < len(lines) else 'no line' for lines in (before, after)]
        if pair[0] != pair[1]:
            return ' at line %d: "%s", now "%s"' % (at + 1, pair[0], pair[1])
    return ' in its line ends'


def compared(old_tool, new_tool, image):
    """The differences between what two versions write about an image, one line for each file or folder"""
    with tempfile.TemporaryDirectory() as work:
        folders = [os.path.join(work, name) for name in ('old', 'new')]
        for folder in folders:
            os.mkdir(folder)
        old, new = (written_by(tool, image, folder) for tool, folder in zip((old_tool, new_tool), folders))
        found = []
        for name in sorted(set(old) | set(new)):
            if name not in new:
                found.append('gone: ' + name)
            elif name not in old:
                found.append('new: ' + name)
            elif old[name] != new[name]:
                paths = [os.path.join(folder, name) for folder in folders]
                found.append('differs: ' + name + (first_difference(*paths) if name.endswith(TEXTS) else ''))
        return found
