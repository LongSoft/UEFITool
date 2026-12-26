"""Lets the vendors' own code say whether the hashes in the images that UEFIBuilder saves are right. harness.py
vendor-check calls this for many images.

Firmware of AMI and Insyde has a module that checks these hashes at each start. UEFIEmulator runs it, for the
image as it was, with one changed byte, and after UEFIBuilder removed a driver under a hash and calculated that
anew. If that is right, it runs for an image with another driver added, where AMI's hash may have to cover more.
How a module tells its verdict doesn't matter: a changed byte has to give another result than the original, and the
images of UEFIBuilder the same one.

A module reads only one copy of each hash. For the others the check looks at the bytes: none can stay the same
when a byte under it changed.

Where Boot Guard signs the file with the hashes, no hash in it can follow a change. So the check works with a copy
that has no pointer to the firmware interface table, as if nothing were signed. The module still hears that Boot
Guard found the boot block right, as some versions check nothing otherwise."""
import collections
import concurrent.futures
import functools
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile

import boottest
import fitread
import hashread
import snapread
import taskscheck

Vendor = collections.namedtuple('Vendor', 'guid mechanisms')
VENDORS = {'ami': Vendor('B41956E1-7CA2-42DB-9562-168389F0F066', ('ami-v1', 'ami-v2', 'ami-v3')),
           'insyde': Vendor('B5D0D3B8-4B79-4A48-B981-24201FAF200C', ('insyde',))}
CODE = ('PE32 image', 'TE image')
SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'vendorrun.py')
SECONDS = 1200  # For all calls of a module together
MOST_RANGES = 8  # To look for one that the module checks
WORDS = ('right', 'unused', 'refused', 'finding')
ENOUGH_IMAGES = 30  # With so many of a vendor one at least has to be right, whatever the others show
NO_POINTER = b'\xff' * 4
ALSO_ADDED = 'also with a driver added'
SHOWN = 100  # Characters of a difference
QUESTION = re.compile(r'^\s*Question ([a-z-]+)', re.MULTILINE)

# What came out for an image with such a module: one of WORDS, and the reason. For a right one that is empty, or
# ALSO_ADDED if a driver could be added too
Result = collections.namedtuple('Result', 'name vendor version word reason')


def emulator():
    """The folder of UEFIEmulator, None if the environment names none"""
    folder = os.environ.get('UEFIEMULATOR', '')
    return folder if os.path.exists(os.path.join(folder, 'uefiemulator', 'pei.py')) else None


def python_of(folder):
    """The Python of its virtual environment, or this one if it has none"""
    places = [os.path.join(folder, '.venv', *parts) for parts in (('bin', 'python'), ('Scripts', 'python.exe'))]
    return next(filter(os.path.exists, places), sys.executable)


def run_module(vendor, image, module):
    """What the module in this file did for the image in the other one"""
    command = [python_of(emulator()), '-I', SCRIPT, emulator(), vendor, image, module]
    try:
        ran = subprocess.run(command, capture_output=True, text=True, timeout=SECONDS)
    except subprocess.TimeoutExpired:
        raise RuntimeError('the module came to no end') from None
    if ran.returncode:
        raise RuntimeError('the module could not run: ' + (ran.stderr.strip().split('\n')[-1]))
    return json.loads(ran.stdout)


def module_of(items, vendor, image):
    """The code of the vendor's module, None if it is packed"""
    for file in items:
        if file['type'] == 'File' and file['name'].startswith(vendor.guid) and not file['compressed']:
            for part in items:
                if part['path'].startswith(file['path'] + '.') and part['subtype'] in CODE \
                        and part['base'] is not None and not part['compressed']:
                    start = part['base'] + part['header']
                    return image[start:start + part['body']]
    return None


def without_tables(image):
    """The image without the pointers that lead to a firmware interface table"""
    out = bytearray(image)
    for top in fitread.tops_of(image).values():
        out[top - fitread.POINTER:top - fitread.POINTER + len(NO_POINTER)] = NO_POINTER
    return bytes(out)


def entries_of(tree, vendor):
    """The entries with hashes of the vendor that can follow a change"""
    records = [r for i in tree.items for r in filter(None, map(hashread.INTEGRITY.match, i['records']))]
    groups = {m.group(3) for m in records if m.group(1) in vendor.mechanisms}
    return [e for e in hashread.renewable(tree.items) if e.groups & groups]


