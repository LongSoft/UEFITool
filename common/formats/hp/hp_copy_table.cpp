/* hp_copy_table.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's copy difference tables, called through the table of formats.
 */

#include "hp_copy_table.h"

#include <algorithm>
#include <set>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The copies are where at least half of some places, spread over the table, have their difference. A few of them
// rule out most other offsets
#define COPY_SAMPLES     64
#define MIN_RIGHT_PLACES (COPY_SAMPLES / 2)
#define QUICK_STEP       8

// A place of the table, and which of its one-byte or two-byte differences the second copy has there
struct CopyPlace {
    UINT32 offset;
    bool twoBytes;
    UINT8 number;
};

struct CopyTable {
    CopyTable() : copySize(0), size(0), coveredSize(0) { }

    std::vector<UINT8> bytes;
    std::vector<UINT16> words;
    std::vector<CopyPlace> places;
    UINT32 copySize;
    UINT32 size;
    UINT32 coveredSize; // Up to the last code read, also of a table that isn't valid
};

// Reads a count and as many differences, none of which is zero, and moves the offset behind them
template <typename T>
static bool readDifferences(const ByteReader & reader, UINT64 & offset, std::vector<T> & differences)
{
    UINT32 count = 0;
    if (!reader.read(offset, count)
        || count > HP_COPY_TABLE_MAX_COUNT
        || !reader.readArray(offset + sizeof(count), count, differences))
        return false;
    offset += sizeof(count) + count * sizeof(T);
    return std::count(differences.begin(), differences.end(), 0) == 0;
}

template <typename T> static bool readDistanceOf(const ByteReader & reader, UINT64 & offset, UINT32 & distance)
{
    T value = 0;
    if (!reader.read(offset, value))
        return false;
    distance = value;
    offset += sizeof(value);
    return true;
}

// Reads the distance of a place from the one before, and moves the offset behind it. A code can repeat the last
// distance, so that one stays as it is
static bool readDistance(const ByteReader & reader, const UINT8 code, UINT64 & offset, UINT32 & distance)
{
    switch (code >> HP_COPY_CODE_DISTANCE_SHIFT) {
        case HpCopyDistanceInCode:   distance = code & HP_COPY_CODE_NUMBER_MASK; return true;
        case HpCopyDistance8:        return readDistanceOf<UINT8>(reader, offset, distance);
        case HpCopyDistance16:       return readDistanceOf<UINT16>(reader, offset, distance);
        case HpCopyDistance32:       return readDistanceOf<UINT32>(reader, offset, distance);
        case HpCopyDistanceRepeated: return true;
    }
    return false;
}

// Reads the places up to the end code. Every difference of a table has a place
static bool readPlaces(const ByteReader & reader, const UINT32 start, UINT64 & offset, CopyTable & table)
{
    std::vector<bool> usedBytes(table.bytes.size(), false);
    std::vector<bool> usedWords(table.words.size(), false);
    UINT64 copyOffset = 0;
    UINT32 distance = 0;
    const UINT64 end = std::min((UINT64)start + HP_COPY_TABLE_MAX_SIZE, reader.size());
    for (;;) {
        UINT8 code = 0;
        if (offset >= end || !reader.read(offset, code))
            return false;
        table.coveredSize = (UINT32)(offset - start);
        offset++;
        if (code == HP_COPY_CODE_END)
            break;
        if (!readDistance(reader, code, offset, distance))
            return false;
        CopyPlace place = { 0, (code & HP_COPY_CODE_TWO_BYTES) != 0, (UINT8)(code & HP_COPY_CODE_NUMBER_MASK) };
        if (code >> HP_COPY_CODE_DISTANCE_SHIFT == HpCopyDistanceInCode)
            place.number = 0;
        copyOffset += distance;
        std::vector<bool> & used = place.twoBytes ? usedWords : usedBytes;
        if (place.number >= used.size() || copyOffset >= HP_COPY_MAX_SIZE)
            return false;
        used[place.number] = true;
        place.offset = (UINT32)copyOffset;
        table.places.push_back(place);
    }
    return std::count(usedBytes.begin(), usedBytes.end(), false) == 0
        && std::count(usedWords.begin(), usedWords.end(), false) == 0;
}

