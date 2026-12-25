/* cbfslayout.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include <algorithm>

#include "cbfslayout.h"
#include "formats/coreboot/coreboot_cbfs.h"

namespace {

// Bytes that no file takes
struct Room {
    UINT32 offset;
    UINT32 size;
};

// How many bytes a room is too short for a file. What is left of the room has to hold the header of an empty one
UINT32 bytesMissing(const UINT32 room, const UINT32 needed)
{
    const UINT32 headerSize = CBFS_EMPTY_FILE_SIZE;
    if (needed > room)
        return needed - room;
    const UINT32 rest = room - needed;
    if (rest == 0 || rest >= headerSize)
        return 0;
    return headerSize - rest;
}

class Layout {
public:
    Layout(const std::vector<CbfsPart> & files, const UINT32 wholeSize) : parts(files), size(wholeSize) { }

    CbfsLayout build();

private:
    size_t nextFile(const size_t part) const;
    UINT32 offsetBehind(const size_t part) const;
    UINT32 neededFor(const size_t part) const;
    std::vector<Room> rooms() const;
    void settle(const size_t part, const UINT32 offset);
    bool findPlace(const size_t part);
    void addEmptyFiles(const Room & room, std::vector<CbfsPlace> & places) const;
    CbfsLayout lacking(const size_t part, const UINT32 missing) const;

    const std::vector<CbfsPart> & parts;
    const UINT32 size;
    std::vector<CbfsPlace> settled; // Files that have their place, by their offsets
};

// The next one that isn't empty
size_t Layout::nextFile(const size_t part) const
{
    for (size_t i = part + 1; i < parts.size() && !parts[i].isNew; i++) {
        if (!parts[i].isEmpty)
            return i;
    }
    return NO_CBFS_PART;
}

// Where the next part of any kind was
UINT32 Layout::offsetBehind(const size_t part) const
{
    const size_t next = part + 1;
    return next < parts.size() && !parts[next].isNew ? parts[next].offset : size;
}

// Up to the place for the next file. One of the old size keeps its old end, which that of a CBFS can cut off
UINT32 Layout::neededFor(const size_t part) const
{
    if (parts[part].size == parts[part].oldSize && !parts[part].isNew)
        return offsetBehind(part) - parts[part].offset;
    return (parts[part].size + CBFS_FILE_ALIGNMENT - 1) / CBFS_FILE_ALIGNMENT * CBFS_FILE_ALIGNMENT;
}

std::vector<Room> Layout::rooms() const
{
    std::vector<Room> found;
    UINT32 end = 0;
    for (size_t i = 0; i < settled.size(); i++) {
        const Room room = { end, settled[i].offset - end };
        if (room.size > 0)
            found.push_back(room);
        end = settled[i].offset + settled[i].size;
    }
    const Room last = { end, size - end };
    if (last.size > 0)
        found.push_back(last);
    return found;
}

void Layout::settle(const size_t part, const UINT32 offset)
{
    const CbfsPlace place = { part, offset, neededFor(part) };
    size_t position = 0;
    // Only one without any bytes can have the same place
    while (position < settled.size() && settled[position].offset <= offset)
        position += 1;
    settled.insert(settled.begin() + (std::ptrdiff_t)position, place);
}

// Its old place first, as others may have left the bytes behind it
bool Layout::findPlace(const size_t part)
{
    const UINT32 needed = neededFor(part);
    const UINT32 oldOffset = parts[part].offset;
    const std::vector<Room> found = rooms();
    size_t best = found.size();
    for (size_t i = 0; i < found.size(); i++) {
        const UINT32 end = found[i].offset + found[i].size;
        const bool isOldPlace = !parts[part].isNew && oldOffset >= found[i].offset && oldOffset < end;
        if (isOldPlace && bytesMissing(end - oldOffset, needed) == 0) {
            settle(part, oldOffset);
            return true;
        }
        const bool isSmaller = best == found.size() || found[i].size < found[best].size;
        if (isSmaller && bytesMissing(found[i].size, needed) == 0)
            best = i;
    }
    if (best == found.size())
        return false;
    settle(part, found[best].offset);
    return true;
}

// The old ones when they fill the room, and else a single new one
void Layout::addEmptyFiles(const Room & room, std::vector<CbfsPlace> & places) const
{
    std::vector<CbfsPlace> old;
    UINT32 oldSize = 0;
    for (size_t i = 0; i < parts.size() && !parts[i].isNew; i++) {
        const CbfsPlace place = { i, parts[i].offset, offsetBehind(i) - parts[i].offset };
        const bool isInRoom = place.offset >= room.offset && place.offset + place.size <= room.offset + room.size;
        if (parts[i].isEmpty && isInRoom) {
            old.push_back(place);
            oldSize += place.size;
        }
    }
    if (oldSize == room.size) {
        places.insert(places.end(), old.begin(), old.end());
        return;
    }
    const CbfsPlace place = { NO_CBFS_PART, room.offset, room.size };
    places.push_back(place);
}

CbfsLayout Layout::lacking(const size_t part, const UINT32 missing) const
{
    const CbfsLayout layout = { { }, { }, part, missing, nextFile(part) };
    return layout;
}

CbfsLayout Layout::build()
{
    std::vector<size_t> moving;
    for (size_t i = 0; i < parts.size(); i++) {
        if (parts[i].isEmpty)
            continue;
        if (parts[i].isNew) {
            moving.push_back(i);
            continue;
        }
        const size_t next = nextFile(i);
        const UINT32 end = next == NO_CBFS_PART ? size : parts[next].offset;
        const UINT32 missing = bytesMissing(end - parts[i].offset, neededFor(i));
        if (parts[i].size == parts[i].oldSize || missing == 0)
            settle(i, parts[i].offset);
        else if (parts[i].canMove)
            moving.push_back(i);
        else
            return lacking(i, missing);
    }

    std::stable_sort(moving.begin(), moving.end(),
                     [this](const size_t a, const size_t b) { return neededFor(a) > neededFor(b); });
    for (size_t i = 0; i < moving.size(); i++) {
        if (findPlace(moving[i]))
            continue;
        const std::vector<Room> found = rooms();
        UINT32 missing = neededFor(moving[i]);
        for (size_t k = 0; k < found.size(); k++)
            missing = std::min(missing, bytesMissing(found[k].size, neededFor(moving[i])));
        return lacking(moving[i], missing);
    }

    CbfsLayout layout = { { }, { }, NO_CBFS_PART, 0, NO_CBFS_PART };
    const std::vector<Room> left = rooms();
    size_t next = 0;
    for (size_t i = 0; i < settled.size(); i++) {
        if (next < left.size() && left[next].offset < settled[i].offset) {
            addEmptyFiles(left[next], layout.places);
            next += 1;
        }
        layout.places.push_back(settled[i]);
        const CbfsPart & part = parts[settled[i].part];
        if (part.isNew || settled[i].offset != part.offset)
            layout.moved.push_back(settled[i].part);
    }
    if (next < left.size())
        addEmptyFiles(left[next], layout.places);
    std::sort(layout.moved.begin(), layout.moved.end());
    return layout;
}

} // namespace

CbfsLayout layOutCbfs(const std::vector<CbfsPart> & parts, const UINT32 size)
{
    return Layout(parts, size).build();
}
