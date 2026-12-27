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

SIGNATURES = ('key-manifest-signature', 'boot-policy-signature')
MECHANISMS = ('ami-v2', 'ami-v3', 'dell-volume-hash', 'insyde', 'phoenix', 'lenovo-obb-digest', *SIGNATURES)
IBB, POLICY_KEY = 'boot-guard-ibb', 'boot-policy-key'  # These two have no records with their place
SIGNED = re.compile(r'^signature-block group=(\d+) range=([0-9A-F]+)h\+')
TOP_FILE = uuid.UUID('1BA0062E-C779-4582-8566-336AE8F78F09').bytes_le
FILE_HEADER_SIZE, FILE_SIZE = 24, 20  # The size has 3 bytes
SECONDS = 300
# What the parser says instead of a record about a wrong hash of AMI that is no error. The document of the hash
# file has the reasons
NO_ERRORS = re.compile('only the hashed ROM layout in it differs|Boot block backup at .*: not in the image'
                       '|not verified, a range ends inside another volume')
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


def swaps_below(image, top):
    """The sizes that the two blocks of a top swap below this offset can have. The second one has a pointer of
    its own, whose address leads to a table after the swap"""
    size = fitread.MIN_BLOCK
    while size <= fitread.MAX_BLOCK and top >= 2 * size:
        pointer = top - size - fitread.POINTER
        address = int.from_bytes(image[pointer:pointer + 4], 'little')
        table = fitread.offset_of(address, len(image), top, size)
        if table is not None and image.startswith(fitread.SIGNATURE, table):
            yield size
        size *= 2


def views(image):
    """The pairs of an offset that can be at 4 GB and the size of the blocks that a top swap exchanges below it, 0
    without a swap"""
    places = tops(image)
    return {(top, 0) for top in places} | {(top, size) for top in places for size in swaps_below(image, top)}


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
        for m in filter(None, map(SIGNED.match, item['records'])):
            places.setdefault(m.group(1), []).append(None if item['compressed'] else int(m.group(2), 16))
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


def without_capsules(ours, parsers, items):
    """Without what lies in an update capsule and has no record. The parser shows the pages in it as a whole"""
    places = [(i['base'], i['base'] + snapread.size(i)) for i in items
              if i['type'] == 'PFR block' and i['base'] is not None]
    return {key: found for key, found in ours.items()
            if key in parsers or not any(start <= key[1] < end for start, end in places)}


def best(verdicts):
    """{(mechanism, place): the verdicts that count}, from those for every offset that can be at 4 GB. A hash is
    right if it is for one of them, and one that nothing relies on for one of them says nothing. The verdicts with
    the most ranges count, and there are several when an image holds the same bytes twice"""
    found = {}
    for verdict in verdicts:
        found.setdefault((verdict.mechanism, verdict.place), []).append(verdict)
    for key, all_of_it in found.items():
        ranks = [(RANKS[v.is_right], len(v.ranges)) for v in all_of_it]
        found[key] = [v for v, rank in zip(all_of_it, ranks) if rank == max(ranks)]
    return found


def text_of(ranges):
    return ', '.join('%Xh+%Xh' % r for r in ranges) or 'no range'


def difference(verdicts, result, ranges, is_backup_possible):
    """What the verifier says of one hash, if the parser says something else, or None. Ranges only count for right
    ones: a wrong hash can be read in several ways"""
    if not verdicts:
        return None if result == 'not-verified' else 'not found'
    mine = verdicts[-1]
    if result == 'valid':
        differs = not mine.is_right or sorted(ranges) not in [sorted(v.ranges) for v in verdicts]
    elif result is None and mine.is_right is False:
        # A wrong hash of a whole volume can stand for one that isn't in the image
        differs = bool(mine.ranges)
    else:
        differs = mine.is_right and not (result is None and is_backup_possible)
    return '%s over %s' % (WORDS[mine.is_right], text_of(mine.ranges)) if differs else None


def differences(ours, parsers):
    """A line for each hash that the two see in another way"""
    lines = []
    # The parser verifies only manifests that a table with a pointer leads to, and an image can have copies of them
    has_signatures = {mechanism for mechanism, _ in parsers if mechanism in SIGNATURES}
    for mechanism, place in sorted(set(ours) | set(parsers)):
        result, ranges = parsers.get((mechanism, place), (None, ()))
        text = difference(ours.get((mechanism, place)), result, ranges, mechanism in has_signatures)
        if text:
            other = 'has no record of it' if result is None else 'says %s over %s' % (result, text_of(ranges))
            lines.append('%s at %Xh: %s, but the parser %s' % (mechanism, place, text, other))
    return lines


