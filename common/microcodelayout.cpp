/* microcodelayout.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "microcodelayout.h"

#include <algorithm>

#include "bytereader.h"
#include "formats/ami/ami_microcode_table.h"
#include "formats/intel/intel_microcode.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "records.h"
#include "types.h"
#include "utility.h"

namespace {

// What takes a place in the body: an item, or the empty place that an entry of a FIT leads to, which has no size
struct Piece {
    size_t part; // Its number, or that of all parts for an empty place
    UModelIndex index; // The entry for an empty place, also for a new update that goes there
    UINT32 oldPlace;
    UINT64 place;
    UINT32 size;
    UINT32 room; // Empty bytes in front of the item that belong to it in the tree
    bool canMove;
    bool isAtEnd; // It keeps its distance to the end
    bool isNew;
};

// A place without an update that an entry of a FIT leads to
struct EmptyPlace {
    UModelIndex entry;
    UINT32 place;
    UINT64 end; // Of the room there
};

// Where updates can begin: at every step from the first place on. New ones can have a smaller step
struct UpdatePlaces {
    UINT64 first;
    UINT64 step;
    UINT64 newStep;
};

} // namespace

bool holdsMovableMicrocode(const TreeModel* model, const UModelIndex & holder)
{
    SPLIT_ITEM_RECORD splitRecord = { };
    if (model->compressed(holder) || isPacked(model, holder) || model->record(holder, splitRecord))
        return false;
    const UINT8 subtype = model->subtype(holder);
    VOLUME_RECORD volumeRecord = { };
    bool canHold = false;
    switch (model->type(holder)) {
        case Types::File:    canHold = subtype == EFI_FV_FILETYPE_RAW; break;
        case Types::Section: canHold = subtype == EFI_SECTION_RAW; break;
        case Types::Padding: canHold = true; break;
        case Types::Region:  canHold = subtype == Subtypes::BiosRegion; break;
        case Types::Image:   canHold = subtype == Subtypes::UefiImage; break;
        case Types::Volume:
            canHold = subtype != Subtypes::AppleMicrocodeVolume
                && (!model->record(holder, volumeRecord) || volumeRecord.ffsVersion == 0);
            break;
    }
    for (int i = 0; canHold && i < model->rowCount(holder); i++) {
        if (model->type(model->index(i, 0, holder)) == Types::IntelMicrocode)
            return true;
    }
    return false;
}

static UINT32 placeOf(const TreeModel* model, const UModelIndex & holder, const UModelIndex & index)
{
    return model->offset(index) - model->headerSize(holder);
}

// Whether an item is empty, was so before, and updates can move into it
static bool isRoom(const TreeModel* model, ItemPlaces & places, const VolumePart & part)
{
    if (model->type(part.index) != Types::Padding || part.bytes.isEmpty() || model->rowCount(part.index) > 0)
        return false;
    const char byte = part.bytes.at(0);
    const bool isEmptyByte = (UINT8)byte == 0 || (UINT8)byte == ERASED_BYTE;
    return isEmptyByte
        && part.bytes == model->full(part.index)
        && isUniformByte(part.bytes, (UINT8)byte)
        && places.roomForMicrocode(part.index) == model->fullSize(part.index);
}

// The byte that room in an item is filled with, where nothing there shows it
static UINT8 emptyByteAround(const TreeModel* model, const UModelIndex & holder)
{
    for (UModelIndex item = holder; item.isValid(); item = model->parent(item)) {
        VOLUME_RECORD volumeRecord = { };
        if (model->record(item, volumeRecord))
            return volumeRecord.emptyByte;
    }
    return ERASED_BYTE;
}

// The parser makes one item of data it doesn't know and the empty bytes in front of them. Returns how many bytes
// are empty as the flash is, so that updates can move there. The data itself stays where it is, and so does
// everything from the first byte on that something points at
static UINT32 roomInFront(const TreeModel* model, ItemPlaces & places, const VolumePart & part)
{
    if (model->type(part.index) != Types::Padding
        || model->rowCount(part.index) > 0
        || part.bytes != model->full(part.index))
        return 0;
    const char emptyByte = (char)emptyByteAround(model, part.index);
    const UINT32 limit = places.roomForMicrocode(part.index);
    UINT32 size = 0;
    while (size < limit && part.bytes.at((int)size) == emptyByte)
        size++;
    return size;
}

static bool isRemoved(const VolumePart & part)
{
    return part.index.isValid() && part.bytes.isEmpty();
}

static UINT64 greatestCommonDivisor(UINT64 left, UINT64 right)
{
    while (right != 0) {
        const UINT64 rest = left % right;
        left = right;
        right = rest;
    }
    return left;
}

// The smallest step that keeps to two alignments
static UINT64 commonStep(const UINT64 left, const UINT64 right)
{
    return left / greatestCommonDivisor(left, right) * right;
}

// Updates keep the alignment that all of them have, by their addresses. AMI's table states another one, which
// counts from the start of the body and can be the size of a slot. It holds if all updates keep to it. Where each
// update begins at the end of the one before, only their sizes make the alignment, and a new one follows too
static UpdatePlaces findUpdatePlaces(const TreeModel* model, const UModelIndex & holder,
                                     const std::vector<VolumePart> & parts)
{
    UINT32 distance = 0;
    (void)findAddress(model, holder, distance);
    distance += model->base(holder) + model->headerSize(holder);
    UINT32 addressBits = 0;
    UINT64 stated = 0;
    std::vector<UINT32> updates;
    bool areInSlots = false;
    UINT32 end = 0;
    for (size_t i = 0; i < parts.size(); i++) {
        if (!parts[i].index.isValid())
            continue;
        const UINT32 place = placeOf(model, holder, parts[i].index);
        AMI_MICROCODE_TABLE table = { };
        if (model->type(parts[i].index) == Types::AmiMicrocodeTable && ByteReader(parts[i].bytes).read(0, table))
            stated = table.Alignment;
        if (model->type(parts[i].index) != Types::IntelMicrocode)
            continue;
        areInSlots = areInSlots || (!updates.empty() && place != end);
        end = place + model->fullSize(parts[i].index);
        updates.push_back(place);
        addressBits |= place + distance;
    }
    UpdatePlaces found = { 0, 1, 1 };
    if (!updates.empty())
        found.first = updates[0];
    if (addressBits != 0)
        found.step = addressBits & (0U - addressBits);
    found.newStep = found.step;
    if (!areInSlots)
        found.newStep = std::min(found.step, (UINT64)INTEL_MICROCODE_SIZE_UNIT);
    bool isKept = stated != 0;
    for (size_t i = 0; i < updates.size() && isKept; i++)
        isKept = updates[i] % stated == 0;
    if (isKept) {
        found.step = commonStep(found.step, stated);
        found.newStep = commonStep(found.newStep, stated);
    }
    found.first %= found.step;
    return found;
}

static UINT64 nextPlace(const UpdatePlaces & updatePlaces, const UINT64 end, const bool isNew)
{
    const UINT64 step = isNew ? updatePlaces.newStep : updatePlaces.step;
    const UINT64 past = (end + step - updatePlaces.first % step) % step;
    return past == 0 ? end : end + step - past;
}

static bool isInFrontOf(const Piece & left, const Piece & right)
{
    return left.place < right.place;
}

// Updates that follow each other behind one that goes
struct UpdateRun {
    bool isOpen;
    UINT32 start; // The place of the one that goes, where the next one can begin now
    UINT32 end;   // Of the last one, by the old places
};

// The place of a new update next to its neighbour, by the old places
static Piece newPiece(const TreeModel* model, const UModelIndex & holder, const std::vector<VolumePart> & parts,
                      const size_t part)
{
    UINT32 place = placeOf(model, holder, parts[part].neighbour);
    for (size_t i = 0; i < part; i++) {
        if (parts[i].index == parts[part].neighbour)
            place += model->fullSize(parts[i].index);
    }
    const Piece piece = {
        part, UModelIndex(), place, place, (UINT32)parts[part].bytes.size(), 0, true, false, true
    };
    return piece;
}

// Lets a piece begin at the place of an update that goes, if it follows that one without a gap
static void joinRun(UpdateRun & run, Piece & piece)
{
    run.isOpen = run.isOpen && piece.canMove && piece.oldPlace == run.end;
    if (!run.isOpen)
        return;
    piece.place = run.start;
    if (!piece.isNew)
        run.end = piece.oldPlace + piece.size;
}

static std::vector<EmptyPlace> findEmptyPlaces(const TreeModel* model, ItemPlaces & places,
                                               const UModelIndex & holder, const std::vector<Piece> & rooms)
{
    std::vector<EmptyPlace> found;
    const UINT64 start = (UINT64)model->base(holder) + model->headerSize(holder);
    const std::vector<EmptyMicrocodePlace> & all = places.emptyMicrocodePlaces();
    for (size_t i = 0; i < all.size(); i++) {
        if (all[i].base < start)
            continue;
        const EmptyPlace empty = { all[i].entry, (UINT32)(all[i].base - start), 0 };
        bool isInRoom = false;
        for (size_t k = 0; k < rooms.size() && !isInRoom; k++)
            isInRoom = empty.place >= rooms[k].place && empty.place - rooms[k].place < rooms[k].size;
        if (isInRoom)
            found.push_back(empty);
    }
    return found;
}

// The room at an empty place ends with the next item, the next such place, or the body
static void limitRooms(std::vector<EmptyPlace> & emptyPlaces, const std::vector<Piece> & pieces,
                       const UINT32 bodySize)
{
    for (size_t i = 0; i < emptyPlaces.size(); i++) {
        EmptyPlace & empty = emptyPlaces[i];
        empty.end = std::max(bodySize, empty.place);
        for (size_t k = 0; k < pieces.size(); k++) {
            if (!pieces[k].isNew && pieces[k].oldPlace > empty.place)
                empty.end = std::min(empty.end, (UINT64)pieces[k].oldPlace);
        }
        for (size_t k = 0; k < emptyPlaces.size(); k++) {
            if (emptyPlaces[k].place > empty.place)
                empty.end = std::min(empty.end, (UINT64)emptyPlaces[k].place);
        }
    }
}

// Whether the FIT with an entry leads to an update as well. One in a copy of the BIOS leads to those of the copy
static bool isInFitOf(const TreeModel* model, ItemPlaces & places, const UModelIndex & entry,
                      const UModelIndex & update)
{
    const std::vector<UModelIndex> entries = places.entriesLeadingTo(update);
    for (size_t i = 0; i < entries.size(); i++) {
        if (model->parent(entries[i]) == model->parent(entry))
            return true;
    }
    return false;
}

// Gives each new update the first empty place with enough room that the FIT of its neighbour lists, if there is
// one
static void useEmptyPlaces(const TreeModel* model, ItemPlaces & places, const std::vector<VolumePart> & parts,
                           std::vector<EmptyPlace> & emptyPlaces, std::vector<Piece> & pieces)
{
    for (size_t i = 0; i < pieces.size(); i++) {
        Piece & piece = pieces[i];
        size_t number = piece.isNew ? 0 : emptyPlaces.size();
        while (number < emptyPlaces.size()
               && (emptyPlaces[number].end - emptyPlaces[number].place < piece.size
                   || !isInFitOf(model, places, emptyPlaces[number].entry, parts[piece.part].neighbour)))
            number++;
        if (number == emptyPlaces.size())
            continue;
        const EmptyPlace used = emptyPlaces[number];
        piece.index = used.entry;
        piece.oldPlace = used.place;
        piece.place = used.place;
        piece.canMove = false;
        // Several entries can lead there
        for (size_t k = emptyPlaces.size(); k > 0; k--) {
            if (emptyPlaces[k - 1].place == used.place)
                emptyPlaces.erase(emptyPlaces.begin() + (std::ptrdiff_t)(k - 1));
        }
    }
}

// The items that take a place, and the empty places that entries of a FIT lead to, in their order
static std::vector<Piece> collectPieces(const TreeModel* model, ItemPlaces & places, const UModelIndex & holder,
                                        const std::vector<VolumePart> & parts, const UINT32 bodySize)
{
    std::vector<Piece> pieces;
    std::vector<Piece> rooms;
    UpdateRun run = { false, 0, 0 };
    for (size_t i = 0; i < parts.size(); i++) {
        const UModelIndex & index = parts[i].index;
        if (!index.isValid()) {
            Piece added = newPiece(model, holder, parts, i);
            joinRun(run, added);
            pieces.push_back(added);
            continue;
        }
        const UINT32 oldPlace = placeOf(model, holder, index);
        if (isRemoved(parts[i])) {
            if (!run.isOpen || run.end != oldPlace)
                run.start = oldPlace;
            run.isOpen = true;
            run.end = oldPlace + model->fullSize(index);
            continue;
        }
        Piece piece = { i, index, oldPlace, oldPlace, (UINT32)parts[i].bytes.size(), 0, false, false, false };
        if (isRoom(model, places, parts[i])) {
            rooms.push_back(piece);
            continue;
        }
        piece.room = roomInFront(model, places, parts[i]);
        if (piece.room > 0) {
            const Piece front = { i, index, oldPlace, oldPlace, piece.room, 0, false, false, false };
            rooms.push_back(front);
            piece.oldPlace += piece.room;
            piece.place += piece.room;
            piece.size -= piece.room;
        }
        piece.canMove = places.canMoveAlone(index);
        piece.isAtEnd = i + 1 == parts.size()
            && model->type(index) == Types::AmiMicrocodeTable
            && places.stayReason(index).reason == StayReasons::None;
        if (piece.isAtEnd)
            piece.place = bodySize - std::min(bodySize, piece.size);
        else
            joinRun(run, piece);
        pieces.push_back(piece);
    }
    // Behind the old end of the body everything is room, whatever lay there
    const UINT32 oldSize = std::min(model->bodySize(holder), bodySize);
    const Piece behind = { parts.size(), UModelIndex(), oldSize, oldSize, bodySize - oldSize, 0,
                           false,        false,         false };
    rooms.push_back(behind);

    std::vector<EmptyPlace> emptyPlaces = findEmptyPlaces(model, places, holder, rooms);
    limitRooms(emptyPlaces, pieces, bodySize);
    useEmptyPlaces(model, places, parts, emptyPlaces, pieces);
    for (size_t i = 0; i < emptyPlaces.size(); i++) {
        const UINT32 place = emptyPlaces[i].place;
        const Piece piece = { parts.size(), emptyPlaces[i].entry, place, place, 0, 0, false, false, false };
        pieces.push_back(piece);
    }
    std::stable_sort(pieces.begin(), pieces.end(), isInFrontOf);
    return pieces;
}

static UINT32 atMost32Bits(const UINT64 size)
{
    return (UINT32)std::min(size, (UINT64)UINT32_MAX);
}

// The places at which the blocks begin that a top swap exchanges
static std::vector<UINT64> findSwapBlocks(const TreeModel* model, ItemPlaces & places, const UModelIndex & holder)
{
    std::vector<UINT64> found;
    UINT32 distance = 0;
    if (!findAddress(model, holder, distance))
        return found;
    const UINT64 start = (UINT32)(model->base(holder) + model->headerSize(holder) + distance);
    const std::vector<UINT64> & blocks = places.swapBlocks();
    for (size_t i = 0; i < blocks.size(); i++) {
        if (blocks[i] > start)
            found.push_back(blocks[i] - start);
    }
    return found;
}

// How many bytes of an update get into a block that it was in front of. After a top swap, other bytes are at the
// addresses there, so an update across the start of a block is torn, and one behind it isn't where the FIT says
static UINT64 bytesInSwapBlock(const TreeModel* model, const std::vector<UINT64> & swapBlocks, const Piece & piece)
{
    if (!piece.isNew && model->type(piece.index) != Types::IntelMicrocode)
        return 0;
    UINT64 oldEnd = piece.oldPlace;
    if (!piece.isNew)
        oldEnd += model->fullSize(piece.index);
    const UINT64 end = piece.place + piece.size;
    for (size_t i = 0; i < swapBlocks.size(); i++) {
        if (oldEnd <= swapBlocks[i] && end > swapBlocks[i])
            return end - swapBlocks[i];
    }
    return 0;
}

// Gives each piece its place, or finds what is in the way
static bool placePieces(const TreeModel* model, const UpdatePlaces & updatePlaces, const UINT32 bodySize,
                        const std::vector<UINT64> & swapBlocks, std::vector<Piece> & pieces,
                        MicrocodeLayout & layout)
{
    UINT64 end = 0;
    for (size_t i = 0; i < pieces.size(); i++) {
        Piece & piece = pieces[i];
        if (piece.canMove && (piece.isNew || piece.place < end))
            piece.place = nextPlace(updatePlaces, std::max(end, piece.place), piece.isNew);
        if (piece.place < end) {
            layout.missing = atMost32Bits(end - piece.place);
            if (!piece.isAtEnd)
                layout.blockedBy = piece.index;
            layout.isUpdateInTheWay = model->type(layout.blockedBy) == Types::IntelMicrocode;
            return false;
        }
        end = piece.place + piece.size;
        const UINT64 tooMany = bytesInSwapBlock(model, swapBlocks, piece);
        if (tooMany > 0) {
            layout.missing = atMost32Bits(tooMany);
            layout.isAtSwapBlock = true;
            return false;
        }
    }
    if (end > bodySize)
        layout.missing = atMost32Bits(end - bodySize);
    return end <= bodySize;
}

// The body with nothing in it. Room has the bytes it had, and what else was there gets those of the next room
static UByteArray emptyBody(const TreeModel* model, ItemPlaces & places, const UModelIndex & holder,
                            const std::vector<VolumePart> & parts, const UINT32 bodySize)
{
    std::vector<char> fills(parts.size(), 0);
    std::vector<size_t> rooms;
    for (size_t i = 0; i < parts.size(); i++) {
        if (!parts[i].index.isValid())
            continue;
        if (isRoom(model, places, parts[i]) || roomInFront(model, places, parts[i]) > 0)
            rooms.push_back(i);
    }
    char fill = (char)emptyByteAround(model, holder);
    if (!rooms.empty())
        fill = parts[rooms.back()].bytes.at(0);
    const char lastFill = fill;
    for (size_t i = parts.size(); i > 0; i--) {
        if (!rooms.empty() && rooms.back() == i - 1) {
            fill = parts[i - 1].bytes.at(0);
            rooms.pop_back();
        }
        fills[i - 1] = fill;
    }
    UByteArray body;
    for (size_t i = 0; i < parts.size(); i++) {
        if (parts[i].index.isValid())
            body += UByteArray((int)model->fullSize(parts[i].index), fills[i]);
    }
    const UINT32 oldSize = std::min((UINT32)body.size(), bodySize);
    return body.left((int)oldSize) + UByteArray((int)(bodySize - oldSize), lastFill);
}

MicrocodeLayout layOutMicrocode(const TreeModel* model, ItemPlaces & places, const UModelIndex & holder,
                                const std::vector<VolumePart> & parts, const UINT32 bodySize)
{
    MicrocodeLayout layout = MicrocodeLayout();
    std::vector<Piece> pieces = collectPieces(model, places, holder, parts, bodySize);
    const std::vector<UINT64> swapBlocks = findSwapBlocks(model, places, holder);
    if (!placePieces(model, findUpdatePlaces(model, holder, parts), bodySize, swapBlocks, pieces, layout))
        return layout;

    const UByteArray empty = emptyBody(model, places, holder, parts, bodySize);
    for (size_t i = 0; i < pieces.size(); i++) {
        const Piece & piece = pieces[i];
        if (piece.part == parts.size())
            continue;
        const int end = (int)layout.body.size();
        layout.body += empty.mid(end, (int)piece.place - end);
        layout.body += parts[piece.part].bytes.mid((int)piece.room);
        const UINT32 roomStart = piece.oldPlace - piece.room;
        if (piece.room > 0 && (UINT32)end > roomStart) {
            const TakenRoom taken = { piece.part, piece.room, (UINT32)end - roomStart };
            layout.taken.push_back(taken);
        }
        const UINT32 headerSize = model->headerSize(holder);
        if (piece.isNew) {
            const AddedPart added = { piece.part, headerSize + (UINT32)piece.place, piece.index };
            layout.added.push_back(added);
            continue;
        }
        const MovedPart moved = { piece.part, headerSize + piece.oldPlace, headerSize + (UINT32)piece.place };
        if (moved.from != moved.to)
            layout.moved.push_back(moved);
    }
    layout.body += empty.mid((int)layout.body.size());
    return layout;
}

UINT32 largestMicrocodeThatFits(const TreeModel* model, ItemPlaces & places, const UModelIndex & holder,
                                const std::vector<VolumePart> & parts, const UINT32 bodySize)
{
    size_t larger = parts.size();
    for (size_t i = 0; i < parts.size(); i++) {
        UINT32 oldSize = 0;
        if (parts[i].index.isValid())
            oldSize = model->fullSize(parts[i].index);
        if ((UINT32)parts[i].bytes.size() <= oldSize)
            continue;
        if (larger != parts.size())
            return 0;
        larger = i;
    }
    if (larger == parts.size())
        return 0;
    // A larger update never needs less room, so the sizes that fit are the ones up to the largest of them
    std::vector<VolumePart> tried = parts;
    UINT32 fits = 0;
    UINT32 first = 1;
    if (parts[larger].index.isValid())
        first = model->fullSize(parts[larger].index) / INTEL_MICROCODE_SIZE_UNIT;
    UINT32 last = (UINT32)parts[larger].bytes.size() / INTEL_MICROCODE_SIZE_UNIT;
    while (first <= last) {
        const UINT32 middle = first + (last - first) / 2;
        tried[larger].bytes = parts[larger].bytes.left((int)(middle * INTEL_MICROCODE_SIZE_UNIT));
        if (layOutMicrocode(model, places, holder, tried, bodySize).missing == 0) {
            fits = middle * INTEL_MICROCODE_SIZE_UNIT;
            first = middle + 1;
        }
        else {
            last = middle - 1;
        }
    }
    return fits;
}
