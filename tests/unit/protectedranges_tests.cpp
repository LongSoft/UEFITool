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

#include "../../common/crypto/sha2.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/ami/ami_hash_file.h"
#include "../../common/formats/ami/ami_nvar.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/messages.h"
#include "../../common/parsercontext.h"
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

TEST_CASE("What the ranges of a region leave out is taken as FFh")
{
    const UByteArray image = toBytes("0123456789");
    const HASHED_REGION_RECORD region = { 2, 6 };
    CHECK((withErasedGaps(image, region, ByteRanges()) == UByteArray(6, '\xFF')));
    CHECK((withErasedGaps(image, region, { { 3, 5 }, { 7, 8 } })
           == toBytes("\xFF"
                      "34"
                      "\xFF\xFF"
                      "7")));
    CHECK((withErasedGaps(image, region, { { 2, 8 } }) == toBytes("234567")));
    const HASHED_REGION_RECORD tooLarge = { 2, 9 };
    CHECK(withErasedGaps(image, tooLarge, ByteRanges()).isEmpty());
    const ByteRanges outside[] = { { { 1, 3 } }, { { 7, 9 } }, { { 5, 4 } } };
    for (size_t i = 0; i < sizeof(outside) / sizeof(outside[0]); i++) {
        CAPTURE(i);
        CHECK(withErasedGaps(image, region, outside[i]).isEmpty());
    }
}

TEST_CASE("Ranges that are too large to be joined are said to be too much to hash")
{
    TreeModel model;
    ParserContext context(&model);
    const UByteArray image(0x100000, '\xFF');
    context.reset(image);
    context.openedImage = image;
    context.hashingBudget = UINT64_MAX - 1;
    PROTECTED_RANGE range = { };
    range.Size = (UINT32)image.size();
    const std::vector<PROTECTED_RANGE> ranges((size_t)(MAX_JOINED_SIZE / range.Size) + 1, range);
    UByteArray joined;
    CHECK_FALSE(joinRanges(context, ranges, 1, joined));
    CHECK(joined.isEmpty());
    REQUIRE(context.getMessages().size() == 1);
    CHECK(context.getMessages()[0].number == ProtectedRangeMessages::TooMuchToHash);
}

TEST_CASE("Ranges of an image without addresses are recorded as hashes that don't say what they cover")
{
    TreeModel model;
    ParserContext context(&model);
    const UByteArray image(0x1000, '\x5A');
    context.reset(image);
    context.openedImage = image;
    const UModelIndex root = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(),
                                           UString(), UByteArray(), image, UByteArray(), UModelIndex());
    const struct {
        UINT8 type;
        UINT8 set;
        UINT16 algorithm;
        UINT8 mechanism; // Of its record, or 0 if it shares one or got it before
    } ranges[] = {
        { PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB, 0, TCG_HASH_ALGORITHM_ID_SHA256,
          IntegrityMechanisms::BootGuardIbb },
        { PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB, 0, TCG_HASH_ALGORITHM_ID_SHA256, 0 },
        { PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB, 1, TCG_HASH_ALGORITHM_ID_SHA256,
          IntegrityMechanisms::BootGuardIbb },
        { PROTECTED_RANGE_INTEL_BOOT_GUARD_POST_IBB, 0, TCG_HASH_ALGORITHM_ID_SHA384,
          IntegrityMechanisms::BootGuardPostIbb },
        { PROTECTED_RANGE_INTEL_BOOT_GUARD_OBB, 0, TCG_HASH_ALGORITHM_ID_SHA256, 0 },
        { PROTECTED_RANGE_INTEL_BOOT_GUARD_BSIS, 0, TCG_HASH_ALGORITHM_ID_SHA256,
          IntegrityMechanisms::BootGuardBsis },
        { PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA, 0, TCG_HASH_ALGORITHM_ID_SHA256,
          IntegrityMechanisms::MicrosoftPmda },
        { PROTECTED_RANGE_VENDOR_HASH_INSYDE, 0, TCG_HASH_ALGORITHM_ID_SHA256, IntegrityMechanisms::Insyde },
        { PROTECTED_RANGE_VENDOR_HASH_AMI_V2, 0, TCG_HASH_ALGORITHM_ID_SHA256, IntegrityMechanisms::AmiV2 },
        { PROTECTED_RANGE_VENDOR_HASH_AMI_V3, 0, TCG_HASH_ALGORITHM_ID_SHA256, IntegrityMechanisms::AmiV3 },
    };
    const size_t count = sizeof(ranges) / sizeof(ranges[0]);
    std::vector<UINT8> expected;
    for (size_t i = 0; i < count; i++) {
        PROTECTED_RANGE range = { };
        range.Type = ranges[i].type;
        range.IbbSet = ranges[i].set;
        range.AlgorithmId = ranges[i].algorithm;
        range.Source = root;
        range.Offset = 0xFFFFF000;
        range.Size = 0x100;
        context.protectedRanges.push_back(range);
        if (ranges[i].mechanism != 0)
            expected.push_back(ranges[i].mechanism);
    }
    checkUnmappedProtectedRanges(context, root);
    const std::vector<INTEGRITY_RECORD> records = integrityOf(model, root);
    REQUIRE(records.size() == expected.size());
    for (size_t i = 0; i < records.size(); i++) {
        CAPTURE(i);
        CHECK(records[i].mechanism == expected[i]);
        CHECK(records[i].result == IntegrityResults::NotVerified);
        CHECK(records[i].size == 0);
        CHECK(records[i].group == records[0].group + i);
    }
    CHECK(records[2].algorithm == TCG_HASH_ALGORITHM_ID_SHA384);
    CHECK(model.coverage(root) == ItemCoverage::None);
}

