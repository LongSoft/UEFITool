"""What people change most in images, done with UEFIBuild. harness.py tasks-check calls this for many images.

For each image it writes a list for each task it has an item for, runs the tool with it as a plan and with every
question allowed, and looks for the change in the saved image with the snapshot tool. It finds the items and counts
them itself, so a list that names the wrong one of several shows as well. After every task it reads the vendor
hashes of the new image from its bytes: those that could follow the change have to be right again.
"""
import collections
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import uuid
import zlib
from concurrent.futures import ProcessPoolExecutor

import bootcode
import boottest
import cbfsimage
import fitread
import hashread
import replacecheck
import snapread
import vendorhashes

# line is the change as a list has it, files the ones it names, and wrong(tree) says what is wrong about the
# result. has_new_start_order(tree) says whether the tool has to ask about one, and asks_version whether about
# another version of a volume, for tasks that look at it
Task = collections.namedtuple('Task', 'line files wrong has_new_start_order asks_version', defaults=(None, None))
Run = collections.namedtuple('Run', 'code out err files')

NEW_FILE, SAVED, LOG = 'new.bin', 'new.fd', 'new.fd.log'
PE32, RAW = '10', '19'
SUBTYPES = {PE32: 'PE32 image', RAW: 'Raw'}
DONE, OPEN = 0, 4
HEX_SIGNATURE = 'CPU signature: '
UPDATE_REVISION, UPDATE_CHECKSUM = 4, 16  # Offsets in the header of a microcode update
FILE_HEADER_SUM = 16
DRIVER_GROWTH, PATCH_SIZE = 0x200, 0x10
UPDATE_CHANGE = 0x400  # The sizes of updates are multiples of it
NEW_CPU = '5A5A5'  # The CPU signature of a new update, which no processor has
MIN_SECTION, MAX_SECTION = 0x10, 0x100000  # Of a section that grows
SMALL_PART = 4  # The new driver is a copy of one of the smallest quarter
FAULT, BROKEN_HASH = 'fault of the program', 'Question broken-hash'
START_ORDER, VOLUME_VERSION = 'Question start-order', 'Question volume-version'
LARGER_WINDOW = 'Question larger-window'
WINDOW_LINE = 'LZMA dictionary size: %Xh' % boottest.LARGE_WINDOW  # The only size that the builder makes larger
LARGE_WINDOW_HEADER = b'\x5d' + struct.pack('<I', boottest.LARGE_WINDOW)  # What LZMA data with it begin with
GUID_SIZE, FILE_TYPE = 16, 18  # In the header of a file
# The types of the files that firmware starts, or looks into, in their order: cores, modules, drivers and volumes
STARTED_TYPES = {3, 4, 5, 6, 7, 8, 0xA, 0xB, 0xC, 0xD, 0xE, 0xF}
# The files that list what is started first, wherever it is
APRIORI = [boottest.DXE_APRIORI, uuid.UUID('1b45cc0a-156a-428a-af62-49864da0e6e6').bytes_le]
# The header of a compressed BIOS binary, and where it states the size of the Zlib stream behind it
BINARY_HEADER, BINARY_STREAM_SIZE = 0x100, 0x14
BIOS_DIRECTORIES = b'$BHD', b'$BL2'  # What their tables begin with
MIN_MODULE, MODULE_CHANGE = 0x400, 0x100
# So much that a packed file needs more room than it has, and not more than the empty files mostly have
MOVING_CHANGE = 0x4000
# Levels of zlib that make longer streams than the best one. A vendor can have used the first
OTHER_LEVELS, MORE_DATA = (6, 5), 0x1000
# A volume with 15 MB or more gets a file that makes it too large for the short header of its section
NEAR_LIMIT = 0xF00000
SHORT_HEADER, LONG_HEADER = 4, 8
CHANGEABLE_VOLUMES = ('FFSv2', 'FFSv3')
HASH_FILE = 'protected ranges hash file'  # The name of AMI's, whose data the parser checks
DESCRIPTOR_STRAP = 0x104  # A byte of the flash descriptor without a meaning for the parser
# On so many images each task works at least once, unless the builder refuses it for no good reason
ENOUGH_RUNS = 30
GUID = re.compile(r'^[0-9A-F]{8}(-[0-9A-F]{4}){3}-[0-9A-F]{12}$')


def parent_file(by_path, item):
    """The nearest file around an item"""
    path = item['path']
    while '.' in path:
        path = path.rsplit('.', 1)[0]
        if by_path.get(path, {}).get('type') == 'File':
            return by_path[path]
    return None


def guid_of(file):
    """None for a file with a name in the place of its GUID, as some of older Phoenix firmware have"""
    name = file['name'].split(' | ')[0] if file else ''
    return name if GUID.match(name) else None


def files_of(items, guid):
    return [i for i in items if i['type'] == 'File' and guid_of(i) == guid]


def sections_of(items, guid, section_type):
    by_path = {i['path']: i for i in items}
    kind = ('Section', SUBTYPES[section_type])
    return [i for i in items if (i['type'], i['subtype']) == kind and guid_of(parent_file(by_path, i)) == guid]


def signature_of(update):
    return next((line[len(HEX_SIGNATURE):].rstrip('h').lstrip('0') for line in update['info']
                 if line.startswith(HEX_SIGNATURE)), None)


def updates_of(items, signature):
    return [i for i in items if i['type'] == 'Intel microcode' and signature_of(i) == signature]


