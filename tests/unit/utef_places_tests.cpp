/* utef_places_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of finding items by the places they lie at.
 */

#include <string>
#include <vector>

#include "../../common/records.h"
#include "../../common/types.h"
#include "../../common/utef/places.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("UTEF places");

static const size_t driverSize = 0x100;

static std::string packedImage()
{
    return volumeOf(packedVolume('V', { fileWith('A', driverSize), fileWith('B', driverSize) }),
                    fileWith('C', driverSize));
}

static std::vector<UModelIndex> itemsBelow(const TreeModel & model, const UModelIndex & parent)
{
    std::vector<UModelIndex> items;
    for (int row = 0; row < model.rowCount(parent); row++) {
        items.push_back(model.index(row, 0, parent));
        const std::vector<UModelIndex> below = itemsBelow(model, items.back());
        items.insert(items.end(), below.begin(), below.end());
    }
    return items;
}

TEST_CASE("every item is found at its place")
{
    const Parsed parsed(packedImage());
    const std::vector<UModelIndex> items = itemsBelow(parsed.model, UModelIndex());
    CHECK(items.size() > 10);
    for (const UModelIndex & item : items) {
        const ItemPointer pointer = pointerTo(parsed.model, item);
        CHECK(itemAtPlace(parsed.model, pointer) == item);
        // Its range is one of the image, or of the data unpacked last
        UByteArray data = parsed.bytes;
        for (UModelIndex above = item.parent(); above.isValid(); above = above.parent()) {
            if (parsed.model.hasEmptyUncompressedData(above))
                continue;
            data = parsed.model.uncompressedData(above);
            break;
        }
        const PlaceRange range = pointer.place.back();
        CAPTURE(str(parsed.model.name(item)));
        CHECK(data.mid((int)range.at, (int)range.size) == parsed.model.full(item));
    }
}

TEST_CASE("the place of an unpacked item begins with the item it was packed in")
{
    const Parsed parsed(packedImage());
    const UModelIndex packed = parsed.model.index(0, 0, parsed.file('V'));
    const ItemPlace place = placeOf(parsed.model, parsed.file('B'));
    REQUIRE(place.size() == 2);
    const std::vector<PlaceRange> ofPacked = placeOf(parsed.model, packed);
    REQUIRE(ofPacked.size() == 1);
    CHECK(place[0] == ofPacked[0]);
    CHECK(place[0].at == parsed.model.base(packed));
    CHECK(place[0].size == parsed.model.fullSize(packed));
    CHECK(place[1].size == parsed.model.fullSize(parsed.file('B')));
    // The first item in unpacked data begins where the data does
    CHECK(placeOf(parsed.model, parsed.model.index(0, 0, packed)).back().at == 0);
    CHECK(placeOf(parsed.model, UModelIndex()).empty());
}

TEST_CASE("an item is only found with its type and GUID")
{
    const Parsed parsed(packedImage());
    ItemPointer pointer = pointerTo(parsed.model, parsed.file('A'));
    CHECK(pointer.hasGuid);
    pointer.guid.Data1 = pointer.guid.Data1 + 1;
    CHECK_FALSE(itemAtPlace(parsed.model, pointer).isValid());
    pointer.hasGuid = false;
    CHECK(itemAtPlace(parsed.model, pointer) == parsed.file('A'));
    pointer.type = Types::Section;
    CHECK_FALSE(itemAtPlace(parsed.model, pointer).isValid());
    pointer.type = Types::File;
    pointer.place.back().size -= 1;
    CHECK_FALSE(itemAtPlace(parsed.model, pointer).isValid());
    CHECK_FALSE(itemAtPlace(parsed.model, ItemPointer()).isValid());
}

TEST_CASE("an item without a GUID isn't found with one")
{
    const Parsed parsed(packedImage());
    ItemPointer pointer = pointerTo(parsed.model, parsed.raw('C'));
    CHECK_FALSE(pointer.hasGuid);
    CHECK(itemAtPlace(parsed.model, pointer) == parsed.raw('C'));
    pointer.hasGuid = true;
    CHECK_FALSE(itemAtPlace(parsed.model, pointer).isValid());
}

TEST_CASE("the smallest item around some bytes is found, as far as the tree goes")
{
    const Parsed parsed(packedImage());
    const UModelIndex packed = parsed.model.index(0, 0, parsed.file('V'));
    ItemPlace place = placeOf(parsed.model, parsed.raw('B'));
    place.back().at += 8;
    place.back().size = 4;
    CHECK(itemAround(parsed.model, place) == parsed.raw('B'));

    // Data that this program doesn't unpack
    place = placeOf(parsed.model, parsed.raw('B'));
    place.push_back({ 0, 4 });
    CHECK(itemAround(parsed.model, place) == parsed.raw('B'));

    // Another range than that of the packed item: what follows lies in no data that is known here
    place = placeOf(parsed.model, parsed.raw('B'));
    place[0].size--;
    CHECK(itemAround(parsed.model, place) == packed);

    place = { { (UINT64)parsed.bytes.size(), 1 } };
    CHECK_FALSE(itemAround(parsed.model, place).isValid());
    CHECK_FALSE(itemAround(parsed.model, ItemPlace()).isValid());
}

TEST_CASE("items in joined data lie at places in the whole of it")
{
    TreeModel model;
    const UByteArray first(0x40, 'a');
    const UByteArray rest(0x20, 'b');
    const UModelIndex root = model.addItem(0, Types::Image, Subtypes::IntelImage, UString("image"), UString(),
                                           UString(), UByteArray(), first + rest, UByteArray());
    const UModelIndex partition =
        model.addItem(0, Types::CpdPartition, Subtypes::CodeCpdPartition, UString("code"), UString(), UString(),
                      UByteArray(), first, UByteArray(), root);
    model.setUncompressedData(partition, first + rest);
    SPLIT_ITEM_RECORD splitRecord = { };
    splitRecord.firstSize = (UINT32)first.size();
    splitRecord.restBase = (UINT32)first.size();
    CHECK(model.addRecord(partition, splitRecord));
    const UModelIndex across =
        model.addItem(0x30, Types::CpdPartition, Subtypes::MetadataCpdPartition, UString("across"), UString(),
                      UString(), UByteArray(), (first + rest).mid(0x30, 0x20), UByteArray(), partition);

    const ItemPlace place = placeOf(model, across);
    REQUIRE(place.size() == 2);
    CHECK(place[0] == PlaceRange { 0, 0x40 });
    CHECK(place[1] == PlaceRange { 0x30, 0x20 });
    CHECK(itemAtPlace(model, pointerTo(model, across)) == across);
    CHECK(itemAtPlace(model, pointerTo(model, partition)) == partition);
}

TEST_SUITE_END();

} // namespace