def drivers_by_hash(tree, entries):
    """(a driver, the hashes over it, a byte of it) for each of these entries that covers one"""
    found = {}
    for driver, entry in taskscheck.drivers_under(tree, entries):
        found.setdefault(id(entry), (driver, entry))
    by_path = {i['path']: i for i in tree.items}
    out = []
    for driver, entry in found.values():
        holder = taskscheck.holder_of(by_path, driver)
        start, end = holder['base'], holder['base'] + snapread.size(holder)
        first, last = next((max(a, start), min(b, end)) for ranges in entry.covered for a, b in ranges
                           if a < end and start < b)
        out.append((driver, entry, (first + last) // 2))
    return out


def is_changed(entry, old, new):
    """Whether a byte under these hashes is another one"""
    return any(old[start:end] != new[start:end] for ranges in entry.covered for start, end in ranges)


def old_hashes(entries, old, new):
    """The places of the hashes that stayed although a byte under them changed"""
    return [start for entry in entries if is_changed(entry, old, new) for start, end in entry.places
            if old[start:end] == new[start:end]]


def with_old_hashes(result, entries, old, new):
    """The result for a new image with the old hashes in place of the ones that this image has at the same places.
    A module can pass on what it calculated, and that is right if the image says the same"""
    text = json.dumps(result)
    for start, end in [place for entry in entries for place in entry.places]:
        text = text.replace(new[start:end].hex(), old[start:end].hex())
    return json.loads(text)


def differences(before, after):
    """What is different about two results of a module"""
    return ', '.join('%s: %s instead of %s' % (key, str(after[key])[:SHOWN], str(before[key])[:SHOWN])
                     for key in before if before[key] != after[key])


def verdict(tree, entries, module, original, judge, image):
    """(one of WORDS, the reason) for an image that UEFIBuilder saved"""
    if module not in image:
        return 'finding', 'the module itself changed'
    if not any(is_changed(entry, tree.image, image) for entry in entries):
        return 'finding', 'nothing changed under the hash'
    wrong = differences(original, with_old_hashes(judge(image), entries, tree.image, image))
    if wrong:
        return 'finding', 'the module rejects the new image, ' + wrong
    stayed = old_hashes(entries, tree.image, image)
    return ('finding', 'the hash at %Xh is the old one' % stayed[0]) if stayed else ('right', '')


def look_at_added(tree, entries, module, original, judge, build):
    """The same for an image with a driver added next to the DXE core. One without room for it, or without a hash
    over it, shows nothing"""
    task = taskscheck.foreign_driver_task(tree, 0)
    if not task:
        return 'right', ''
    code, _, image = build(task)
    if code in (boottest.OPEN_QUESTIONS, boottest.REFUSED):
        return 'right', ''
    if code != taskscheck.DONE:
        return 'finding', 'with a driver added: UEFIBuilder ends with %d' % code
    if not any(is_changed(entry, tree.image, image) for entry in entries):
        return 'right', ''
    word, reason = verdict(tree, entries, module, original, judge, image)
    return (word, ALSO_ADDED) if word == 'right' else (word, 'with a driver added: ' + reason)


def look(tree, vendor, module, judge, build):
    """(one of WORDS, the reason) for an image. judge(image) is what the module does with it, and build(task) the
    exit code of UEFIBuilder, what it printed, and the new image"""
    entries = entries_of(tree, vendor)
    drivers = drivers_by_hash(tree, entries)
    if not drivers:
        return 'unused', 'no driver is under a hash that can follow'
    original = judge(tree.image)
    if original['ending'][0] != 'returned':
        return 'unused', 'the module rejects the original: %s' % original['ending'][0]
    for driver, entry, place in drivers[:MOST_RANGES]:
        damaged = bytearray(tree.image)
        damaged[place] ^= 0xFF
        if judge(bytes(damaged)) != original:
            break
    else:
        return 'unused', 'no changed byte is noticed'
    code, text, image = build(taskscheck.removed_under(tree, driver, entry))
    if code == boottest.OPEN_QUESTIONS:
        return 'refused', 'asks about ' + ', '.join(sorted(set(QUESTION.findall(text))))
    if code == boottest.REFUSED:
        return 'refused', '; '.join(taskscheck.refusals(text))
    if code != taskscheck.DONE:
        return 'finding', 'UEFIBuilder ends with %d' % code
    if module in image and not is_changed(entry, tree.image, image):
        return 'finding', 'nothing changed under the hash'
    word, reason = verdict(tree, entries, module, original, judge, image)
    return look_at_added(tree, entries, module, original, judge, build) if word == 'right' else (word, reason)


def judge_image(vendor, module, folder, image):
    path = os.path.join(folder, 'judged.bin')
    with open(path, 'wb') as f:
        f.write(image)
    return run_module(vendor, path, module)


def build_image(tools, path, folder, task):
    """Every question but those about hashes is allowed"""
    for file, data in task.files.items():
        with open(os.path.join(folder, file), 'wb') as f:
            f.write(data)
    with open(os.path.join(folder, 'list.txt'), 'w') as f:
        f.write(task.line + '\n')
    allowed = [word for risk in boottest.RISKS if risk not in boottest.HASH_RISKS for word in ('--allow', risk)]
    run = taskscheck.run_tool(tools.builder, path, folder, ['-o', taskscheck.SAVED, *allowed])
    if run.code != taskscheck.DONE:
        return run.code, run.out, None
    with open(os.path.join(folder, taskscheck.SAVED), 'rb') as f:
        return run.code, run.out, f.read()


def check(job):
    """The result for (tools, image, its snapshot), None if it has no such module or no hashes of its vendor"""
    tools, path, snapshot = job
    text = snapread.read(snapshot)
    name = next((n for n, v in VENDORS.items() if v.guid in text
                 and any('mechanism=%s ' % m in text for m in v.mechanisms)), None)
    if name is None:
        return None
    vendor, result = VENDORS[name], functools.partial(Result, os.path.basename(path), name)
    with open(path, 'rb') as f:
        image = f.read()
    module = module_of(snapread.parse(text), vendor, image)
    if module is None:
        return result('packed', 'unused', 'the module is packed')
    with tempfile.TemporaryDirectory() as folder:
        paths = [os.path.join(folder, file) for file in ('open.bin', 'module.efi')]
        for place, data in zip(paths, (without_tables(image), module)):
            with open(place, 'wb') as f:
                f.write(data)
        try:
            word, reason = look(boottest.Firmware(tools, paths[0], folder), vendor, module,
                                functools.partial(judge_image, name, paths[1], folder),
                                functools.partial(build_image, tools, paths[0], folder))
        except RuntimeError as error:
            word, reason = 'finding', str(error)
    return result(hashlib.sha256(module).hexdigest()[:10], word, reason)


def check_images(jobs, processes):
    """The results of those images that have one"""
    with concurrent.futures.ProcessPoolExecutor(processes) as pool:
        yield from filter(None, pool.map(check, jobs))


def summary(results):
    """The lines for all results: how many of each kind, for each vendor"""
    lines = []
    for vendor in sorted({r.vendor for r in results}):
        own = [r for r in results if r.vendor == vendor]
        versions = {r.version for r in own}
        lines.append('%-8s %3d images, %3d versions of the module' % (vendor, len(own), len(versions)))
        for word in WORDS:
            found = [r for r in own if r.word == word]
            if word == 'right' and found:
                added = len([r for r in found if r.reason == ALSO_ADDED])
                lines.append('  %4d  right, with %d versions' % (len(found), len({r.version for r in found}))
                             + (', %d %s' % (added, ALSO_ADDED) if added else ''))
                continue
            for reason, count in collections.Counter(r.reason for r in found).most_common():
                example = next(r.name for r in found if r.reason == reason)
                lines.append('  %4d  %s: %s, such as %s' % (count, word, reason, example))
    return lines


def without_right(results):
    """The vendors with no image that is right, although there were many or UEFIBuilder refused to change one. A
    check like that shows nothing"""
    images = collections.Counter(r.vendor for r in results)
    words = {(r.vendor, r.word) for r in results}
    return [vendor for vendor, count in sorted(images.items()) if (vendor, 'right') not in words
            and (count >= ENOUGH_IMAGES or (vendor, 'refused') in words)]