static bool readCopyTable(const ByteReader & reader, const UINT32 start, CopyTable & table)
{
    UINT64 offset = (UINT64)start + sizeof(UINT8);
    if (!readDifferences(reader, offset, table.bytes)
        || !readDifferences(reader, offset, table.words)
        || !readPlaces(reader, start, offset, table)
        || table.places.size() < HP_COPY_TABLE_MIN_PLACES)
        return false;
    if (table.places.back().offset < HP_COPY_MIN_SIZE)
        return false;

    // The copy ends with the page of its last byte that differs. Places can have the same offset, so the last one
    // needn't reach furthest
    UINT32 end = 0;
    for (size_t i = 0; i < table.places.size(); i++) {
        const UINT32 size = table.places[i].twoBytes ? sizeof(UINT16) : sizeof(UINT8);
        end = std::max(end, table.places[i].offset + size);
    }
    const UINT32 pages = (end + HP_COPY_PAGE_SIZE - 1) / HP_COPY_PAGE_SIZE;
    table.copySize = pages * HP_COPY_PAGE_SIZE;
    table.size = (UINT32)(offset - start);
    return true;
}

// Such tables can start in each other in crafted data, so what one that isn't valid covers isn't read again
UINT32 hpCopyTableSize(RawAreaSearch & search, const UINT32 offset)
{
    UINT32 value = 0;
    if (search.isCovered(CoveringFormats::HpCopyTable, offset) || !search.reader.read(offset, value))
        return 0;
    const UINT32 byteCount = value >> HP_COPY_TABLE_COUNT_SHIFT;
    if (byteCount == 0 || byteCount > HP_COPY_TABLE_MAX_COUNT)
        return 0;
    CopyTable table;
    if (readCopyTable(search.reader, offset, table))
        return table.size;
    search.covered.ends[CoveringFormats::HpCopyTable] = offset + table.coveredSize;
    return 0;
}

USTATUS parseHpCopyTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    CopyTable table;
    if (!readCopyTable(ByteReader(data), 0, table))
        return U_INVALID_PARAMETER;
    std::vector<UString> bytes;
    for (size_t i = 0; i < table.bytes.size(); i++)
        bytes.push_back(usprintf("%02Xh", table.bytes[i]));
    std::vector<UString> words;
    for (size_t i = 0; i < table.words.size(); i++)
        words.push_back(usprintf("%04Xh", table.words[i]));
    ItemInfo info;
    info.size("Copy size", table.copySize);
    info.number("Place count", table.places.size());
    info.numbers("One-byte differences", bytes);
    if (!words.empty())
        info.numbers("Two-byte differences", words);

    const UModelIndex index =
        context.model->addItem(localOffset, Types::HpCopyTable, 0, UString("HP copy difference table"), UString(),
                               info.toString(), UByteArray(), data, UByteArray(), parent);
    if (context.model->inImage(index))
        context.verifyLater(ItemLists::HpCopyTables, index);
    return U_SUCCESS;
}

// Whether the second copy, which is a distance behind the first one, has the difference of a place
static bool hasDifference(const ByteReader & reader, const CopyTable & table, const CopyPlace & place,
                          const UINT64 first, const UINT64 distance)
{
    const UINT64 offset = first + place.offset;
    if (place.twoBytes) {
        UINT16 a = 0;
        UINT16 b = 0;
        return reader.read(offset, a)
            && reader.read(offset + distance, b)
            && (UINT16)(b - a) == table.words[place.number];
    }
    UINT8 a = 0;
    UINT8 b = 0;
    return reader.read(offset, a)
        && reader.read(offset + distance, b)
        && (UINT8)(b - a) == table.bytes[place.number];
}

static size_t countRightPlaces(const ByteReader & reader, const CopyTable & table,
                               const std::vector<CopyPlace> & places, const UINT64 first, const UINT64 distance)
{
    bool any = false;
    for (size_t i = 0; i < places.size() && !any; i += QUICK_STEP)
        any = hasDifference(reader, table, places[i], first, distance);
    if (!any)
        return 0;
    size_t right = 0;
    for (size_t i = 0; i < places.size(); i++) {
        if (hasDifference(reader, table, places[i], first, distance))
            right++;
    }
    return right;
}

struct CopyOffsets {
    UINT32 first;
    UINT32 distance; // Of the second copy from the first
};

