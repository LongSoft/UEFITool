/* layout.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "layout.h"

#include <algorithm>

// The end of the numbers, for a place that there isn't
static const UINT64 NOWHERE = UINT64_MAX;

namespace {

// One way to place the items up to one of them
struct Placement {
    UINT64 position; // Behind that item, where the next one can begin
    UINT64 offset;   // Of that item
    size_t moved;    // How many items aren't where they were
    size_t previous; // The placement of the items in front of it
};

typedef std::vector<Placement> Placements;

} // namespace

static UINT64 roundUp(const UINT64 value, const UINT64 multiple)
{
    return (value + multiple - 1) / multiple * multiple;
}

static UINT64 behind(const LayoutItem & item, const UINT64 offset, const LayoutRules & rules)
{
    return roundUp(offset + item.size, rules.granularity);
}

static bool canFill(const UINT64 gap, const LayoutRules & rules)
{
    return gap == 0 || (rules.smallestPad != 0 && gap >= rules.smallestPad);
}

// The places of an item are those with one remainder in steps of the larger of both alignments
static UINT64 stepOf(const LayoutItem & item, const LayoutRules & rules)
{
    return std::max(item.alignment, rules.granularity);
}

static UINT64 remainderOf(const LayoutItem & item, const LayoutRules & rules)
{
    if (item.alignment <= rules.granularity)
        return 0;
    return (item.alignment - item.alignedOffset % item.alignment) % item.alignment;
}

static UINT64 firstPlace(const LayoutItem & item, const UINT64 position, const LayoutRules & rules)
{
    const UINT64 step = stepOf(item, rules);
    const UINT64 remainder = remainderOf(item, rules);
    if (position <= remainder)
        return remainder;
    return roundUp(position - remainder, step) + remainder;
}

static UINT64 lastPlace(const LayoutItem & item, const UINT64 end, const LayoutRules & rules)
{
    const UINT64 step = stepOf(item, rules);
    const UINT64 needed = roundUp(item.size, rules.granularity) + remainderOf(item, rules);
    return end < needed ? NOWHERE : (end - needed) / step * step + remainderOf(item, rules);
}

// The places worth a try: where it was, the first ones without and with a pad file in front, and the last ones
// that let the next item stay
static std::vector<UINT64> placesToTry(const std::vector<LayoutItem> & items, const size_t i,
                                       const UINT64 position, const LayoutRules & rules)
{
    std::vector<UINT64> places;
    if (items[i].offset != UINT32_MAX)
        places.push_back(items[i].offset);
    if (items[i].isFixed)
        return places;
    places.push_back(firstPlace(items[i], position, rules));
    places.push_back(firstPlace(items[i], position + rules.smallestPad, rules));
    if (i + 1 < items.size() && items[i + 1].offset != UINT32_MAX) {
        const UINT64 next = items[i + 1].offset;
        places.push_back(lastPlace(items[i], next, rules));
        if (next >= rules.smallestPad)
            places.push_back(lastPlace(items[i], next - rules.smallestPad, rules));
    }
    return places;
}

static bool isBetter(const Placement & left, const Placement & right)
{
    return left.moved != right.moved ? left.moved < right.moved : left.position < right.position;
}

// Leaves out a placement when another one moves no more items and leaves all the room that this one does: it
// ends at the same position, or so far in front of it that a pad file fits between them
static void keepBest(Placements & placements, const LayoutRules & rules)
{
    std::sort(placements.begin(), placements.end(), isBetter);
    Placements best;
    for (size_t i = 0; i < placements.size(); i++) {
        bool isWorse = false;
        for (size_t j = 0; j < best.size() && !isWorse; j++)
            isWorse = best[j].position <= placements[i].position
                && canFill(placements[i].position - best[j].position, rules);
        if (!isWorse)
            best.push_back(placements[i]);
    }
    placements.swap(best);
}

static Placements placeNext(const std::vector<LayoutItem> & items, const size_t i, const Placements & before,
                            const LayoutRules & rules)
{
    Placements placements;
    for (size_t previous = 0; previous < before.size(); previous++) {
        const UINT64 position = before[previous].position;
        const std::vector<UINT64> places = placesToTry(items, i, position, rules);
        for (size_t place = 0; place < places.size(); place++) {
            const UINT64 offset = places[place];
            const bool isInPlace = offset == items[i].offset;
            const bool isAligned = isInPlace || firstPlace(items[i], offset, rules) == offset;
            if (offset == NOWHERE || offset < position || !isAligned)
                continue;
            const UINT64 room = offset - position;
            if (!canFill(room, rules) || (room == 0 && items[i].needsRoom))
                continue;
            const size_t moved = isInPlace ? before[previous].moved : before[previous].moved + 1;
            const Placement placement = { behind(items[i], offset, rules), offset, moved, previous };
            placements.push_back(placement);
        }
    }
    keepBest(placements, rules);
    return placements;
}

// How many bytes the best of some placements goes beyond a place, or lacks for a pad file in front of it
static UINT32 missingBytes(const Placements & placements, const UINT64 place, const LayoutRules & rules)
{
    UINT64 fewest = NOWHERE;
    for (size_t i = 0; i < placements.size(); i++) {
        const UINT64 position = placements[i].position;
        UINT64 missing = rules.granularity;
        if (position > place)
            missing = position - place;
        else if (rules.smallestPad > place - position)
            missing = rules.smallestPad - (place - position);
        fewest = std::min(fewest, missing);
    }
    return (UINT32)std::min<UINT64>(fewest, UINT32_MAX);
}

Layout placeItems(const std::vector<LayoutItem> & items, const LayoutRules & rules)
{
    Layout layout = { std::vector<UINT32>(), 0, items.size() };
    const Placement start = { rules.start, rules.start, 0, 0 };
    std::vector<Placements> steps(1, Placements(1, start));
    for (size_t i = 0; i < items.size(); i++) {
        steps.push_back(placeNext(items, i, steps.back(), rules));
        if (steps.back().empty()) {
            layout.missing = missingBytes(steps[i], items[i].offset, rules);
            layout.blockedBy = i;
            return layout;
        }
    }

    size_t best = SIZE_MAX;
    for (size_t i = 0; i < steps.back().size() && best == SIZE_MAX; i++) {
        if (steps.back()[i].position <= rules.end)
            best = i;
    }
    if (best == SIZE_MAX) {
        layout.missing = missingBytes(steps.back(), rules.end, rules);
        return layout;
    }
    layout.offsets.resize(items.size());
    for (size_t i = items.size(); i > 0; i--) {
        layout.offsets[i - 1] = (UINT32)steps[i][best].offset;
        best = steps[i][best].previous;
    }
    return layout;
}
