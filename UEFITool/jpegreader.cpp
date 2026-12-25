/* jpegreader.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The reader of JPEG pictures.
 */

#include "jpegreader.h"

#include <algorithm>
#include <cmath>

#include "../common/bytereader.h"
#include "../common/formats/misc/pictures.h"
#include "../common/utility.h"

// A picture is cut into blocks of 8 x 8 values, of each component on its own. A block is stored as the heights of
// 64 waves, whose sum gives the values. The first height is the mean, and the others come by their frequency
static const UINT32 BLOCK_SIDE = 8;
static const UINT32 BLOCK_SIZE = BLOCK_SIDE * BLOCK_SIDE;
static const UINT8 PROGRESSIVE_FRAME = 0xC2;
static const UINT8 HUFFMAN_TABLES = 0xC4;
static const UINT8 QUANTIZATION_TABLES = 0xDB;
static const UINT8 RESTART_INTERVAL = 0xDD;
static const UINT8 HALF_BYTE = 4; // Many bytes hold two numbers
static const UINT8 LOW_HALF = 0x0F;
static const UINT8 PRECISION = 8;
static const UINT8 COLOR_COMPONENTS = 3; // The brightness, and how blue and how red it is
static const UINT8 TABLE_COUNT = 4;      // Of each kind
static const UINT8 CODE_LENGTHS = 16;
static const UINT8 MAX_SAMPLING = 4;
static const UINT8 MAX_SHIFT = 13;
static const UINT8 LONGEST_RUN = 15;
static const INT32 MAX_HEIGHT = 0x7FFF;
static const float MIDDLE = 128; // Of the values, which are stored as the distance from it
static const UINT32 MIN_BLOCKS_PER_BYTE = 8;
// A progressive picture has about ten. Each goes over all blocks, and takes only a few bytes if it has no values
static const UINT32 MAX_SCANS = 100;

// Where the heights lie in a block, by the order in which they are stored
static const UINT8 PLACES[BLOCK_SIZE] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

#pragma pack(push, 1)

typedef struct JPEG_COMPONENT_ {
    UINT8 Id;
    UINT8 Sampling; // Blocks in each unit of the picture, across and down, with 4 bits each
    UINT8 QuantizationTable;
} JPEG_COMPONENT;

typedef struct JPEG_SCAN_COMPONENT_ {
    UINT8 Id;
    UINT8 Tables; // Of the first height and of the others, with 4 bits each
} JPEG_SCAN_COMPONENT;

typedef struct JPEG_SCAN_RANGE_ {
    UINT8 First; // Of the heights in the scan
    UINT8 Last;
    UINT8 Shifts; // Of the scan before this one for the same heights, 0 if there is none, and of this one
} JPEG_SCAN_RANGE;

#pragma pack(pop)

// The symbols by the order of their codes, of which each length has so many
struct HuffmanTable {
    HuffmanTable() : counts() { }

    UINT8 counts[CODE_LENGTHS];
    std::vector<UINT8> symbols;
};

struct Component {
    UINT8 id;
    UINT32 across; // Blocks in each unit
    UINT32 down;
    UINT8 quantizationTable;
    UINT32 columns; // Blocks that hold a part of the picture
    UINT32 rows;
    UINT32 storedColumns; // Blocks of whole units
    // First the heights of all blocks, as the scans of a progressive picture bring them bit by bit. Then the
    // values
    std::vector<INT16> blocks;
};

struct Jpeg {
    Jpeg()
        : width(0),
          height(0),
          isProgressive(false),
          across(1),
          down(1),
          unitColumns(0),
          unitRows(0),
          restartInterval(0),
          scanCount(0),
          quantization()
    { }

    UINT32 width;
    UINT32 height;
    bool isProgressive;
    UINT32 across; // The most blocks that a component has in a unit
    UINT32 down;
    UINT32 unitColumns;
    UINT32 unitRows;
    UINT32 restartInterval; // In units, 0 if there are no restarts
    UINT32 scanCount;
    std::vector<Component> components;
    HuffmanTable firstTables[TABLE_COUNT];
    HuffmanTable otherTables[TABLE_COUNT];
    UINT8 quantization[TABLE_COUNT][BLOCK_SIZE];
};

struct ScanComponent {
    Component* component;
    const HuffmanTable* firstTable;
    const HuffmanTable* otherTable;
    INT32 lastHeight; // The first height of the block before
};