TEST_CASE("A protected range outside of the image is named by its addresses")
{
    const struct {
        UINT32 address;
        UINT32 size;
        std::string place;
        UINT32 partOffset; // What the image has of it
        UINT32 partSize;
    } cases[] = {
        { 0xFFE80000, 0x80000, "[FFE80000h:FFF00000h]", 0, 0 }, // Before the start of the image
        { 0xFFFEF000, 0x2000, "[FFFEF000h:FFFF1000h]", 0, 0x1000 },
        { 0xFFFFF000, 0x2000, "[FFFFF000h:100001000h]", 0xF000, 0x1000 },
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
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(model, firstItem(model, Types::BootGuardBootPolicy), IntegrityMechanisms::MicrosoftPmda);
        const size_t recordCount = cases[i].partSize != 0 ? 1 : 0;
        REQUIRE(records.size() == recordCount);
        for (size_t r = 0; r < records.size(); r++) {
            CHECK(records[r].offset == cases[i].partOffset);
            CHECK(records[r].size == cases[i].partSize);
            CHECK(records[r].result == IntegrityResults::NotVerified);
        }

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
                         UByteArray(size, '\x5A'), UByteArray(), parent);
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

TEST_CASE("A hash in compressed data protects as a signature over the compressed data does")
{
    for (UINT32 signedSize = 8; signedSize <= 0x10; signedSize += 8) {
        CAPTURE(signedSize);
        TreeModel model;
        const UModelIndex image = add(model, 0, 0x40, UModelIndex(), Types::Image);
        const UModelIndex section = add(model, 0x10, 0x10, image);
        model.setCompressed(section, true);
        model.setUncompressedData(section, UByteArray(0x80, '\x5A'));
        // In the image, the place of the table in the unpacked data is another item's
        const UModelIndex table = add(model, 0, 8, add(model, 0, 0x80, section));
        const UModelIndex data = add(model, 0x20, 0x10, image);
        cover(model, image, 0x10, signedSize, IntegrityResults::Valid, IntegrityMechanisms::VolumeSignature, 1);
        cover(model, table, 0x20, 0x10, IntegrityResults::Valid, IntegrityMechanisms::DellRanges, 2);
        findCoveredItems(&model, image);
        checkCoverage(model, data, ItemCoverage::Full, IntegrityResults::Valid);
        const bool isSigned = model.coverageKind(data) == CoverageKinds::Signature;
        CHECK(isSigned == (signedSize == 0x10));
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

TEST_CASE("A hash that lies in bytes with an invalid signature or hash isn't protected by a signature")
{
    TreeModel model;
    const UModelIndex image = add(model, 0, 0x100, UModelIndex(), Types::Image);
    const UModelIndex table = add(model, 0x00, 0x20, image);
    const UModelIndex data = add(model, 0x20, 0x20, image);
    const UModelIndex goodTable = add(model, 0x40, 0x20, image);
    const UModelIndex changedTable = add(model, 0x60, 0x20, image);
    const UModelIndex further = add(model, 0x80, 0x20, image);
    const UModelIndex twice = add(model, 0xA0, 0x20, image);
    const UModelIndex vouched = add(model, 0xC0, 0x20, image);
    const UINT8 signature = IntegrityMechanisms::DellSignature;
    // Whoever changed the table could change the hash in it as well
    cover(model, table, 0x00, 0x20, IntegrityResults::Invalid, signature);
    cover(model, table, 0x20, 0x20, IntegrityResults::Valid);
    // The signed table is as it was, but the one it has the hash of isn't
    cover(model, goodTable, 0x40, 0x20, IntegrityResults::Valid, signature);
    cover(model, goodTable, 0x60, 0x20, IntegrityResults::Invalid);
    cover(model, changedTable, 0x80, 0x20, IntegrityResults::Valid);
    // One valid signature is enough
    cover(model, twice, 0xA0, 0x20, IntegrityResults::Invalid, signature);
    cover(model, twice, 0xA0, 0x20, IntegrityResults::Valid, signature, 1);
    cover(model, twice, 0xC0, 0x20, IntegrityResults::Valid);
    findCoveredItems(&model, image);

    checkCoverage(model, table, ItemCoverage::Full, IntegrityResults::Invalid);
    CHECK(model.coverageKind(table) == CoverageKinds::Signature);
    checkCoverage(model, data, ItemCoverage::Full, IntegrityResults::Valid);
    CHECK(model.coverageKind(data) == CoverageKinds::Hash);
    checkCoverage(model, changedTable, ItemCoverage::Full, IntegrityResults::Invalid);
    CHECK(model.coverageKind(changedTable) == CoverageKinds::Signature);
    checkCoverage(model, further, ItemCoverage::Full, IntegrityResults::Valid);
    CHECK(model.coverageKind(further) == CoverageKinds::Hash);
    CHECK(model.coverageKind(vouched) == CoverageKinds::Signature);
}

TEST_CASE("What can't be verified doesn't count in bytes that a valid signature protects")
{
    TreeModel model;
    const UModelIndex image = add(model, 0, 0x200, UModelIndex(), Types::Image);
    const UModelIndex holder = add(model, 0x00, 0x10, image);
    const UModelIndex whole = add(model, 0x10, 0x10, image);
    const UModelIndex part = add(model, 0x20, 0x10, image);
    const UModelIndex inside = add(model, 0x30, 0x20, image);
    const UModelIndex table = add(model, 0x50, 0x10, image);
    const UModelIndex listed = add(model, 0x60, 0x10, image);
    const UModelIndex hashed = add(model, 0x70, 0x10, image);
    const UModelIndex broken = add(model, 0x80, 0x10, image);
    const UModelIndex brokenTable = add(model, 0x90, 0x10, image);
    const UModelIndex brokenListed = add(model, 0xA0, 0x10, image);
    const UModelIndex middle = add(model, 0xB0, 0x10, image);
    const UModelIndex gap = add(model, 0xC0, 0x10, image);
    const UModelIndex further = add(model, 0xD0, 0x10, image);
    const UINT8 signature = IntegrityMechanisms::DellSignature;
    const UINT8 valid = IntegrityResults::Valid;
    const UINT8 notVerified = IntegrityResults::NotVerified;
    const UINT8 invalid = IntegrityResults::Invalid;
    cover(model, holder, 0x10, 0xB0, notVerified);
    cover(model, holder, 0x10, 0x10, valid, signature);
    // Half of the item is signed, the other half still can't be verified
    cover(model, holder, 0x20, 0x08, valid, signature);
    // Two signatures that meet
    cover(model, holder, 0x30, 0x10, valid, signature);
    cover(model, holder, 0x40, 0x10, valid, signature);
    // A hash in signed bytes is as good as the signature, a hash without one isn't
    cover(model, holder, 0x50, 0x10, valid, signature);
    cover(model, table, 0x60, 0x10, valid);
    cover(model, holder, 0x70, 0x10, valid);
    // Invalid stays the worst result, and an invalid signature doesn't vouch for the hashes in its bytes
    cover(model, holder, 0x80, 0x10, valid, signature);
    cover(model, holder, 0x80, 0x01, invalid);
    cover(model, holder, 0x90, 0x10, invalid, signature);
    cover(model, brokenTable, 0xA0, 0x10, valid);
    // What can't be verified lies on both sides of the signed bytes
    cover(model, holder, 0xB4, 0x04, valid, signature);
    // The next range that can't be verified begins behind a gap
    cover(model, holder, 0xC0, 0x10, valid);
    cover(model, holder, 0xD0, 0x10, notVerified);
    findCoveredItems(&model, image);

    checkCoverage(model, whole, ItemCoverage::Full, valid);
    checkCoverage(model, part, ItemCoverage::Full, notVerified);
    checkCoverage(model, inside, ItemCoverage::Full, valid);
    checkCoverage(model, table, ItemCoverage::Full, valid);
    checkCoverage(model, listed, ItemCoverage::Full, valid);
    checkCoverage(model, hashed, ItemCoverage::Full, notVerified);
    checkCoverage(model, broken, ItemCoverage::Full, invalid);
    checkCoverage(model, brokenTable, ItemCoverage::Full, invalid);
    checkCoverage(model, brokenListed, ItemCoverage::Full, notVerified);
    checkCoverage(model, middle, ItemCoverage::Full, notVerified);
    checkCoverage(model, gap, ItemCoverage::Full, valid);
    checkCoverage(model, further, ItemCoverage::Full, notVerified);
}

TEST_CASE("A stale copy of AMI's capsule header says nothing against areas that another copy proves")
{
    TreeModel model;
    const UModelIndex image = add(model, 0, 0x100, UModelIndex(), Types::Image);
    const UModelIndex good = add(model, 0x00, 0x10, image, Types::AptioCapsuleHeader);
    const UModelIndex stale = add(model, 0x10, 0x10, image, Types::AptioCapsuleHeader);
    const UModelIndex other = add(model, 0x20, 0x10, image);
    const UModelIndex proven = add(model, 0x30, 0x10, image);
    const UModelIndex longer = add(model, 0x40, 0x20, image);
    const UModelIndex alone = add(model, 0x60, 0x10, image);
    const UModelIndex byOther = add(model, 0x70, 0x10, image);
    const UModelIndex validByOther = add(model, 0x80, 0x10, image);
    const UINT8 signature = IntegrityMechanisms::AptioSignature;
    const UINT8 valid = IntegrityResults::Valid;
    const UINT8 invalid = IntegrityResults::Invalid;
    cover(model, good, 0x30, 0x10, valid, signature);
    cover(model, stale, 0x30, 0x10, invalid, signature);
    // The stale copy covers more than what the other one proves
    cover(model, good, 0x40, 0x10, valid, signature);
    cover(model, stale, 0x40, 0x20, invalid, signature);
    cover(model, stale, 0x60, 0x10, invalid, signature);
    // Only copies of the header are compared, not a whole capsule or another format
    cover(model, good, 0x70, 0x10, valid, signature);
    cover(model, other, 0x70, 0x10, invalid, signature);
    cover(model, other, 0x80, 0x10, valid, signature);
    cover(model, stale, 0x80, 0x10, invalid, signature);
    findCoveredItems(&model, image);

    checkCoverage(model, proven, ItemCoverage::Full, valid);
    checkCoverage(model, longer, ItemCoverage::Full, invalid);
    checkCoverage(model, alone, ItemCoverage::Full, invalid);
    checkCoverage(model, byOther, ItemCoverage::Full, invalid);
    checkCoverage(model, validByOther, ItemCoverage::Full, invalid);
}

// The unverified range starts before the signed bytes or ends behind them
TEST_CASE("Bytes next to the signed ones still count as not verified")
{
    const struct {
        UINT32 offset;
        UINT32 size;
        UINT8 before;
        UINT8 behind;
        UINT8 image;
    } cases[] = {
        { 0x10, 0x10, 0, 0, IntegrityResults::Valid },
        { 0x0F, 0x11, IntegrityResults::NotVerified, 0, IntegrityResults::NotVerified },
        { 0x10, 0x11, 0, IntegrityResults::NotVerified, IntegrityResults::NotVerified },
        { 0x00, 0x30, IntegrityResults::NotVerified, IntegrityResults::NotVerified,
          IntegrityResults::NotVerified },
    };
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(i);
        TreeModel model;
        const UModelIndex image = add(model, 0, 0x30, UModelIndex(), Types::Image);
        const UModelIndex before = add(model, 0x00, 0x10, image);
        const UModelIndex isSigned = add(model, 0x10, 0x10, image);
        const UModelIndex behind = add(model, 0x20, 0x10, image);
        cover(model, image, 0x10, 0x10, IntegrityResults::Valid, IntegrityMechanisms::DellSignature);
        cover(model, image, cases[i].offset, cases[i].size, IntegrityResults::NotVerified);
        findCoveredItems(&model, image);

        CHECK(model.coverageResult(before) == cases[i].before);
        checkCoverage(model, isSigned, ItemCoverage::Full, IntegrityResults::Valid);
        CHECK(model.coverageResult(behind) == cases[i].behind);
        CHECK(model.coverageResult(image) == cases[i].image);
    }
}

TEST_CASE("The coverage of an item is told in words")
{
    const UINT8 hash = CoverageKinds::Hash;
    const UINT8 signature = CoverageKinds::Signature;
    CHECK(str(coverageToUString(ItemCoverage::None, 0, 0)).empty());
    CHECK(str(coverageToUString(ItemCoverage::Full, IntegrityResults::Valid, signature))
          == "Covered in full by signatures, or by hashes they protect, valid");
    CHECK(str(coverageToUString(ItemCoverage::Partial, IntegrityResults::Invalid, hash))
          == "Covered in part by hashes that no known signature protects, at least one invalid");
    CHECK(str(coverageToUString(ItemCoverage::Partial, IntegrityResults::NotVerified, signature))
          == "Covered in part by signatures, or by hashes they protect, at least one not verified");
}

static const size_t TESTED_VOLUME_SIZE = 0x1000;

// A PE32 section with an image for this subsystem
static std::string executable(const UINT16 subsystem)
{
    const size_t peHeader = sizeof(EFI_COMMON_SECTION_HEADER) + 0x40;
    const size_t optionalHeader = peHeader + sizeof(UINT32) + sizeof(EFI_IMAGE_FILE_HEADER);
    std::string section = pe32Section(0, 0, 0);
    put(section, optionalHeader + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, Subsystem), subsystem, 2);
    return section;
}

// Such an image without a section around it, whose end is known
static std::string bareExecutable()
{
    const size_t optionalHeader = 0x40 + sizeof(UINT32) + sizeof(EFI_IMAGE_FILE_HEADER);
    std::string image = peWithSection();
    put(image, optionalHeader + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, Subsystem),
        EFI_IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER, 2);
    return image;
}