def with_number(name, matches, item):
    """A name with K/N where several items have it"""
    if len(matches) == 1:
        return name
    return '%s %d/%d' % (name, [i['path'] for i in matches].index(item['path']) + 1, len(matches))


def name_of_file(items, file):
    return with_number(guid_of(file), files_of(items, guid_of(file)), file)


def name_of_section(items, section, section_type):
    guid = guid_of(parent_file({i['path']: i for i in items}, section))
    return with_number('%s %s' % (guid, section_type), sections_of(items, guid, section_type), section)


def file_count(items):
    return len([i for i in items if i['type'] == 'File' and i['subtype'] != 'Pad'])


def chosen(candidates, seed):
    """Another one for each image, and always the same for one"""
    return candidates[seed % len(candidates)] if candidates else None


def wrong_body(find, number, content):
    """A check that the item with this number among those that find(items) returns has these bytes"""
    def wrong(tree):
        matches = find(tree.items)
        if number >= len(matches) or tree.body(matches[number]) != content:
            return ["the item isn't the new one"]
        return []
    return wrong


def replaced_section(tree, section, section_type, content, expected=None):
    """A section with another body, or one that has other bytes in the end as the builder corrects some"""
    guid = guid_of(parent_file({i['path']: i for i in tree.items}, section))

    def find(items):
        return sections_of(items, guid, section_type)
    number = [i['path'] for i in find(tree.items)].index(section['path'])
    line = 'replace %s body %s' % (name_of_section(tree.items, section, section_type), NEW_FILE)
    return Task(line, {NEW_FILE: content}, wrong_body(find, number, expected or content))


def replaced_update(tree, update, new, wrong_about):
    """An update with new bytes. wrong_about(result, found) looks at the item that is there now"""
    signature = signature_of(update)
    matches = updates_of(tree.items, signature)
    number = [i['path'] for i in matches].index(update['path'])

    def wrong(result):
        found = updates_of(result.items, signature)
        is_there = number < len(found) and result.whole(found[number]) == new
        return wrong_about(result, found[number]) if is_there else ["the item isn't the new one"]
    return Task('replace %s %s' % (with_number('microcode ' + signature, matches, update), NEW_FILE),
                {NEW_FILE: new}, wrong)


def updates_in_image(tree):
    return [i for i in tree.items if i['type'] == 'Intel microcode' and i['base'] is not None and signature_of(i)]


def updates_outside(tree, holders):
    """The updates of the image that don't lie in an item of these types"""
    types = {i['path']: i['type'] for i in tree.items}
    return [i for i in updates_in_image(tree) if types.get(i['path'].rpartition('.')[0]) not in holders]


def shown_fits(tree):
    return {i['base'] for i in tree.items if i['type'] == 'FIT' and i['base'] is not None}


def microcode_task(tree, seed):
    """An update with another revision, and with the checksum that keeps the sum of all its words"""
    update = chosen(updates_in_image(tree), seed)
    if not update:
        return None
    new = bytearray(tree.whole(update))
    for offset, change in ((UPDATE_REVISION, 1), (UPDATE_CHECKSUM, -1)):
        value = struct.unpack_from('<I', new, offset)[0]
        struct.pack_into('<I', new, offset, (value + change) % 2 ** 32)
    return replaced_update(tree, update, bytes(new),
                           lambda _, found: ['the item moved'] if found['base'] != update['base'] else [])


FILE_OF_COREBOOT = ('CBFS file',)  # Its updates are found by its size, so none of them can have another one


def resized_microcode_task(tree, seed, change):
    """An update that a FIT leads to, with more or less data. Every entry of each FIT has to lead to what it did"""
    named = {entry.offset for fit in fitread.fits_of(tree.image) for entry in fit.entries
             if entry.type == fitread.MICROCODE}
    update = chosen([i for i in updates_outside(tree, FILE_OF_COREBOOT) if i['base'] in named], seed)
    new = update and fitread.resized(tree.whole(update), change)
    if not new:
        return None
    return replaced_update(tree, update, new,
                           lambda result, _: fitread.wrong_after(tree.image, result.image, update['base'], new))


def larger_microcode_task(tree, seed):
    return resized_microcode_task(tree, seed, UPDATE_CHANGE)


def smaller_microcode_task(tree, seed):
    return resized_microcode_task(tree, seed, -UPDATE_CHANGE)


# Items that hold one update, or several as one piece, so that none can come or go
CONTAINERS_OF_ONE = 'CBFS file', 'CPD partition'


def named_updates(tree, count=1):
    """The updates that a FIT leads to and that can get others beside them, if each FIT leads to so many"""
    offsets = [{entry.offset for entry in fit.entries if entry.type == fitread.MICROCODE}
               for fit in fitread.fits_of(tree.image)]
    updates = updates_outside(tree, CONTAINERS_OF_ONE)
    if any(len([i for i in updates if i['base'] in named]) < count for named in offsets):
        return []
    return [i for i in updates if any(i['base'] in named for named in offsets)]


def name_of_update(tree, update):
    signature = signature_of(update)
    return with_number('microcode ' + signature, updates_of(tree.items, signature), update)