struct Scan {
    std::vector<ScanComponent> components;
    UINT32 first;
    UINT32 last;
    INT32 step; // What the lowest bit in the scan stands for
    bool isRefinement;
    UINT32 blocksToSkip;
};

// The bits of a scan, from the highest one of each byte. A byte FFh has a 0 behind it, else it begins a marker
class CodedBits {
public:
    explicit CodedBits(const UByteArray & data) : reader(data), offset(0), byte(0), bitsLeft(0) { }

    bool read(const UINT32 count, UINT32 & value)
    {
        value = 0;
        for (UINT32 i = 0; i < count; i++) {
            if (bitsLeft == 0 && !nextByte())
                return false;
            bitsLeft--;
            value = value << 1 | (byte >> bitsLeft & 1);
        }
        return true;
    }

    bool passRestart()
    {
        UINT8 marker = 0;
        bitsLeft = 0;
        if (!readJpegMarker(reader, offset, marker))
            return false;
        offset += JPEG_MARKER_SIZE;
        return marker >= JPEG_FIRST_RESTART && marker <= JPEG_LAST_RESTART;
    }

private:
    bool nextByte()
    {
        UINT8 stuffed = 0;
        if (!reader.read(offset, byte))
            return false;
        offset++;
        if (byte == JPEG_MARKER_PREFIX) {
            if (!reader.read(offset, stuffed) || stuffed != 0)
                return false;
            offset++;
        }
        bitsLeft = 8;
        return true;
    }

    const ByteReader reader;
    UINT64 offset;
    UINT8 byte;
    UINT32 bitsLeft;
};

static bool readSymbol(CodedBits & bits, const HuffmanTable & table, UINT8 & symbol)
{
    UINT32 code = 0;
    UINT32 firstCode = 0; // With the length of the code
    UINT32 firstSymbol = 0;
    for (UINT8 i = 0; i < CODE_LENGTHS; i++) {
        UINT32 bit = 0;
        if (!bits.read(1, bit))
            return false;
        code = code << 1 | bit;
        firstCode <<= 1;
        if (code - firstCode < table.counts[i]) {
            symbol = table.symbols[firstSymbol + code - firstCode];
            return true;
        }
        firstCode += table.counts[i];
        firstSymbol += table.counts[i];
    }
    return false;
}

// The lower half of the numbers with a size stands for negative ones
static bool readSigned(CodedBits & bits, const UINT32 size, INT32 & value)
{
    UINT32 number = 0;
    if (size > LONGEST_RUN || !bits.read(size, number))
        return false;
    value = (INT32)number;
    if (size > 0 && number < 1U << (size - 1))
        value -= (1 << size) - 1;
    return true;
}

static bool readFirstHeight(CodedBits & bits, const Scan & scan, ScanComponent & part, INT16* const block)
{
    if (scan.isRefinement) {
        UINT32 bit = 0;
        if (!bits.read(1, bit))
            return false;
        if (bit != 0)
            block[0] = (INT16)(block[0] | scan.step);
        return true;
    }
    UINT8 size = 0;
    INT32 difference = 0;
    if (!readSymbol(bits, *part.firstTable, size) || !readSigned(bits, size, difference))
        return false;
    part.lastHeight += difference;
    if (part.lastHeight > MAX_HEIGHT || part.lastHeight < -MAX_HEIGHT)
        return false;
    block[0] = (INT16)(part.lastHeight * scan.step);
    return true;
}

// This block and so many others have no more heights in the scan
static bool readBlocksToSkip(CodedBits & bits, const UINT32 size, Scan & scan)
{
    UINT32 more = 0;
    if (!bits.read(size, more))
        return false;
    scan.blocksToSkip = (1U << size) + more;
    return true;
}

// Each symbol is a number of heights that are 0, and the size of the one behind them
static bool readOtherHeights(CodedBits & bits, Scan & scan, const HuffmanTable & table, INT16* const block)
{
    for (UINT32 i = std::max(scan.first, 1U); scan.blocksToSkip == 0 && i <= scan.last; i++) {
        UINT8 symbol = 0;
        INT32 height = 0;
        if (!readSymbol(bits, table, symbol))
            return false;
        const UINT32 zeros = symbol >> HALF_BYTE;
        const UINT32 size = symbol & LOW_HALF;
        if (size == 0 && zeros < LONGEST_RUN) {
            if (!readBlocksToSkip(bits, zeros, scan))
                return false;
            continue;
        }
        i += zeros;
        if (i > scan.last || !readSigned(bits, size, height))
            return false;
        block[PLACES[i]] = (INT16)(height * scan.step);
    }
    if (scan.blocksToSkip > 0)
        scan.blocksToSkip--;
    return true;
}