static std::string volumeOf(const std::string & files)
{
    return ffsVolume(std::vector<std::string>(1, files), TESTED_VOLUME_SIZE);
}

// A volume with a driver, then the other one, then a volume at the top of the flash with an AMI hash file. That
// has the hash of one of the two, or of the first file of its own volume
static UByteArray imageWithHash(const std::string & covered, const std::string & other, const size_t hashedVolume,
                                const bool isPacked)
{
    const std::string volumes = covered + other;
    const std::string data(0x10, 'x');
    const size_t imageSize = volumes.size() + 0x10000;
    const bool isOfVolume = hashedVolume < 2;
    const size_t offset = isOfVolume ? hashedVolume * TESTED_VOLUME_SIZE : volumes.size() + 0x60;
    const std::string hashed = isOfVolume ? volumes.substr(offset, TESTED_VOLUME_SIZE) : data;
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(hashed.data(), (unsigned long)hashed.size(), hash);
    const std::string entry = hashEntry(std::string(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE),
                                        topAddress(imageSize, offset), (UINT32)hashed.size());
    const std::string blankEntry = hashEntry(std::string(SHA256_HASH_SIZE, '\xFF'), 0xFFFFFFFF, 0xFFFFFFFF);
    const std::string rawSection = ffsSection(EFI_SECTION_RAW, entry + blankEntry);
    const std::string section = isPacked ? zlibSection(rawSection) : rawSection;
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(ffsFileWithGuid(std::string(AMI_HASH_FILE_GUID.constData(), sizeof(EFI_GUID)),
                                    EFI_FV_FILETYPE_FREEFORM, section));
    return toBytes(volumes + topVolume(files));
}

