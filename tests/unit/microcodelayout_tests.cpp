/* microcodelayout_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the places that microcode updates get when one of them has another size.
 */

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/itemplaces.h"
#include "../../common/microcodelayout.h"
#include "../../common/types.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("microcode layout");

static const UINT32 UPDATE_SIZE = 0x400;

// Other bytes for an update, which is given by its number
struct NewSize {
    size_t update;
    UINT32 size;
};

// What an update is replaced by
static std::string otherUpdate(const NewSize & change)
{
    return std::string(change.size, (char)('A' + change.update));
}

// The items around the updates of an image, some of which get another size, and the places they all get
struct LaidOut {
    Parsed image;
    UModelIndex holder;
    std::vector<VolumePart> parts;
    std::vector<size_t> updates; // Their numbers among the parts
    MicrocodeLayout layout;

    LaidOut(const std::string & bytes, const std::vector<NewSize> & changes, const UINT32 growth = 0)
        : image(bytes),
          holder(image.model.parent(firstItem(image.model, Types::IntelMicrocode)))
    {
        const std::vector<UModelIndex> items = childrenOf(image.model, holder);
        for (size_t i = 0; i < items.size(); i++) {
            const VolumePart part = { items[i], image.model.full(items[i]), 0, UModelIndex() };
            parts.push_back(part);
            if (image.model.type(items[i]) == Types::IntelMicrocode)
                updates.push_back(i);
        }
        for (size_t i = 0; i < changes.size(); i++)
            parts[updates[changes[i].update]].bytes = toBytes(otherUpdate(changes[i]));
        ItemPlaces places(&image.model);
        layout = layOutMicrocode(&image.model, places, holder, parts, image.model.bodySize(holder) + growth);
    }

    UINT32 oldPlace(const size_t update) const
    {
        return image.model.offset(parts[updates[update]].index) - image.model.headerSize(holder);
    }
};

// Checks that the updates are at the places given, and that nothing but the other items and the fill is around
// them
static void checkPlaced(const LaidOut & result, const std::vector<UINT32> & places, const char fill)
{
    const TreeModel & model = result.image.model;
    REQUIRE(result.updates.size() == places.size());
    REQUIRE(result.layout.missing == 0);
    REQUIRE(!result.layout.body.isEmpty());
    std::string expected((size_t)result.layout.body.size(), fill);
    size_t moved = 0;
    for (size_t i = 0; i < places.size(); i++) {
        const std::string bytes = textOf(result.parts[result.updates[i]].bytes);
        expected.replace(places[i], bytes.size(), bytes);
        if (places[i] == result.oldPlace(i))
            continue;
        REQUIRE(moved < result.layout.moved.size());
        const UINT32 headerSize = model.headerSize(result.holder);
        CHECK(result.layout.moved[moved].part == result.updates[i]);
        CHECK(result.layout.moved[moved].from == headerSize + result.oldPlace(i));
        CHECK(result.layout.moved[moved].to == headerSize + places[i]);
        moved++;
    }
    const UModelIndex table = firstItem(model, Types::AmiMicrocodeTable);
    const bool isLarger = (UINT32)result.layout.body.size() != model.bodySize(result.holder);
    if (table.isValid() && isLarger) {
        REQUIRE(moved < result.layout.moved.size());
        CHECK(result.layout.moved[moved].part == result.parts.size() - 1);
        moved++;
    }
    CHECK(result.layout.moved.size() == moved);
    if (table.isValid()) {
        const std::string bytes = textOf(model.full(table));
        expected.replace(expected.size() - bytes.size(), bytes.size(), bytes);
    }
    CHECK(textOf(result.layout.body) == expected);
}

static std::vector<std::string> threeUpdates()
{
    std::vector<std::string> updates;
    updates.push_back(microcodeFor(0x906EA, UPDATE_SIZE));
    updates.push_back(microcodeFor(0x906EB, UPDATE_SIZE));
    updates.push_back(microcodeFor(0x906EC, UPDATE_SIZE));
    return updates;
}

static std::string threeUpdatesWith(const UINT32 room, const bool hasTable)
{
    return microcodeImage(threeUpdates(), room, hasTable, { 0, 0x400, 0x800 });
}