def insert_microcode_task(tree, seed):
    """An update for one more processor behind one that a FIT leads to. In every second image it is a small one"""
    beside = chosen(named_updates(tree), seed // 2)
    if not beside:
        return None
    new = tree.whole(beside)
    if seed % 2 and len(new) > UPDATE_CHANGE:
        new = make_small(new)
    new = bytearray(new)
    struct.pack_into('<I', new, fitread.SIGNATURE_OF_CPU, int(NEW_CPU, 16))
    new = fitread.with_right_sums(new)
    empty = {entry.offset for fit in fitread.fits_of(tree.image) for entry in fit.entries
             if entry.type == fitread.MICROCODE} - {i['base'] for i in updates_in_image(tree)}

    def wrong(result):
        found = updates_of(result.items, NEW_CPU)
        out = [] if [result.whole(i) for i in found] == [new] else ["the new update isn't there once"]
        in_front = [i for i in updates_in_image(result) if found and i['base'] < found[0]['base']]
        is_beside = in_front and result.whole(max(in_front, key=lambda i: i['base'])) == tree.whole(beside)
        if found and not is_beside and found[0]['base'] not in empty:
            out.append("the new update isn't behind the old one")
        return out + fitread.wrong_with_other_count(tree.image, result.image, beside['base'], new,
                                                    shown_fits(tree))
    return Task('insert after %s %s' % (name_of_update(tree, beside), NEW_FILE), {NEW_FILE: new}, wrong)


def make_small(update):
    """The smallest update, with the header of another one"""
    out = bytearray(update[:UPDATE_CHANGE])
    struct.pack_into('<II', out, fitread.DATA_SIZE, UPDATE_CHANGE - fitread.HEADER_SIZE, UPDATE_CHANGE)
    return bytes(out)


def remove_microcode_task(tree, seed):
    """An update that a FIT leads to goes, if that leads to others too"""
    update = chosen(named_updates(tree, 2), seed)
    if not update:
        return None
    old, count = tree.whole(update), len(updates_in_image(tree)) - 1
    copies = len([i for i in updates_in_image(tree) if tree.whole(i) == old]) - 1

    def wrong(result):
        updates, out = updates_in_image(result), []
        if len([i for i in updates if result.whole(i) == old]) != copies:
            out.append('the update is still there')
        if len(updates) != count:
            out.append('%d updates instead of %d' % (len(updates), count))
        return out + fitread.wrong_with_other_count(tree.image, result.image, update['base'],
                                                    shown=shown_fits(tree))
    return Task('remove ' + name_of_update(tree, update), {}, wrong)


def driver_images(tree):
    """The PE32 sections in drivers that a list can name"""
    by_path = {i['path']: i for i in tree.items}
    images = [i for i in tree.items if (i['type'], i['subtype']) == ('Section', SUBTYPES[PE32])]
    files = [parent_file(by_path, i) for i in images]
    return [i for i, file in zip(images, files) if guid_of(file) and file['subtype'] == 'DXE driver']


def driver_task(tree, seed):
    """The image of a packed driver, as a newer version of it that is larger"""
    image = chosen([i for i in driver_images(tree) if i['compressed']], seed)
    return image and replaced_section(tree, image, PE32, tree.body(image) + b'\0' * DRIVER_GROWTH)


def option_rom_task(tree, seed):
    """Raw data that is half as long again, an option ROM where there is one"""
    by_path = {i['path']: i for i in tree.items}
    sections = [i for i in tree.items if (i['type'], i['subtype']) == ('Section', SUBTYPES[RAW])
                and MIN_SECTION <= i['body'] <= MAX_SECTION and guid_of(parent_file(by_path, i))
                and HASH_FILE not in parent_file(by_path, i)['name']]
    roms = [i for i in sections if by_path.get(i['path'] + '.0', {}).get('type') == 'Option ROM']
    section = chosen(roms or sections, seed)
    if not section:
        return None
    body = tree.body(section)
    return replaced_section(tree, section, RAW, body + body[:len(body) // 2])


def changeable_files(tree, subtype):
    """The files of a type in volumes that can have a file more or less. Those of older Phoenix firmware can't"""
    old = {i['path'] for i in tree.items if (i['type'], i['subtype']) == ('Volume', 'Phoenix')}
    return [i for i in tree.items if (i['type'], i['subtype']) == ('File', subtype)
            and i['path'].rpartition('.')[0] not in old]


def drivers_of(tree):
    """The drivers that a list can name, in volumes that can have a file more or less"""
    return [i for i in changeable_files(tree, 'DXE driver') if guid_of(i)]


def insert_task(tree, seed):
    """A driver behind another one: its copy with a GUID of its own"""
    drivers = sorted(drivers_of(tree), key=snapread.size)
    driver = chosen(drivers[:max(1, len(drivers) // SMALL_PART)], seed)
    if not driver:
        return None
    new = bytearray(tree.whole(driver))
    old_byte, new[0] = new[0], new[0] ^ 0xFF
    new[FILE_HEADER_SUM] = (new[FILE_HEADER_SUM] + old_byte - new[0]) % 256
    new, count = bytes(new), file_count(tree.items) + 1

    def is_new(result, file):
        # The code of a driver outside of packed data can be linked for its new place
        whole = result.whole(file)
        return whole[:FILE_HEADER_SUM] == new[:FILE_HEADER_SUM] and (not file['compressed'] or whole == new)

    def wrong(result):
        out, found = [], file_count(result.items)
        if found != count:
            out.append('%d files instead of %d' % (found, count))
        if len([i for i in result.items if i['type'] == 'File' and is_new(result, i)]) != 1:
            out.append("the new file isn't there once")
        return out
    return Task('insert after %s %s' % (name_of_file(tree.items, driver), NEW_FILE), {NEW_FILE: new}, wrong)


def files_in(tree, volume):
    """The bytes of the files in a volume, without the pad files"""
    return [tree.whole(i) for i in tree.items if i['type'] == 'File' and i['subtype'] != 'Pad'
            and i['path'].rpartition('.')[0] == volume]


def listed_first(tree, volume):
    """The GUIDs that the a priori files of a volume list"""
    out = set()
    for file in tree.items:
        if file['type'] != 'File' or file['path'].rpartition('.')[0] != volume:
            continue
        if tree.whole(file)[:GUID_SIZE] not in APRIORI:
            continue
        for section in tree.items:
            if section['path'].rpartition('.')[0] == file['path'] and section['subtype'] == SUBTYPES[RAW]:
                body = tree.body(section)
                out |= {body[n:n + GUID_SIZE] for n in range(0, len(body) - GUID_SIZE + 1, GUID_SIZE)}
    return out


def foreign_driver_task(tree, _):
    """A driver that has nothing in common with the others goes into the volume with the DXE core. It needs so much
    room that some images only have it once their files get another order"""
    core = next(iter(changeable_files(tree, 'DXE core')), None)
    if not core:
        return None
    volume = core['path'].rpartition('.')[0]
    new = bootcode.driver(bootcode.X64, boottest.FOREIGN_SIZE)
    guid, old = new[:GUID_SIZE], files_in(tree, volume)

    def keep(file):
        """What stays of a file for sure. Code outside of packed data can be linked for its new place"""
        return file if core['compressed'] else file[:GUID_SIZE] + file[FILE_TYPE:FILE_TYPE + 1]

    def around_new(result):
        """The volume with the new file in the changed image"""
        found = [i for i in result.items if i['type'] == 'File' and result.whole(i)[:GUID_SIZE] == guid]
        return found[0]['path'].rpartition('.')[0] if len(found) == 1 else None

    def others(result):
        return [file for file in files_in(result, around_new(result)) if file[:GUID_SIZE] != guid]

    def wrong(result):
        if around_new(result) is None:
            return ["the new file isn't there once"]
        before, after = list(map(keep, old)), list(map(keep, others(result)))
        if sorted(before) != sorted(after):
            return ["the other files aren't those from before"]
        names = {file[:GUID_SIZE] for file in before}
        moved = [name for name in names if [f for f in before if f[:GUID_SIZE] == name]
                 != [f for f in after if f[:GUID_SIZE] == name]]
        return ['files with one GUID changed places'] if moved else []

    def has_new_start_order(result):
        listed = listed_first(tree, volume) | listed_first(result, around_new(result))

        def started(files):
            return [keep(f) for f in files if f[FILE_TYPE] in STARTED_TYPES and f[:GUID_SIZE] not in listed]
        return started(old) != started(others(result))
    lines = ['image ' + hashlib.sha256(tree.image).hexdigest(), 'insert into item %s %s' % (volume, NEW_FILE)]
    return Task('\n'.join(lines), {NEW_FILE: new}, wrong, has_new_start_order)


def volumes_of(tree):
    return [i for i in tree.items if i['type'] == 'Volume']


def around(tree, item, kind):
    """The nearest item of a type around another one, None if there is none"""
    by_path = {i['path']: i for i in tree.items}
    path = item['path'].rpartition('.')[0]
    while path and by_path[path]['type'] != kind:
        path = path.rpartition('.')[0]
    return by_path.get(path)


def large_volume_task(tree, _):
    """A file of zeros for the first volume in a section with nearly 16 MB. The section then needs a longer header,
    which only version 3 of the file system has, and which mustn't move the volume"""
    near = {i['path'] for i in tree.items if i['type'] == 'Section' and i['header'] == SHORT_HEADER
            and snapread.size(i) >= NEAR_LIMIT}
    volume = next((i for i in volumes_of(tree) if i['subtype'] in CHANGEABLE_VOLUMES
                   and i['path'].rpartition('.')[0] in near), None)
    if not volume:
        return None
    section = around(tree, volume, 'Section')
    new = boottest.file_over_limit(tree, volume)
    guid, old = new[:GUID_SIZE], files_in(tree, volume['path'])
    outer = around(tree, section, 'Volume')
    versions = ['FFSv3' if i is outer else i['subtype'] for i in volumes_of(tree)]
    place = section['offset'] + section['header']

    def wrong(result):
        found = [i for i in result.items if i['type'] == 'File' and result.whole(i)[:GUID_SIZE] == guid]
        if len(found) != 1 or result.whole(found[0]) != new:
            return ["the new file isn't there once"]
        inner = around(result, found[0], 'Volume')
        holder, out = around(result, inner, 'Section'), []
        if sorted(f for f in files_in(result, inner['path']) if f[:GUID_SIZE] != guid) != sorted(old):
            out.append("the other files aren't those from before")
        if snapread.size(holder) < boottest.LARGE_SIZE:
            out.append('the section is smaller than 16 MB')
        if holder['header'] != LONG_HEADER:
            out.append('the section has a header of %d bytes' % holder['header'])
        elif holder['offset'] + holder['header'] != place:
            out.append('the volume begins at another place of its file')
        now = [i['subtype'] for i in volumes_of(result)]
        if now != versions:
            out.append('the volumes are %s, not %s' % (' '.join(now), ' '.join(versions)))
        return out
    lines = ['image ' + hashlib.sha256(tree.image).hexdigest(),
             'insert into item %s %s' % (volume['path'], NEW_FILE)]
    return Task('\n'.join(lines), {NEW_FILE: new}, wrong, asks_version=outer['subtype'] == 'FFSv2')


def removable_drivers(tree):
    return [i for i in drivers_of(tree) if not any(r.startswith('pin ') for r in i['records'])]


def removed(tree, name, number=1):
    """The files with a name removed, of which there are so many"""
    count = file_count(tree.items) - number

    def wrong(result):
        found = file_count(result.items)
        return ['%d files instead of %d' % (found, count)] if found != count else []
    return Task('remove ' + name, {}, wrong)


def remove_task(tree, seed):
    driver = chosen(removable_drivers(tree), seed)
    return driver and removed(tree, name_of_file(tree.items, driver))


def holder_of(by_path, item):
    """The item itself, or the one in the image with the packed data it comes from"""
    while item['compressed'] and '.' in item['path']:
        item = by_path[item['path'].rsplit('.', 1)[0]]
    return item


def drivers_under(tree, entries):
    """(a driver, the first of these entries with hashes that covers it) for each driver under one"""
    by_path = {i['path']: i for i in tree.items}
    out = []
    for driver in removable_drivers(tree):
        holder = holder_of(by_path, driver)
        if holder['base'] is None:
            continue
        place = [(holder['base'], holder['base'] + snapread.size(holder))]
        entry = next((e for e in entries if any(hashread.overlap(place, ranges) for ranges in e.covered)), None)
        if entry:
            out.append((driver, entry))
    return out


def descriptor_task(tree, entries):
    """Another strap in a flash descriptor with a hash, and in the backup copy that has the same bytes"""
    first = entries[0].covered[0][0][0]
    size = hashread.DESCRIPTOR_SIZE
    new = bytearray(tree.image[first:first + size])
    new[DESCRIPTOR_STRAP] ^= 1
    starts = [start - hashread.DESCRIPTOR_HASH for e in entries for start, _ in e.places]
    lines = ['image ' + hashlib.sha256(tree.image).hexdigest()]
    lines += ['replace item %s body %s' % (e.path, NEW_FILE) for e in entries]

    def wrong(result):
        there = all(result.image[start + DESCRIPTOR_STRAP] == new[DESCRIPTOR_STRAP] for start in starts)
        return [] if there else ["the change isn't in both copies"]
    return Task('\n'.join(lines), {NEW_FILE: bytes(new)}, wrong)


def removed_under(tree, driver, entry):
    """The driver removed from every volume that the hashes over it stand for"""
    copies = files_of(tree.items, guid_of(driver))
    if len(entry.covered) > 1 and len(copies) > 1:
        return removed(tree, guid_of(driver) + ' all', len(copies))
    return removed(tree, name_of_file(tree.items, driver))


def unsigned_hash_task(tree, seed):
    """Something under a hash that can be calculated anew: a driver, which leaves every volume that the hash stands
    for, or the flash descriptor with its copy"""
    entries = hashread.renewable(tree.items)
    found = drivers_under(tree, [e for e in entries if not e.is_descriptor])
    descriptors = [e for e in entries if e.is_descriptor]
    if descriptors and (seed % 2 or not found):
        return descriptor_task(tree, descriptors)
    if not found:
        return None
    return removed_under(tree, *chosen(found, seed))


def one_copy_task(tree, seed):
    """A driver that leaves only one of the volumes a hash stands for"""
    entries = [e for e in hashread.renewable(tree.items) if len(e.covered) > 1 and not e.is_descriptor]
    found = chosen(drivers_under(tree, entries), seed)
    return found and removed(tree, name_of_file(tree.items, found[0]))


def table_task(tree, seed):
    """Another last byte of an ACPI or Video BIOS table in a raw section. Its checksum has to follow if it was
    right, and any other one stays"""
    by_path = {i['path']: i for i in tree.items}
    found = []
    for table in tree.items:
        section = by_path.get(table['path'].rpartition('.')[0])
        is_raw = section and (section['type'], section['subtype']) == ('Section', SUBTYPES[RAW])
        if is_raw and replacecheck.table_checksum(table) and guid_of(parent_file(by_path, section)):
            found.append((table, section))
    if not found:
        return None
    table, section = chosen(found, seed)
    field, _, result = replacecheck.table_checksum(table)
    start = table['offset'] - section['header']
    last = start + table['header'] + table['body'] - 1
    old = tree.body(section)
    new = bytearray(old)
    new[last] ^= 0xFF
    expected = bytearray(new)
    if result == 'valid':
        expected[start + field] = (old[start + field] + old[last] - new[last]) % 256
    task = replaced_section(tree, section, RAW, bytes(new), bytes(expected))
    guid = guid_of(parent_file(by_path, section))
    if len(sections_of(tree.items, guid, RAW)) > 1:
        return task
    return Task('%s %s O:%X:%02X' % (guid, RAW, last, new[last]), {}, task.wrong)


def patch_task(tree, seed):
    """An old patch line for bytes that are once in the image of a driver"""
    by_path = {i['path']: i for i in tree.items}
    image = chosen(driver_images(tree), seed)
    if not image:
        return None
    body = tree.body(image)
    places = [n for n in range(len(body) // 4, len(body) - PATCH_SIZE, PATCH_SIZE)]
    start = next((n for n in places if body.count(body[n:n + PATCH_SIZE]) == 1), None)
    if start is None:
        return None
    old = body[start:start + PATCH_SIZE]
    new = old[:-1] + bytes([old[-1] ^ 0xFF])
    task = replaced_section(tree, image, PE32, body[:start] + new + body[start + PATCH_SIZE:])
    line = '%s %s P:%s:%s' % (guid_of(parent_file(by_path, image)), PE32, old.hex().upper(), new.hex().upper())
    return Task(line, {}, task.wrong)


def data_of_binary(image, base):
    """The data of the compressed BIOS binary at a place, read from the bytes of the image. None if the stream
    hasn't the size that its header states"""
    size = struct.unpack_from('<I', image, base + BINARY_STREAM_SIZE)[0]
    unpacker = zlib.decompressobj()
    try:
        data = unpacker.decompress(image[base + BINARY_HEADER:base + BINARY_HEADER + size])
    except zlib.error:
        return None
    return data if unpacker.eof and not unpacker.unused_data else None


def binaries_of(tree):
    """The compressed BIOS binaries that lie in the image as they are"""
    return [i for i in tree.items if i['type'] == 'PSP file' and i['uncompressed'] is not None
            and i['base'] is not None]


def modules_in(tree, holders):
    """[(section, the one of these items it is in)] with executables, and raw data without items in it"""
    by_path = {i['path']: i for i in tree.items}
    parents = {i['path'].rpartition('.')[0] for i in tree.items}
    return [(i, holder) for holder in holders for i in tree.items if i['path'].startswith(holder['path'] + '.')
            and i['type'] == 'Section' and i['subtype'] in SUBTYPES.values() and i['path'] not in parents
            and i['body'] >= MIN_MODULE and guid_of(parent_file(by_path, i))]


def with_noise(tree, section, count, seed):
    """The task that replaces so many bytes in the middle of a module by noise, and the new bytes of the module"""
    old = tree.body(section)
    start = (len(old) - count) // 2
    new = old[:start] + hashlib.shake_128(b'%d' % seed).digest(count) + old[start + count:]
    section_type = next(number for number, name in SUBTYPES.items() if name == section['subtype'])
    return replaced_section(tree, section, section_type, new), new


def amd_binary_task(tree, seed):
    """A module in the BIOS that AMD's PSP unpacks, with noise in its middle. In every second image that is half of
    the largest one, which mostly makes the stream longer, as a small change doesn't"""
    found = modules_in(tree, binaries_of(tree))
    if not found:
        return None
    (section, binary), count = chosen(found, seed // 2), MODULE_CHANGE
    if seed % 2:
        section, binary = max(found, key=lambda pair: pair[0]['body'])
        count = section['body'] // 2
    task, new = with_noise(tree, section, count, seed)
    size = len(data_of_binary(tree.image, binary['base']) or b'')

    def wrong(result):
        data = data_of_binary(result.image, binary['base'])
        if data is None:
            return ["the stream of the binary hasn't the size that its header states"]
        out = task.wrong(result)
        if size and len(data) != size:
            out.append('the data of the binary has another size')
        if new not in data and not is_packed_in(tree, section, binary):
            out.append("the binary hasn't the new data")
        return out
    return Task(task.line, task.files, wrong)


def packed_coreboot_files(tree):
    """The files of coreboot in the image that are packed as a whole or have packed segments"""
    packed = {path for i in tree.items if i['uncompressed'] is not None and i['type'].startswith('CBFS')
              for path in (i['path'], i['path'].rpartition('.')[0])}
    return [i for i in tree.items if i['type'] == 'CBFS file' and i['base'] is not None and i['path'] in packed]


def in_coreboot(tree, section, file, count, seed):
    """Noise in a module, after which the file of coreboot around it has to be the only one that changed"""
    task, _ = with_noise(tree, section, count, seed)

    def wrong(result):
        return task.wrong(result) + cbfsimage.wrong_after(tree.image, result.image, file['base'])
    return Task(task.line, task.files, wrong)


def coreboot_module_task(tree, seed):
    """A module in a packed file of coreboot, with a small change that mostly leaves the file in its place"""
    found = chosen(modules_in(tree, packed_coreboot_files(tree)), seed)
    return found and in_coreboot(tree, *found, MODULE_CHANGE, seed)


def coreboot_move_task(tree, seed):
    """The largest module in such a file, with so much noise that the file has to move"""
    found = modules_in(tree, packed_coreboot_files(tree))
    file = chosen(sorted({file['path'] for _, file in found}), seed)
    if not file:
        return None
    section, holder = max((pair for pair in found if pair[1]['path'] == file), key=lambda pair: pair[0]['body'])
    return in_coreboot(tree, section, holder, min(section['body'] // 2, MOVING_CHANGE), seed)


def new_amd_binary_task(tree, seed):
    """A whole compressed BIOS binary with the same data in a stream of another size. In every second image it has
    more data, which its directory doesn't state, so it has to be refused"""
    binary = chosen(binaries_of(tree), seed // 2)
    data = binary and data_of_binary(tree.image, binary['base'])
    if not data:
        return None
    has_more = seed % 2 == 1
    base = binary['base']
    streams = [zlib.compress(b'\xff' * MORE_DATA * has_more + data, level) for level in OTHER_LEVELS]
    stream = next(s for s in streams if not tree.image.startswith(s, base + BINARY_HEADER))
    header = bytearray(tree.image[base:base + BINARY_HEADER])
    struct.pack_into('<I', header, BINARY_STREAM_SIZE, len(stream))
    new = bytes(header) + stream

    def wrong(result):
        if has_more:
            return ['a binary that unpacks to another size was taken']
        return [] if result.image[base:base + len(new)] == new else ["the binary isn't the new one"]
    # Only a list for this very image can name an item by its path
    line = 'image %s\nreplace item %s %s' % (hashlib.sha256(tree.image).hexdigest(), binary['path'], NEW_FILE)
    return Task(line, {NEW_FILE: new}, wrong)


def is_packed_in(tree, item, holder):
    """Whether something between the two has packed data of its own"""
    by_path = {i['path']: i for i in tree.items}
    path = item['path'].rpartition('.')[0]
    while path != holder['path'] and by_path[path]['uncompressed'] is None:
        path = path.rpartition('.')[0]
    return path != holder['path']


TASKS = collections.OrderedDict([
    ('microcode', microcode_task), ('driver', driver_task), ('option-rom', option_rom_task),
    ('insert', insert_task), ('remove', remove_task), ('patch', patch_task),
    ('larger-microcode', larger_microcode_task), ('smaller-microcode', smaller_microcode_task),
    ('microcode-insert', insert_microcode_task), ('microcode-remove', remove_microcode_task),
    ('unsigned-hash', unsigned_hash_task), ('one-copy', one_copy_task), ('table-checksum', table_task),
    ('foreign-driver', foreign_driver_task), ('large-volume', large_volume_task), ('amd-binary', amd_binary_task),
    ('new-amd-binary', new_amd_binary_task), ('coreboot-module', coreboot_module_task),
    ('coreboot-move', coreboot_move_task)])


def has_fit(image):
    return fitread.SIGNATURE in image


def has_bios_directory(image):
    return any(cookie in image for cookie in BIOS_DIRECTORIES)


def has_coreboot_file(image):
    return cbfsimage.MAGIC in image


# A part of each reason that a task may be refused for, apart from those that every task can have
USUAL_REFUSALS = ("isn't what a flash chip holds", "can't be packed again", 'lies in an update capsule')
NO_ROOM = (' lacks ', ' would move', "can't have another size")
# A new file can end behind the ranges that hashes cover, and then the free space behind it is one no hash covers
NO_COVERED_ROOM = (*NO_ROOM, 'Volume has room for another executable')
REFUSALS = {
    'driver': NO_ROOM, 'option-rom': NO_ROOM, 'foreign-driver': NO_COVERED_ROOM, 'larger-microcode': NO_ROOM,
    'microcode-insert': NO_ROOM, 'microcode-remove': (" can't be removed",),
    'insert': NO_COVERED_ROOM, 'large-volume': (' lacks ', "can't hold that"),
    'amd-binary': NO_ROOM, 'new-amd-binary': (' lacks ', "can't hold data of another size"),
    'coreboot-module': NO_ROOM, 'coreboot-move': NO_ROOM}

# What the bytes of an image have to have for some of the tasks
NEEDS = {'larger-microcode': has_fit, 'smaller-microcode': has_fit,
         'microcode-insert': has_fit, 'microcode-remove': has_fit,
         'unsigned-hash': vendorhashes.right_hashes, 'one-copy': vendorhashes.right_hashes,
         'amd-binary': has_bios_directory, 'new-amd-binary': has_bios_directory,
         'coreboot-module': has_coreboot_file, 'coreboot-move': has_coreboot_file}


def is_worth_it(names, image):
    """Whether it is worth to parse an image for these tasks"""
    return any(name not in NEEDS or NEEDS[name](image) for name in names)


def in_turn(number, count):
    """The tasks of an image when each gets only some of them: all tasks get as many images"""
    names = list(TASKS)
    if count >= len(names):
        return names
    return [names[(number * count + k) % len(names)] for k in range(count)]


def refusals(text):
    """The reasons for refusals without names and numbers, which every image has of its own"""
    out = []
    for line in map(str.strip, text.split('\n')):
        if line.startswith('Refused: '):
            words = ['*' if re.search(r'\d|.[A-Z]', word) else word for word in line[len('Refused: '):].split()]
            out.append(re.sub(r'\*( \*)+', '*', ' '.join(words)))
    return out


def wrong_refusals(name, text):
    """The reasons for refusals that the task with this name can't have. One of them is a fault of the builder, or
    the task is no change that somebody would make"""
    expected = (*USUAL_REFUSALS, *REFUSALS.get(name, ()))
    return ['is refused, as ' + reason for reason in refusals(text)
            if not any(part in reason for part in expected)]


def findings(plan, run):
    """What is wrong about the two runs of a task, apart from the saved image"""
    if run.code not in (DONE, boottest.REFUSED):
        return ['ends with %d: %s' % (run.code, run.err.strip().split('\n')[0])]
    out = []
    if plan.code == OPEN and run.code == DONE:
        if 'Question ' not in plan.out:
            out.append('the plan ends with %d without a question' % OPEN)
    elif plan.code != run.code:
        out.append('the plan ends with %d, and the run with %d' % (plan.code, run.code))
    expected = {SAVED, LOG} if run.code == DONE else set()
    out += ['%s is missing' % name for name in sorted(expected - run.files)]
    out += ['%s is left over' % name for name in sorted(run.files - expected)]
    out += ['%s is left over by the plan' % name for name in sorted(plan.files)]
    if run.code == boottest.REFUSED and not refusals(run.out):
        out.append('is refused without a reason')
    if FAULT in run.out:
        out.append('blames the program: ' + '; '.join(refusals(run.out)))
    return out


def wrong_hashes(old, new, text):
    """What is wrong about the vendor hashes of a changed image, for which the builder printed this"""
    changes = vendorhashes.changes(old.image, new.image)
    renewable = {place for e in hashread.renewable(old.items) if e.is_over(changes) for place in e.places}
    is_asked = BROKEN_HASH in text
    return (vendorhashes.wrong_after(old.image, new.image, renewable, is_asked)
            + cbfsimage.wrong_signatures(old.image, new.image, text))


def wrong_question(task, result, text):
    """Whether the tool, which printed this, asks about a new start order or version exactly when there is one"""
    is_asked = VOLUME_VERSION in text
    if task.asks_version is not None and task.asks_version != is_asked:
        return ['asks about a new version that no volume needs' if is_asked
                else "doesn't ask about the new version of a volume"]
    if not task.has_new_start_order:
        return []
    is_asked = START_ORDER in text
    if task.has_new_start_order(result) == is_asked:
        return []
    return ['asks about a start order that is as before' if is_asked else "doesn't ask about the new start order"]


def wrong_window(old, new, text, files):
    """Whether the tool, which printed this, asks about a larger window exactly when more data has it. The new
    files can bring packed data that had it before"""
    before, after = (sum(WINDOW_LINE in i['info'] for i in tree.items) for tree in (old, new))
    brought = sum(data.count(LARGE_WINDOW_HEADER) for data in files.values())
    if LARGER_WINDOW in text:
        return [] if after > before else ['asks about a larger window that no data has']
    return [] if after - before <= brought else ["doesn't ask about the larger window of packed data"]


def run_tool(tool, image, folder, options):
    before = set(os.listdir(folder))
    r = subprocess.run([tool, image, 'list.txt', *options], cwd=folder, capture_output=True, encoding='utf-8',
                       errors='replace')
    return Run(r.returncode, r.stdout, r.stderr, set(os.listdir(folder)) - before)


def check_task(tools, tree, folder, name, task):
    """(the run's exit code, what is wrong, why it was refused) for the task with this name"""
    image = tree.path
    os.makedirs(folder)
    for file, data in task.files.items():
        with open(os.path.join(folder, file), 'wb') as f:
            f.write(data)
    with open(os.path.join(folder, 'list.txt'), 'w') as f:
        f.write(task.line + '\n')
    plan = run_tool(tools.builder, image, folder, ['--plan'])
    allowed = [word for risk in boottest.RISKS for word in ('--allow', risk)]
    run = run_tool(tools.builder, image, folder, ['-o', SAVED, *allowed])
    wrong = findings(plan, run) + wrong_refusals(name, run.out)
    if run.code == DONE and SAVED in run.files:
        result = boottest.Firmware(tools, os.path.join(folder, SAVED), folder)
        wrong_files = task.wrong(result)
        wrong += wrong_files + wrong_hashes(tree, result, plan.out)
        if not wrong_files:
            wrong += wrong_question(task, result, plan.out) + wrong_window(tree, result, plan.out, task.files)
    with open(os.path.join(folder, 'output.txt'), 'w') as f:
        f.write(plan.out + plan.err + '\n' + run.out + run.err)
    return run.code, wrong, refusals(run.out)


def check_image(job):
    """[(task, exit code, what is wrong, why it was refused)] of an image. The folder of a task stays when
    something is wrong"""
    tools, image, work, names = job
    with open(image, 'rb') as f:
        if not is_worth_it(names, f.read()):
            return []
    folder = os.path.join(work, os.path.basename(image))
    os.makedirs(folder)
    tree = boottest.Firmware(tools, image, folder)
    seed = zlib.crc32(os.path.basename(image).encode())
    out = []
    for name in names:
        task = TASKS[name](tree, seed)
        if task:
            place = os.path.join(folder, name)
            code, wrong, reasons = check_task(tools, tree, place, name, task)
            out.append((name, code, wrong, reasons))
            if not wrong:
                shutil.rmtree(place)
    if not any(wrong for _, _, wrong, _ in out):
        shutil.rmtree(folder)
    return out


def check_images(jobs, workers):
    """What check_image returns for each of these jobs, in their order. In processes, as reading a tree and
    looking for places in it is work of Python itself, which threads do one after the other"""
    try:
        pool = ProcessPoolExecutor(workers)
    except OSError as e:  # A sandbox can refuse the semaphores a pool needs
        sys.stderr.write('running in one process: %s\n' % e)
        yield from map(check_image, jobs)
        return
    with pool:
        yield from pool.map(check_image, jobs)


def without_images(names, results):
    """Those of the named tasks that no image had anything for. A check of them has shown nothing"""
    met = {task[0] for _, tasks in results for task in tasks}
    return [name for name in names if name not in met]


def summary(results):
    """(lines on how each task went over all images, the number of tasks with findings), from [(image, what
    check_image returned)]"""
    lines, wrong_ones = [], 0
    for task in TASKS:
        runs = [(image, *rest) for image, tasks in results for name, *rest in tasks if name == task]
        if not runs:
            continue
        findings_of = [(image, wrong) for image, _, wrong, _ in runs if wrong]
        wrong_ones += len(findings_of)
        done = len([r for r in runs if r[1] == DONE and not r[2]])
        refused = len([r for r in runs if r[1] == boottest.REFUSED and not r[2]])
        lines.append('%-17s %2d done, %d refused, %d with findings' % (task, done, refused, len(findings_of)))
        reasons = collections.Counter(reason for r in runs for reason in r[3])
        first = {reason: r[0] for r in reversed(runs) for reason in r[3]}
        lines += ['%6d  %s, such as %s' % (count, reason, first[reason])
                  for reason, count in reasons.most_common()]
        for image, wrong in findings_of:
            lines += ['  %s %s: %s' % (image, task, '; '.join(wrong)),
                      "    again: harness.py tasks-check --task %s '%s'" % (task, image)]
        if len(runs) >= ENOUGH_RUNS and refused == len(runs):
            lines.append('  %s: is refused in every image' % task)
            wrong_ones += 1
    return lines, wrong_ones
