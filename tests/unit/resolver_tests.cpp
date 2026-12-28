/* resolver_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Hand-built trees with an address mapping, and the items physical addresses resolve to.
 */

#include <string>
#include <vector>

#include "unit_tests.h"
#include "../../common/records.h"
#include "../../common/resolver.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"

namespace {

// An item of a size at an offset in its parent, all of its bytes body
static UModelIndex add(TreeModel & model, const UINT32 offset, const UINT32 size, const UModelIndex & parent)
{
    const UINT8 type = parent.isValid() ? (UINT8)Types::Padding : (UINT8)Types::Image;
    return model.addItem(offset, type, 0, UString("item"), UString(), UString(), UByteArray(),
                         UByteArray((size_t)size, '\0'), UByteArray(), parent);
}

TEST_CASE("An address resolves through the mapping above it")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, 0x10000, UModelIndex());
    const UModelIndex child = add(model, 0x1000, 0x2000, root);
    const UModelIndex grandchild = add(model, 0x20, 0x100, child);
    ReferenceTarget target;
    CHECK_FALSE(resolvePhysicalAddress(&model, grandchild, 0xFFFF1030, target));

    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = 0xFFFF0000;
    REQUIRE(model.addRecord(root, mappingRecord));
    REQUIRE(resolvePhysicalAddress(&model, grandchild, 0xFFFF1030, target));
    CHECK(target.item == grandchild);
    CHECK(target.offset == 0x10);
    REQUIRE(resolvePhysicalAddress(&model, root, 0xFFFF1000, target));
    CHECK(target.item == child);
    CHECK(target.offset == 0);

    // The root's first bytes lie in no item below it, and the address space ends at 4 GB
    CHECK_FALSE(resolvePhysicalAddress(&model, grandchild, 0xFFFF0000, target));
    CHECK_FALSE(resolvePhysicalAddress(&model, grandchild, 0xFFFEFFFF, target));
    CHECK_FALSE(resolvePhysicalAddress(&model, grandchild, 0x100000000ULL, target));

    // Decompressed data has no physical address, so nothing in it resolves one
    const UModelIndex boundary = add(model, 0x200, 0x100, child);
    model.setCompressed(boundary, true);
    model.setUncompressedData(boundary, UByteArray((size_t)0x100, '\0'));
    const UModelIndex decompressed = add(model, 0, 0x10, boundary);
    model.setCompressed(decompressed, true);
    CHECK_FALSE(resolvePhysicalAddress(&model, decompressed, 0xFFFF1030, target));
}

TEST_CASE("A reference resolves by its encoding")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, 0x10000, UModelIndex());
    const UModelIndex child = add(model, 0x1000, 0x2000, root);
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = 0xFFFF0000;
    REQUIRE(model.addRecord(root, mappingRecord));

    REFERENCE_RECORD referenceRecord = { };
    referenceRecord.value = 0xFFFF1004;
    referenceRecord.width = 4;
    referenceRecord.encoding = ReferenceEncodings::PhysicalAddress;
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, child, referenceRecord, target));
    CHECK(target.item == child);
    CHECK(target.offset == 4);

    referenceRecord.encoding = 0;
    CHECK_FALSE(resolveReference(&model, child, referenceRecord, target));
}

TEST_CASE("An AMD address resolves in the 16 MB below 4 GB and in the window of the flash at FD00000000h")
{
    // A 256 KB AMD image, which the PSP reads at FFFC0000h, with an item at 21000h
    TreeModel model;
    const UModelIndex root =
        model.addItem(0, Types::Image, Subtypes::AmdImage, UString("AMD image"), UString(), UString(),
                      UByteArray(), UByteArray((size_t)0x40000, '\0'), UByteArray(), UModelIndex());
    const UModelIndex child = add(model, 0x21000, 0x1000, root);
    const struct {
        UINT64 address;
        bool found;
    } cases[] = {
        { 0xFFFE1004ULL, true },
        { 0xFD00021004ULL, true },
        { 0xFD00041000ULL, false }, // Past the end of the flash
        { 0x100021004ULL, false },  // Above 4 GB, but outside the window
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        ReferenceTarget target;
        CHECK(resolveAmdPhysicalAddress(&model, child, cases[i].address, target) == cases[i].found);
        if (!cases[i].found)
            continue;
        CHECK(target.item == child);
        CHECK(target.offset == 4);
    }
}

