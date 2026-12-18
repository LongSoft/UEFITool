/* protectedranges_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the checks of protected ranges share.
 */

#include <string>
#include <vector>

#include "../../common/ffsparser.h"
#include "../../common/protectedranges.h"
#include "../../common/records.h"
#include "../../common/types.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

// The top 10000h bytes of a flash, with a Boot Guard v2 policy that lists these ranges of its other parts
static UByteArray topOfFlash(const SegmentList & ibbSegments, const std::string & elements)
{
    return manifestImage(
        std::vector<std::string>(
            1, bootPolicyV2(TCG_HASH_ALGORITHM_ID_NULL, std::string(), HashList(), ibbSegments, elements)),
        std::vector<size_t>(1, 0));
}

TEST_CASE("A protected range outside of the image is named by its addresses")
{
    const struct {
        UINT32 address;
        UINT32 size;
        std::string place;
    } cases[] = {
        { 0xFFE80000, 0x80000, "[FFE80000h:FFF00000h]" }, // Before the start of the image
        { 0xFFFFF000, 0x2000, "[FFFFF000h:100001000h]" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string place =
            " protected range at addresses " + cases[i].place + " is outside of the opened image";
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(topOfFlash(SegmentList(), pmdaElement("TAG1", cases[i].address, cases[i].size)))
                == U_SUCCESS);
        CHECK(messageCount(parser, "Microsoft PMDA" + place) == 1);

        TreeModel ibbModel;
        FfsParser ibbParser(&ibbModel);
        const SegmentList segments(1, std::make_pair(cases[i].address, cases[i].size));
        REQUIRE(ibbParser.parse(topOfFlash(segments, std::string())) == U_SUCCESS);
        CHECK(messageCount(ibbParser, "IBB" + place) == 1);
        CHECK(messageCount(ibbParser, "protected range") == 1);
    }
}

// Boot Guard hashes the segments of a set one after another, so a set with a segment it can't read can't be
// verified. The segments in front of that one are covered all the same
TEST_CASE("An IBB set with a segment outside of the image isn't verified, and covers the segments before it")
{
    const UINT32 segmentBase = 0x60; // In the body of the first file
    const std::pair<UINT32, UINT32> inside(topAddress(0x10000, segmentBase), 8);
    const std::pair<UINT32, UINT32> outside(0xFFE80000, 0x80000);
    const struct {
        bool outsideFirst;
        UINT8 coverage;
        UINT8 result;
    } cases[] = {
        { false, ItemCoverage::Partial, IntegrityResults::NotVerified },
        { true, ItemCoverage::None, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        SegmentList segments;
        if (cases[i].outsideFirst)
            segments.push_back(outside);
        segments.push_back(inside);
        if (!cases[i].outsideFirst)
            segments.push_back(outside);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(topOfFlash(segments, std::string())) == U_SUCCESS);
        CHECK(messageCount(parser,
                           "IBB protected range at addresses [FFE80000h:FFF00000h] is outside of the opened image")
              == 1);
        CHECK(str(parser.getSecurityInfo()).find("Computed IBB hash") == std::string::npos);
        const UModelIndex holder = model.findByBase(segmentBase);
        REQUIRE(model.type(holder) == Types::File);
        CHECK(model.coverage(holder) == cases[i].coverage);
        CHECK(model.coverageResult(holder) == cases[i].result);
    }
}

// An item of a tree made by hand, at this offset in its parent
static UModelIndex add(TreeModel & model, const UINT32 offset, const int size, const UModelIndex & parent,
                       const UINT8 type = Types::Padding)
{
    return model.addItem(offset, type, 0, UString("item"), UString(), UString(), UByteArray(),
                         UByteArray(size, '\x5A'), UByteArray(), Fixed, parent);
}

static void cover(TreeModel & model, const UModelIndex & source, const UINT32 offset, const UINT32 size,
                  const UINT8 result, const UINT8 mechanism = IntegrityMechanisms::DellRanges,
                  const UINT32 group = 0)
{
    INTEGRITY_RECORD integrityRecord = { };
    integrityRecord.offset = offset;
    integrityRecord.size = size;
    integrityRecord.mechanism = mechanism;
    integrityRecord.group = group;
    integrityRecord.result = result;
    CHECK(model.addRecord(source, integrityRecord));
}

static void checkCoverage(const TreeModel & model, const UModelIndex & index, const UINT8 coverage,
                          const UINT8 result)
{
    CHECK(model.coverage(index) == coverage);
    CHECK(model.coverageResult(index) == result);
}