def boot_guard_differences(ours, items):
    """A line for each boot policy whose IBB the two see in another way, and for each wrong hash of its key. The
    program has a verdict for each algorithm. The parser records one for all of them, which is right if none is
    wrong, and nothing for the policy in a backup of the boot block"""
    lines, has_records = [], False
    left = {place: found for (mechanism, place), found in ours.items() if mechanism == IBB}
    for item in items:
        groups = {}
        for m in filter(None, map(hashread.INTEGRITY.match, item['records'])):
            if m.group(1) == IBB and m.group(2) != 'not-verified' and m.group(4):
                _, ranges = groups.setdefault(m.group(3), (m.group(2) == 'valid', []))
                ranges.append((int(m.group(4), 16), int(m.group(5), 16)))
        if item['base'] is None or item['compressed'] or not groups:
            continue
        has_records = True
        theirs = {(is_valid, tuple(sorted(ranges))) for is_valid, ranges in groups.values()}
        inside = [p for p in left if item['base'] <= p < item['base'] + snapread.size(item)]
        by_ranges = collections.defaultdict(list)
        for place in inside:
            options = [(v.is_right, tuple(sorted(v.ranges))) for v in left.pop(place)]
            is_right, ranges = next((o for o in options if o in theirs), options[-1])
            by_ranges[ranges].append(is_right)
        mine = {(all(results), ranges) for ranges, results in by_ranges.items()}
        if mine != theirs:
            texts = (' and '.join('%s over %s' % (WORDS[r], text_of(ranges)) for r, ranges in sorted(found))
                     or 'nothing' for found in (mine, theirs))
            lines.append('%s of the policy at %Xh: %s, but the parser says %s' % (IBB, item['base'], *texts))
    if not has_records:
        lines += ['%s at %Xh: %s, but the parser has no record of it' % (IBB, place, WORDS[found[-1].is_right])
                  for place, found in sorted(left.items())]
    return lines + ['%s at %Xh: wrong' % key for key, found in ours.items()
                    if key[0] == POLICY_KEY and not found[-1].is_right]


def implied_tops(found, parsers):
    """The offsets that the parser takes for 4 GB, where that isn't one of those in {offset: verdicts}. A hash that
    is right over the parser's range proves it, wherever the offset came from"""
    tops_of_parser = set()
    for top, verdicts in found.items():
        for v in verdicts:
            _, ranges = parsers.get((v.mechanism, v.place), (None, ()))
            shifts = {theirs - mine for (mine, _), (theirs, _) in zip(sorted(v.ranges), sorted(ranges))}
            same_sizes = sorted(size for _, size in v.ranges) == sorted(size for _, size in ranges)
            if v.is_right is False and same_sizes and len(shifts) == 1:
                tops_of_parser.add(top + shifts.pop())
    return tops_of_parser - set(found)


def run_for(program, path, places):
    """{view: verdicts} for each of these pairs of views()"""
    found = {}
    for top, swap in sorted(places):
        try:
            found[top, swap] = verifier.run(program, path, top, swap, SECONDS)
        except (OSError, subprocess.SubprocessError) as error:
            text = getattr(error, 'stderr', None) or str(error)
            raise RuntimeError('the verifier failed with the top %Xh: %s' % (top, text.strip()[:300])) from error
        if found[top, swap] is None:
            raise RuntimeError('the verifier came to no end with the top %Xh' % top)
    return found


def check(job):
    """The result for (program, image, its snapshot). Without a snapshot the program only has to come to its end"""
    program, path, snapshot = job
    name, counts = os.path.basename(path), collections.Counter()
    if snapshot and not os.path.exists(snapshot):
        return Result(name, ['no baseline of it is recorded'], counts)
    with open(path, 'rb') as f:
        image = f.read()
    items = snapread.parse(snapread.read(snapshot)) if snapshot else []
    parsers, packed = recorded(items, MECHANISMS)
    try:
        found = run_for(program, path, views(image))
        without_swap = {top: verdicts for (top, swap), verdicts in found.items() if not swap}
        more = {(top, 0) for top in implied_tops(without_swap, parsers) if 0 < top <= len(image)}
        found.update(run_for(program, path, more))
    except RuntimeError as error:
        return Result(name, [str(error)], counts)
    ours = best(without_expected([v for view in sorted(found) for v in found[view]], items))
    for (mechanism, _), verdicts in ours.items():
        counts[mechanism, WORDS[verdicts[0].is_right]] += 1
    if not snapshot:
        return Result(name, [], counts)
    for mechanism, count in packed.items():
        counts[mechanism, 'packed'] += count
    compared = {key: verdicts for key, verdicts in ours.items() if key[0] in MECHANISMS}
    compared = without_capsules(compared, parsers, items)
    return Result(name, differences(compared, parsers) + boot_guard_differences(ours, items), counts)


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