TEST_CASE("A volume with executables that nothing covers is reported if another one is covered")
{
    const std::string driver = executable(EFI_IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER);
    const std::string first = ffsFile(0x51, EFI_FV_FILETYPE_DRIVER, driver);
    const std::string second = ffsFile(0x52, EFI_FV_FILETYPE_DRIVER, driver);
    std::string te = teSection(0, 0x40, 0);
    put(te, sizeof(EFI_COMMON_SECTION_HEADER) + offsetof(EFI_IMAGE_TE_HEADER, Subsystem),
        EFI_IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER, 1);
    const std::string nested = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volumeOf(second));
    const std::string bare = bareExecutable();
    const std::string file = ffsFile(0x52, EFI_FV_FILETYPE_RAW, std::string(0x40, 'r'));
    const std::string one = "Volume with 1 executable is not covered by any known hash or signature";
    const std::string two = "Volume with 2 executables is not covered by any known hash or signature";
    const struct {
        std::string name;
        std::string files;
        size_t hashedVolume;
        std::string message;
    } cases[] = {
        { "driver", second, 0, one },
        { "two drivers", second + ffsFile(0x53, EFI_FV_FILETYPE_PEIM, driver), 0, two },
        { "packed volume", ffsFile(0x54, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, zlibSection(nested)), 0, one },
        { "first subsystem",
          ffsFile(0x52, EFI_FV_FILETYPE_APPLICATION, executable(EFI_IMAGE_SUBSYSTEM_EFI_APPLICATION)), 0, one },
        { "last subsystem",
          ffsFile(0x52, EFI_FV_FILETYPE_DRIVER, executable(EFI_IMAGE_SUBSYSTEM_SAL_RUNTIME_DRIVER)), 0, one },
        { "TE image", ffsFile(0x52, EFI_FV_FILETYPE_PEIM, te), 0, one },
        { "type of the vendor's own", ffsFile(0x52, EFI_FV_FILETYPE_OEM_MIN, driver), 0, "" },
        { "subsystem above those of EFI",
          ffsFile(0x52, EFI_FV_FILETYPE_DRIVER, executable(EFI_IMAGE_SUBSYSTEM_SAL_RUNTIME_DRIVER + 1)), 0, "" },
        { "Windows program", ffsFile(0x52, EFI_FV_FILETYPE_DRIVER, executable(EFI_IMAGE_SUBSYSTEM_WINDOWS_CUI)), 0,
          "" },
        { "executable as data", ffsFile(0x52, EFI_FV_FILETYPE_FREEFORM, driver), 0, "" },
        { "executable in a raw section", ffsFile(0x52, EFI_FV_FILETYPE_DRIVER, ffsSection(EFI_SECTION_RAW, bare)),
          0, one },
        { "executable in a raw file", ffsFile(0x52, EFI_FV_FILETYPE_RAW, bare), 0, "" },
        { "executable in a raw file of a packed volume",
          ffsFile(0x54, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                  zlibSection(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE,
                                         volumeOf(ffsFile(0x52, EFI_FV_FILETYPE_RAW, bare))))),
          0, "" },
        { "no executable", file, 0, "" },
        { "copy of the covered volume", first, 0, "" },
        { "only the hash file's volume is covered", second, 2, "" },
        { "volume without executables is covered", file, 1, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (int packed = 0; packed < 2; packed++) {
            CAPTURE(cases[i].name);
            CAPTURE(packed);
            TreeModel model;
            FfsParser parser(&model);
            const UByteArray image =
                imageWithHash(volumeOf(first), volumeOf(cases[i].files), cases[i].hashedVolume, packed != 0);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            REQUIRE(!hasMessage(parser, "hash mismatch"));
            CHECK_FALSE(hasMessage(parser, "decompressed data"));
            const size_t expected = cases[i].message.empty() ? 0 : 1;
            // The message about the volumes without executables has the same words in it
            const size_t others = messageCount(parser, "without executables");
            CHECK(messageCount(parser, "not covered by any known") == expected + others);
            if (cases[i].message.empty())
                continue;
            CHECK(messageCount(parser, cases[i].message) == 1);
            const std::vector<Message> messages = parser.getMessages();
            for (size_t m = 0; m < messages.size(); m++) {
                if (messages[m].number != ImageMessages::VolumeNotCovered)
                    continue;
                CHECK(messages[m].level == MessageLevels::Warning);
                CHECK(model.type(messages[m].index) == Types::Volume);
                CHECK(model.base(messages[m].index) == TESTED_VOLUME_SIZE);
            }
        }
    }
}