TEST_CASE("Ranges cover an item together, in full or in part")
{
    TreeModel model;
    const UModelIndex image = add(model, 0, 0x100, UModelIndex(), Types::Image);
    const UModelIndex table = add(model, 0, 0x10, image);
    const UModelIndex joined = add(model, 0x10, 0x20, image);
    const UModelIndex partial = add(model, 0x30, 0x10, image);
    const UModelIndex gap = add(model, 0x40, 0x20, image);
    const UModelIndex behind = add(model, 0x60, 0xA0, image);
    // Two ranges that meet cover what lies across the border, and one that ends at an item doesn't touch it
    cover(model, table, 0x20, 0x18, IntegrityResults::Valid);
    cover(model, table, 0x10, 0x10, IntegrityResults::Valid);
    // A byte is missing between these two
    cover(model, table, 0x40, 0xF, IntegrityResults::Valid);
    cover(model, table, 0x50, 0x10, IntegrityResults::Valid);
    // A hash that names no range covers nothing
    cover(model, table, 0x80, 0, IntegrityResults::Valid);
    findCoveredItems(&model, image);

    checkCoverage(model, image, ItemCoverage::Partial, IntegrityResults::Valid);
    checkCoverage(model, table, ItemCoverage::None, 0);
    checkCoverage(model, joined, ItemCoverage::Full, IntegrityResults::Valid);
    checkCoverage(model, partial, ItemCoverage::Partial, IntegrityResults::Valid);
    checkCoverage(model, gap, ItemCoverage::Partial, IntegrityResults::Valid);
    checkCoverage(model, behind, ItemCoverage::None, 0);
}

// An invalid hash counts most, then one that can't be verified, however much of the item each of them covers
TEST_CASE("The worst result of the ranges an item lies in counts")
{
    TreeModel model;
    const UModelIndex image = add(model, 0, 0x40, UModelIndex(), Types::Image);
    const UModelIndex valid = add(model, 0, 0x10, image);
    const UModelIndex notVerified = add(model, 0x10, 0x10, image);
    const UModelIndex invalid = add(model, 0x20, 0x20, image);
    cover(model, valid, 0, 0x40, IntegrityResults::Valid);
    cover(model, valid, 0x18, 0x10, IntegrityResults::NotVerified);
    cover(model, valid, 0x3F, 1, IntegrityResults::Invalid);
    findCoveredItems(&model, image);

    checkCoverage(model, image, ItemCoverage::Full, IntegrityResults::Invalid);
    checkCoverage(model, valid, ItemCoverage::Full, IntegrityResults::Valid);
    checkCoverage(model, notVerified, ItemCoverage::Full, IntegrityResults::NotVerified);
    checkCoverage(model, invalid, ItemCoverage::Full, IntegrityResults::Invalid);
}

TEST_CASE("Items in compressed data are covered as the item with their bytes is")
{
    TreeModel model;
    const UModelIndex image = add(model, 0, 0x20, UModelIndex(), Types::Image);
    const UModelIndex section = add(model, 0x10, 0x10, image);
    model.setCompressed(section, true);
    model.setUncompressedData(section, UByteArray(0x40, '\x5A'));
    const UModelIndex inside = add(model, 0, 0x40, section);
    const UModelIndex deeper = add(model, 0, 4, inside);
    // Their places in the unpacked data mean nothing in the image, where the range starts behind the second one
    cover(model, image, 0x18, 8, IntegrityResults::Valid, IntegrityMechanisms::VolumeSignature);
    findCoveredItems(&model, image);

    const UModelIndex items[] = { section, inside, deeper };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        checkCoverage(model, items[i], ItemCoverage::Partial, IntegrityResults::Valid);
        CHECK(model.coverageKind(items[i]) == CoverageKinds::Signature);
    }
}

// The data of the partition goes on at 80h, so the entry lies at 18h and at 80h, with 8 bytes in each place
TEST_CASE("An item in two places is covered in full only when both are")
{
    for (UINT32 rest = 0; rest < 2; rest++) {
        CAPTURE(rest);
        TreeModel model;
        const UModelIndex image = add(model, 0, 0x100, UModelIndex(), Types::Image);
        const UModelIndex partition = add(model, 0x10, 0x10, image, Types::CpdPartition);
        SPLIT_ITEM_RECORD splitRecord = { };
        splitRecord.firstSize = 0x10;
        splitRecord.restBase = 0x80;
        CHECK(model.addRecord(partition, splitRecord));
        model.setUncompressedData(partition, UByteArray(0x20, '\x5A'));
        const UModelIndex entry = add(model, 8, 0x10, partition, Types::CpdPartition);
        cover(model, image, 0x18, 8, IntegrityResults::Valid);
        if (rest == 1)
            cover(model, image, 0x80, 8, IntegrityResults::NotVerified);
        findCoveredItems(&model, image);

        if (rest == 1)
            checkCoverage(model, entry, ItemCoverage::Full, IntegrityResults::NotVerified);
        else
            checkCoverage(model, entry, ItemCoverage::Partial, IntegrityResults::Valid);
    }
}

static void addBlock(TreeModel & model, const UModelIndex & item, const UINT32 offset, const UINT32 size,
                     const UINT32 group)
{
    SIGNATURE_BLOCK_RECORD blockRecord = { };
    blockRecord.offset = offset;
    blockRecord.size = size;
    blockRecord.group = group;
    CHECK(model.addRecord(item, blockRecord));
}