TEST_CASE("In an AMD flash over 16 MB, the 16 MB below 4 GB are its end, and an offset stays as it is")
{
    const UINT32 megabyte = 0x100000;
    // An image of 17 MB or 34 MB has bytes behind a flash of 16 MB or 32 MB
    const struct {
        UINT32 imageSize; // In megabytes
        UINT64 address;
        UINT32 itemBase;
    } cases[] = {
        { 32, 0xFF000000ULL, 0x1000000 }, { 32, 0xFF080004ULL, 0x1080000 },   { 32, 0xFD00080004ULL, 0x80000 },
        { 32, 0x1080004ULL, 0x1080000 },  { 34, 0xFF080004ULL, 0x1080000 },   { 64, 0xFF080004ULL, 0x3080000 },
        { 64, 0x2080004ULL, 0x2080000 },  { 64, 0xFD03080004ULL, 0x3080000 }, { 17, 0xFF080004ULL, 0x80000 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        const UByteArray body((size_t)cases[i].imageSize * megabyte, '\0');
        const UModelIndex root =
            model.addItem(0, Types::Image, Subtypes::AmdImage, UString("AMD image"), UString(), UString(),
                          UByteArray(), body, UByteArray(), UModelIndex());
        UModelIndex wanted;
        for (UINT32 window = 0; window < (UINT32)body.size(); window += 16 * megabyte) {
            const UModelIndex first = add(model, window, 0x1000, root);
            const UModelIndex second = add(model, window + 0x80000, 0x1000, root);
            if (window == cases[i].itemBase)
                wanted = first;
            else if (window + 0x80000 == cases[i].itemBase)
                wanted = second;
        }
        REQUIRE(wanted.isValid());
        ReferenceTarget target;
        REQUIRE(resolveAmdPhysicalAddress(&model, wanted, cases[i].address, target));
        CHECK(target.item == wanted);
        CHECK(target.offset == cases[i].address % 0x1000);
    }
}

TEST_CASE("Jumps and startup pages resolve next to the top of the address space")
{
    // The image ends at 4 GB, and its last item holds the last 100h bytes
    TreeModel model;
    const UModelIndex root = add(model, 0, 0x10000, UModelIndex());
    (void)add(model, 0xE000, 0x1000, root);
    const UModelIndex vtf = add(model, 0xFF00, 0x100, root);
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = 0xFFFF0000;
    REQUIRE(model.addRecord(root, mappingRecord));
    const struct {
        UINT8 encoding;
        UINT8 width;
        UINT64 value;
        UINT32 field;
        bool found;
        UINT32 base; // Of the target
    } cases[] = {
        { ReferenceEncodings::RelativeJump, 2, 0xE80D, 0xF1, true, 0xE800 }, // Back by 17F3h
        { ReferenceEncodings::RelativeJump, 2, 0x0005, 0xF1, true, 0xFFF8 },
        { ReferenceEncodings::RelativeJump, 1, 0xB5, 0xF3, true, 0xFFA9 },
        { ReferenceEncodings::StartupPage, 4, 0xFE, 0xF8, true, 0xE000 },
        { ReferenceEncodings::StartupPage, 4, 0xEF, 0xF8, false, 0 },
        { ReferenceEncodings::StartupPage, 4, 0x1FE, 0xF8, false, 0 },
        { ReferenceEncodings::StartupPage, 4, 0, 0xF8, false, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        REFERENCE_RECORD referenceRecord = { };
        referenceRecord.value = cases[i].value;
        referenceRecord.field = cases[i].field;
        referenceRecord.width = cases[i].width;
        referenceRecord.encoding = cases[i].encoding;
        ReferenceTarget target;
        REQUIRE(resolveReference(&model, vtf, referenceRecord, target) == cases[i].found);
        if (cases[i].found)
            CHECK(model.base(target.item) + target.offset == cases[i].base);
    }
}

TEST_CASE("An offset counts from the start or the end of the list that has it")
{
    TreeModel model;
    const UModelIndex root = add(model, 0x100, 0x10000, UModelIndex());
    const UModelIndex list = add(model, 0x1000, 0x40, root);
    const UModelIndex entry = add(model, 8, 8, list);
    const UModelIndex region = add(model, 0x1040, 0x1000, root);
    const struct {
        UINT8 encoding;
        UINT64 value;
        UModelIndex target; // Not valid if there is none
        UINT32 offset;
    } cases[] = {
        { ReferenceEncodings::ListOffset, 0x40, region, 0 },
        { ReferenceEncodings::ListOffset, 0x50, region, 0x10 },
        { ReferenceEncodings::ListEndOffset, 0, region, 0 },
        { ReferenceEncodings::ListEndOffset, 0x10, region, 0x10 },
        { ReferenceEncodings::ListEndOffset, 0x1000, UModelIndex(), 0 }, // No item there
        { ReferenceEncodings::ListOffset, 0x100000, UModelIndex(), 0 },
        { ReferenceEncodings::ListOffset, 0xFFFFFFFFFFFFFFFFULL, UModelIndex(), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        REFERENCE_RECORD reference = { };
        reference.value = cases[i].value;
        reference.width = 4;
        reference.encoding = cases[i].encoding;
        ReferenceTarget target;
        REQUIRE(resolveReference(&model, entry, reference, target) == cases[i].target.isValid());
        if (!cases[i].target.isValid())
            continue;
        CHECK(target.item == cases[i].target);
        CHECK(target.offset == cases[i].offset);
    }
}

TEST_CASE("A top swap exchanges the two blocks below 4 GB, and nothing else")
{
    const struct {
        UINT64 address;
        UINT64 swapped;
    } cases[] = {
        { 0xFFFF1000, 0xFFFE1000 },         { 0xFFFFFFFF, 0xFFFEFFFF },
        { 0xFFFF0000, 0xFFFE0000 },         { 0xFFFE0000, 0xFFFF0000 },
        { 0xFFFDFFFF, 0xFFFDFFFF },         { 0xFFFD0000, 0xFFFD0000 },
        { 0x100000000ULL, 0x100000000ULL }, { 0, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        CHECK(swappedAddress(cases[i].address, 0x10000) == cases[i].swapped);
        CHECK(swappedAddress(cases[i].swapped, 0x10000) == cases[i].address);
        CHECK(swappedAddress(cases[i].address, 0) == cases[i].address);
    }
}

TEST_CASE("An address for after a top swap leads into the other block, and follows what moves there")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, 0x30000, UModelIndex());
    const UModelIndex below = add(model, 0x1000, 0x1000, root);
    const UModelIndex second = add(model, 0x11000, 0x1000, root);
    const UModelIndex top = add(model, 0x21000, 0x1000, root);
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = 0xFFFD0000;
    REQUIRE(model.addRecord(root, mappingRecord));
    const struct {
        UINT8 encoding;
        UINT64 value;
        UModelIndex target;
        UINT32 distance;
        UINT64 moved;
    } cases[] = {
        { ReferenceEncodings::SwappedPhysicalAddress, 0xFFFF1000, second, 0x400, 0xFFFF1400 },
        { ReferenceEncodings::SwappedPhysicalAddress, 0xFFFE1000, top, 0x400, 0xFFFE1400 },
        { ReferenceEncodings::SwappedPhysicalAddress, 0xFFFD1000, below, 0x400, 0xFFFD1400 },
        // It moves out of the lower block, whose addresses come first after the swap
        { ReferenceEncodings::SwappedPhysicalAddress, 0xFFFD1000, below, 0xF000, 0xFFFF0000 },
        { ReferenceEncodings::SwappedPhysicalAddress, 0xFFFF1000, second, 0U - 0x2000, 0xFFFDF000 },
        { ReferenceEncodings::PhysicalAddress, 0xFFFF1000, top, 0x400, 0xFFFF1400 },
        { ReferenceEncodings::PhysicalAddress, 0xFFFF1000, top, 0U - 0x400, 0xFFFF0C00 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        REFERENCE_RECORD reference = { };
        reference.value = cases[i].value;
        reference.width = 8;
        reference.encoding = cases[i].encoding;
        if (reference.encoding == ReferenceEncodings::SwappedPhysicalAddress)
            reference.swapSize = 0x10000;
        ReferenceTarget target;
        REQUIRE(resolveReference(&model, root, reference, target));
        CHECK(target.item == cases[i].target);
        CHECK(target.offset == 0);
        CHECK(valueForMoved(reference, cases[i].distance) == cases[i].moved);
        CHECK(valueForMoved(reference, 0) == cases[i].value);
    }
}

TEST_CASE("The address in a copy leads to as far in front of its target as the copy lies in front of the original")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, 0x30000, UModelIndex());
    const UModelIndex inCopy = add(model, 0x1000, 0x1000, root);
    const UModelIndex behind = add(model, 0x28000, 0x1000, root);
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = 0xFFFD0000;
    REQUIRE(model.addRecord(root, mappingRecord));
    const struct {
        UINT64 value;
        UINT32 distance;
        UModelIndex target;
    } cases[] = {
        { 0xFFFF1000, 0x20000, inCopy },
        { 0xFFFD8000, 0U - 0x20000, behind },        // The copy lies behind the original
        { 0xFFFD1000, 0x20000, UModelIndex() },      // In front of the image
        { 0xFFFF8000, 0U - 0x20000, UModelIndex() }, // Behind it
        { 0x100001000ULL, 0x20000, UModelIndex() },  // Not an address below 4 GB, although the target is
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        REFERENCE_RECORD reference = { };
        reference.value = cases[i].value;
        reference.width = 8;
        reference.encoding = ReferenceEncodings::PhysicalAddress;
        reference.copyDistance = cases[i].distance;
        ReferenceTarget target;
        const bool isFound = resolveReference(&model, root, reference, target);
        REQUIRE(isFound == cases[i].target.isValid());
        if (!isFound)
            continue;
        CHECK(target.item == cases[i].target);
        CHECK(target.offset == 0);
        CHECK(valueForMoved(reference, 0x400) == cases[i].value + 0x400);
    }
}

TEST_CASE("The items an item points at are listed with their names")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, 0x10000, UModelIndex());
    const UModelIndex source = add(model, 0, 0x1000, root);
    const UModelIndex target = add(model, 0x1000, 0x1000, root);
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = 0xFFFF0000;
    REQUIRE(model.addRecord(root, mappingRecord));
    CHECK(referencedItems(&model, UModelIndex()).empty());
    CHECK(referencedItems(&model, source).empty());

    REFERENCE_RECORD referenceRecord = { };
    referenceRecord.value = 0xFFFF1004;
    referenceRecord.width = 4;
    referenceRecord.encoding = ReferenceEncodings::PhysicalAddress;
    REQUIRE(model.addRecord(source, referenceRecord));
    std::vector<ReferencedItem> items = referencedItems(&model, source);
    REQUIRE(items.size() == 1);
    CHECK(items[0].item == target);
    CHECK(str(items[0].text) == "item");

    // Nothing in the image is at the second address
    referenceRecord.field = 4;
    referenceRecord.value = 0xFED00000;
    REQUIRE(model.addRecord(source, referenceRecord));
    referenceRecord.field = 8;
    referenceRecord.value = 0xFFFF1000;
    referenceRecord.purpose = ReferencePurposes::BootVolume;
    REQUIRE(model.addRecord(source, referenceRecord));
    items = referencedItems(&model, source);
    REQUIRE(items.size() == 2);
    CHECK(str(items[1].text) == "Boot volume: item");
}

