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
    bool isFixed;    // Whether that item is one that stays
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
// that let an item stay which can follow it
static std::vector<UINT64> placesToTry(const LayoutItem & item, const std::vector<UINT32> & followers,
                                       const UINT64 position, const LayoutRules & rules)
{
    std::vector<UINT64> places;
    if (item.offset != UINT32_MAX)
        places.push_back(item.offset);
    if (item.isFixed)
        return places;
    places.push_back(firstPlace(item, position, rules));
    places.push_back(firstPlace(item, position + rules.smallestPad, rules));
    for (size_t i = 0; i < followers.size(); i++) {
        const UINT64 next = followers[i];
        if (next == UINT32_MAX)
            continue;
        places.push_back(lastPlace(item, next, rules));
        if (next >= rules.smallestPad)
            places.push_back(lastPlace(item, next - rules.smallestPad, rules));
    }
    return places;
}

static bool isBetter(const Placement & left, const Placement & right)
{
    return left.moved != right.moved ? left.moved < right.moved : left.position < right.position;
}

// How many ways to place the items up to one of them are kept. In real volumes there are fewer
static const size_t MOST_PLACEMENTS = 256;

// Leaves out a placement when another one moves no more items and leaves all the room that this one does: it
// ends at the same position, or so far in front of it that a pad file fits between them
static void keepBest(Placements & placements, const LayoutRules & rules)
{
    std::stable_sort(placements.begin(), placements.end(), isBetter);
    Placements best;
    for (size_t i = 0; i < placements.size(); i++) {
        bool isWorse = false;
        for (size_t j = 0; j < best.size() && !isWorse; j++)
            isWorse = best[j].position <= placements[i].position
                && canFill(placements[i].position - best[j].position, rules);
        if (!isWorse)
            best.push_back(placements[i]);
    }
    // A later item can do without the ones in the middle most easily: the first ones move the fewest items, and
    // the last ones leave the most room
    if (best.size() > MOST_PLACEMENTS)
        best.erase(best.begin() + (std::ptrdiff_t)MOST_PLACEMENTS / 2,
                   best.end() - (std::ptrdiff_t)MOST_PLACEMENTS / 2);
    placements.swap(best);
}

