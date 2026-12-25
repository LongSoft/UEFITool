"""Small modules for boottest.py, made by hand: a driver and a PEI module that write a line to the serial port.
The PEI module finds its line by an absolute address, so the line only shows when the builder linked the module for
the place it gave it.
"""
import hashlib
import struct

DRIVER_LINE, MODULE_LINE = b'[inserted driver runs]', b'[new PEI module runs]'
X64, ARM64 = 0x8664, 0xAA64
SERIAL_X64 = b'\x66\xBA\xF8\x03'  # mov dx, 3F8h
SERIAL_ARM64 = 0xD2A12009  # mov x9, #9000000h
# Where an AArch64 machine has its serial port. In x86-64 ones it is always at the same place
QEMU_PORT, FUSION_PORT = 0x9000000, 0x3FFF03F8
RETURN_X64 = b'\x31\xC0\xC3'  # xor eax, eax; ret
RETURN_ARM64 = (0xD2800000, 0xD65F03C0)  # mov x0, #0; ret
SECTION_SIZE = 0x200
RAW_TYPE, FREEFORM_TYPE, MODULE_TYPE, DRIVER_TYPE = 1, 2, 6, 7
PE32_SECTION, RAW_SECTION = 0x10, 0x19
BOOT_SERVICE_DRIVER = 11
RELOCATION_TABLE = 5
HAS_NO_RELOCATIONS, CHARACTERISTICS = 1, 0x2022
RELOCATED_64_BIT = 10
# The header of an FFS file
HEADER_SIZE, HEADER_SUM, DATA_SUM, ATTRIBUTES, SIZE, STATE = 0x18, 0x10, 0x11, 0x13, 0x14, 0x17
HAS_DATA_SUM, NO_DATA_SUM = 0x40, 0xAA


def pe_image(machine, code, relocated=None, alignment=SECTION_SIZE, stripped=False):
    """A PE32+ image based at 0 with code at 200h, and with the offset of an address in it as its one relocation.
    A stripped one says it has none, which keeps firmware from loading it anywhere but at 0"""
    code += b'\0' * (SECTION_SIZE - len(code))
    directories = [(0, 0)] * 16
    table = b''
    flags = CHARACTERISTICS
    if stripped:
        flags |= HAS_NO_RELOCATIONS
    if relocated is not None:
        table = struct.pack('<IIHH', 0, 12, RELOCATED_64_BIT << 12 | SECTION_SIZE + relocated, 0)
        directories[RELOCATION_TABLE] = (2 * SECTION_SIZE, len(table))
        table += b'\0' * (SECTION_SIZE - len(table))
    dos = b'MZ' + b'\0' * 58 + struct.pack('<I', 0x40)
    coff = struct.pack('<4sHHIIIHH', b'PE\0\0', machine, 2 if table else 1, 0, 0, 0, 0xF0, flags)
    optional = struct.pack('<HBBIIIII', 0x20B, 1, 0, SECTION_SIZE, len(table), 0, SECTION_SIZE, SECTION_SIZE)
    optional += struct.pack('<QIIHHHHHHIIIIHH', 0, alignment, alignment, 0, 0, 0, 0, 0, 0, 0,
                            SECTION_SIZE * 2 + len(table), SECTION_SIZE, 0, BOOT_SERVICE_DRIVER, 0)
    optional += struct.pack('<QQQQII', 0, 0, 0, 0, 0, len(directories))
    optional += b''.join(struct.pack('<II', *d) for d in directories)
    sections = struct.pack('<8sIIIIIIHHI', b'.text', SECTION_SIZE, SECTION_SIZE, SECTION_SIZE, SECTION_SIZE, 0, 0,
                           0, 0, 0x60000020)
    if table:
        sections += struct.pack('<8sIIIIIIHHI', b'.reloc', SECTION_SIZE, 2 * SECTION_SIZE, SECTION_SIZE,
                                2 * SECTION_SIZE, 0, 0, 0, 0, 0x42000040)
    head = dos + coff + optional + sections
    return head + b'\0' * (SECTION_SIZE - len(head)) + code + table