TEST_CASE("An NVAR link leads to the last entry of its chain")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, 0x1000, UModelIndex());
    UModelIndex entries[4];
    for (UINT32 i = 0; i < 4; i++) {
        const Subtypes::NvarEntrySubtypes subtype = i == 3 ? Subtypes::DataNvarEntry : Subtypes::LinkNvarEntry;
        entries[i] = model.addItem(i * 0x100, Types::NvarEntry, subtype, UString("Setup"), UString(), UString(),
                                   UByteArray(), UByteArray((size_t)0x100, '\0'), UByteArray(), root);
    }
    // The second entry is of another variable, and leads to no entry
    const UINT32 next[] = { 0x200, 0x80, 0x100, 0xFFFFFF };
    for (size_t i = 0; i < 4; i++) {
        NVAR_ENTRY_RECORD entryRecord = { };
        entryRecord.next = next[i];
        REQUIRE(model.addRecord(entries[i], entryRecord));
    }
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(i);
        const std::vector<ReferencedItem> items = referencedItems(&model, entries[i]);
        const int linkedEntries = i == 0 || i == 2 ? 1 : 0;
        REQUIRE(items.size() == linkedEntries);
        if (!items.empty()) {
            CHECK(items[0].item == entries[3]);
            CHECK(str(items[0].text) == "Setup");
        }
    }
}

}