// Adds the ways to place an item behind those that are placed
static void placeNext(const LayoutItem & item, const std::vector<UINT32> & followers, const Placements & before,
                      const LayoutRules & rules, Placements & placements)
{
    for (size_t previous = 0; previous < before.size(); previous++) {
        const UINT64 position = before[previous].position;
        const std::vector<UINT64> places = placesToTry(item, followers, position, rules);
        for (size_t place = 0; place < places.size(); place++) {
            const UINT64 offset = places[place];
            const bool isInPlace = offset == item.offset;
            const bool isAligned = isInPlace || firstPlace(item, offset, rules) == offset;
            if (offset == NOWHERE || offset < position || !isAligned)
                continue;
            const UINT64 room = offset - position;
            if (!canFill(room, rules) || (room == 0 && item.needsRoom))
                continue;
            const size_t moved = isInPlace ? before[previous].moved : before[previous].moved + 1;
            const Placement placement = { behind(item, offset, rules), offset, moved, previous, item.isFixed };
            placements.push_back(placement);
        }
    }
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

// The number of the best placement that ends in front of a place, or SIZE_MAX if there is none
static size_t bestWithin(const Placements & placements, const UINT64 end)
{
    for (size_t i = 0; i < placements.size(); i++) {
        if (placements[i].position <= end)
            return i;
    }
    return SIZE_MAX;
}

Layout placeItems(const std::vector<LayoutItem> & items, const LayoutRules & rules)
{
    Layout layout = { std::vector<UINT32>(), 0, items.size(), 0 };
    const Placement start = { rules.start, rules.start, 0, 0, false };
    std::vector<Placements> steps(1, Placements(1, start));
    for (size_t i = 0; i < items.size(); i++) {
        std::vector<UINT32> followers;
        if (i + 1 < items.size())
            followers.push_back(items[i + 1].offset);
        Placements placements;
        placeNext(items[i], followers, steps.back(), rules, placements);
        keepBest(placements, rules);
        steps.push_back(placements);
        if (steps.back().empty()) {
            layout.missing = missingBytes(steps[i], items[i].offset, rules);
            layout.blockedBy = i;
            return layout;
        }
    }

    size_t best = bestWithin(steps.back(), rules.end);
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

namespace {

// The ways to place items that may pass fixed ones. Each step places the next one of either kind, so there is a
// set of placements for each pair of how many of both are placed
class PassingSearch {
public:
    PassingSearch(const std::vector<LayoutItem> & allItems, const LayoutRules & allRules,
                  const Barriers & barriers);
    // Changes a layout without places to the one found, or to say what is missing at the end
    void find(Layout & layout);

private:
    const std::vector<LayoutItem> & items;
    const LayoutRules & rules;
    std::vector<size_t> movable; // The numbers of the items of both kinds
    std::vector<size_t> fixed;
    // How many of the fixed ones have to be, and can be, in front of each item that may move
    std::vector<size_t> fewestInFront;
    std::vector<size_t> mostInFront;
    std::vector<Placements> found;

    Placements & placementsOf(const size_t movableCount, const size_t fixedCount)
    {
        return found[movableCount * (fixed.size() + 1) + fixedCount];
    }
    UINT32 offsetOf(const std::vector<size_t> & numbers, const size_t i) const
    {
        return i < numbers.size() ? items[numbers[i]].offset : UINT32_MAX;
    }
    void place(const size_t movableCount, const size_t fixedCount);
    UINT32 missingAtEnd();
};

} // namespace

PassingSearch::PassingSearch(const std::vector<LayoutItem> & allItems, const LayoutRules & allRules,
                             const Barriers & barriers)
    : items(allItems),
      rules(allRules)
{
    for (size_t i = 0; i < items.size(); i++) {
        if (items[i].isFixed)
            fixed.push_back(i);
        else
            movable.push_back(i);
    }
    fewestInFront.assign(movable.size(), 0);
    mostInFront.assign(movable.size(), fixed.size());
    if ((UINT64)movable.size() * fixed.size() > MOST_PAIRS_TO_PASS)
        return;
    for (size_t i = 0; i < movable.size(); i++) {
        for (size_t j = 0; j < fixed.size(); j++) {
            if (barriers.count(std::make_pair(movable[i], fixed[j])) == 0)
                continue;
            if (fixed[j] < movable[i])
                fewestInFront[i] = j + 1;
            else
                mostInFront[i] = std::min(mostInFront[i], j);
        }
    }
}

void PassingSearch::place(const size_t movableCount, const size_t fixedCount)
{
    Placements & placements = placementsOf(movableCount, fixedCount);
    if (fixedCount > 0)
        placeNext(items[fixed[fixedCount - 1]], std::vector<UINT32>(), placementsOf(movableCount, fixedCount - 1),
                  rules, placements);
    const size_t last = movableCount - 1;
    if (movableCount > 0 && fixedCount >= fewestInFront[last] && fixedCount <= mostInFront[last]) {
        std::vector<UINT32> followers(1, offsetOf(movable, movableCount));
        followers.push_back(offsetOf(fixed, fixedCount));
        placeNext(items[movable[last]], followers, placementsOf(last, fixedCount), rules, placements);
    }
    keepBest(placements, rules);
}

// Behind which fixed one all others got a place tells where the end is
UINT32 PassingSearch::missingAtEnd()
{
    for (size_t i = fixed.size() + 1; i > 0; i--) {
        const Placements & placements = placementsOf(movable.size(), i - 1);
        if (placements.empty())
            continue;
        const UINT32 end = i - 1 < fixed.size() ? offsetOf(fixed, i - 1) : rules.end;
        return missingBytes(placements, end, rules);
    }
    return 0;
}

void PassingSearch::find(Layout & layout)
{
    if ((UINT64)movable.size() * fixed.size() > MOST_PAIRS_TO_PASS)
        return;
    found.resize((movable.size() + 1) * (fixed.size() + 1));
    const Placement start = { rules.start, rules.start, 0, 0, false };
    placementsOf(0, 0).push_back(start);
    for (size_t i = 0; i <= movable.size(); i++) {
        for (size_t j = 0; j <= fixed.size(); j++) {
            if (i > 0 || j > 0)
                place(i, j);
        }
    }

    size_t movableCount = movable.size();
    size_t fixedCount = fixed.size();
    size_t best = bestWithin(placementsOf(movableCount, fixedCount), rules.end);
    if (best == SIZE_MAX) {
        layout.missingAtEnd = missingAtEnd();
        return;
    }
    layout.missing = 0;
    layout.blockedBy = items.size();
    layout.offsets.resize(items.size());
    while (movableCount > 0 || fixedCount > 0) {
        const Placement placement = placementsOf(movableCount, fixedCount)[best];
        if (placement.isFixed)
            fixedCount--;
        else
            movableCount--;
        const size_t number = placement.isFixed ? fixed[fixedCount] : movable[movableCount];
        layout.offsets[number] = (UINT32)placement.offset;
        best = placement.previous;
    }
}

Layout placeItemsPastFixed(const std::vector<LayoutItem> & items, const LayoutRules & rules,
                           const Barriers & barriers)
{
    Layout layout = placeItems(items, rules);
    if (layout.missing > 0)
        PassingSearch(items, rules, barriers).find(layout);
    return layout;
}
