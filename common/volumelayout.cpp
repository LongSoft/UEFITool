/* volumelayout.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "volumelayout.h"

#include <algorithm>
#include <map>
#include <string>

#include "builderfields.h"
#include "bytereader.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_volume.h"
#include "layout.h"
#include "records.h"
#include "startorder.h"
#include "types.h"
#include "utility.h"

// Files begin at multiples of 8 bytes
static const UINT32 FILE_GRANULARITY = 8;
// The largest size that fits into the header of a pad file, and is a multiple of 8
static const UINT32 LARGEST_PAD_FILE = 0xFFFFF8;

namespace {

// What is the same for all files of a volume
struct VolumeFacts {
    UINT32 headerSize;
    UINT32 oldSize;
    UINT32 newSize;
    UINT8 emptyByte;
    UINT8 freeSpaceByte; // Not the empty byte in a volume whose free space is filled wrong
    UINT8 ffsVersion;
    UINT8 revision;
    EFI_GUID padFileGuid;
};

// The pad files between two items that can be taken for room
struct OldPad {
    UINT32 start;
    UINT32 end;
};

// Where empty pad files that something points into begin at the latest, by the numbers of their parts
typedef std::map<size_t, UINT32> LatestStarts;

} // namespace

static VolumeFacts factsOf(const TreeModel* model, const UModelIndex & volume, const UINT32 bodySize)
{
    VolumeFacts facts = { };
    VOLUME_RECORD volumeRecord = { };
    (void)model->record(volume, volumeRecord);
    facts.headerSize = model->headerSize(volume);
    facts.oldSize = model->fullSize(volume);
    facts.newSize = facts.headerSize + bodySize;
    facts.emptyByte = volumeRecord.emptyByte;
    facts.freeSpaceByte = volumeRecord.emptyByte;
    facts.ffsVersion = volumeRecord.ffsVersion;
    facts.revision = volumeRecord.revision;
    for (int i = 0; i < model->rowCount(volume); i++) {
        const UModelIndex child = model->index(i, 0, volume);
        if (model->type(child) == Types::FreeSpace && !model->hasEmptyBody(child))
            facts.freeSpaceByte = (UINT8)model->body(child).at(0);
    }

    // The GUID most of its pad files have, as some firmware starts only with the one it knows
    const UByteArray noGuid(sizeof(EFI_GUID), (char)ERASED_BYTE);
    (void)ByteReader(noGuid).read(0, facts.padFileGuid);
    UINT32 mostFiles = 0;
    const std::vector<ItemRecord> guids = model->records(volume, RecordKinds::PadFileGuid);
    for (size_t i = 0; i < guids.size(); i++) {
        PAD_FILE_GUID_RECORD guidRecord = { };
        if (ByteReader(guids[i].data).read(0, guidRecord) && guidRecord.count > mostFiles) {
            mostFiles = guidRecord.count;
            facts.padFileGuid = guidRecord.guid;
        }
    }
    return facts;
}

static bool isEmptyPadFile(const TreeModel* model, const VolumePart & part, const UINT8 emptyByte)
{
    const UModelIndex & index = part.index;
    const bool wasPadFile = model->type(index) == Types::File
        && model->subtype(index) == EFI_FV_FILETYPE_PAD
        && isUniformByte(model->body(index), emptyByte);
    EFI_FFS_FILE_HEADER header;
    if (!wasPadFile || !ByteReader(part.bytes).read(0, header) || header.Type != EFI_FV_FILETYPE_PAD)
        return false;
    const int headerSize = (int)model->headerSize(index);
    const int bodySize = (int)part.bytes.size() - headerSize - (int)model->tailSize(index);
    return isUniformByte(part.bytes.mid(headerSize, std::max(0, bodySize)), emptyByte);
}

// Firmware can look for something at a place in an empty pad file, such as an update that is added later. The
// place has to stay empty and in the pad file, whose start can move up to it. Returns whether that gives any room
static bool findLatestStart(const TreeModel* model, ItemPlaces & places, const VolumePart & part,
                            const UINT8 emptyByte, UINT32 & start)
{
    const UModelIndex & index = part.index;
    if (!index.isValid()
        || !isEmptyPadFile(model, part, emptyByte)
        || places.stayReason(index).reason != StayReasons::Referenced)
        return false;
    const UINT32 oldStart = model->offset(index);
    const UINT32 place = oldStart + places.firstReferencedByte(index);
    start = (place - (UINT32)sizeof(EFI_FFS_FILE_HEADER)) / FILE_GRANULARITY * FILE_GRANULARITY;
    return place >= oldStart + 2 * sizeof(EFI_FFS_FILE_HEADER) && model->fullSize(index) <= LARGEST_PAD_FILE;
}

// Writes a pad file of a size. The fields over it are those of every other file
static UByteArray padFile(const VolumeFacts & facts, const UINT32 size)
{
    EFI_FFS_FILE_HEADER header = { };
    header.Name = facts.padFileGuid;
    header.Type = EFI_FV_FILETYPE_PAD;
    header.State = EFI_FILE_HEADER_CONSTRUCTION | EFI_FILE_HEADER_VALID | EFI_FILE_DATA_VALID;
    if (facts.emptyByte == ERASED_BYTE)
        header.State = (UINT8)~header.State;
    UByteArray file(reinterpret_cast<const char*>(&header), (int)sizeof(header));
    file += UByteArray((int)(size - sizeof(header)), (char)facts.emptyByte);

    FieldFacts fieldFacts = { };
    fieldFacts.headerSize = sizeof(header);
    fieldFacts.ffsVersion = facts.ffsVersion;
    fieldFacts.volumeRevision = facts.revision;
    const std::vector<FieldCalculator> fields = fileFields();
    for (size_t i = 0; i < fields.size(); i++) {
        DerivedField field = { };
        if (fields[i](file, fieldFacts, field))
            writeField(file, field);
    }
    return file;
}

// Fills the room between two items. Pad files that fill it already stay as they are
static UByteArray fillRoom(const UByteArray & oldVolume, const std::vector<OldPad> & pads,
                           const VolumeFacts & facts, const UINT32 start, const UINT32 end)
{
    UINT32 position = start;
    for (size_t i = 0; i < pads.size(); i++) {
        if (pads[i].start == position)
            position = pads[i].end;
    }
    if (position == end)
        return oldVolume.mid((int)start, (int)(end - start));

    UByteArray room;
    UINT32 left = end - start;
    while (left > LARGEST_PAD_FILE) {
        // What is left has to hold a pad file as well
        UINT32 size = LARGEST_PAD_FILE;
        if (left - LARGEST_PAD_FILE < sizeof(EFI_FFS_FILE_HEADER))
            size = LARGEST_PAD_FILE - FILE_GRANULARITY * 4;
        room += padFile(facts, size);
        left -= size;
    }
    return room + padFile(facts, left);
}

// Whether a file ends with its volume, where the processor or a debugger looks for it
static bool endsWithVolume(const TreeModel* model, const VolumePart & part, const VolumeFacts & facts)
{
    if (!part.index.isValid())
        return false;
    const UINT32 oldEnd = model->offset(part.index) + model->fullSize(part.index);
    return part.bytes.left(sizeof(EFI_GUID)) == EFI_FFS_VOLUME_TOP_FILE_GUID && oldEnd == facts.oldSize;
}

static std::string guidOf(const VolumePart & part)
{
    return std::string(part.bytes.constData(), std::min((size_t)part.bytes.size(), sizeof(EFI_GUID)));
}

// What the layout has to know about an item. What follows the free space keeps its distance to the end
static LayoutItem layoutItemOf(const TreeModel* model, const StayReason & reason, const VolumePart & part,
                               const VolumeFacts & facts, const bool isBehindFreeSpace)
{
    LayoutItem item = { (UINT32)part.bytes.size(), FILE_GRANULARITY, 0, UINT32_MAX, false, false };
    EFI_FFS_FILE_HEADER header;
    const bool isFile = !part.index.isValid() || model->type(part.index) == Types::File;
    if (isFile && ByteReader(part.bytes).read(0, header)) {
        item.alignment = fileAlignment(header.Attributes, facts.revision);
        item.alignedOffset = fileHeaderSize(header.Attributes, facts.ffsVersion, facts.revision);
    }
    if (!part.index.isValid())
        return item;
    item.offset = model->offset(part.index);
    item.isFixed = !isFile || isBehindFreeSpace || reason.reason != StayReasons::None;
    if (isBehindFreeSpace || endsWithVolume(model, part, facts)) {
        const UINT32 oldSize = model->fullSize(part.index);
        item.offset = facts.newSize - (facts.oldSize - item.offset) + oldSize - item.size;
        item.isFixed = true;
    }
    // The old place can be a wrong one for data behind a header of another size, or that asks for more alignment
    const UByteArray oldBytes = model->header(part.index);
    EFI_FFS_FILE_HEADER oldHeader;
    bool asksForOther = false;
    if (isFile && ByteReader(oldBytes).read(0, oldHeader))
        asksForOther = item.alignedOffset != model->headerSize(part.index)
            || item.alignment != fileAlignment(oldHeader.Attributes, facts.revision);
    const bool isUnaligned = asksForOther && (item.offset + item.alignedOffset) % item.alignment != 0;
    if (isUnaligned && !item.isFixed)
        item.offset = UINT32_MAX;
    return item;
}

// An item that keeps its distance to the end of the volume begins elsewhere with another size. It has to begin
// at a place of files, with its data aligned as it asks, and not move at all if the parser pinned it. Items in it
// that have to stay can keep their places, as they keep their distance to the end too
static UINT8 endProblemOf(const LayoutItem & item, const UINT32 oldOffset, const bool isPinned)
{
    if (item.offset % FILE_GRANULARITY != 0)
        return EndProblems::BetweenPlaces;
    if (item.offset == oldOffset)
        return EndProblems::None;
    if (isPinned)
        return EndProblems::Pinned;
    const bool isAligned =
        item.alignment <= FILE_GRANULARITY || (item.offset + item.alignedOffset) % item.alignment == 0;
    if (!isAligned)
        return EndProblems::Unaligned;
    return EndProblems::None;
}

// The parts of a volume that get a place, by their numbers, and what the layout has to know about them
struct PlacedParts {
    std::vector<size_t> numbers;
    std::vector<LayoutItem> items;
    std::vector<bool> isDriver; // Whether it can have any place in the order
    size_t behindFreeSpace;     // How many are in front of the free space
};

// Whether nothing passes an item that has to stay: one that isn't a file, as the parser looks for no files behind
// it, one at the end of the volume, and one that a new file is to be next to
static bool isAlwaysPassedByNone(const TreeModel* model, const std::vector<VolumePart> & parts,
                                 const PlacedParts & placed, const size_t item, const VolumeFacts & facts)
{
    if (item >= placed.behindFreeSpace)
        return true;
    const VolumePart & part = parts[placed.numbers[item]];
    if (model->type(part.index) != Types::File || endsWithVolume(model, part, facts))
        return true;
    for (size_t i = 0; i < parts.size(); i++) {
        if (parts[i].neighbour.isValid() && parts[i].neighbour == part.index)
            return true;
    }
    return false;
}

// Whether an item stays right behind the one in front of it, as one of them is new and goes next to the other, or
// both are new and go to the same place
static bool isJoined(const VolumePart & part, const VolumePart & before)
{
    if (!part.neighbour.isValid())
        return before.neighbour.isValid() && before.neighbour == part.index;
    return part.neighbour == before.index || part.neighbour == before.neighbour;
}

// The tree knows what is in the packed sections of a file, as long as that file has no change
static bool isMovablePart(const TreeModel* model, const VolumePart & part)
{
    if (part.index.isValid() && model->full(part.index) == part.bytes)
        return isMovableDriver(*model, part.index);
    return isMovableDriver(part.bytes);
}

// Puts the drivers of a volume into another order, as far as nothing but files is in front of them. New files that
// go next to the item behind them stay there
static void orderDrivers(const TreeModel* model, const std::vector<VolumePart> & parts, const VolumeFacts & facts,
                         const UINT8 order, PlacedParts & placed)
{
    std::map<std::string, size_t> filesWithGuid;
    std::vector<OrderedFile> files;
    for (size_t i = 0; i < placed.behindFreeSpace; i++) {
        const VolumePart & part = parts[placed.numbers[i]];
        const bool isFile = !part.index.isValid() || model->type(part.index) == Types::File;
        if (!isFile || endsWithVolume(model, part, facts))
            break;
        OrderedFile file = { part.bytes, 0, !placed.items[i].isFixed && isMovablePart(model, part), false };
        EFI_FFS_FILE_HEADER header = { };
        (void)ByteReader(part.bytes).read(0, header);
        file.type = header.Type;
        file.isJoined = i > 0 && isJoined(part, parts[placed.numbers[i - 1]]);
        files.push_back(file);
        filesWithGuid[guidOf(part)] += 1;
    }
    while (!files.empty()
           && files.size() < placed.numbers.size()
           && isJoined(parts[placed.numbers[files.size()]], parts[placed.numbers[files.size() - 1]]))
        files.pop_back();
    for (size_t i = 0; i < files.size(); i++)
        files[i].isMovable = files[i].isMovable && filesWithGuid[guidOf(parts[placed.numbers[i]])] == 1;

    const std::vector<size_t> newOrder = orderOfFiles(files, order);
    const PlacedParts before = placed;
    for (size_t i = 0; i < newOrder.size(); i++) {
        placed.numbers[i] = before.numbers[newOrder[i]];
        placed.items[i] = before.items[newOrder[i]];
        placed.isDriver[i] = files[newOrder[i]].isMovable;
        // An old place would only pull the files apart
        if (!placed.items[i].isFixed)
            placed.items[i].offset = UINT32_MAX;
    }
}

// Which items can't pass which that have to stay. Firmware starts files in their order, and of two with the same
// GUID it finds the first. A new file that only goes into the volume has no place in the order yet
static Barriers barriersIn(const TreeModel* model, const std::vector<VolumePart> & parts,
                           const PlacedParts & placed, const VolumeFacts & facts, const bool canPass)
{
    std::vector<EFI_FFS_FILE_HEADER> headers(placed.items.size(), EFI_FFS_FILE_HEADER());
    for (size_t i = 0; i < placed.numbers.size(); i++)
        (void)ByteReader(parts[placed.numbers[i]].bytes).read(0, headers[i]);
    Barriers barriers;
    for (size_t i = 0; i < placed.items.size(); i++) {
        if (!placed.items[i].isFixed)
            continue;
        const bool stopsAll = isAlwaysPassedByNone(model, parts, placed, i, facts);
        for (size_t j = 0; j < placed.numbers.size(); j++) {
            const VolumePart & part = parts[placed.numbers[j]];
            const bool hasOrder = part.index.isValid() || part.neighbour.isValid();
            const bool areStarted = hasOrder && isStartedType(headers[i].Type) && isStartedType(headers[j].Type);
            const bool isTwin = memcmp(&headers[i].Name, &headers[j].Name, sizeof(EFI_GUID)) == 0;
            const bool keepsOrder = !placed.isDriver[j] && (!canPass || areStarted || isTwin);
            if (!placed.items[j].isFixed && (stopsAll || keepsOrder))
                barriers.insert(std::make_pair(j, i));
        }
    }
    return barriers;
}

// Whether so few items are to be placed that a search can go through all pairs of them
static bool areFewEnough(const PlacedParts & placed)
{
    const UINT64 pairs = (UINT64)placed.items.size() * placed.items.size() / 4; // The most, with half of each kind
    return pairs <= MOST_PAIRS_TO_PASS;
}

static Layout placeParts(const TreeModel* model, const std::vector<VolumePart> & parts, const PlacedParts & placed,
                         const VolumeFacts & facts, const LayoutFreedom & freedom)
{
    const LayoutRules rules = { facts.headerSize, facts.newSize, FILE_GRANULARITY, sizeof(EFI_FFS_FILE_HEADER) };
    const bool canAnyPass = freedom.canPass || freedom.order != FileOrders::Old;
    if (!canAnyPass || !areFewEnough(placed))
        return placeItems(placed.items, rules);
    return placeItemsPastFixed(placed.items, rules, barriersIn(model, parts, placed, facts, freedom.canPass));
}

// The items that passed others, by their places in the old and the new order
static std::vector<PassedPart> passedIn(const PlacedParts & placed, const std::vector<UINT32> & offsets)
{
    std::vector<PassedPart> passed;
    for (size_t i = 0; i < placed.numbers.size(); i++) {
        PassedPart part = { placed.numbers[i], SIZE_MAX, false };
        const bool keepsOrder = !placed.items[i].isFixed && !placed.isDriver[i];
        for (size_t j = 0; j < placed.numbers.size() && keepsOrder; j++) {
            const bool isBehindNow = offsets[j] < offsets[i];
            if (!placed.items[j].isFixed || isBehindNow == (j < i))
                continue;
            // Of those that it is behind now the last one, and of the others the first
            if (part.stayingPart == SIZE_MAX || isBehindNow)
                part.stayingPart = placed.numbers[j];
            part.isBehind = isBehindNow;
        }
        if (part.stayingPart != SIZE_MAX)
            passed.push_back(part);
    }
    return passed;
}

static VolumeLayout layOutParts(const TreeModel* model, ItemPlaces & places, const UModelIndex & volume,
                                const std::vector<VolumePart> & parts, const UINT32 bodySize,
                                const LatestStarts & latestStarts, const LayoutFreedom & freedom)
{
    VolumeFacts facts = factsOf(model, volume, bodySize);
    if (freedom.ffsVersion != 0)
        facts.ffsVersion = freedom.ffsVersion;
    VolumeLayout layout = VolumeLayout();
    layout.usedSpace = facts.newSize;

    PlacedParts placedParts = PlacedParts();
    std::vector<size_t> & placed = placedParts.numbers;
    std::vector<LayoutItem> & items = placedParts.items;
    std::vector<OldPad> pads;
    bool isBehindFreeSpace = false;
    bool hasDataBehind = false; // An item behind the free space got a place
    bool endsWithPad = false;
    for (size_t i = 0; i < parts.size(); i++) {
        const UModelIndex & index = parts[i].index;
        endsWithPad = false;
        if (index.isValid() && model->type(index) == Types::FreeSpace) {
            isBehindFreeSpace = true;
            continue;
        }
        const bool canGo = index.isValid() && places.stayReason(index).reason == StayReasons::None;
        if (canGo && isEmptyPadFile(model, parts[i], facts.emptyByte)) {
            const UINT32 start = model->offset(index);
            const OldPad pad = { start,
                                 start + model->fullSize(index) + (UINT32)model->alignmentBytes(index).size() };
            pads.push_back(pad);
            layout.oldRoom += pad.end - pad.start;
            endsWithPad = true;
            continue;
        }
        StayingPart staying = { i, StayReason() };
        if (index.isValid())
            staying.reason = places.stayReason(index);
        if (staying.reason.reason != StayReasons::None)
            layout.staying.push_back(staying);
        placed.push_back(i);
        placedParts.isDriver.push_back(false);
        items.push_back(layoutItemOf(model, staying.reason, parts[i], facts, isBehindFreeSpace));
        const LatestStarts::const_iterator latest = latestStarts.find(i);
        if (latest != latestStarts.end()) {
            items.back().size -= latest->second - items.back().offset;
            items.back().offset = latest->second;
        }
        // The parser ends the files where a file header is empty, and only then finds the data behind it
        items.back().needsRoom = isBehindFreeSpace && !hasDataBehind;
        hasDataBehind = isBehindFreeSpace;
        if (!isBehindFreeSpace)
            placedParts.behindFreeSpace = placed.size();
    }

    for (size_t i = 0; i < placed.size(); i++) {
        const VolumePart & part = parts[placed[i]];
        const bool hasOtherSize = part.index.isValid() && (UINT32)part.bytes.size() != model->fullSize(part.index);
        if (!hasOtherSize || !items[i].isFixed)
            continue;
        layout.endProblem = endProblemOf(items[i], model->offset(part.index), places.isPinned(part.index));
        if (layout.endProblem != EndProblems::None) {
            layout.keepsSize = part.index;
            return layout;
        }
    }

    if (freedom.order != FileOrders::Old)
        orderDrivers(model, parts, facts, freedom.order, placedParts);
    // Room at the end of a volume without free space needs a pad file, as if an item stood behind it
    const LayoutItem end = { 0, FILE_GRANULARITY, 0, facts.newSize, true, false };
    if (endsWithPad)
        items.push_back(end);
    const Layout found = placeParts(model, parts, placedParts, facts, freedom);
    if (found.missing > 0) {
        layout.missing = found.missing;
        layout.missingAtEnd = found.missingAtEnd;
        if (found.blockedBy < placed.size())
            layout.blockedBy = parts[placed[found.blockedBy]].index;
        return layout;
    }

    if (freedom.canPass && areFewEnough(placedParts))
        layout.passed = passedIn(placedParts, found.offsets);
    std::vector<size_t> order;
    for (size_t i = 0; i < items.size(); i++)
        order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&found](const size_t left, const size_t right) {
        return found.offsets[left] < found.offsets[right];
    });
    if (freedom.order != FileOrders::Old) {
        std::vector<size_t> places;
        for (size_t i = 0; i < order.size(); i++) {
            if (order[i] < placed.size())
                places.push_back(placed[order[i]]);
        }
        layout.reordered = changedPlaces(places);
    }

    const UByteArray oldVolume = model->full(volume);
    UINT32 position = facts.headerSize;
    UINT32 freeSpace = 0; // Where it begins, when data follows it
    for (size_t next = 0; next < order.size(); next++) {
        const size_t i = order[next];
        layout.newRoom += found.offsets[i] - position;
        if (i < placed.size() && latestStarts.count(placed[i]) > 0) {
            // One pad file takes the room and what is left of the old one
            const UINT32 from = model->offset(parts[placed[i]].index);
            const UINT32 end = from + (UINT32)parts[placed[i]].bytes.size();
            const MovedPart shortened = { placed[i], from, position };
            if (position > from)
                layout.shortened.push_back(shortened);
            layout.body += padFile(facts, end - position);
            position = (UINT32)ALIGN8(end);
            layout.body += UByteArray((int)(position - end), (char)facts.emptyByte);
            continue;
        }
        // Room in front of data behind the free space is that free space, and a pad file would end it
        const bool isFreeSpace = i < placed.size() && items[i].needsRoom;
        if (isFreeSpace)
            freeSpace = position;
        if (found.offsets[i] > position && isFreeSpace)
            layout.body += UByteArray((int)(found.offsets[i] - position), (char)facts.freeSpaceByte);
        else if (found.offsets[i] > position)
            layout.body += fillRoom(oldVolume, pads, facts, position, found.offsets[i]);
        if (i == placed.size())
            break;
        const VolumePart & part = parts[placed[i]];
        const UINT32 from = part.index.isValid() ? model->offset(part.index) : UINT32_MAX;
        const bool isAsItWas = from == found.offsets[i] && part.bytes == model->full(part.index);
        if (from != found.offsets[i]) {
            const MovedPart moved = { placed[i], from, found.offsets[i] };
            layout.moved.push_back(moved);
        }
        layout.body += part.bytes;
        position = facts.headerSize + (UINT32)layout.body.size();
        const UINT32 toBoundary = std::min((UINT32)ALIGN8(position), facts.newSize) - position;
        UByteArray alignmentBytes(toBoundary, (char)facts.emptyByte);
        if (isAsItWas && (UINT32)model->alignmentBytes(part.index).size() == toBoundary)
            alignmentBytes = model->alignmentBytes(part.index);
        layout.body += alignmentBytes;
        position += toBoundary;
    }
    const UINT32 itemsEnd = facts.headerSize + (UINT32)layout.body.size();
    layout.body += UByteArray((int)(facts.newSize - itemsEnd), (char)facts.freeSpaceByte);
    layout.usedSpace = itemsEnd;
    if (freeSpace != 0)
        layout.usedSpace = freeSpace;
    return layout;
}

VolumeLayout layOutVolume(const TreeModel* model, ItemPlaces & places, const UModelIndex & volume,
                          const std::vector<VolumePart> & parts, const UINT32 bodySize,
                          const LayoutFreedom & freedom)
{
    const UINT8 emptyByte = factsOf(model, volume, bodySize).emptyByte;
    LayoutFreedom withoutPassing = freedom;
    withoutPassing.canPass = false;
    LatestStarts latestStarts;
    while (true) {
        const VolumeLayout layout =
            layOutParts(model, places, volume, parts, bodySize, latestStarts, withoutPassing);
        size_t inTheWay = 0;
        while (inTheWay < parts.size() && parts[inTheWay].index != layout.blockedBy)
            inTheWay++;
        UINT32 start = 0;
        const bool canGiveRoom = layout.missing > 0
            && layout.blockedBy.isValid()
            && inTheWay < parts.size()
            && latestStarts.count(inTheWay) == 0;
        if (!canGiveRoom || !findLatestStart(model, places, parts[inTheWay], emptyByte, start)) {
            if (layout.missing == 0 || !freedom.canPass)
                return layout;
            return layOutParts(model, places, volume, parts, bodySize, latestStarts, freedom);
        }
        latestStarts[inTheWay] = start;
    }
}
