"""Runs a vendor's module that checks the hashes of an image, and prints what it did as JSON. vendorcheck.py starts
this with the Python that has the engine of UEFIEmulator.
Usage: vendorrun.py EMULATOR VENDOR IMAGE MODULE"""
import itertools
import json
import re
import sys

SECONDS = 60  # For the entry and for each notification
BOOT_GUARD_STATUS = 0x13A  # An MSR
# Its value after Boot Guard found the boot block right. Without it some modules check nothing
VERIFIED = 0x10000007D
TIMER, TIMER_STEP = 0x1808, 0x1000  # The port of the ACPI timer, and how far it gets from one read to the next
PCD, PCD_OF_PLATFORM = '06E81C58-4AD7-44BC-8390-F10265F72480', '01F34D25-4DE2-23AD-3FF3-36353FF323F1'
GET_64, FLASH_MAP_ADDRESS = 4, 0x30000017  # A function of the second PPI, and a value it gives to Insyde's module
MAP_SIGNATURE, MAP_HEADER_SIZE, MAX_MAP_SIZE = b'HFDM', 28, 0x10000


def flash_map(image):
    """The place of the last flash map of Insyde, None without one"""
    found = None
    for match in re.finditer(MAP_SIGNATURE, image):
        header = image[match.start():match.start() + MAP_HEADER_SIZE]
        if MAP_HEADER_SIZE < int.from_bytes(header[4:8], 'little') <= MAX_MAP_SIZE and sum(header) & 0xFF == 0:
            found = match.start()
    return found


def options_for(pei, vendor, image):
    """What the module needs of the rest of the firmware"""
    if vendor == 'ami':
        ticks = itertools.count(0, TIMER_STEP)
        return pei.Options(msrs={BOOT_GUARD_STATUS: VERIFIED}, ports={TIMER: lambda _: next(ticks)},
                           stand_ins={PCD: 0}, seconds=SECONDS)
    flash = pei.Flash(image)
    place = flash_map(flash.image)

    def answer(number, arguments):
        if number == GET_64 and arguments[1] == FLASH_MAP_ADDRESS and place is not None:
            return flash.base + place
        return 0
    return pei.Options(stand_ins={PCD_OF_PLATFORM: answer}, seconds=SECONDS)


def main():
    emulator, vendor, image_path, module_path = sys.argv[1:]
    sys.path.insert(0, emulator)
    from uefiemulator import pei
    with open(image_path, 'rb') as image_file, open(module_path, 'rb') as module_file:
        image, module = image_file.read(), module_file.read()
    result = pei.Pei(image, options_for(pei, vendor, image), lambda line: None).run(module)
    json.dump({'ending': [result.ending.kind, result.ending.value], 'boot mode': result.boot_mode,
               'notifications': [[guid, end.kind, end.value] for guid, end in result.notifications],
               'statuses': result.statuses, 'ports': result.ports, 'ppis': result.ppis,
               'hobs': [[kind, content.hex()] for kind, content in result.hobs]}, sys.stdout)


if __name__ == '__main__':
    main()