def finished(file):
    """An FFS file with the size and the checksums that build tools give it. The sum of the header leaves out the
    data's checksum and the state"""
    data = bytearray(file)
    state = data[STATE]
    data[SIZE:SIZE + 3] = len(data).to_bytes(3, 'little')
    data[HEADER_SUM] = data[DATA_SUM] = data[STATE] = 0
    data[HEADER_SUM] = -sum(data[:HEADER_SIZE]) % 256
    data[DATA_SUM], data[STATE] = NO_DATA_SUM, state
    if data[ATTRIBUTES] & HAS_DATA_SUM:
        data[DATA_SUM] = -sum(data[HEADER_SIZE:]) % 256
    return bytes(data)


def noise(size):
    """Bytes that no packer makes shorter, always the same"""
    blocks = (hashlib.sha256(n.to_bytes(4, 'little')).digest() for n in range(size // 32 + 1))
    return b''.join(blocks)[:size]


def section(section_type, data):
    return (len(data) + 4).to_bytes(3, 'little') + bytes([section_type]) + data


def ffs_file(first_byte, file_type, sections):
    guid = bytes(range(first_byte, first_byte + 16))
    return finished(guid + b'\0\0' + bytes([file_type, 0]) + b'\0\0\0' + b'\xF8' + sections)


def data_file(first_byte, file_type, size):
    """A file of this size with bytes that no packer makes shorter, in a section if its type has some"""
    size -= HEADER_SIZE
    contents = noise(size) if file_type == RAW_TYPE else section(RAW_SECTION, noise(size - 4))
    return ffs_file(first_byte, file_type, contents)


def empty_data_file(first_byte, size):
    """A file of this size with a raw section of zeros, which takes next to no room in packed data"""
    return ffs_file(first_byte, FREEFORM_TYPE, section(RAW_SECTION, bytes(size - HEADER_SIZE - 4)))


def driver(machine, noise_size=0, port=QEMU_PORT):
    """Writes its line byte by byte, without an address in it. So many bytes that don't pack go in front of it"""
    line = DRIVER_LINE + b'\r\n'
    if machine == X64:
        # mov al, c; out dx, al
        code = SERIAL_X64 + b''.join(b'\xB0' + bytes([c]) + b'\xEE' for c in line) + RETURN_X64
    else:
        # movz x9, the lower half of the port; movk x9, the upper one, lsl #16
        words = [0xD2800009 | (port & 0xFFFF) << 5, 0xF2A00009 | port >> 16 << 5]
        for c in line:
            words += [0x52800008 | c << 5, 0x39000128]  # mov w8, #c; strb w8, [x9]
        code = struct.pack('<%dI' % (len(words) + 2), *words, *RETURN_ARM64)
    alignment = 0x1000 if machine == ARM64 else SECTION_SIZE
    sections = section(PE32_SECTION, pe_image(machine, code, alignment=alignment))
    if noise_size:
        more = section(RAW_SECTION, noise(noise_size))
        sections = more + bytes(-len(more) % 4) + sections  # Each begins at a multiple of 4 bytes
    return ffs_file(0x20, DRIVER_TYPE, sections)


def pei_module(machine, has_relocations=True):
    """Runs in place in the flash. Its alignment is small, as firmware doesn't load it from a place that has
    less"""
    line = MODULE_LINE + b'\r\n\0'
    if machine == X64:
        start = SERIAL_X64 + b'\x56\x48\xBE'  # push rsi; mov rsi, line
        # lodsb; test al, al; jz; out dx, al; jmp; pop rsi
        loop = b'\xAC\x84\xC0\x74\x03\xEE\xEB\xF8\x5E' + RETURN_X64
    else:
        load = 0x58000000 | 8 << 5 | 10  # ldr x10, the address behind the code
        start = struct.pack('<8I', SERIAL_ARM64, load - (1 << 5), 0x38401548, 0x34000068, 0x39000128, 0x17FFFFFD,
                            *RETURN_ARM64)  # ldrb w8, [x10], #1; cbz w8; strb w8, [x9]; b
        loop = b''
    address = SECTION_SIZE + len(start) + 8 + len(loop)
    code = start + struct.pack('<Q', address) + loop + line
    relocated = None
    if has_relocations:
        relocated = len(start)
    image = pe_image(machine, code, relocated, 4, stripped=not has_relocations)
    return ffs_file(0x40, MODULE_TYPE, section(PE32_SECTION, image))