// A signature can't cover its own bytes, and changing them makes it invalid all the same. The item can hold
// another hash, of other bytes, whose result says nothing about the block
TEST_CASE("The key and the signature count as covered by the signature")
{
    TreeModel model;
    const UModelIndex image = add(model, 0, 0x100, UModelIndex(), Types::Image);
    const UModelIndex manifest = add(model, 0x10, 0x30, image);
    const UModelIndex key = add(model, 0x20, 0x10, manifest);
    const UModelIndex other = add(model, 0x40, 0xC0, image);
    INTEGRITY_RECORD integrityRecord = { };
    integrityRecord.offset = 0x80;
    integrityRecord.size = 0x10;
    integrityRecord.group = 1;
    integrityRecord.mechanism = IntegrityMechanisms::BootGuardIbb;
    integrityRecord.result = IntegrityResults::Invalid;
    CHECK(model.addRecord(manifest, integrityRecord));
    integrityRecord.offset = 0x10;
    integrityRecord.size = 0x20;
    integrityRecord.group = 2;
    integrityRecord.mechanism = IntegrityMechanisms::BootPolicySignature;
    integrityRecord.result = IntegrityResults::NotVerified;
    CHECK(model.addRecord(manifest, integrityRecord));
    addBlock(model, manifest, 0x30, 0x10, 2);
    findCoveredItems(&model, image);

    checkCoverage(model, manifest, ItemCoverage::Full, IntegrityResults::NotVerified);
    checkCoverage(model, key, ItemCoverage::Full, IntegrityResults::NotVerified);
    checkCoverage(model, other, ItemCoverage::Partial, IntegrityResults::Invalid);
}

TEST_CASE("A hash that lies in signed bytes protects as the signature does")
{
    TreeModel model;
    const UModelIndex image = add(model, 0, 0x200, UModelIndex(), Types::Image);
    const UModelIndex table = add(model, 0x00, 0x20, image);
    const UModelIndex data = add(model, 0x20, 0x20, image);
    const UModelIndex further = add(model, 0x40, 0x20, image);
    const UModelIndex looseTable = add(model, 0x60, 0x20, image);
    const UModelIndex looseData = add(model, 0x80, 0x20, image);
    const UModelIndex halfTable = add(model, 0xA0, 0x20, image);
    const UModelIndex halfData = add(model, 0xC0, 0x20, image);
    const UModelIndex block = add(model, 0xE0, 0x20, image);
    const UModelIndex content = add(model, 0x10, 0x10, block);
    const UModelIndex rest = add(model, 0x100, 0x20, image);
    const UINT8 signature = IntegrityMechanisms::DellSignature;
    // The signed table has the hash of the data, which has the hash of more data
    cover(model, data, 0x40, 0x20, IntegrityResults::Valid);
    cover(model, table, 0x20, 0x20, IntegrityResults::Valid);
    cover(model, table, 0x00, 0x20, IntegrityResults::Valid, signature);
    cover(model, looseTable, 0x80, 0x20, IntegrityResults::Valid);
    // A signature of only a part of a table says nothing about the hashes in it
    cover(model, halfTable, 0xA0, 0x10, IntegrityResults::Valid, signature);
    cover(model, halfTable, 0xC0, 0x20, IntegrityResults::Valid);
    // Unless a record tells that the hash lies in the signed part, as that of the content in a signed header does
    cover(model, block, 0xE0, 0x10, IntegrityResults::Valid, signature);
    cover(model, block, 0xF0, 0x10, IntegrityResults::Valid, IntegrityMechanisms::PfrContentHash, 1);
    addBlock(model, block, 0xE8, 8, 1);
    findCoveredItems(&model, image);

    CHECK(model.coverageKind(table) == CoverageKinds::Signature);
    CHECK(model.coverageKind(data) == CoverageKinds::Signature);
    CHECK(model.coverageKind(further) == CoverageKinds::Signature);
    CHECK(model.coverage(looseTable) == ItemCoverage::None);
    CHECK(model.coverageKind(looseData) == CoverageKinds::Hash);
    CHECK(model.coverageKind(halfTable) == CoverageKinds::Signature);
    CHECK(model.coverageKind(halfData) == CoverageKinds::Hash);
    CHECK(model.coverage(block) == ItemCoverage::Full);
    CHECK(model.coverageKind(content) == CoverageKinds::Signature);
    CHECK(model.coverage(rest) == ItemCoverage::None);
    CHECK(model.coverage(image) == ItemCoverage::Partial);
    CHECK(model.coverageKind(image) == CoverageKinds::Signature);
}

TEST_CASE("The coverage of an item is told in words")
{
    const UINT8 hash = CoverageKinds::Hash;
    const UINT8 signature = CoverageKinds::Signature;
    CHECK(str(coverageToUString(ItemCoverage::None, 0, 0)).empty());
    CHECK(str(coverageToUString(ItemCoverage::Full, IntegrityResults::Valid, signature))
          == "Covered in full by signatures, or by hashes they protect, all valid");
    CHECK(str(coverageToUString(ItemCoverage::Partial, IntegrityResults::Invalid, hash))
          == "Covered in part by hashes that no known signature protects, at least one invalid");
    CHECK(str(coverageToUString(ItemCoverage::Partial, IntegrityResults::NotVerified, signature))
          == "Covered in part by signatures, or by hashes they protect, at least one not verified");
}
}