// Goes over so many heights that are still 0, up to the next one of them. All others on the way get a bit more
static bool refineHeights(CodedBits & bits, const Scan & scan, UINT32 zeros, UINT32 & i, INT16* const block)
{
    for (; i <= scan.last; i++) {
        INT16 & height = block[PLACES[i]];
        if (height == 0 && zeros == 0)
            return true;
        if (height == 0) {
            zeros--;
            continue;
        }
        UINT32 bit = 0;
        if (!bits.read(1, bit))
            return false;
        const INT32 step = height < 0 ? -scan.step : scan.step;
        if (bit != 0)
            height = (INT16)(height + step);
    }
    return true;
}

static bool refineOtherHeights(CodedBits & bits, Scan & scan, const HuffmanTable & table, INT16* const block)
{
    UINT32 i = std::max(scan.first, 1U);
    while (scan.blocksToSkip == 0 && i <= scan.last) {
        UINT8 symbol = 0;
        UINT32 isPositive = 0;
        if (!readSymbol(bits, table, symbol))
            return false;
        const UINT32 zeros = symbol >> HALF_BYTE;
        const bool hasNewHeight = (symbol & LOW_HALF) != 0;
        if (!hasNewHeight && zeros < LONGEST_RUN) {
            if (!readBlocksToSkip(bits, zeros, scan))
                return false;
            continue;
        }
        if (hasNewHeight && !bits.read(1, isPositive))
            return false;
        if (!refineHeights(bits, scan, zeros, i, block))
            return false;
        const INT32 newHeight = isPositive != 0 ? scan.step : -scan.step;
        if (hasNewHeight && i <= scan.last)
            block[PLACES[i]] = (INT16)newHeight;
        i++;
    }
    if (scan.blocksToSkip == 0)
        return true;
    scan.blocksToSkip--;
    return refineHeights(bits, scan, BLOCK_SIZE, i, block);
}

static bool readBlock(CodedBits & bits, Scan & scan, ScanComponent & part, const UINT32 row, const UINT32 column)
{
    Component & component = *part.component;
    INT16* const block = &component.blocks[((size_t)row * component.storedColumns + column) * BLOCK_SIZE];
    if (scan.first == 0 && !readFirstHeight(bits, scan, part, block))
        return false;
    if (scan.last == 0)
        return true;
    if (scan.isRefinement)
        return refineOtherHeights(bits, scan, *part.otherTable, block);
    return readOtherHeights(bits, scan, *part.otherTable, block);
}

// A unit of a scan with a single component is one block
static bool readUnit(CodedBits & bits, Scan & scan, const UINT32 row, const UINT32 column)
{
    if (scan.components.size() == 1)
        return readBlock(bits, scan, scan.components[0], row, column);
    for (ScanComponent & part : scan.components) {
        const UINT32 across = part.component->across;
        const UINT32 down = part.component->down;
        for (UINT32 i = 0; i < across * down; i++) {
            if (!readBlock(bits, scan, part, row * down + i / across, column * across + i % across))
                return false;
        }
    }
    return true;
}

static bool readCodedData(const Jpeg & jpeg, Scan & scan, const UByteArray & data)
{
    CodedBits bits(data);
    UINT32 columns = jpeg.unitColumns;
    UINT32 rows = jpeg.unitRows;
    if (scan.components.size() == 1) {
        columns = scan.components[0].component->columns;
        rows = scan.components[0].component->rows;
    }
    for (UINT32 i = 0; i < columns * rows; i++) {
        if (jpeg.restartInterval != 0 && i != 0 && i % jpeg.restartInterval == 0) {
            if (!bits.passRestart())
                return false;
            scan.blocksToSkip = 0;
            for (ScanComponent & part : scan.components)
                part.lastHeight = 0;
        }
        if (!readUnit(bits, scan, i / columns, i % columns))
            return false;
    }
    return true;
}