TEST_CASE("An executable in a raw section is as protected as its volume, and counts for others that aren't")
{
    const std::string bare = bareExecutable();
    const std::string first = volumeOf(ffsFile(0x51, EFI_FV_FILETYPE_DRIVER, ffsSection(EFI_SECTION_RAW, bare)));
    const std::string second = volumeOf(ffsFile(0x52, EFI_FV_FILETYPE_DRIVER, ffsSection(EFI_SECTION_PE32, bare)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWithHash(first, second, 0, false)) == U_SUCCESS);
    REQUIRE(!hasMessage(parser, "hash mismatch"));
    const UModelIndex executable = firstItem(model, Types::ExecutableImage);
    REQUIRE(executable.isValid());
    CHECK(model.coverage(executable) == ItemCoverage::Full);
    CHECK(model.coverageResult(executable) == IntegrityResults::Valid);
    CHECK(messageCount(parser, "Volume with 1 executable is not covered by any known hash or signature") == 1);
}

// The brute-force search puts what it finds next to the items it replaces, so an executable can be there twice
TEST_CASE("Volumes that are marked for removal aren't reported")
{
    for (int removed = 0; removed < 2; removed++) {
        CAPTURE(removed);
        TreeModel model;
        ParserContext context(&model);
        const UModelIndex image = add(model, 0, 0x300, UModelIndex(), Types::Image);
        const UModelIndex table = add(model, 0x000, 0x100, image);
        const UModelIndex area = add(model, 0x200, 0x100, image);
        const UModelIndex volumes[] = { add(model, 0x100, 0x100, image, Types::Volume),
                                        add(model, 0, 0x100, area, Types::Volume) };
        for (int i = 0; i < 2; i++) {
            const UModelIndex file =
                model.addItem(0, Types::File, EFI_FV_FILETYPE_DRIVER, UString("file"), UString(), UString(),
                              UByteArray(), UByteArray(0x80, '\x5A'), UByteArray(), volumes[i]);
            context.verifyLater(ItemLists::EfiExecutables, add(model, 0, 0x40, file, Types::Section));
        }
        cover(model, table, 0x100, 0x100, IntegrityResults::Valid);
        if (removed != 0)
            model.setAction(area, Actions::Remove);
        findCoveredItems(&model, image);
        const size_t before = context.messageCount();
        reportUncoveredVolumes(context, image);
        CHECK(context.messageCount() - before == 1 - (size_t)removed);
    }
}

// A volume at 80h with a driver at 100h, an item at 200h, free space at 300h, and behind it a file that the
// brute-force search found
struct VolumeForRoom {
    TreeModel model;
    ParserContext context;
    UModelIndex image;
    UModelIndex table;
    std::vector<UModelIndex> items;

    VolumeForRoom(const UINT8 type, const UINT32 headerSize) : context(&model)
    {
        image = add(model, 0, 0x600, UModelIndex(), Types::Image);
        table = add(model, 0, 0x80, image);
        const UModelIndex volume = add(model, 0x80, 0x480, image, Types::Volume);
        addItem(volume, 0x100, Types::File, sizeof(EFI_FFS_FILE_HEADER), 0x100);
        addItem(volume, 0x200, type, headerSize, 0x100);
        addItem(volume, 0x300, Types::FreeSpace, 0, 0x100);
        addItem(volume, 0x400, Types::File, sizeof(EFI_FFS_FILE_HEADER), 0x100);
        context.verifyLater(ItemLists::EfiExecutables, add(model, 0, 0x40, items[0], Types::Section));
    }

    void addItem(const UModelIndex & volume, const UINT32 base, const UINT8 type, const UINT32 headerSize,
                 const UINT32 size)
    {
        items.push_back(model.addItem(base - 0x80, type, EFI_FV_FILETYPE_DRIVER, UString("item"), UString(),
                                      UString(), UByteArray(headerSize, '\x5A'),
                                      UByteArray(size - headerSize, '\x5A'), UByteArray(), volume));
    }
};

