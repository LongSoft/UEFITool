/* treemodel_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include <cstring>
#include <vector>

#include "unit_tests.h"
#include "../../common/records.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"

#if defined(UNIT_TESTS_QTTEST)
#include <QAbstractItemModelTester>
#endif

namespace {

static UModelIndex add(TreeModel & model, const char* name, const UModelIndex & at,
                       UINT8 mode = CREATE_MODE_APPEND)
{
    return model.addItem(0, Types::Padding, 0, UString(name), UString(), UString(), UByteArray(), ba("x"),
                         UByteArray(), at, mode);
}

// Where to search in a body of 100h bytes with children at these places of it, which have 10h bytes each
static std::string rangesAround(const std::vector<UINT32> & places, const UINT32 patternSize)
{
    TreeModel model;
    const UByteArray header(0x20, 'h');
    const UModelIndex parent = model.addItem(0, Types::Padding, 0, UString("parent"), UString(), UString(), header,
                                             UByteArray(0x100, 'b'), UByteArray());
    for (size_t i = 0; i < places.size(); i++)
        model.addItem((UINT32)header.size() + places[i], Types::Padding, 0, UString("child"), UString(), UString(),
                      header.left(8), header.left(8), UByteArray(), parent);
    const std::vector<std::pair<UINT32, UINT32>> ranges =
        rangesBetweenChildren(&model, parent, 0x100, patternSize);
    std::string text;
    for (size_t i = 0; i < ranges.size(); i++)
        text += str(usprintf("%Xh-%Xh ", ranges[i].first, ranges[i].second));
    return text;
}

static std::string childNames(const TreeModel & model, const UModelIndex & parent)
{
    std::string names;
    for (int i = 0; i < model.rowCount(parent); i++)
        names += (i ? "," : "") + str(model.name(model.index(i, 0, parent)));
    return names;
}

TEST_CASE("A pattern is searched for in a body only where it isn't all in one of the items below")
{
    CHECK(rangesAround(std::vector<UINT32>(), 4) == "0h-100h ");
    // A match can end up to 3 bytes behind the start of a child, and begin up to 3 bytes in front of its end
    CHECK(rangesAround(std::vector<UINT32>(1, 0x40), 4) == "0h-43h 4Dh-100h ");
    CHECK(rangesAround(std::vector<UINT32>(1, 0x40), 1) == "0h-40h 50h-100h ");
    CHECK(rangesAround(std::vector<UINT32>(1, 0), 4) == "Dh-100h ");
    CHECK(rangesAround(std::vector<UINT32>(1, 0xF0), 4) == "0h-F3h FDh-100h ");
    std::vector<UINT32> neighbors(1, 0x40);
    neighbors.push_back(0x50);
    CHECK(rangesAround(neighbors, 4) == "0h-43h 4Dh-53h 5Dh-100h ");
    // A pattern longer than a child can begin in front of it and end behind it, and no match is in two ranges
    CHECK(rangesAround(neighbors, 0x20) == "0h-5Fh 40h-6Fh 50h-100h ");
}

TEST_CASE("Rows and parents stay consistent when items are inserted before others")
{
    TreeModel model;
    const UModelIndex root = add(model, "root", UModelIndex());
    const UModelIndex b = add(model, "b", root);
    add(model, "d", root);
    add(model, "a", root, CREATE_MODE_PREPEND);
    add(model, "c", b, CREATE_MODE_AFTER);
    // b was appended as row 0 and has moved to row 1 since then
    const UModelIndex g = add(model, "g", b);

    CHECK(childNames(model, root) == "a,b,c,d");
    for (int i = 0; i < model.rowCount(root); i++) {
        const UModelIndex child = model.index(i, 0, root);
        CHECK(child.row() == i);
        CHECK(model.parent(child) == root);
    }
    CHECK(model.parent(g).row() == 1);
    CHECK(str(model.name(model.parent(g))) == "b");
    CHECK(!model.index(model.rowCount(root), 0, root).isValid());
}

TEST_CASE("An item put beside another one is packed when their parent is, not when its neighbor is")
{
    const UINT8 modes[] = { CREATE_MODE_BEFORE, CREATE_MODE_AFTER };
    for (int isParentPacked = 0; isParentPacked < 2; isParentPacked++) {
        for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
            CAPTURE(isParentPacked);
            CAPTURE((int)modes[i]);
            TreeModel model;
            const UModelIndex parent = add(model, "parent", UModelIndex());
            model.setCompressed(parent, isParentPacked != 0);
            const UModelIndex neighbor = add(model, "neighbor", parent);
            model.setCompressed(neighbor, isParentPacked == 0);
            const UModelIndex added = add(model, "added", neighbor, modes[i]);
            REQUIRE(model.parent(added) == parent);
            CHECK(model.compressed(added) == (isParentPacked != 0));
            CHECK(model.compressed(neighbor) == (isParentPacked == 0));
        }
    }
}

TEST_CASE("Size getters return 0 for an invalid index")
{
    const TreeModel model;
    CHECK(model.fullSize(UModelIndex()) == 0);
    CHECK(model.headerSize(UModelIndex()) == 0);
    CHECK(model.bodySize(UModelIndex()) == 0);
    CHECK(model.tailSize(UModelIndex()) == 0);
}

TEST_CASE("A line added to an info gets one line break before it, never two")
{
    TreeModel model;
    const UModelIndex item = add(model, "item", UModelIndex());
    model.addInfoLine(item, UString("First"));
    CHECK(str(model.info(item)) == "First");
    model.addInfoLine(item, UString("Second"));
    CHECK(str(model.info(item)) == "First\nSecond");
    // An info can end in a line break, as the reset vector lines of a volume top file do
    model.addInfo(item, UString("\n"));
    model.addInfoLine(item, UString("Third"));
    CHECK(str(model.info(item)) == "First\nSecond\nThird");
}

// A record of a made-up kind, laid out as the record structures of records.h are
struct TestRecord {
    UINT32 a;
    UINT32 b;
    enum { kind = 7 };
};

static UByteArray bytesOf(const TestRecord & record)
{
    return UByteArray(reinterpret_cast<const char*>(&record), (int)sizeof(record));
}

TEST_CASE("Only items whose bytes are in the image are inImage")
{
    TreeModel model;
    const UModelIndex root = add(model, "root", UModelIndex());
    const UModelIndex child = add(model, "child", root);
    const UModelIndex boundary = add(model, "boundary", root);
    model.setCompressed(boundary, true);
    const UModelIndex inside = add(model, "inside", boundary);
    REQUIRE(model.compressed(inside));
    CHECK(model.inImage(root));
    CHECK(model.inImage(child));
    // The item where compressed data begins holds the compressed bytes of the image, its children don't
    CHECK(model.inImage(boundary));
    CHECK_FALSE(model.inImage(inside));
    CHECK_FALSE(model.inImage(UModelIndex()));
}

TEST_CASE("The item at a place is found among any children, whatever their order")
{
    TreeModel model;
    const UModelIndex image = model.addItem(0, Types::Image, Subtypes::UefiImage, "Image", UString(), UString(),
                                            UByteArray(4, 'H'), UByteArray(0x60, 'B'), UByteArray());
    // The offsets count from the start of the parent, header included. No child holds the bytes from 40h on
    const struct {
        UINT32 offset;
        int size;
        UINT8 mode;
    } children[] = { { 0x14, 0x10, CREATE_MODE_APPEND },
                     { 0x24, 0x04, CREATE_MODE_APPEND },
                     { 0x04, 0x10, CREATE_MODE_PREPEND },
                     { 0x30, 0x10, CREATE_MODE_APPEND } };
    std::vector<UModelIndex> added;
    for (size_t i = 0; i < 4; i++) {
        added.push_back(model.addItem(children[i].offset, Types::Padding, Subtypes::DataPadding, "P", UString(),
                                      UString(), UByteArray(), UByteArray(children[i].size, 'P'), UByteArray(),
                                      image, children[i].mode));
    }
    const struct {
        UINT32 base;
        int child; // -1 for the image alone
    } places[] = {
        { 0x00, -1 }, { 0x03, -1 }, { 0x04, 2 },  { 0x13, 2 }, { 0x14, 0 }, { 0x23, 0 },  { 0x24, 1 },
        { 0x27, 1 },  { 0x28, -1 }, { 0x2F, -1 }, { 0x30, 3 }, { 0x3F, 3 }, { 0x40, -1 }, { 0x1000, -1 }
    };
    for (size_t round = 0; round < 2; round++) {
        CAPTURE(round);
        for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
            CAPTURE(i);
            UINT32 offset = 0;
            const UModelIndex found = model.findByBase(places[i].base, UModelIndex(), &offset);
            if (places[i].child < 0) {
                CHECK_FALSE(found.isValid());
                CHECK(offset == places[i].base);
                continue;
            }
            // The rows of the items changed since they were added
            CHECK(found.internalPointer() == added[(size_t)places[i].child].internalPointer());
            CHECK(offset == places[i].base - children[places[i].child].offset);
        }
        // An item that overlaps the others doesn't take their places, as it comes behind them
        model.addItem(0x04, Types::Image, Subtypes::UefiImage, "Found later", UString(), UString(), UByteArray(),
                      UByteArray(0x24, 'I'), UByteArray(), image);
    }
    TreeModel empty;
    CHECK_FALSE(empty.findByBase(0).isValid());
}

TEST_CASE("Items in the image and in data the PSP decompresses have fixed addresses, others don't")
{
    TreeModel model;
    const UModelIndex root = add(model, "root", UModelIndex());
    const UModelIndex boundary = add(model, "boundary", root);
    model.setCompressed(boundary, true);
    model.setUncompressedData(boundary, ba("abcd"));
    const UModelIndex inside = add(model, "inside", boundary);
    const UModelIndex nested = add(model, "nested", inside);
    model.setUncompressedData(nested, ba("ef"));
    const UModelIndex deeper = add(model, "deeper", nested);
    CHECK(model.hasFixedAddress(root));
    CHECK(model.hasFixedAddress(boundary));
    CHECK_FALSE(model.hasFixedAddress(inside));
    CHECK_FALSE(model.hasFixedAddress(UModelIndex()));

    // Data the PSP decompresses before the x86 side starts has fixed addresses, but data decompressed again
    // inside it doesn't
    PSP_DECOMPRESSION_RECORD pspRecord = { };
    pspRecord.destination = 0x9BFFFE0;
    REQUIRE(model.addRecord(boundary, pspRecord));
    CHECK(model.hasFixedAddress(inside));
    CHECK(model.hasFixedAddress(nested));
    CHECK_FALSE(model.hasFixedAddress(deeper));
}

TEST_CASE("Records keep their order and read back by kind")
{
    TreeModel model;
    const UModelIndex item = add(model, "item", UModelIndex());
    const TestRecord first = { 1, 2 };
    const TestRecord second = { 3, 4 };
    CHECK(model.addRecord(item, first));
    CHECK(model.addRecord(item, 9, ba("xy")));
    CHECK(model.addRecord(item, second));

    CHECK(model.recordCount(item) == 3);
    const std::vector<ItemRecord> all = model.records(item);
    REQUIRE(all.size() == 3);
    CHECK(all[0].kind == 7);
    CHECK(all[0].data == bytesOf(first));
    CHECK(all[1].kind == 9);
    CHECK(all[1].data == ba("xy"));
    CHECK(all[2].kind == 7);
    CHECK(all[2].data == bytesOf(second));
    CHECK(model.records(item, 7).size() == 2);

    TestRecord value = { 0, 0 };
    CHECK(model.record(item, value));
    CHECK(value.a == 1);
    CHECK(value.b == 2);
}

TEST_CASE("An item without a record of a kind reads nothing")
{
    TreeModel model;
    const UModelIndex item = add(model, "item", UModelIndex());
    TestRecord value = { 0, 0 };
    CHECK(!model.record(item, value));
    CHECK(!model.record(UModelIndex(), value));
    CHECK(!model.addRecord(UModelIndex(), 7, ba("12345678")));
    CHECK(model.records(UModelIndex()).empty());
    CHECK(model.recordCount(UModelIndex()) == 0);
}

TEST_CASE("A record shorter than its structure reads as absent")
{
    TreeModel model;
    const UModelIndex item = add(model, "item", UModelIndex());
    CHECK(model.addRecord(item, 7, ba("abc")));
    TestRecord value = { 0, 0 };
    CHECK(!model.record(item, value));
}

TEST_CASE("An item refuses records past the cap and records too large for the size field")
{
    TreeModel model;
    const UModelIndex full = add(model, "full", UModelIndex());
    const TestRecord value = { 1, 2 };
    bool allAdded = true;
    for (UINT32 i = 0; i < MAX_ITEM_RECORDS; i++)
        allAdded = model.addRecord(full, value) && allAdded;
    CHECK(allAdded);
    CHECK(!model.addRecord(full, value));
    CHECK(model.recordCount(full) == MAX_ITEM_RECORDS);
    CHECK(model.records(full).size() == MAX_ITEM_RECORDS);

    const UModelIndex large = add(model, "large", UModelIndex());
    CHECK(!model.addRecord(large, 1, UByteArray(0x10000, 'x')));
    CHECK(model.recordCount(large) == 0);
    CHECK(model.addRecord(large, 1, UByteArray(0xFFFF, 'x')));
    REQUIRE(model.records(large, 1).size() == 1);
    CHECK(model.records(large, 1)[0].data.size() == 0xFFFF);
}

#if defined(UNIT_TESTS_QTTEST)
static std::vector<std::string> testerFailures;

static void collectTesterFailures(QtMsgType type, const QMessageLogContext & context, const QString & message)
{
    if (type != QtDebugMsg && type != QtInfoMsg && context.category && !strcmp(context.category, "qt.modeltest"))
        testerFailures.push_back(message.toStdString());
}

TEST_CASE("Qt's model tester accepts the signals of every insertion mode")
{
    // The tester rechecks the whole model on every signal, which is fine for a model this small
    testerFailures.clear();
    qInstallMessageHandler(collectTesterFailures);
    {
        TreeModel model;
        const QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::Warning);
        const UModelIndex root = add(model, "root", UModelIndex());
        const UModelIndex c = add(model, "c", root);
        add(model, "a", root, CREATE_MODE_PREPEND);
        add(model, "b", c, CREATE_MODE_BEFORE);
        add(model, "d", c, CREATE_MODE_AFTER);
        add(model, "e", root);
        CHECK(childNames(model, root) == "a,b,c,d,e");
    }
    qInstallMessageHandler(nullptr);
    CHECK(testerFailures.empty());
    if (!testerFailures.empty())
        MESSAGE(testerFailures[0]);
}
#endif

}
