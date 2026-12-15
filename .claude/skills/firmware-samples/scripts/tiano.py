"""Unpacks the EFI 1.1 and Tiano compression of compressed sections. UEFITool's common/compression/tiano.md
describes the format; this is a slow copy of its unpacker, for scripts"""
import struct

BLOCK_SIZE_BITS = 16
CODE_LENGTH_BITS = 3
LONG_CODE_LENGTH = 7  # Followed by one set bit for each further one
LONGEST_CODE = 16
LENGTH_VALUE_COUNT = 19  # Of the code for code lengths
LENGTH_VALUE_COUNT_BITS = 5
GAP_INDEX = 3  # Behind the third length of that code, 2 bits say how many of the next ones are 0
GAP_BITS = 2
SYMBOL_COUNT = 510  # 256 bytes, and matches of 3 to 256 bytes
SYMBOL_COUNT_BITS = 9
MATCH_SYMBOLS = 256
SHORTEST_MATCH = 3
UNUSED_ONE, UNUSED_SHORT_RUN, UNUSED_LONG_RUN = 0, 1, 2  # Values of the code for code lengths
SHORTEST_SHORT_RUN, SHORT_RUN_BITS, SHORTEST_LONG_RUN = 3, 4, 20
LENGTH_VALUES = 2  # A value above the runs is a length plus this

EFI11 = ('EFI 1.1', 4)  # Name, bits of the number of distance code lengths
TIANO = ('Tiano', 5)


class Damaged(Exception):
    pass


class Bits:
    """Reads from the highest bit of each byte on. Past the end it reads zeros"""

    def __init__(self, data):
        self.data, self.place, self.buffer, self.count = data, 0, 0, 0

    def peek(self, count):
        while self.count < count:
            self.buffer = (self.buffer << 8) | (self.data[self.place] if self.place < len(self.data) else 0)
            self.place += 1
            self.count += 8
        return (self.buffer >> (self.count - count)) & ((1 << count) - 1)

    def skip(self, count):
        self.peek(count)
        self.count -= count
        self.buffer &= (1 << self.count) - 1

    def read(self, count):
        value = self.peek(count)
        self.skip(count)
        return value

    def past_end(self):
        return self.place * 8 - self.count > len(self.data) * 8


def code(lengths):
    """A canonical code: codes are given out in the order of their lengths, then of their symbols. Returns the
    longest length and a list of (symbol, length) for each value of that many bits"""
    longest = max(lengths)
    starts = [0] * (LONGEST_CODE + 2)
    for length in range(1, LONGEST_CODE + 1):
        starts[length + 1] = starts[length] + (lengths.count(length) << (LONGEST_CODE - length))
    if longest == 0 or starts[LONGEST_CODE + 1] != 1 << LONGEST_CODE:
        raise Damaged('a code is incomplete')
    table = [None] * (1 << longest)
    for symbol, length in enumerate(lengths):
        if length:
            first = starts[length] >> (LONGEST_CODE - longest)
            span = 1 << (longest - length)
            table[first:first + span] = [(symbol, length)] * span
            starts[length] += 1 << (LONGEST_CODE - length)
    return longest, table


def decode(bits, symbols):
    """The next symbol. A code of only one symbol is that symbol, and takes no bits"""
    if isinstance(symbols, int):
        return symbols
    longest, table = symbols
    symbol, length = table[bits.peek(longest)]
    bits.skip(length)
    return symbol


def only_symbol(bits, count_bits, count):
    symbol = bits.read(count_bits)
    if symbol >= count:
        raise Damaged('a code has an unknown symbol')
    return symbol


def read_lengths(bits, count, count_bits, gap_index):
    """The code for code lengths, or the one for distances"""
    used = bits.read(count_bits)
    if used == 0:
        return only_symbol(bits, count_bits, count)
    if used > count:
        raise Damaged('a code has too many lengths')
    lengths = [0] * count
    index = 0
    while index < used:
        length = bits.read(CODE_LENGTH_BITS)
        while length >= LONG_CODE_LENGTH and bits.read(1):
            length += 1
            if length > LONGEST_CODE:
                raise Damaged('a code is too long')
        lengths[index] = length
        index += 1
        if index == gap_index:
            index += bits.read(GAP_BITS)
    return code(lengths)


def read_symbol_lengths(bits, length_values):
    used = bits.read(SYMBOL_COUNT_BITS)
    if used == 0:
        return only_symbol(bits, SYMBOL_COUNT_BITS, SYMBOL_COUNT)
    if used > SYMBOL_COUNT:
        raise Damaged('a code has too many lengths')
    lengths = [0] * SYMBOL_COUNT
    index = 0
    while index < used:
        value = decode(bits, length_values)
        if value == UNUSED_ONE:
            index += 1
        elif value == UNUSED_SHORT_RUN:
            index += SHORTEST_SHORT_RUN + bits.read(SHORT_RUN_BITS)
        elif value == UNUSED_LONG_RUN:
            index += SHORTEST_LONG_RUN + bits.read(SYMBOL_COUNT_BITS)
        else:
            lengths[index] = value - LENGTH_VALUES
            index += 1
    if index > used:
        raise Damaged('a code has too many lengths')
    return code(lengths)


def unpack_block(bits, data, size, distance_bits):
    left = bits.read(BLOCK_SIZE_BITS)
    if left == 0:
        raise Damaged('a block is empty')
    length_values = read_lengths(bits, LENGTH_VALUE_COUNT, LENGTH_VALUE_COUNT_BITS, GAP_INDEX)
    symbols = read_symbol_lengths(bits, length_values)
    distances = read_lengths(bits, (1 << distance_bits) - 1, distance_bits, None)
    while left > 0 and len(data) < size:
        symbol = decode(bits, symbols)
        left -= 1
        if symbol < MATCH_SYMBOLS:
            data.append(symbol)
            continue
        length = symbol - MATCH_SYMBOLS + SHORTEST_MATCH
        # The code gives the number of bits of the distance, the first of which is always set
        distance = decode(bits, distances)
        if distance > 1:
            distance = (1 << (distance - 1)) | bits.read(distance - 1)
        if distance >= len(data):
            raise Damaged('a match begins before the data')
        if length > size - len(data):
            raise Damaged('a match goes on past the end of the data')
        start = len(data) - distance - 1
        if distance + 1 >= length:
            data += data[start:start + length]
        else:  # It reaches into its own copy
            for place in range(start, start + length):
                data.append(data[place])
        if bits.past_end():
            raise Damaged('the codes go on past the end')
    if bits.past_end():
        raise Damaged('the codes go on past the end')
    if left > 0:
        raise Damaged('a block goes on past the end of the data')


def unpack(stream, stream_format):
    """The data of a stream: the size of the packed data and of the data, then the packed data"""
    if len(stream) < 8:
        raise Damaged('the stream is shorter than its header')
    packed_size, size = struct.unpack_from('<II', stream)
    if len(stream) - 8 < packed_size:
        raise Damaged('the stream is shorter than its header says')
    bits = Bits(stream[8:8 + packed_size])
    data = bytearray()
    while len(data) < size:
        unpack_block(bits, data, size, stream_format[1])
    return bytes(data)


def readings(stream):
    """[(format, data)] of the formats the stream reads in. Read in the wrong one, nearly every stream breaks a
    rule in its first block"""
    result = []
    for stream_format in (EFI11, TIANO):
        try:
            result.append((stream_format[0], unpack(stream, stream_format)))
        except Damaged:
            pass
    return result