TEST_CASE(
    "Room for another executable is reported where the firmware looks for a file and nothing covers the bytes")
{
    const UINT8 file = Types::File;
    const struct {
        std::string name;
        UINT8 type; // Of the item at 200h, with the size of its header
        UINT32 headerSize;
        std::vector<std::pair<UINT32, UINT32>> covered; // Start and end
        int item;                                       // With the room, -1 for none
        UINT32 size;
    } cases[] = {
        { "all covered", file, 0x18, { { 0x80, 0x500 } }, -1, 0 },
        { "free space", file, 0x18, { { 0x80, 0x300 }, { 0x400, 0x500 } }, 2, 0x100 },
        { "free space up to the end", file, 0x18, { { 0x80, 0x300 } }, 2, 0x200 },
        { "free space behind a covered header", file, 0x18, { { 0x80, 0x318 } }, -1, 0 },
        { "last byte of the header", file, 0x18, { { 0x80, 0x317 }, { 0x400, 0x500 } }, 2, 0xE9 },
        { "file", file, 0x18, { { 0x80, 0x200 }, { 0x300, 0x500 } }, 1, 0x100 },
        { "body of the file", file, 0x18, { { 0x80, 0x218 }, { 0x300, 0x500 } }, -1, 0 },
        { "header of a large file", file, 0x20, { { 0x80, 0x218 }, { 0x300, 0x500 } }, 1, 0xE8 },
        { "data that is no file", Types::Padding, 0x18, { { 0x80, 0x200 }, { 0x300, 0x500 } }, -1, 0 },
        { "first of two places", file, 0x18, { { 0x80, 0x200 } }, 1, 0x300 },
        { "least room", file, 0x18, { { 0x80, 0x200 }, { 0x28C, 0x500 } }, 1, 0x8C },
        { "too little room", file, 0x18, { { 0x80, 0x200 }, { 0x28B, 0x500 } }, -1, 0 },
        { "one byte of a header", file, 0x18, { { 0x80, 0x211 }, { 0x212, 0x500 } }, -1, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        VolumeForRoom test(cases[i].type, cases[i].headerSize);
        for (size_t c = 0; c < cases[i].covered.size(); c++) {
            const std::pair<UINT32, UINT32> range = cases[i].covered[c];
            cover(test.model, test.table, range.first, range.second - range.first, IntegrityResults::Valid);
        }
        findCoveredItems(&test.model, test.image);
        const size_t before = test.context.messageCount();
        reportUncoveredVolumes(test.context, test.image);
        const std::vector<Message> messages = test.context.getMessages();
        const size_t count = cases[i].item < 0 ? 0 : 1;
        REQUIRE(messages.size() - before == count);
        if (count == 0)
            continue;
        const Message message = messages.back();
        CHECK(message.level == MessageLevels::Warning);
        CHECK(message.number == ImageMessages::UncoveredRoomForFile);
        CHECK(message.index == test.items[cases[i].item]);
        const UString expected =
            usprintf("Volume has room for another executable at base %Xh, ", 0x100 + cases[i].item * 0x100)
            + usprintf("%Xh bytes not covered by any known hash or signature", cases[i].size);
        CHECK(str(message.text) == str(expected));
    }
}

// What lies behind such a volume isn't its free space, and the hash can end there
TEST_CASE("Free space that can't hold the header of a file is no room for an executable")
{
    TreeModel model;
    ParserContext context(&model);
    const UModelIndex image = add(model, 0, 0x400, UModelIndex(), Types::Image);
    const UModelIndex table = add(model, 0, 0x80, image);
    const UModelIndex volume = add(model, 0x80, 0x108, image, Types::Volume);
    const UModelIndex file =
        model.addItem(0, Types::File, EFI_FV_FILETYPE_DRIVER, UString("file"), UString(), UString(),
                      UByteArray(sizeof(EFI_FFS_FILE_HEADER), '\x5A'),
                      UByteArray(0x100 - sizeof(EFI_FFS_FILE_HEADER), '\x5A'), UByteArray(), volume);
    (void)add(model, 0x100, 8, volume, Types::FreeSpace);
    context.verifyLater(ItemLists::EfiExecutables, add(model, 0, 0x40, file, Types::Section));
    cover(model, table, 0x80, 0x110, IntegrityResults::Valid);
    findCoveredItems(&model, image);
    const size_t before = context.messageCount();
    reportUncoveredVolumes(context, image);
    CHECK(context.messageCount() == before);
}

TEST_CASE("Volumes that only hashes protect are reported when signatures protect others")
{
    const std::string title = "Root of trust\n";
    const struct {
        std::string name;
        UINT32 signedSize; // From the start of the image on, 0 without a signature
        UINT8 signatureResult;
        UINT8 mechanism; // Of the table with the hash of the second volume
        std::string info;
        bool isReported;
        bool isCopy; // The second volume is a copy of the first one
    } cases[] = {
        { "a hash in unsigned bytes", 0x200, IntegrityResults::Valid, IntegrityMechanisms::DellRanges,
          "Protected by a signature: 1 volume with executables\n"
          "Protected only by hashes that no known signature covers: 1 volume with executables\n",
          true, false },
        { "a copy of a signed volume", 0x200, IntegrityResults::Valid, IntegrityMechanisms::DellRanges,
          "Protected by a signature: 1 volume with executables\n", false, true },
        { "a hash in signed bytes", 0x300, IntegrityResults::Valid, IntegrityMechanisms::DellRanges,
          "Protected by a signature: 2 volumes with executables\n", false, false },
        { "a table with a signature of its own", 0x200, IntegrityResults::Valid,
          IntegrityMechanisms::LenovoTcpaBlock,
          "Protected by a signature: 1 volume with executables\n"
          "Protected by hashes with an unverified signature: 1 volume with executables\n",
          false, false },
        { "a hash in bytes with an invalid signature", 0x300, IntegrityResults::Invalid,
          IntegrityMechanisms::DellRanges,
          "Protected by hashes under an invalid hash or signature: 1 volume with executables\n", false, false },
        { "a table with an invalid signature of its own", 0x300, IntegrityResults::Invalid,
          IntegrityMechanisms::LenovoTcpaBlock,
          "Protected by hashes under an invalid hash or signature: 1 volume with executables\n", false, false },
        { "no signature", 0, IntegrityResults::Valid, IntegrityMechanisms::DellRanges,
          "Protected by hashes in an image without known signatures: 1 volume with executables\n", false, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        TreeModel model;
        ParserContext context(&model);
        const UModelIndex image = add(model, 0, 0x400, UModelIndex(), Types::Image);
        const UModelIndex first = add(model, 0, 0x200, image, Types::Volume);
        const UModelIndex table = add(model, 0x200, 0x100, image);
        const UModelIndex second = add(model, 0x300, 0x100, image, Types::Volume);
        const UModelIndex volumes[] = { first, second };
        if (cases[i].isCopy) {
            VOLUME_COPY_RECORD copyRecord = { };
            copyRecord.base = model.base(first);
            model.addRecord(second, copyRecord);
        }
        for (int j = 0; j < 2; j++) {
            const UModelIndex driver =
                model.addItem(0, Types::File, EFI_FV_FILETYPE_DRIVER, UString("file"), UString(), UString(),
                              UByteArray(), UByteArray(0x80, '\x5A'), UByteArray(), volumes[j]);
            context.verifyLater(ItemLists::EfiExecutables, add(model, 0, 0x40, driver, Types::Section));
        }
        if (cases[i].signedSize != 0)
            cover(model, image, 0, cases[i].signedSize, cases[i].signatureResult,
                  IntegrityMechanisms::AcmSignature);
        cover(model, table, 0x300, 0x100, IntegrityResults::Valid, cases[i].mechanism);
        findCoveredItems(&model, image);
        const size_t before = context.messageCount();
        context.securityInfo = UString("Other texts\n");
        reportUnsignedHashes(context, image);
        CHECK(str(context.securityInfo) == title + cases[i].info + "\nOther texts\n");
        const std::vector<Message> messages = context.getMessages();
        const size_t count = cases[i].isReported ? 1 : 0;
        REQUIRE(messages.size() - before == count);
        if (!cases[i].isReported)
            continue;
        CHECK(messages.back().level == MessageLevels::Warning);
        CHECK(messages.back().number == ImageMessages::HashesNotSigned);
        CHECK(messages.back().index == second);
        CHECK(str(messages.back().text)
              == "1 volume with executables is protected only by hashes that no known signature covers, "
                 "at base 300h");
    }
}

TEST_CASE("Executables next to a variable store are reported, also in an image without hashes")
{
    const struct {
        std::string name;
        UByteArray guid; // Of the file with the store
        UINT8 fileType;
        UINT8 itemType; // Of what is in it
        bool isNested;  // The executable is in a volume inside of the volume with the store
        bool isReported;
    } cases[] = {
        { "store", NVRAM_NVAR_STORE_FILE_GUID, EFI_FV_FILETYPE_RAW, Types::NvarEntry, false, true },
        { "other data", NVRAM_NVAR_STORE_FILE_GUID, EFI_FV_FILETYPE_RAW, Types::Padding, false, false },
        { "default values", NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID, EFI_FV_FILETYPE_RAW, Types::NvarEntry,
          false, false },
        { "default values of the boot block", NVRAM_NVAR_BB_DEFAULTS_FILE_GUID, EFI_FV_FILETYPE_RAW,
          Types::NvarEntry, false, false },
        { "default values in a section", NVRAM_NVAR_STORE_FILE_GUID, EFI_FV_FILETYPE_FREEFORM, Types::NvarEntry,
          false, false },
        { "executable in a volume of its own", NVRAM_NVAR_STORE_FILE_GUID, EFI_FV_FILETYPE_RAW, Types::NvarEntry,
          true, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        TreeModel model;
        ParserContext context(&model);
        const UModelIndex image = add(model, 0, 0x400, UModelIndex(), Types::Image);
        const UModelIndex volume = add(model, 0x100, 0x300, image, Types::Volume);
        const UModelIndex store =
            model.addItem(0, Types::File, cases[i].fileType, UString("file"), UString(), UString(), cases[i].guid,
                          UByteArray(0xF0, '\x5A'), UByteArray(), volume);
        (void)add(model, 0, 0x20, store, cases[i].itemType);
        UModelIndex parent = volume;
        if (cases[i].isNested)
            parent = add(model, 0x100, 0x200, volume, Types::Volume);
        const UINT32 offset = cases[i].isNested ? 0 : 0x100;
        const UModelIndex driver =
            model.addItem(offset, Types::File, EFI_FV_FILETYPE_DRIVER, UString("file"), UString(), UString(),
                          UByteArray(), UByteArray(0x100, '\x5A'), UByteArray(), parent);
        context.verifyLater(ItemLists::EfiExecutables, add(model, 0, 0x40, driver, Types::Section));
        const size_t before = context.messageCount();
        reportWritableExecutables(context);
        const std::vector<Message> messages = context.getMessages();
        const size_t count = cases[i].isReported ? 1 : 0;
        REQUIRE(messages.size() - before == count);
        if (!cases[i].isReported)
            continue;
        CHECK(messages.back().level == MessageLevels::Warning);
        CHECK(messages.back().number == ImageMessages::ExecutablesNextToVariables);
        CHECK(messages.back().index == volume);
        CHECK(str(messages.back().text)
              == "Volume with 1 executable also holds a variable store, so it stays writable");
    }
}

// An image with a driver in a covered volume at 100h, and behind it the volumes of the test, 200h bytes each
struct VolumesWithoutCode {
    TreeModel model;
    ParserContext context;
    UModelIndex image;
    UModelIndex table;

    VolumesWithoutCode() : context(&model)
    {
        image = add(model, 0, 0x1000, UModelIndex(), Types::Image);
        table = add(model, 0, 0x100, image);
        const UModelIndex driver = addFile(addVolume(Subtypes::Ffs2Volume, 0x100), EFI_FV_FILETYPE_DRIVER);
        context.verifyLater(ItemLists::EfiExecutables, add(model, 0, 0x40, driver, Types::Section));
    }

    UModelIndex addVolume(const UINT8 subtype, const UINT32 base)
    {
        return model.addItem(base, Types::Volume, subtype, UString("volume"), UString(), UString(), UByteArray(),
                             UByteArray(0x200, '\x5A'), UByteArray(), image);
    }

    UModelIndex addFile(const UModelIndex & volume, const UINT8 type)
    {
        const int headerSize = sizeof(EFI_FFS_FILE_HEADER);
        return model.addItem(0, Types::File, type, UString("file"), UString(), UString(),
                             UByteArray(headerSize, '\x5A'), UByteArray(0x200 - headerSize, '\x5A'), UByteArray(),
                             volume);
    }

    // The text of the message about the volumes, empty if there is none
    std::string messageText(UModelIndex & index)
    {
        findCoveredItems(&model, image);
        reportUncoveredVolumes(context, image);
        std::string text;
        const std::vector<Message> messages = context.getMessages();
        for (size_t i = 0; i < messages.size(); i++) {
            if (messages[i].number != ImageMessages::OtherVolumesNotCovered)
                continue;
            CHECK(text.empty());
            CHECK(messages[i].level == MessageLevels::Warning);
            text = str(messages[i].text);
            index = messages[i].index;
        }
        return text;
    }
};

TEST_CASE("Uncovered volumes without executables get one message for the image")
{
    VolumesWithoutCode test;
    cover(test.model, test.table, 0x100, 0x200, IntegrityResults::Valid);
    // Covered up to behind the header, where the firmware stops, so nothing can be added
    (void)add(test.model, 0, 0x200, test.addVolume(Subtypes::Ffs2Volume, 0x300), Types::FreeSpace);
    cover(test.model, test.table, 0x300, 0x18, IntegrityResults::Valid);
    const UModelIndex empty = test.addVolume(Subtypes::Ffs3Volume, 0x500);
    (void)add(test.model, 0, 0x200, empty, Types::FreeSpace);
    (void)test.addFile(test.addVolume(Subtypes::PhoenixVolume, 0x700), EFI_FV_FILETYPE_RAW);
    // The firmware looks for no files in these
    (void)add(test.model, 0, 0x200, test.addVolume(Subtypes::NvramVolume, 0x900), Types::FreeSpace);
    (void)add(test.model, 0, 0x200, test.addVolume(Subtypes::AppleMicrocodeVolume, 0xB00), Types::FreeSpace);
    const UModelIndex removed = test.addVolume(Subtypes::Ffs2Volume, 0xD00);
    (void)add(test.model, 0, 0x200, removed, Types::FreeSpace);
    test.model.setAction(removed, Actions::Remove);
    // A volume in compressed data belongs to the item that holds the data
    const UModelIndex packed = add(test.model, 0xF00, 0x100, test.image, Types::Section);
    test.model.setCompressed(packed, true);
    test.model.setUncompressedData(packed, UByteArray(0x200, '\x5A'));
    const UModelIndex inside =
        test.model.addItem(0, Types::Volume, Subtypes::Ffs2Volume, UString("volume"), UString(), UString(),
                           UByteArray(), UByteArray(0x200, '\x5A'), UByteArray(), packed);
    test.model.setCompressed(inside, true);
    (void)add(test.model, 0, 0x200, inside, Types::FreeSpace);
    UModelIndex index;
    CHECK(
        test.messageText(index)
        == "2 volumes without executables are not covered by any known hash or signature, the first at base 500h");
    CHECK(index == empty);
}

TEST_CASE("The message about a single uncovered volume without executables is in the singular")
{
    VolumesWithoutCode test;
    cover(test.model, test.table, 0x100, 0x200, IntegrityResults::Valid);
    (void)add(test.model, 0, 0x200, test.addVolume(Subtypes::Ffs2Volume, 0x300), Types::FreeSpace);
    UModelIndex index;
    CHECK(test.messageText(index)
          == "1 volume without executables is not covered by any known hash or signature, at base 300h");
}

TEST_CASE("Volumes without executables aren't reported when no executable of the image is covered")
{
    VolumesWithoutCode test;
    (void)add(test.model, 0, 0x200, test.addVolume(Subtypes::Ffs2Volume, 0x300), Types::FreeSpace);
    cover(test.model, test.table, 0x300, 0x10, IntegrityResults::Valid);
    UModelIndex index;
    CHECK(test.messageText(index).empty());
}

TEST_CASE("An uncovered volume with executables and one without them have a message each")
{
    VolumesWithoutCode test;
    cover(test.model, test.table, 0x100, 0x200, IntegrityResults::Valid);
    (void)add(test.model, 0, 0x200, test.addVolume(Subtypes::Ffs2Volume, 0x300), Types::FreeSpace);
    const UModelIndex driver = test.addFile(test.addVolume(Subtypes::Ffs2Volume, 0x500), EFI_FV_FILETYPE_DRIVER);
    test.context.verifyLater(ItemLists::EfiExecutables, add(test.model, 0, 0x40, driver, Types::Section));
    findCoveredItems(&test.model, test.image);
    reportUncoveredVolumes(test.context, test.image);
    CHECK(test.context.getMessages().size() == 2);
}

TEST_CASE("A volume with uncovered executables doesn't count as one without them")
{
    VolumesWithoutCode test;
    cover(test.model, test.table, 0x100, 0x200, IntegrityResults::Valid);
    const UModelIndex driver = test.addFile(test.addVolume(Subtypes::Ffs2Volume, 0x300), EFI_FV_FILETYPE_DRIVER);
    test.context.verifyLater(ItemLists::EfiExecutables, add(test.model, 0, 0x40, driver, Types::Section));
    UModelIndex index;
    CHECK(test.messageText(index).empty());
}
}