TEST_CASE("Updates behind a larger one move as far as they have to")
{
    const struct {
        const char* name;
        std::vector<NewSize> changes;
        std::vector<UINT32> places;
    } cases[] = {
        { "the next ones follow", { { 0, 0x800 } }, { 0, 0x800, 0xC00 } },
        { "they keep their alignment", { { 0, 0x600 } }, { 0, 0x800, 0xC00 } },
        { "a smaller one leaves its room", { { 0, 0x200 } }, { 0, 0x400, 0x800 } },
        { "the last one has nothing behind it", { { 2, 0xC00 } }, { 0, 0x400, 0x800 } },
        { "a larger and a smaller one", { { 0, 0x800 }, { 2, 0x200 } }, { 0, 0x800, 0xC00 } },
        { "two larger ones", { { 0, 0x800 }, { 1, 0x800 } }, { 0, 0x800, 0x1000 } },
        { "one of the same size moves too", { { 0, 0x800 }, { 1, 0x400 } }, { 0, 0x800, 0xC00 } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        for (int hasTable = 0; hasTable < 2; hasTable++) {
            CAPTURE(hasTable);
            checkPlaced(LaidOut(threeUpdatesWith(0x800, hasTable != 0), cases[i].changes), cases[i].places,
                        '\xFF');
        }
    }
}

TEST_CASE("Room between two updates is used before the next one moves")
{
    std::vector<std::string> parts = threeUpdates();
    parts.insert(parts.begin() + 1, std::string(0x400, '\xFF'));
    const std::string image = microcodeImage(parts, 0x400, false, { 0, 0x800, 0xC00 });
    checkPlaced(LaidOut(image, { { 0, 0x800 } }), { 0, 0x800, 0xC00 }, '\xFF');
    checkPlaced(LaidOut(image, { { 0, 0xC00 } }), { 0, 0xC00, 0x1000 }, '\xFF');
}

TEST_CASE("Room is filled with the bytes it had")
{
    std::vector<std::string> parts = threeUpdates();
    parts.push_back(std::string(0x400, '\0'));
    const std::string image = microcodeImage(parts, 0, false, { 0, 0x400, 0x800 });
    checkPlaced(LaidOut(image, { { 0, 0x200 } }), { 0, 0x400, 0x800 }, '\0');
    checkPlaced(LaidOut(image, { { 0, 0x600 } }), { 0, 0x800, 0xC00 }, '\0');

    // Each room is filled with its own, and what was behind an update with those of the next one
    std::vector<std::string> mixed = threeUpdates();
    mixed.insert(mixed.begin() + 1, std::string(0x400, '\0'));
    const std::string twoRooms = microcodeImage(mixed, 0x400, false, { 0, 0x800, 0xC00 });
    const LaidOut smaller(twoRooms, { { 0, 0x200 }, { 2, 0x200 } });
    CHECK(textOf(smaller.layout.body)
          == std::string(0x200, 'A')
              + std::string(0x600, '\0')
              + mixed[2]
              + std::string(0x200, 'C')
              + std::string(0x600, '\xFF'));
}

TEST_CASE("The empty bytes in front of data that the parser doesn't know are room, and the data stays")
{
    const std::string updates[] = { microcodeFor(0x906EA, 0x400), microcodeFor(0x906EB, 0x400) };
    const std::string data(0x200, '\xAA');
    const std::string image =
        microcodeImage({ updates[0], updates[1], std::string(0x800, '\xFF') + data }, 0x200, false, { 0, 0x400 });
    const struct {
        UINT32 size;
        UINT32 missing;
    } cases[] = {
        { 0x800, 0 },
        { 0xC00, 0 }, // No empty byte is left then
        { 0x1000, 0x400 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const NewSize change = { 0, cases[i].size };
        const LaidOut result(image, { change });
        CHECK(result.layout.missing == cases[i].missing);
        const UModelIndex padding = result.parts.back().index;
        if (cases[i].missing != 0) {
            CHECK(result.layout.blockedBy == padding);
            continue;
        }
        const std::string room(0x1000 - 0x400 - cases[i].size, '\xFF');
        const std::string behind(0x200, '\xFF');
        CHECK(textOf(result.layout.body) == otherUpdate(change) + updates[1] + room + data + behind);
        CHECK(result.layout.moved.size() == 1);
    }
}

TEST_CASE("Room in front of unknown data ends at the first byte that something points at")
{
    const std::string update = microcodeFor(0x906EA, 0x400);
    const struct {
        UINT32 pointer;
        UINT32 size;
        UINT32 missing;
    } cases[] = {
        { 0xC00, 0xC00, 0 },                           // To the data
        { 0xC00, 0x1000, 0x400 }, { 0xD00, 0xC00, 0 }, // Into them
        { 0x800, 0x800, 0 },                           // To an empty place
        { 0x800, 0xC00, 0x400 },  { 0x400, 0x800, 0x400 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string image = imageWithPointer(update, cases[i].pointer);
        const LaidOut result(image, { { 0, cases[i].size } });
        CHECK(result.layout.missing == cases[i].missing);
        const bool isMissing = result.layout.body.isEmpty();
        CHECK(isMissing == (cases[i].missing != 0));
        if (!isMissing)
            CHECK(textOf(result.layout.body).substr(cases[i].size) == image.substr(cases[i].size));
    }
}

TEST_CASE("Something that points into an empty place ends the room there too")
{
    const std::string update = microcodeFor(0x906EA, 0x400);
    const std::string image = imageWithPointer(update, 0x800, false);
    CHECK(LaidOut(image, { { 0, 0x800 } }).layout.missing == 0);
    const LaidOut result(image, { { 0, 0xC00 } });
    CHECK(result.layout.missing == 0x400);
    REQUIRE(result.image.model.subtype(result.layout.blockedBy) == Subtypes::OnePadding);
}

TEST_CASE("A padding is no room when it is to be kept, or has to stay for more than the data in it")
{
    Parsed image(imageWithPointer(microcodeFor(0x906EA, 0x400), 0x800));
    const UModelIndex padding = image.model.findByBase(0x400);
    REQUIRE(image.model.type(padding) == Types::Padding);
    REQUIRE(image.model.recordCount(padding) == 1); // The pin for the data in it
    ItemPlaces places(&image.model);
    CHECK(places.roomForMicrocode(padding) == 0x400);
    places.keep(std::vector<UModelIndex>(1, padding));
    CHECK(places.roomForMicrocode(padding) == 0);

    PIN_RECORD pinRecord = { };
    pinRecord.reason = PinReasons::NotUnderstood;
    pinRecord.detail = NotUnderstoodCauses::UnknownPointer;
    REQUIRE(image.model.addRecord(padding, pinRecord));
    ItemPlaces others(&image.model);
    CHECK(others.roomForMicrocode(padding) == 0);
}

TEST_CASE("Zeros in front of unknown data are no room where the flash is empty with FFh")
{
    const std::string update = microcodeFor(0x906EA, 0x400);
    const std::string data = std::string(0x800, '\0') + std::string(0x200, '\xAA');
    const LaidOut result(microcodeImage({ update, data }, 0x200, false, { 0 }), { { 0, 0x800 } });
    CHECK(result.layout.missing == 0x400);
}

namespace Edits {
enum Edit : UINT8 { InsertBefore, InsertBehind, Remove };
}

// An update that comes next to one of an image, or goes
struct NewCount {
    size_t update;
    UINT8 edit;
    UINT32 size;
};

struct PlacedBytes {
    UINT32 place;
    std::string bytes;
};

// The items around the updates of an image, with some more or fewer updates
struct Edited {
    Parsed image;
    UModelIndex holder;
    std::vector<VolumePart> parts;
    MicrocodeLayout layout;

    Edited(const std::string & bytes, const std::vector<NewCount> & edits, const UINT32 growth = 0)
        : image(bytes),
          holder(image.model.parent(firstItem(image.model, Types::IntelMicrocode)))
    {
        const std::vector<UModelIndex> items = childrenOf(image.model, holder);
        size_t update = 0;
        for (size_t i = 0; i < items.size(); i++) {
            VolumePart part = { items[i], image.model.full(items[i]), 0, UModelIndex() };
            const bool isUpdate = image.model.type(items[i]) == Types::IntelMicrocode;
            for (size_t k = 0; k < edits.size() && isUpdate; k++) {
                if (edits[k].update == update && edits[k].edit == Edits::Remove)
                    part.bytes = UByteArray();
            }
            if (isUpdate)
                addNew(items[i], update, Edits::InsertBefore, edits);
            parts.push_back(part);
            if (isUpdate)
                addNew(items[i], update, Edits::InsertBehind, edits);
            update += isUpdate ? 1 : 0;
        }
        ItemPlaces places(&image.model);
        layout = layOutMicrocode(&image.model, places, holder, parts, image.model.bodySize(holder) + growth);
    }

    void addNew(const UModelIndex & neighbour, const size_t update, const UINT8 edit,
                const std::vector<NewCount> & edits)
    {
        for (size_t i = 0; i < edits.size(); i++) {
            if (edits[i].update != update || edits[i].edit != edit)
                continue;
            const VolumePart part = { UModelIndex(), toBytes(std::string(edits[i].size, 'N')), i, neighbour };
            parts.push_back(part);
        }
    }

    // The body has to hold these bytes at their places, and empty ones everywhere else
    void check(const std::vector<PlacedBytes> & wanted, const std::vector<UINT32> & newPlaces) const
    {
        REQUIRE(layout.missing == 0);
        std::string expected((size_t)layout.body.size(), '\xFF');
        REQUIRE(!expected.empty());
        for (size_t i = 0; i < wanted.size(); i++)
            expected.replace(wanted[i].place, wanted[i].bytes.size(), wanted[i].bytes);
        CHECK(textOf(layout.body) == expected);
        REQUIRE(layout.added.size() == newPlaces.size());
        for (size_t i = 0; i < newPlaces.size(); i++) {
            CHECK_FALSE(parts[layout.added[i].part].index.isValid());
            CHECK(layout.added[i].place == image.model.headerSize(holder) + newPlaces[i]);
        }
    }
};

TEST_CASE("A new update gets the place next to its neighbour, and those behind it move")
{
    const std::vector<std::string> old = threeUpdates();
    const std::string added(UPDATE_SIZE, 'N');
    const std::string larger(0x800, 'N');
    const std::string image = threeUpdatesWith(0x1000, false);
    Edited(image, { { 0, Edits::InsertBehind, UPDATE_SIZE } })
        .check({ { 0, old[0] }, { 0x400, added }, { 0x800, old[1] }, { 0xC00, old[2] } }, { 0x400 });
    Edited(image, { { 0, Edits::InsertBefore, UPDATE_SIZE } })
        .check({ { 0, added }, { 0x400, old[0] }, { 0x800, old[1] }, { 0xC00, old[2] } }, { 0 });
    Edited(image, { { 1, Edits::InsertBefore, 0x800 } })
        .check({ { 0, old[0] }, { 0x400, larger }, { 0xC00, old[1] }, { 0x1000, old[2] } }, { 0x400 });
    const Edited last(image, { { 2, Edits::InsertBehind, 0x800 } });
    last.check({ { 0, old[0] }, { 0x400, old[1] }, { 0x800, old[2] }, { 0xC00, larger } }, { 0xC00 });
    CHECK(last.layout.moved.empty());
    Edited(image, { { 0, Edits::InsertBehind, UPDATE_SIZE }, { 2, Edits::InsertBehind, UPDATE_SIZE } })
        .check({ { 0, old[0] }, { 0x400, added }, { 0x800, old[1] }, { 0xC00, old[2] }, { 0x1000, added } },
               { 0x400, 0x1000 });
}

TEST_CASE("The updates behind one that goes move up as far as they follow each other")
{
    const std::vector<std::string> old = threeUpdates();
    const std::string image = threeUpdatesWith(0x800, false);
    const Edited first(image, { { 0, Edits::Remove, 0 } });
    first.check({ { 0, old[1] }, { 0x400, old[2] } }, { });
    CHECK(first.layout.moved.size() == 2);
    Edited(image, { { 1, Edits::Remove, 0 } }).check({ { 0, old[0] }, { 0x400, old[2] } }, { });
    const Edited last(image, { { 2, Edits::Remove, 0 } });
    last.check({ { 0, old[0] }, { 0x400, old[1] } }, { });
    CHECK(last.layout.moved.empty());
    Edited(image, { { 0, Edits::Remove, 0 }, { 1, Edits::Remove, 0 } }).check({ { 0, old[2] } }, { });

    // Behind room, an update keeps its place, and so does one that no FIT leads to
    std::vector<std::string> parts = old;
    parts.insert(parts.begin() + 2, std::string(0x400, '\xFF'));
    Edited(microcodeImage(parts, 0x400, false, { 0, 0x400, 0xC00 }), { { 0, Edits::Remove, 0 } })
        .check({ { 0, old[1] }, { 0xC00, old[2] } }, { });
    Edited(microcodeImage(old, 0x400, false, { 0, 0x400 }), { { 0, Edits::Remove, 0 } })
        .check({ { 0, old[1] }, { 0x800, old[2] } }, { });
}

TEST_CASE("One update goes and another one comes in the same build")
{
    const std::vector<std::string> old = threeUpdates();
    const std::string larger(0x800, 'N');
    const std::string image = threeUpdatesWith(0x800, false);
    Edited(image, { { 0, Edits::Remove, 0 }, { 0, Edits::InsertBehind, 0x800 } })
        .check({ { 0, larger }, { 0x800, old[1] }, { 0xC00, old[2] } }, { 0 });
    Edited(image, { { 0, Edits::Remove, 0 }, { 2, Edits::InsertBehind, 0x800 } })
        .check({ { 0, old[1] }, { 0x400, old[2] }, { 0x800, larger } }, { 0x800 });
}

TEST_CASE("A new update is aligned as the others are, or follows them as they follow each other")
{
    const std::string added(UPDATE_SIZE, 'N');
    const std::vector<std::string> old = threeUpdates();
    // A single one says nothing on its alignment, whatever its address is
    Edited(microcodeImage(std::vector<std::string>(1, old[0]), 0x1000, false, { 0 }),
           { { 0, Edits::InsertBehind, UPDATE_SIZE } })
        .check({ { 0, old[0] }, { 0x400, added } }, { 0x400 });
    // Slots of 800h bytes
    std::vector<std::string> padded;
    padded.push_back(old[0] + std::string(0x400, '\xFF'));
    padded.push_back(old[1] + std::string(0x400, '\xFF'));
    Edited(microcodeImage(padded, 0x1000, false, { 0, 0x800 }), { { 1, Edits::InsertBehind, UPDATE_SIZE } })
        .check({ { 0, old[0] }, { 0x800, old[1] }, { 0x1000, added } }, { 0x1000 });
}

TEST_CASE("A new update goes to an empty place that an entry of a FIT leads to, if it is large enough")
{
    const std::vector<std::string> old = threeUpdates();
    const std::string added(UPDATE_SIZE, 'N');
    const std::string larger(0x800, 'N');
    // The places at C00h and 1000h, where the last one goes on to the end at 1C00h
    const std::string image = microcodeImage(old, 0x1000, false, { 0, 0x400, 0x800, 0xC00, 0x1000 });
    const Edited small(image, { { 0, Edits::InsertBehind, UPDATE_SIZE } });
    small.check({ { 0, old[0] }, { 0x400, old[1] }, { 0x800, old[2] }, { 0xC00, added } }, { 0xC00 });
    CHECK(small.layout.moved.empty());
    Edited(image, { { 0, Edits::InsertBefore, 0x800 } })
        .check({ { 0, old[0] }, { 0x400, old[1] }, { 0x800, old[2] }, { 0x1000, larger } }, { 0x1000 });
    Edited(image, { { 0, Edits::InsertBehind, UPDATE_SIZE }, { 0, Edits::InsertBehind, 0x800 } })
        .check({ { 0, old[0] }, { 0x400, old[1] }, { 0x800, old[2] }, { 0xC00, added }, { 0x1000, larger } },
               { 0xC00, 0x1000 });
    // Two entries that lead to the same place are one place
    Edited(microcodeImage(old, 0x800, false, { 0, 0x400, 0x800, 0x1000, 0x1000 }),
           { { 1, Edits::InsertBehind, UPDATE_SIZE } })
        .check({ { 0, old[0] }, { 0x400, old[1] }, { 0x800, old[2] }, { 0x1000, added } }, { 0x1000 });
    // Too large for any of them, and next to the others the first one is in the way
    const Edited tooLarge(image, { { 2, Edits::InsertBehind, 0x1000 } });
    CHECK(tooLarge.layout.missing == 0x1000);
    CHECK(tooLarge.image.model.type(tooLarge.layout.blockedBy) == Types::IntelFitEntry);
}

TEST_CASE("A new update that doesn't fit tells how much is missing")
{
    const Edited atEnd(threeUpdatesWith(0x400, false), { { 0, Edits::InsertBehind, 0x800 } });
    CHECK(atEnd.layout.body.isEmpty());
    CHECK(atEnd.layout.missing == 0x400);
    CHECK_FALSE(atEnd.layout.blockedBy.isValid());
    Edited(threeUpdatesWith(0x400, false), { { 2, Edits::InsertBehind, 0x800 } }, 0x400)
        .check({ { 0, threeUpdates()[0] },
                 { 0x400, threeUpdates()[1] },
                 { 0x800, threeUpdates()[2] },
                 { 0xC00, std::string(0x800, 'N') } },
               { 0xC00 });
    // Nothing leads to the second one, so it can't make room
    const Edited blocked(microcodeImage(threeUpdates(), 0x800, false, { 0 }),
                         { { 0, Edits::InsertBehind, UPDATE_SIZE } });
    CHECK(blocked.layout.missing == 0x400);
    CHECK(blocked.layout.isUpdateInTheWay);
}

TEST_CASE("What is missing is told with what is in the way")
{
    SUBCASE("The end of the file")
    {
        const LaidOut result(threeUpdatesWith(0x800, false), { { 0, 0x1400 } });
        CHECK(result.layout.body.isEmpty());
        CHECK(result.layout.missing == 0x800);
        CHECK_FALSE(result.layout.blockedBy.isValid());
        CHECK_FALSE(result.layout.isUpdateInTheWay);
    }
    SUBCASE("AMI's table goes with the end of the file")
    {
        const LaidOut result(threeUpdatesWith(0x800, true), { { 0, 0x1400 } });
        CHECK(result.layout.missing == 0x800);
        CHECK_FALSE(result.layout.blockedBy.isValid());
        const LaidOut larger(threeUpdatesWith(0x800, true), { { 0, 0x1400 } }, 0x800);
        checkPlaced(larger, { 0, 0x1400, 0x1800 }, '\xFF');
    }
    SUBCASE("An update that nothing leads to")
    {
        const std::string image = microcodeImage(threeUpdates(), 0x800, false, { 0, 0x400 });
        const LaidOut result(image, { { 0, 0x800 } });
        CHECK(result.layout.body.isEmpty());
        CHECK(result.layout.missing == 0x400);
        CHECK(result.layout.blockedBy == result.parts[2].index);
        CHECK(result.layout.isUpdateInTheWay);
        // It can be replaced itself, and be in front of others
        checkPlaced(LaidOut(image, { { 2, 0xC00 } }), { 0, 0x400, 0x800 }, '\xFF');
        const std::string second = microcodeImage(threeUpdates(), 0x800, false, { 0, 0x800 });
        checkPlaced(LaidOut(second, { { 1, 0x800 } }), { 0, 0x400, 0xC00 }, '\xFF');
    }
    SUBCASE("The empty place that an entry of the FIT leads to")
    {
        const std::string image = microcodeImage(threeUpdates(), 0x800, false, { 0, 0x400, 0x800, 0x1000 });
        const LaidOut result(image, { { 0, 0x1000 } });
        CHECK(result.layout.missing == 0x800);
        CHECK(result.layout.blockedBy == fitEntry(result.image.model, 4));
        CHECK_FALSE(result.layout.isUpdateInTheWay);
        checkPlaced(LaidOut(image, { { 0, 0x800 } }), { 0, 0x800, 0xC00 }, '\xFF');
    }
    SUBCASE("Such a place behind the file is in the way of its growth")
    {
        const std::string image = microcodeImage(threeUpdates(), 0, false, { 0, 0x400, 0x800, 0x1000 });
        const LaidOut result(image, { { 0, 0xC00 } }, 0x800);
        CHECK(result.layout.missing == 0x400);
        CHECK(result.layout.blockedBy == fitEntry(result.image.model, 4));
        checkPlaced(LaidOut(image, { { 0, 0x800 } }, 0x400), { 0, 0x800, 0xC00 }, '\xFF');
    }
    SUBCASE("Data that isn't known")
    {
        std::vector<std::string> parts = threeUpdates();
        parts.push_back(std::string(0x100, '\xFF') + std::string(0x100, 'x'));
        const std::string image = microcodeImage(parts, 0x800, false, { 0, 0x400, 0x800 });
        const LaidOut result(image, { { 0, 0x800 } });
        CHECK(result.layout.body.isEmpty());
        CHECK(result.image.model.type(result.layout.blockedBy) == Types::Padding);
        CHECK_FALSE(result.layout.isUpdateInTheWay);
    }
}

TEST_CASE("Updates in a file of AMI's keep to the alignment that its table states")
{
    std::vector<std::string> parts;
    parts.push_back(microcodeFor(0x906EA, 0x1800));
    parts.push_back(microcodeFor(0x906EB, 0x400));
    std::string image = microcodeImage(parts, 0x3000, true, { 0, 0x1800 });
    checkPlaced(LaidOut(image, { { 0, 0x1A00 } }), { 0, 0x2000 }, '\xFF');
    put(image, image.find("MPDT") + 8, 0x1800, 4);
    checkPlaced(LaidOut(image, { { 0, 0x1A00 } }), { 0, 0x3000 }, '\xFF');

    // One that the updates don't keep to says nothing about them
    put(image, image.find("MPDT") + 8, 0x1000, 4);
    checkPlaced(LaidOut(image, { { 0, 0x1A00 } }), { 0, 0x2000 }, '\xFF');
}

TEST_CASE("Updates directly in the image have the room up to the next item")
{
    const std::string updates = threeUpdates()[0] + threeUpdates()[1];
    const std::vector<std::pair<UINT64, UINT8>> entries = {
        { topAddress(0x20000, 0), (UINT8)INTEL_FIT_TYPE_MICROCODE },
        { topAddress(0x20000, 0x400), (UINT8)INTEL_FIT_TYPE_MICROCODE }
    };
    std::string image = updates + std::string(0x800, '\xFF') + fitTable(entries);
    image += std::string(0x10000 - image.size(), '\xFF');
    image += topVolume(std::vector<std::string>(), topAddress(0x20000, 0x1000));
    const LaidOut larger(image, { { 0, 0xC00 } });
    CHECK(larger.image.model.type(larger.holder) == Types::Image);
    REQUIRE(larger.layout.missing == 0);
    REQUIRE(larger.layout.moved.size() == 1);
    CHECK(larger.layout.moved[0].to == 0xC00);
    CHECK(textOf(larger.layout.body.mid(0xC00, 0x400)) == threeUpdates()[1]);
    CHECK(textOf(larger.layout.body.mid(0x1000)) == image.substr(0x1000));

    const LaidOut tooLarge(image, { { 0, 0x1000 } });
    CHECK(tooLarge.layout.missing == 0x400);
    CHECK(tooLarge.image.model.type(tooLarge.layout.blockedBy) == Types::IntelFit);
}

TEST_CASE("Updates have places of their own in files, regions and volumes, but not where a format numbers them")
{
    const struct {
        UINT8 type;
        UINT8 subtype;
        bool isHolder;
    } cases[] = {
        { Types::File, EFI_FV_FILETYPE_RAW, true },
        { Types::File, EFI_FV_FILETYPE_FREEFORM, false },
        { Types::Section, EFI_SECTION_RAW, true },
        { Types::Section, EFI_SECTION_PE32, false },
        { Types::Padding, Subtypes::DataPadding, true },
        { Types::Region, Subtypes::BiosRegion, true },
        { Types::Image, Subtypes::UefiImage, true },
        { Types::Image, Subtypes::IntelImage, false },
        { Types::Volume, Subtypes::NvramVolume, true },
        { Types::Volume, Subtypes::AppleMicrocodeVolume, false },
        { Types::CbfsFile, 0, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        const UByteArray update = toBytes(microcodeFor(0x906EA, UPDATE_SIZE));
        const UModelIndex holder = model.addItem(0, cases[i].type, cases[i].subtype, UString("holder"), UString(),
                                                 UString(), UByteArray(), update, UByteArray());
        CHECK_FALSE(holdsMovableMicrocode(&model, holder));
        (void)model.addItem(0, Types::IntelMicrocode, 0, UString("update"), UString(), UString(), UByteArray(),
                            update, UByteArray(), holder);
        CHECK(holdsMovableMicrocode(&model, holder) == cases[i].isHolder);
        model.setCompressed(holder, true);
        CHECK_FALSE(holdsMovableMicrocode(&model, holder));
    }
}

TEST_CASE("An update moves alone only when microcode entries of a FIT are all that leads to it")
{
    const std::string image = microcodeImage(threeUpdates(), 0x800, false, { 0, 0x400 });
    Parsed named(image);
    const UModelIndex file = named.model.parent(firstItem(named.model, Types::IntelMicrocode));
    const UModelIndex second = named.model.index(1, 0, file);
    ItemPlaces places(&named.model);
    CHECK(places.canMoveAlone(named.model.index(0, 0, file)));
    CHECK(places.canMoveAlone(second));
    CHECK_FALSE(places.canMoveAlone(named.model.index(2, 0, file))); // Nothing leads to it
    CHECK_FALSE(places.canMoveAlone(file));
    CHECK(places.stayReason(file).reason == StayReasons::Referenced);

    SUBCASE("It is to be kept")
    {
        places.keep(std::vector<UModelIndex>(1, second));
        CHECK_FALSE(places.canMoveAlone(second));
    }
    SUBCASE("Something else leads to it")
    {
        REFERENCE_RECORD reference = { };
        reference.value = topAddress(0x10000, MICROCODE_FILE_BODY + 0x400);
        reference.width = 4;
        reference.encoding = ReferenceEncodings::PhysicalAddress;
        REQUIRE(named.model.addRecord(file, reference));
        places.clear();
        CHECK_FALSE(places.canMoveAlone(second));
        CHECK(places.canMoveAlone(named.model.index(0, 0, file)));
    }
    SUBCASE("It comes out of packed data")
    {
        named.model.setCompressed(second, true);
        CHECK_FALSE(places.canMoveAlone(second));
    }
    SUBCASE("Another entry leads into it")
    {
        const Parsed other(microcodeImage(threeUpdates(), 0x800, false, { 0, 0x400, 0x440 }));
        ItemPlaces otherPlaces(&other.model);
        CHECK_FALSE(otherPlaces.canMoveAlone(other.model.findByBase(MICROCODE_FILE_BODY + 0x400)));
    }
    SUBCASE("An entry of another type leads to it")
    {
        std::string bytes = image;
        const size_t type = bytes.find("_FIT_   ") + 2 * sizeof(INTEL_FIT_ENTRY) + offsetof(INTEL_FIT_ENTRY, Type);
        REQUIRE(bytes[type] == INTEL_FIT_TYPE_MICROCODE);
        bytes[type] = INTEL_FIT_TYPE_BIOS_STARTUP_MODULE;
        const Parsed other(bytes);
        ItemPlaces otherPlaces(&other.model);
        CHECK(otherPlaces.canMoveAlone(other.model.findByBase(MICROCODE_FILE_BODY)));
        CHECK_FALSE(otherPlaces.canMoveAlone(other.model.findByBase(MICROCODE_FILE_BODY + 0x400)));
    }
    SUBCASE("Only a FIT that nothing points to has it")
    {
        std::string bytes = image;
        put(bytes, bytes.size() - INTEL_FIT_POINTER_OFFSET, 0, 4);
        const Parsed other(bytes);
        ItemPlaces otherPlaces(&other.model);
        CHECK_FALSE(otherPlaces.canMoveAlone(other.model.findByBase(MICROCODE_FILE_BODY)));
    }
}

TEST_SUITE_END();

}