// The volumes don't tell where the copies are. Addresses in the second differ by its distance from the first, so
// one of the differences is that distance without its low bits. The start is the page from which most of the
// samples have their difference
static bool findCopies(const UByteArray & image, const CopyTable & table, CopyOffsets & copies)
{
    std::vector<CopyPlace> samples;
    const size_t step = std::max((size_t)1, table.places.size() / COPY_SAMPLES);
    for (size_t i = 0; i < table.places.size() && samples.size() < COPY_SAMPLES; i += step)
        samples.push_back(table.places[i]);
    std::set<UINT32> distances;
    for (size_t i = 0; i < table.bytes.size(); i++)
        distances.insert((UINT32)table.bytes[i] << 16);
    for (size_t i = 0; i < table.words.size(); i++)
        distances.insert((UINT32)table.words[i] << 8);

    const ByteReader reader(image);
    size_t most = 0;
    for (std::set<UINT32>::const_iterator it = distances.begin(); it != distances.end(); ++it) {
        const UINT32 distance = *it;
        if (distance < table.copySize || distance % HP_COPY_PAGE_SIZE != 0)
            continue;
        const UINT64 size = (UINT64)distance + table.copySize;
        for (UINT64 first = 0; first + size <= reader.size(); first += HP_COPY_PAGE_SIZE) {
            const size_t right = countRightPlaces(reader, table, samples, first, distance);
            if (right < MIN_RIGHT_PLACES || right <= most)
                continue;
            most = right;
            copies.first = (UINT32)first;
            copies.distance = distance;
        }
    }
    return most != 0;
}

// What the second copy has to be: the first one with all differences added
static std::vector<UINT8> expectedCopy(const UINT8* firstCopy, const CopyTable & table)
{
    std::vector<UINT8> copy(firstCopy, firstCopy + table.copySize);
    for (size_t i = 0; i < table.places.size(); i++) {
        const UINT32 offset = table.places[i].offset;
        const UINT8 number = table.places[i].number;
        if (!table.places[i].twoBytes) {
            copy[offset] = (UINT8)(copy[offset] + table.bytes[number]);
            continue;
        }
        const UINT32 value = copy[offset] + ((UINT32)copy[offset + 1] << 8) + table.words[number];
        copy[offset] = (UINT8)value;
        copy[offset + 1] = (UINT8)(value >> 8);
    }
    return copy;
}

// Old firmware reads some codes of its own table wrongly, so copies that differ are no sign of damage and give no
// message
static void compareCopies(ParserContext & context, const UModelIndex & item)
{
    const UByteArray bytes = context.model->body(item);
    CopyTable table;
    CopyOffsets copies = { };
    const char* problem = NULL;
    if (!readCopyTable(ByteReader(bytes), 0, table) || !findCopies(context.openedImage, table, copies))
        problem = "the two copies weren't found";
    else if (!context.takeHashingBudget(table.copySize))
        problem = "there is too much to compare";
    if (problem != NULL) {
        context.model->addInfoLine(item, UString("Copies: not compared, ") + UString(problem));
        return;
    }

    const UINT8* first = reinterpret_cast<const UINT8*>(context.openedImage.constData()) + copies.first;
    const UINT8* second = first + copies.distance;
    const std::vector<UINT8> expected = expectedCopy(first, table);
    UINT32 differing = 0;
    UINT32 firstDiffering = 0;
    for (UINT32 i = 0; i < table.copySize; i++) {
        if (expected[i] == second[i])
            continue;
        if (differing == 0)
            firstDiffering = copies.first + i;
        differing++;
    }
    if (differing == 0) {
        context.model->addInfoLine(item, UString("Copies match: yes"));
        return;
    }
    const char* words = differing == 1 ? "byte differs" : "bytes differ";
    context.model->addInfoLine(
        item, usprintf("Copies match: no, %u %s, first at %Xh", differing, words, firstDiffering));
}

void verifyHpCopies(ParserContext & context)
{
    const std::vector<UModelIndex> & tables = context.itemsToVerify[ItemLists::HpCopyTables];
    for (size_t i = 0; i < tables.size() && i < MAX_VERIFIED_ITEMS; i++)
        compareCopies(context, tables[i]);
    for (size_t i = MAX_VERIFIED_ITEMS; i < tables.size(); i++)
        context.model->addInfoLine(tables[i],
                                   UString("Copies: not compared, the image has too many HP copy tables"));
}