static bool readScanHeader(Jpeg & jpeg, const UByteArray & segment, Scan & scan)
{
    const ByteReader reader(segment);
    UINT8 count = 0;
    UINT64 offset = sizeof(UINT16);
    if (!reader.read(offset, count) || count == 0 || count > jpeg.components.size())
        return false;
    offset += sizeof(count);
    for (UINT8 i = 0; i < count; i++) {
        JPEG_SCAN_COMPONENT header = { };
        if (!reader.read(offset, header))
            return false;
        offset += sizeof(header);
        const UINT8 firstTable = header.Tables >> HALF_BYTE;
        const UINT8 otherTable = header.Tables & LOW_HALF;
        if (firstTable >= TABLE_COUNT || otherTable >= TABLE_COUNT)
            return false;
        for (Component & component : jpeg.components) {
            if (component.id == header.Id)
                scan.components.push_back(
                    { &component, &jpeg.firstTables[firstTable], &jpeg.otherTables[otherTable], 0 });
        }
    }
    // Only a progressive picture has several scans for the same component, and uses these
    JPEG_SCAN_RANGE range = { 0, BLOCK_SIZE - 1, 0 };
    if (jpeg.isProgressive && !reader.read(offset, range))
        return false;
    const UINT8 shift = range.Shifts & LOW_HALF;
    scan.first = range.First;
    scan.last = range.Last;
    scan.step = 1 << shift;
    scan.isRefinement = range.Shifts >> HALF_BYTE != 0;
    scan.blocksToSkip = 0;
    return scan.components.size() == count
        && scan.first <= scan.last
        && scan.last < BLOCK_SIZE
        && shift <= MAX_SHIFT;
}

static USTATUS readFrame(Jpeg & jpeg, const UByteArray & segment, const UINT64 dataSize)
{
    const ByteReader reader(segment);
    JPEG_FRAME frame = { };
    UINT8 count = 0;
    if (!jpeg.components.empty() || !reader.read(0, frame) || !reader.read(sizeof(frame), count))
        return U_INVALID_IMAGE;
    if (frame.Precision != PRECISION || (count != 1 && count != COLOR_COMPONENTS))
        return U_NOT_IMPLEMENTED;
    jpeg.width = bigEndian16(frame.Width);
    jpeg.height = bigEndian16(frame.Height);
    if (jpeg.width == 0 || jpeg.height == 0)
        return U_INVALID_IMAGE;
    if ((UINT64)jpeg.width * jpeg.height > PICTURE_MAX_PIXELS)
        return U_OUT_OF_MEMORY;
    UINT32 blocksPerUnit = 0;
    for (UINT8 i = 0; i < count; i++) {
        JPEG_COMPONENT header = { };
        if (!reader.read(sizeof(frame) + sizeof(count) + i * sizeof(header), header))
            return U_INVALID_IMAGE;
        const UINT32 across = header.Sampling >> HALF_BYTE;
        const UINT32 down = header.Sampling & LOW_HALF;
        const bool isSamplingValid = across != 0 && across <= MAX_SAMPLING && down != 0 && down <= MAX_SAMPLING;
        if (!isSamplingValid || header.QuantizationTable >= TABLE_COUNT)
            return U_INVALID_IMAGE;
        jpeg.across = std::max(jpeg.across, across);
        jpeg.down = std::max(jpeg.down, down);
        blocksPerUnit += across * down;
        jpeg.components.push_back(
            { header.Id, across, down, header.QuantizationTable, 0, 0, 0, std::vector<INT16>() });
    }
    const UINT32 unitWidth = BLOCK_SIDE * jpeg.across;
    const UINT32 unitHeight = BLOCK_SIDE * jpeg.down;
    jpeg.unitColumns = (jpeg.width + unitWidth - 1) / unitWidth;
    jpeg.unitRows = (jpeg.height + unitHeight - 1) / unitHeight;
    // The first height of every block takes a bit at least, so data that are too short can't ask for much memory
    if ((UINT64)jpeg.unitColumns * jpeg.unitRows * blocksPerUnit > dataSize * MIN_BLOCKS_PER_BYTE)
        return U_INVALID_IMAGE;
    for (Component & component : jpeg.components) {
        component.columns = (jpeg.width * component.across + unitWidth - 1) / unitWidth;
        component.rows = (jpeg.height * component.down + unitHeight - 1) / unitHeight;
        component.storedColumns = jpeg.unitColumns * component.across;
        const size_t blocks = (size_t)component.storedColumns * jpeg.unitRows * component.down;
        component.blocks.resize(blocks * BLOCK_SIZE);
    }
    return U_SUCCESS;
}

