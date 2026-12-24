"""Compares what the parser says about hashes and signatures with what a second program says, which knows them from
the documents of the formats alone (verifier.py). A hash that a vendor made and that comes out right proves that we
know what it covers. Where the two differ, one of them is wrong."""
import collections
import concurrent.futures
import os
import re
import subprocess
import uuid

import fitread
import hashread
import snapread
import verifier

MECHANISMS = ('ami-v2', 'ami-v3', 'dell-volume-hash')
TOP_FILE = uuid.UUID('1BA0062E-C779-4582-8566-336AE8F78F09').bytes_le
FILE_HEADER_SIZE, FILE_SIZE = 24, 20  # The size has 3 bytes
SECONDS = 300
# What the parser says instead of a record about a wrong hash of AMI that is no error. The document of the hash
# file has the reasons
NO_ERRORS = re.compile('only the hashed ROM layout in it differs|Boot block backup at .*: not in the image')
RANKS = {False: 0, None: 1, True: 2}

WORDS = {True: 'right', False: 'wrong', None: 'unused'}

# The lines about one image, and how many hashes it has by their mechanism and one of WORDS or 'packed'
Result = collections.namedtuple('Result', 'name findings counts')


def tops(image):
    """Every offset that can be at 4 GB: the ones that tables lead to, the ends of the volumes with a volume top
    file, and the end of the image. Hashes with addresses are right for one of them"""
    found = {len(image), *fitread.tops_of(image).values()}
    start = image.find(TOP_FILE)
    while start >= 0:
        size = int.from_bytes(image[start + FILE_SIZE:start + FILE_SIZE + 3], 'little')
        if FILE_HEADER_SIZE <= size <= len(image) - start:
            found.add(start + size)
        start = image.find(TOP_FILE, start + 1)
    return found


def recorded(items, mechanisms):
    """{(mechanism, place of the hash): (result, ranges)} of the parser's records, and how many of each mechanism
    lie in packed data, where the program doesn't look"""
    groups, places, packed = {}, {}, collections.Counter()
    for item in items:
        for m in filter(None, map(hashread.INTEGRITY.match, item['records'])):
            if m.group(1) in mechanisms:
                _, _, ranges = groups.setdefault(m.group(3), (m.group(1), m.group(2), []))
                if m.group(4):
                    ranges.append((int(m.group(4), 16), int(m.group(5), 16)))
        for m in filter(None, map(hashread.STORED.match, item['records'])):
            place = None
            if item['base'] is not None and not item['compressed']:
                place = item['base'] + int(m.group(2), 16)
            places.setdefault(m.group(1), []).append(place)
    found = {}
    for group, (mechanism, result, ranges) in groups.items():
        own = places.get(group)
        if not own or None in own:
            packed[mechanism] += 1
            continue
        _, others = found.get((mechanism, min(own)), (result, ()))
        found[mechanism, min(own)] = (result, others + tuple(ranges))
    return found, dict(packed)


def without_expected(verdicts, items):
    """Without the wrong hashes that are no error: those that the parser gives a reason for, and those in update
    capsules, which leave blank pages out, so that no address fits in them"""
    places = [(i['base'], i['base'] + snapread.size(i)) for i in items if i['base'] is not None
              and (i['type'] == 'PFR block' or any(map(NO_ERRORS.search, i['info'])))]
    return [v for v in verdicts
            if v.is_right is not False or not any(start <= v.place < end for start, end in places)]


def best(verdicts):
    """{(mechanism, place): verdict}, from verdicts in the order of the offsets that can be at 4 GB. A hash is
    right if it is for one of them, and one that nothing relies on for one of them says nothing. Of equal verdicts
    the last one counts, as more of the image lies below its offset"""
    found = {}
    for verdict in verdicts:
        key = verdict.mechanism, verdict.place
        if key not in found or RANKS[verdict.is_right] >= RANKS[found[key].is_right]:
            found[key] = verdict
    return found


def text_of(ranges):
    return ', '.join('%Xh+%Xh' % r for r in ranges)


def differences(ours, parsers):
    """A line for each hash that the two see in another way. Ranges only count for right ones: a wrong hash can
    be read in several ways"""
    lines = []
    for mechanism, place in sorted(set(ours) | set(parsers)):
        mine = ours.get((mechanism, place))
        result, ranges = parsers.get((mechanism, place), (None, ()))
        is_valid = result == 'valid'
        if mine is None and result != 'not-verified':
            text = 'not found'
        elif mine is None or mine.is_right is None:
            continue
        elif not mine.is_right and (not mine.ranges or result == 'not-verified'):
            continue
        elif mine.is_right != is_valid or result is None or (is_valid and sorted(mine.ranges) != sorted(ranges)):
            text = '%s over %s' % ('right' if mine.is_right else 'wrong', text_of(mine.ranges))
        else:
            continue
        other = 'has no record of it' if result is None else 'says %s over %s' % (result, text_of(ranges))
        lines.append('%s at %Xh: %s, but the parser %s' % (mechanism, place, text, other))
    return lines


def check(job):
    """The result for (program, image, its snapshot). Without a snapshot the program only has to come to its end"""
    program, path, snapshot = job
    name, counts = os.path.basename(path), collections.Counter()
    with open(path, 'rb') as f:
        image = f.read()
    verdicts = []
    for top in sorted(tops(image)):
        try:
            found = verifier.run(program, path, top, SECONDS)
        except (OSError, subprocess.SubprocessError) as error:
            text = getattr(error, 'stderr', None) or str(error)
            return Result(name, ['the verifier failed with the top %Xh: %s' % (top, text.strip()[:300])], counts)
        if found is None:
            return Result(name, ['the verifier came to no end with the top %Xh' % top], counts)
        verdicts += found
    items = snapread.parse(snapread.read(snapshot)) if snapshot else []
    ours = best(without_expected(verdicts, items))
    for (mechanism, _), verdict in ours.items():
        counts[mechanism, WORDS[verdict.is_right]] += 1
    if not snapshot:
        return Result(name, [], counts)
    parsers, packed = recorded(items, MECHANISMS)
    for mechanism, count in packed.items():
        counts[mechanism, 'packed'] += count
    return Result(name, differences(ours, parsers), counts)


def check_images(jobs, processes):
    with concurrent.futures.ProcessPoolExecutor(processes) as pool:
        yield from pool.map(check, jobs, chunksize=4)


def summary(results):
    """The lines for a set: what was found of each mechanism in how many images"""
    images, hashes = collections.Counter(), collections.Counter()
    for result in results:
        images.update({mechanism for mechanism, _ in result.counts})
        hashes.update(result.counts)
    return ['%-22s in %4d images: %5d right, %4d wrong, %3d unused, %4d in packed data'
            % (m, images[m], *(hashes[m, word] for word in ('right', 'wrong', 'unused', 'packed')))
            for m in sorted(images)]