static bool readHuffmanTables(Jpeg & jpeg, const UByteArray & segment)
{
    const ByteReader reader(segment);
    UINT64 offset = sizeof(UINT16);
    while (offset < reader.size()) {
        UINT8 place = 0;
        HuffmanTable table;
        if (!reader.read(offset, place) || !reader.read(offset + sizeof(place), table.counts))
            return false;
        const UINT8 number = place & LOW_HALF;
        const UINT8 kind = place >> HALF_BYTE;
        if (number >= TABLE_COUNT || kind > 1)
            return false;
        offset += sizeof(place) + sizeof(table.counts);
        UINT32 symbolCount = 0;
        for (const UINT8 count : table.counts)
            symbolCount += count;
        if (!reader.readArray(offset, symbolCount, table.symbols))
            return false;
        offset += symbolCount;
        if (kind == 0)
            jpeg.firstTables[number] = table;
        else
            jpeg.otherTables[number] = table;
    }
    return true;
}

// A table says how much each height was divided by. Tables with 16-bit numbers are for pictures with 12 bits
static bool readQuantizationTables(Jpeg & jpeg, const UByteArray & segment)
{
    const ByteReader reader(segment);
    UINT64 offset = sizeof(UINT16);
    while (offset < reader.size()) {
        UINT8 number = 0;
        UINT8 divisors[BLOCK_SIZE] = { };
        if (!reader.read(offset, number)
            || number >= TABLE_COUNT
            || !reader.read(offset + sizeof(number), divisors))
            return false;
        offset += sizeof(number) + sizeof(divisors);
        for (UINT32 i = 0; i < BLOCK_SIZE; i++)
            jpeg.quantization[number][PLACES[i]] = divisors[i];
    }
    return true;
}

static USTATUS readSegment(Jpeg & jpeg, const UINT8 marker, const UByteArray & segment, const UINT64 dataSize)
{
    bool isValid = true;
    if (marker <= JPEG_FRAME_MAX) {
        jpeg.isProgressive = marker == PROGRESSIVE_FRAME;
        return readFrame(jpeg, segment, dataSize);
    }
    if (marker == HUFFMAN_TABLES)
        isValid = readHuffmanTables(jpeg, segment);
    else if (marker == QUANTIZATION_TABLES)
        isValid = readQuantizationTables(jpeg, segment);
    else if (marker == RESTART_INTERVAL) {
        UINT8 interval[sizeof(UINT16)] = { };
        isValid = ByteReader(segment).read(sizeof(UINT16), interval);
        jpeg.restartInterval = bigEndian16(interval);
    }
    return isValid ? U_SUCCESS : U_INVALID_IMAGE;
}

static USTATUS readSegments(Jpeg & jpeg, const UByteArray & data)
{
    const ByteReader reader(data);
    const UINT32 end = (UINT32)reader.size();
    UINT32 offset = JPEG_MARKER_SIZE;
    UINT8 marker = 0;
    while (readJpegMarker(reader, offset, marker)) {
        if (marker == JPEG_END)
            return jpeg.scanCount == 0 ? U_INVALID_IMAGE : U_SUCCESS;
        offset += JPEG_MARKER_SIZE;
        UINT8 sizeBytes[sizeof(UINT16)] = { };
        if (marker < JPEG_FIRST_MARKER || !reader.read(offset, sizeBytes))
            break;
        const UINT32 size = bigEndian16(sizeBytes);
        if (size < sizeof(sizeBytes) || !reader.fits(offset, size))
            break;
        const UByteArray segment = data.mid((int)offset, (int)size);
        offset += size;
        const USTATUS status = readSegment(jpeg, marker, segment, reader.size());
        if (status != U_SUCCESS)
            return status;
        if (marker != JPEG_SCAN)
            continue;
        Scan scan;
        jpeg.scanCount++;
        const UINT32 scanEnd = jpegScanEnd(reader, offset, end);
        if (jpeg.scanCount > MAX_SCANS
            || !readScanHeader(jpeg, segment, scan)
            || !readCodedData(jpeg, scan, data.mid((int)offset, (int)(scanEnd - offset))))
            break;
        offset = scanEnd;
    }
    return U_INVALID_IMAGE;
}

static UINT8 toByte(const float value)
{
    static const float BRIGHTEST = 255;
    static const float HALF_STEP = 0.5F;
    return (UINT8)(std::min(std::max(value, 0.0F), BRIGHTEST) + HALF_STEP);
}

// The waves of each frequency at the 8 places of a block's side
struct Waves {
    Waves()
    {
        const double pi = std::acos(-1.0);
        for (UINT32 i = 0; i < BLOCK_SIZE; i++) {
            const UINT32 frequency = i % BLOCK_SIDE;
            const double scale = frequency == 0 ? std::sqrt(0.5) : 1;
            const double angle = (2 * (i / BLOCK_SIDE) + 1) * frequency * pi / (2 * BLOCK_SIDE);
            heights[i] = (float)(scale * std::cos(angle) / 2);
        }
    }

    float heights[BLOCK_SIZE];
};

// Adds up the waves of each row. The rows of the result are the columns, so a second call adds up those
static void addWaves(const Waves & waves, const float (&heights)[BLOCK_SIZE], float (&values)[BLOCK_SIZE])
{
    for (UINT32 i = 0; i < BLOCK_SIZE; i++) {
        const UINT32 place = i / BLOCK_SIDE;
        const UINT32 row = i % BLOCK_SIDE;
        values[i] = 0;
        for (UINT32 frequency = 0; frequency < BLOCK_SIDE; frequency++)
            values[i] += heights[row * BLOCK_SIDE + frequency] * waves.heights[place * BLOCK_SIDE + frequency];
    }
}

static void turnHeightsIntoValues(const UINT8 (&quantization)[BLOCK_SIZE], Component & component)
{
    const Waves waves;
    for (size_t start = 0; start < component.blocks.size(); start += BLOCK_SIZE) {
        float heights[BLOCK_SIZE];
        float turned[BLOCK_SIZE];
        float values[BLOCK_SIZE];
        for (UINT32 i = 0; i < BLOCK_SIZE; i++)
            heights[i] = (float)component.blocks[start + i] * quantization[i];
        addWaves(waves, heights, turned);
        addWaves(waves, turned, values);
        for (UINT32 i = 0; i < BLOCK_SIZE; i++)
            component.blocks[start + i] = toByte(values[i] + MIDDLE);
    }
}

// The value of a component for a pixel. One with fewer values than pixels has each for several of them
static float valueAt(const Jpeg & jpeg, const size_t number, const UINT32 x, const UINT32 y)
{
    const Component & component = jpeg.components[number];
    const UINT32 column = x * component.across / jpeg.across;
    const UINT32 row = y * component.down / jpeg.down;
    const size_t block = (size_t)(row / BLOCK_SIDE) * component.storedColumns + column / BLOCK_SIDE;
    return component.blocks[block * BLOCK_SIZE + row % BLOCK_SIDE * BLOCK_SIDE + column % BLOCK_SIDE];
}

static void addColors(const Jpeg & jpeg, const UINT32 x, const UINT32 y, std::vector<UINT8> & colors)
{
    // How much of the two color components is in red, green and blue
    static const float RED_OF_RED = 1.402F;
    static const float RED_OF_GREEN = 0.714136F;
    static const float BLUE_OF_GREEN = 0.344136F;
    static const float BLUE_OF_BLUE = 1.772F;
    const float brightness = valueAt(jpeg, 0, x, y);
    float blue = 0;
    float red = 0;
    if (jpeg.components.size() == COLOR_COMPONENTS) {
        blue = valueAt(jpeg, 1, x, y) - MIDDLE;
        red = valueAt(jpeg, 2, x, y) - MIDDLE;
    }
    colors.push_back(toByte(brightness + RED_OF_RED * red));
    colors.push_back(toByte(brightness - BLUE_OF_GREEN * blue - RED_OF_GREEN * red));
    colors.push_back(toByte(brightness + BLUE_OF_BLUE * blue));
}

USTATUS readJpegPixels(const UByteArray & data, PicturePixels & pixels)
{
    Jpeg jpeg;
    pixels = PicturePixels();
    const USTATUS status = readSegments(jpeg, data);
    if (status != U_SUCCESS)
        return status;
    for (Component & component : jpeg.components)
        turnHeightsIntoValues(jpeg.quantization[component.quantizationTable], component);
    pixels.width = jpeg.width;
    pixels.height = jpeg.height;
    pixels.colors.reserve((size_t)jpeg.width * jpeg.height * PICTURE_BYTES_PER_PIXEL);
    for (UINT32 y = 0; y < jpeg.height; y++) {
        for (UINT32 x = 0; x < jpeg.width; x++)
            addColors(jpeg, x, y, pixels.colors);
    }
    return U_SUCCESS;
}
