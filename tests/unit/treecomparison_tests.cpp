/* treecomparison_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the comparison of an image with the one that changes made of it.
 */

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "../../common/builderfields.h"
#include "../../common/bytereader.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/intel/intel_flash_descriptor.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/intel/intel_microcode.h"
#include "../../common/formats/misc/pictures.h"
#include "../../common/formats/uefi/uefi_acpi.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/treecomparison.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "hashed_images.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("tree comparison");

// The differences, one line for each, with the type of the item from before if there is one
static std::string differencesIn(const Parsed & before, const Parsed & after, const ItemChanges & changes,
                                 const LoggedChanges & logged = LoggedChanges())
{
    TreeComparison comparison(before.model, after.model, changes, logged);
    const std::vector<TreeDifference> found = comparison.find();
    std::string text;
    for (size_t i = 0; i < found.size(); i++) {
        if (found[i].before.isValid())
            text += str(itemTypeToUString(before.model.type(found[i].before))) + " ";
        text += str(found[i].text) + "\n";
    }
    return text;
}

// What a build says that gave a volume another order
static LoggedChanges inOrder(const OtherOrder & order)
{
    LoggedChanges logged;
    logged.otherOrders.push_back(order);
    return logged;
}

// The image that changes make, which has to be possible
static std::string changed(const Parsed & before, const ItemChanges & changes)
{
    std::string image;
    REQUIRE(built(before, changes, image).error == ReplaceErrors::None);
    return image;
}

// A volume with room between its files, and one at the end that has to stay
static std::string volumeWithRoom()
{
    return volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x400),
                    fileWith('C', 0x20, FFS_ATTRIB_FIXED));
}

TEST_CASE("What a list of changes does to the items of a volume is no difference")
{
    const Parsed before(volumeWithRoom());
    const UModelIndex volume = before.model.parent(before.file('A'));
    const std::string file = fileWith('X', 0x30);
    const ItemChanges larger = replacing(before.raw('A'), std::string(0x40, 'Z'), true);
    const ItemChanges other = replacing(before.file('A'), fileWith('Y', 0x40), false);
    const ItemChanges intoVolume = inserting(volume, InsertPlaces::Into, file);
    const ItemChanges cases[] = {
        ItemChanges(),
        larger,
        other,
        removing(before.file('B')),
        inserting(before.file('A'), InsertPlaces::Before, file),
        inserting(before.file('B'), InsertPlaces::Before, file),
        inserting(before.file('B'), InsertPlaces::Behind, file),
        intoVolume,
        together(larger, together(removing(before.file('B')), intoVolume)),
        together(removing(before.file('B')), inserting(before.file('B'), InsertPlaces::Behind, file)),
        together(inserting(before.file('A'), InsertPlaces::Behind, file),
                 inserting(before.file('A'), InsertPlaces::Behind, fileWith('W', 0x10))),
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed after(changed(before, cases[i]));
        CHECK(differencesIn(before, after, cases[i]) == "");
        TreeComparison comparison(before.model, after.model, cases[i]);
        (void)comparison.find();
        CHECK(comparison.itemBefore(after.file('C')) == before.file('C'));
        CHECK(comparison.itemBefore(after.raw('C')) == before.raw('C'));
        CHECK(comparison.itemBefore(after.model.index(0, 0)) == before.model.index(0, 0));
        CHECK_FALSE(comparison.itemBefore(UModelIndex()).isValid());
        if (!cases[i].insertions.empty()) {
            CHECK(comparison.inserted(0) == after.file('X'));
            CHECK(comparison.itemBefore(after.raw('X')) == volume);
        }
    }
}

TEST_CASE("Only the checksum may differ in the blocks of HP that have one over their volume")
{
    const std::string version = std::string("$SIG0F.0A68PVI") + std::string(14, '\0') + std::string(4, '\x11');
    const std::string sum = std::string("$HCS\x11\x11\x11\x11", 8) + std::string(8, '\0');
    const std::string signature = std::string("$HS2") + std::string(12, '\0') + std::string(0x110, '\x5A');
    const struct {
        std::string block;
        size_t changed; // Offset of a byte in the block that is another one in the new image
        bool isDifferent;
    } cases[] = {
        { version, 0x1C, false }, { version, 0x1F, false },  { version, 0x05, true },   { sum, 0x04, false },
        { sum, 0x07, false },     { signature, 0x20, true }, { signature, 0x10, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string & block = cases[i].block;
        std::string image = ffsVolume({ fileWith('A', 0x20) }, 0x1000);
        const size_t offset = image.size() - block.size();
        image.replace(offset, block.size(), block);
        const Parsed before(image);
        image[offset + cases[i].changed] ^= 1;
        const Parsed after(image);
        CHECK((differencesIn(before, after, ItemChanges()) != "") == cases[i].isDifferent);
    }
}

TEST_CASE("A replaced item is found in the new tree, with its data or as a whole")
{
    const Parsed before(volumeWithRoom());
    const ItemChanges changes = together(replacing(before.raw('A'), std::string(0x40, 'Z'), true),
                                         replacing(before.file('B'), fileWith('Y', 0x40), false));
    const Parsed after(changed(before, changes));
    TreeComparison comparison(before.model, after.model, changes);
    CHECK(comparison.find().empty());
    CHECK(comparison.replaced(0) == after.raw('A'));
    CHECK(comparison.replaced(1) == after.file('Y'));
    CHECK(comparison.itemBefore(after.file('Y')) == before.file('B'));
    CHECK(comparison.itemBefore(after.raw('Y')) == before.file('B'));
    CHECK_FALSE(comparison.replaced(2).isValid());
    CHECK_FALSE(comparison.inserted(0).isValid());
}

TEST_CASE("A copy of a file goes into the volume where the file with its GUID isn't the old one")
{
    const Parsed before(volumeWithRoom());
    const UModelIndex volume = before.model.parent(before.file('A'));
    const ItemChanges changes = inserting(volume, InsertPlaces::Into, fileWith('B', 0x30));
    const Parsed after(changed(before, changes));
    TreeComparison comparison(before.model, after.model, changes);
    CHECK(comparison.find().empty());
    const UModelIndex copy = comparison.inserted(0);
    REQUIRE(copy.isValid());
    CHECK(copy != after.file('B'));
    CHECK(after.model.bodySize(after.model.index(0, 0, copy)) == 0x30);
    CHECK(comparison.itemBefore(after.file('B')) == before.file('B'));
}

TEST_CASE("Sections that go into a file are behind the others")
{
    const Parsed before(volumeWithRoom());
    const std::string name = ffsSection(EFI_SECTION_USER_INTERFACE, std::string("n\0\0\0", 4));
    const ItemChanges changes = together(inserting(before.file('A'), InsertPlaces::Into, name),
                                         inserting(before.raw('B'), InsertPlaces::Before, name));
    const Parsed after(changed(before, changes));
    TreeComparison comparison(before.model, after.model, changes);
    CHECK(comparison.find().empty());
    CHECK(comparison.inserted(0) == after.model.index(1, 0, after.file('A')));
    CHECK(comparison.inserted(1) == after.model.index(0, 0, after.file('B')));
}

TEST_CASE("An empty pad file that is inserted is room like any other")
{
    const Parsed before(volumeWithRoom());
    const ItemChanges changes = inserting(before.file('A'), InsertPlaces::Behind, padFile(0x40));
    const Parsed after(changed(before, changes));
    TreeComparison comparison(before.model, after.model, changes);
    CHECK(comparison.find().empty());
    CHECK_FALSE(comparison.inserted(0).isValid());
}

TEST_CASE("Items that no change explains are differences, on the items from before")
{
    const Parsed before(volumeWithRoom());
    const ItemChanges none;
    const ItemChanges larger = replacing(before.raw('A'), std::string(0x40, 'A'), true);
    const ItemChanges inserted = inserting(before.file('A'), InsertPlaces::Behind, fileWith('X', 0x20));
    const std::string a = fileWith('A', 0x20);
    const std::string b = fileWith('B', 0x20);
    const std::string c = fileWith('C', 0x20, FFS_ATTRIB_FIXED);
    std::string otherData = b;
    otherData[otherData.size() - 1] = 'Z';
    const std::string largeA = fileWith('A', 0x40);
    const struct {
        std::string image;
        ItemChanges changes;
        std::string found;
    } cases[] = {
        { volumeOf(a, padFile(0x440), c), none, "Volume has 2 items, not 3\nFile is of another kind\n" },
        { volumeOf(b, a, padFile(0x400), c), none, "File is of another kind\nFile is of another kind\n" },
        { volumeOf(a, otherData, padFile(0x400), c), none, "Section has another body, at A0h\n" },
        { volumeOf(largeA, b, padFile(0x400), c), larger, "File has to stay at 4C8h, and isn't there\n" },
        { volumeOf(a, b, padFile(0x400), c), larger, "Section has another body, at 60h\n" },
        { volumeOf(a, b, padFile(0x400), c), inserted,
          "Volume has 3 items, not 4\nis of another kind\nFile is of another kind\n" },
        { ffsVolume(std::vector<std::string> { a, fileWith('X', 0x28), b, padFile(0x3B8), c }), inserted,
          "has another body, at 88h\n" },
        { ffsVolume(
              std::vector<std::string> { a, ffsFile('X', EFI_FV_FILETYPE_RAW, "RAW"), b, padFile(0x3E0), c }),
          inserted, "is of another kind\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        CHECK(differencesIn(before, Parsed(cases[i].image), cases[i].changes) == cases[i].found);
    }
}

TEST_CASE("An item that was to be kept in place and moved is a difference")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x400), fileWith('C', 0x20)));
    ItemChanges changes = replacing(before.raw('A'), std::string(0x40, 'A'), true);
    const Parsed after(changed(before, changes));
    REQUIRE(differencesIn(before, after, changes) == "");
    changes.kept.push_back(before.file('B'));
    CHECK(differencesIn(before, after, changes) == "File has to stay at 88h, and isn't there\n");
}

TEST_CASE("Code is the same when it is linked for its new place, and only then")
{
    const Parsed before(roomyVolumeWithModules(0x820000));
    const std::string module = ffsFile('X', EFI_FV_FILETYPE_PEIM, teLinkedFor(0x1000));
    const ItemChanges cases[] = {
        inserting(before.file('A'), InsertPlaces::Behind, module),
        replacing(before.file('M'), module, false),
        replacing(before.raw('A'), std::string(0x180, 'A'), true),
    };
    const char modules[] = { 'X', 'X', 'M' };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string image = changed(before, cases[i]);
        const Parsed after(image);
        CHECK(differencesIn(before, after, cases[i]) == "");
        // The address in the code, and a byte of it that is none
        const size_t code = after.model.base(after.raw(modules[i])) + sizeof(EFI_COMMON_SECTION_HEADER);
        const size_t places[] = { code + TE_ADDRESS, code + TE_ADDRESS + 0x20 };
        for (size_t k = 0; k < 2; k++) {
            CAPTURE(k);
            std::string wrong = image;
            wrong[places[k]] = (char)(wrong[places[k]] + 1);
            CHECK(differencesIn(before, Parsed(wrong), cases[i]).find("has another body") != std::string::npos);
        }
    }
}

TEST_CASE("Only the bytes count where a raw area got other data, not the items the parser finds in it")
{
    const std::string first = volumeOf(fileWith('A', 0x20), fileWith('B', 0x20));
    const std::string gap(0x1000, 'U');
    const std::string image = first + gap + volumeOf(fileWith('C', 0x20), fileWith('D', 0x20));
    const Parsed before(image);
    const UModelIndex volume = before.model.parent(before.file('A'));
    REQUIRE(before.model.rowCount(before.model.index(0, 0)) == 3);
    const ItemChanges changes = replacing(volume, std::string(first.size(), 'U'), false);
    const Parsed after(changed(before, changes));
    REQUIRE(after.model.rowCount(after.model.index(0, 0)) == 2);
    TreeComparison comparison(before.model, after.model, changes);
    CHECK(comparison.find().empty());
    CHECK(comparison.replaced(0) == after.model.index(0, 0, after.model.index(0, 0)));
    CHECK(comparison.itemBefore(after.file('D')) == before.file('D'));

    std::string wrong = changed(before, changes);
    wrong[first.size() + 0x10] = 'V';
    CHECK(differencesIn(before, Parsed(wrong), changes) == "Padding has another body, at 200h\n");
}

// A BMP picture with this many rows of four pixels
static std::string picture(const UINT32 rows, const char color)
{
    const UINT32 dataOffset = 0x36;
    std::string bytes("BM");
    bytes.resize(dataOffset, '\0');
    bytes.resize(dataOffset + rows * 16, color);
    put(bytes, offsetof(BMP_HEADER, FileSize), bytes.size(), 4);
    put(bytes, offsetof(BMP_HEADER, DataOffset), dataOffset, 4);
    put(bytes, offsetof(BMP_HEADER, InfoSize), dataOffset - offsetof(BMP_HEADER, InfoSize), 4);
    put(bytes, offsetof(BMP_HEADER, Width), 4, 4);
    put(bytes, offsetof(BMP_HEADER, Height), rows, 4);
    put(bytes, offsetof(BMP_HEADER, Planes), 1, 2);
    put(bytes, offsetof(BMP_HEADER, BitsPerPixel), 32, 2);
    return bytes;
}

TEST_CASE("Pictures of another size in a section move the data behind them")
{
    const auto dataWith = [](const std::string & first, const std::string & second) {
        return first + std::string(0x30, 'U') + second + std::string(0x21, 'V');
    };
    const std::string data = dataWith(picture(4, 'a'), picture(6, 'b'));
    const Parsed before(
        volumeOf(ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data)), fileWith('B', 0x20)));
    const UModelIndex section = before.model.index(0, 0, before.file('A'));
    REQUIRE(before.model.rowCount(section) == 4);
    const UINT32 rows[] = { 1, 4, 9 };
    for (size_t i = 0; i < 3; i++) {
        for (size_t k = 0; k < 3; k++) {
            CAPTURE(i);
            CAPTURE(k);
            const std::string first = picture(rows[i], 'c');
            const std::string second = picture(rows[k], 'd');
            const ItemChanges changes = together(replacing(before.model.index(0, 0, section), first, false),
                                                 replacing(before.model.index(2, 0, section), second, false));
            const std::string image = changed(before, changes);
            const Parsed after(image);
            const UModelIndex newSection = after.model.index(0, 0, after.file('A'));
            CHECK((byteString(after.model.body(newSection)) == dataWith(first, second)));
            TreeComparison comparison(before.model, after.model, changes);
            CHECK(comparison.find().empty());
            CHECK(comparison.replaced(0) == after.model.index(0, 0, newSection));
            CHECK(comparison.replaced(1) == after.model.index(2, 0, newSection));
            CHECK(comparison.itemBefore(after.model.index(3, 0, newSection)) == before.model.index(3, 0, section));

            // A change behind them is one all the same
            std::string wrong = image;
            wrong[wrong.find("VVV") + 0x20] = 'W';
            CHECK(differencesIn(before, Parsed(wrong), changes).find("Padding has another body, at ") == 0);
        }
    }
}

TEST_CASE("The length in the header of an ACPI table is no difference when its body has another size")
{
    const std::string revision("\x01\0\0\0", 4);
    const auto imageWith = [&](const size_t size, const size_t statedSize) {
        std::string table = acpiTable("SSDT", size, 2, "OEMID TABLE_ID", revision, "INTL", revision);
        put(table, offsetof(EFI_ACPI_DESCRIPTION_HEADER, Length), statedSize, 4);
        const std::string section = ffsSection(EFI_SECTION_RAW, table);
        return volumeOf(ffsFile('A', EFI_FV_FILETYPE_FREEFORM, section), fileWith('B', 0x20));
    };
    const Parsed before(imageWith(0x40, 0x40));
    const UModelIndex table = before.model.index(0, 0, before.model.index(0, 0, before.file('A')));
    REQUIRE(before.model.type(table) == Types::AcpiTable);
    const size_t headerSize = sizeof(EFI_ACPI_DESCRIPTION_HEADER);
    const ItemChanges changes = replacing(table, std::string(0x51 - headerSize, '\0'), true);
    const std::string image = changed(before, changes);
    CHECK((image == imageWith(0x51, 0x51)));
    CHECK(differencesIn(before, Parsed(image), changes).empty());
}

TEST_CASE("Microcode updates move in the room next to them, and that comes and goes")
{
    const std::string first = microcodeFor(0x906EA, 0x400);
    const std::string second = microcodeFor(0x906EB, 0x400);
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const Parsed before(microcodeImage({ first, second }, 0x400, false, { 0, 0x400 }));
    const ItemChanges changes = replacing(before.model.findByBase(MICROCODE_FILE_BODY), larger, false);
    // Without room any more, and with some of it between the updates
    const Parsed full(microcodeImage({ larger, second }, 0, false, { 0, 0x800 }));
    CHECK(differencesIn(before, full, changes) == "");
    const Parsed roomy(microcodeImage({ larger, second }, 0x400, false, { 0, 0x800 }));
    const ItemChanges smaller = replacing(roomy.model.findByBase(MICROCODE_FILE_BODY), first, false);
    const Parsed withGap(
        microcodeImage({ first, std::string(0x400, '\xFF'), second }, 0x400, false, { 0, 0x800 }));
    CHECK(differencesIn(roomy, withGap, smaller) == "");

    TreeComparison comparison(before.model, full.model, changes);
    REQUIRE(comparison.find().empty());
    CHECK(comparison.replaced(0) == full.model.findByBase(MICROCODE_FILE_BODY));
    CHECK(comparison.itemBefore(full.model.findByBase(MICROCODE_FILE_BODY + 0x800))
          == before.model.findByBase(MICROCODE_FILE_BODY + 0x400));

    // Room is the only thing that can go
    const Parsed otherUpdate(microcodeImage({ larger, first }, 0, false, { 0, 0x800 }));
    CHECK(differencesIn(before, otherUpdate, changes) == "Intel microcode has another body, at 1800h\n");
    const Parsed otherData(microcodeImage({ first, second }, 0x400, false, { 0, 0x400 }));
    CHECK(differencesIn(before, otherData, changes) == "Intel microcode has another body, at 1000h\n");
}

TEST_CASE("Room in front of data that the parser doesn't know is one item with it")
{
    const std::string first = microcodeFor(0x906EA, 0x400);
    const std::string second = microcodeFor(0x906EB, 0x800);
    const std::string smaller = microcodeFor(0x906EB, 0x400);
    const std::string room(0x400, '\xFF');
    const std::string data(0x200, '\xAA');
    const std::vector<UINT32> entries = { 0, 0x400 };
    const Parsed without(microcodeImage({ first, second, data }, 0x400, false, entries));
    const Parsed with(microcodeImage({ first, smaller, room + data }, 0x400, false, entries));
    const ItemChanges shrunk = replacing(without.model.findByBase(MICROCODE_FILE_BODY + 0x400), smaller, false);
    const ItemChanges grown = replacing(with.model.findByBase(MICROCODE_FILE_BODY + 0x400), second, false);
    CHECK(differencesIn(without, with, shrunk) == "");
    CHECK(differencesIn(with, without, grown) == "");

    // The data itself stays as it is, and where it is
    const Parsed moved(microcodeImage({ first, smaller, data + room }, 0x400, false, entries));
    CHECK(differencesIn(without, moved, shrunk) == "Padding has another body, at 1800h\n");
    const Parsed other(
        microcodeImage({ first, smaller, room + std::string(0x200, '\xAB') }, 0x400, false, entries));
    CHECK(differencesIn(without, other, shrunk) == "Padding has another body, at 1800h\n");
    const Parsed notEmpty(
        microcodeImage({ first, smaller, std::string(0x400, '\xAC') + data }, 0x400, false, entries));
    CHECK(differencesIn(without, notEmpty, shrunk) == "Padding has another body, at 1800h\n");
}

static UModelIndex addPart(TreeModel & model, const UINT32 offset, const UINT8 type, const UINT8 subtype,
                           const std::string & bytes, const UModelIndex & parent = UModelIndex())
{
    return model.addItem(offset, type, subtype, itemTypeToUString(type), UString(), UString(), UByteArray(),
                         toBytes(bytes), UByteArray(), parent);
}

// A microcode update, some room and data in a padding that has to stay, and the empty bytes up to the end
static void addUpdateAndData(TreeModel & model, const UINT32 updateSize, const UINT32 roomSize)
{
    const std::string update = microcodeFor(0x906EA, updateSize);
    const std::string data = std::string(roomSize, '\xFF') + std::string(0x200, '\xAA');
    const std::string behind(0x1000 - update.size() - data.size(), '\xFF');
    const UModelIndex root = addPart(model, 0, Types::Image, Subtypes::UefiImage, update + data + behind);
    addPart(model, 0, Types::IntelMicrocode, 0, update, root);
    const UModelIndex padding = addPart(model, updateSize, Types::Padding, Subtypes::DataPadding, data, root);
    PIN_RECORD pinRecord = { };
    pinRecord.reason = PinReasons::NotUnderstood;
    pinRecord.detail = NotUnderstoodCauses::DataPadding;
    REQUIRE(model.addRecord(padding, pinRecord));
    addPart(model, (UINT32)(update.size() + data.size()), Types::Padding, Subtypes::OnePadding, behind, root);
}

TEST_CASE("Data that has to stay and moved with the updates is a difference")
{
    const struct {
        UINT32 room;
        bool isSame;
    } cases[] = { { 0x400, true }, { 0, false }, { 0x100, false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel before;
        TreeModel after;
        addUpdateAndData(before, 0x800, 0);
        addUpdateAndData(after, 0x400, cases[i].room);
        const UModelIndex root = before.index(0, 0);
        const ItemChanges changes = replacing(before.index(0, 0, root), microcodeFor(0x906EA, 0x400), false);
        TreeComparison comparison(before, after, changes);
        const std::vector<TreeDifference> found = comparison.find();
        CHECK(found.empty() == cases[i].isSame);
        if (!found.empty())
            CHECK(found[0].before == before.index(1, 0, root));
    }
}

TEST_CASE("An empty padding can only go where microcode updates are next to it")
{
    const UINT8 types[] = { Types::IntelMicrocode, Types::Volume };
    const std::string data(0x100, 'D');
    const std::string room(0x100, '\xFF');
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        CAPTURE(i);
        TreeModel before;
        const UModelIndex oldRoot = addPart(before, 0, Types::Image, Subtypes::UefiImage, data + room);
        addPart(before, 0, types[i], 0, data, oldRoot);
        addPart(before, 0x100, Types::Padding, Subtypes::OnePadding, room, oldRoot);
        TreeModel after;
        const UModelIndex newRoot = addPart(after, 0, Types::Image, Subtypes::UefiImage, data);
        addPart(after, 0, types[i], 0, data, newRoot);
        const ItemChanges changes = ItemChanges();
        TreeComparison comparison(before, after, changes);
        const std::vector<TreeDifference> found = comparison.find();
        const size_t expected = types[i] == Types::IntelMicrocode ? 0 : 1;
        CHECK(found.size() == expected);
    }
}

TEST_CASE("Each entry of a FIT has to lead to the update that it led to")
{
    const std::string first = microcodeFor(0x906EA, 0x400);
    const std::string larger = microcodeFor(0x906EA, 0x800);
    // The second and the third one are for the same CPU and have the same size
    const std::string second = microcodeFor(0x906EB, 0x400);
    std::string third = second;
    const size_t checksum = offsetof(INTEL_MICROCODE_HEADER, Checksum);
    const UINT32 sum = littleEndianValue<UINT32>(reinterpret_cast<const uint8_t*>(&second[checksum]));
    put(third, offsetof(INTEL_MICROCODE_HEADER, UpdateRevision), 2, 4);
    put(third, checksum, sum - 1, 4);
    const Parsed before(microcodeImage({ first, second, third }, 0x800, false, { 0, 0x400, 0x800, 0x1000 }));
    const ItemChanges changes = replacing(before.model.findByBase(MICROCODE_FILE_BODY), larger, false);
    const std::string wrong = "FIT entry leads to something else than its old update\n";
    const std::string filled = "FIT entry leads to an update now, and didn't before\n";
    const struct {
        std::vector<UINT32> entries;
        std::string differences;
    } cases[] = {
        { { 0, 0x800, 0xC00, 0x1000 }, "" },
        { { 0, 0xC00, 0x800, 0x1000 }, wrong + wrong },
        { { 0, 0x400, 0xC00, 0x1000 }, wrong },     // The old address, in the larger update now
        { { 0, 0x800, 0x1000, 0x1000 }, wrong },    // To room
        { { 0x800, 0x800, 0xC00, 0x1000 }, wrong }, // The replaced one counts as well
        { { 0, 0x800, 0xC00, 0xC00 }, "FIT entry has another header\n" + filled },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed after(microcodeImage({ larger, second, third }, 0x400, false, cases[i].entries));
        CHECK(differencesIn(before, after, changes) == cases[i].differences);
    }

    // Nothing is known of the updates in a file that was replaced as a whole, or of one that became other data
    const Parsed after(microcodeImage({ larger, second, third }, 0x400, false, { 0, 0x400, 0x800, 0x1000 }));
    const std::string file = textOf(after.model.full(after.file('U')));
    CHECK(differencesIn(before, after, replacing(before.file('U'), file, false)) == "");
    const std::string empty(0x400, '\xFF');
    const Parsed without(microcodeImage({ first, empty, third }, 0x800, false, { 0, 0x400, 0x800, 0x1000 }));
    const UModelIndex update = before.model.findByBase(MICROCODE_FILE_BODY + 0x400);
    CHECK(differencesIn(before, without, replacing(update, empty, false)) == "");
}

TEST_CASE("Entries of a FIT keep their updates without the file that tells the addresses")
{
    const std::string first = microcodeFor(0x906EA, 0x400);
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const std::string second = microcodeFor(0x906EB, 0x400);
    const Parsed before(microcodeImage({ first, second }, 0x800, false, { 0, 0x400, 0x1000 }));
    const UINT32 lastByte = before.model.fullSize(before.model.index(0, 0)) - 1;
    const UModelIndex topFile = before.model.findParentOfType(before.model.findByBase(lastByte), Types::File);
    const ItemChanges removed = removing(topFile);
    const ItemChanges both =
        together(removed, replacing(before.model.findByBase(MICROCODE_FILE_BODY), larger, false));
    const Parsed without(changed(before, removed));
    const Parsed withLarger(changed(before, both));
    CHECK(differencesIn(before, without, removed) == "");
    CHECK(differencesIn(before, withLarger, both) == "");

    // An entry that is wrong is still found. The one that leads to room now leads to the second update
    std::string wrong = changed(before, removed);
    const size_t fit = wrong.find("_FIT_");
    REQUIRE(fit != std::string::npos);
    const size_t thirdEntry = fit + 3 * sizeof(INTEL_FIT_ENTRY);
    std::swap_ranges(wrong.begin() + (std::ptrdiff_t)thirdEntry,
                     wrong.begin() + (std::ptrdiff_t)(thirdEntry + sizeof(UINT64)),
                     wrong.begin() + (std::ptrdiff_t)(thirdEntry - sizeof(INTEL_FIT_ENTRY)));
    const std::string differences = differencesIn(before, Parsed(wrong), removed);
    CHECK(differences.find("leads to something else than its old update") != std::string::npos);
    CHECK(differences.find("leads to an update now, and didn't before") != std::string::npos);
}

TEST_CASE("The rest of split data changes with the item it belongs to")
{
    const char* const bytes[] = { "abcd....efgh", "aXcd....efgY", "aXcd....ZfgY" };
    TreeModel models[3];
    for (size_t i = 0; i < 3; i++) {
        const UByteArray image = toBytes(bytes[i]);
        const UString name("part");
        const UString none;
        TreeModel & model = models[i];
        const UByteArray empty;
        const UModelIndex root = model.addItem(0, Types::Image, 0, name, none, none, empty, image, empty);
        const UModelIndex item =
            model.addItem(0, Types::CpdPartition, 0, name, none, none, empty, image.left(4), empty, root);
        (void)model.addItem(4, Types::Padding, 0, name, none, none, empty, image.mid(4, 4), empty, root);
        const UModelIndex rest =
            model.addItem(8, Types::CpdPartition, 0, name, none, none, empty, image.mid(8, 4), empty, root);
        SPLIT_ITEM_RECORD splitRecord = { };
        splitRecord.firstSize = 4;
        splitRecord.restBase = 8;
        REQUIRE(model.addRecord(item, splitRecord));
        SPLIT_ITEM_REST_RECORD restRecord = { };
        REQUIRE(model.addRecord(rest, restRecord));
        const UByteArray data = image.left(4) + image.mid(8, 4);
        model.setUncompressedData(item, data);
        (void)model.addItem(0, Types::Padding, 0, name, none, none, empty, data.left(6), empty, item);
        (void)model.addItem(6, Types::Padding, 0, name, none, none, empty, data.mid(6), empty, item);
    }
    const UModelIndex item = models[0].index(0, 0, models[0].index(0, 0));
    const ItemChanges changes = together(replacing(models[0].index(0, 0, item), "aXcdef", true),
                                         replacing(models[0].index(1, 0, item), "gY", true));
    CHECK(TreeComparison(models[0], models[1], changes).find().empty());
    CHECK(TreeComparison(models[0], models[1], ItemChanges()).find().size() > 0);
    CHECK(TreeComparison(models[0], models[2], changes).find().size() == 1);
}

TEST_CASE("A hash may differ where it is right in both images, and only that")
{
    std::vector<std::string> files(1, fileWith('A', 0x100));
    files.push_back(fileWith('B', 0x100));
    for (size_t i = 0; i < HASH_FORMATS; i++) {
        CAPTURE(i);
        const Parsed before(imageHashedBy(i, files));
        const ItemChanges changes = replacing(before.raw('A'), std::string(0x100, 'D'), true);
        std::vector<BuildLogEntry> log;
        const std::string image = builtWithNewHashes(before, changes, &log);
        const std::vector<BuildLogEntry> renewed = entriesOf(log, BuildResults::Renewed);
        REQUIRE(renewed.size() == hashesOfFormat(i));
        REQUIRE(renewed[0].written.size() == 1);
        CHECK(differencesIn(before, Parsed(image), changes) == "");
        const std::string kind = str(itemTypeToUString(before.model.type(renewed[0].index)));
        const std::string otherBody =
            kind + str(usprintf(" has another body, at %Xh\n", before.model.base(renewed[0].index)));

        // One that is wrong now
        std::string wrong = image;
        const size_t hash = (size_t)renewed[0].written[0].first;
        wrong[hash] = (char)(wrong[hash] ^ 1);
        CHECK(differencesIn(before, Parsed(wrong), changes).find(otherBody) != std::string::npos);
        // One that was wrong before, which nobody has a reason to correct
        std::string wasWrong = textOf(before.bytes);
        wasWrong[hash] = (char)(wasWrong[hash] ^ 1);
        CHECK(differencesIn(Parsed(wasWrong), Parsed(image), ItemChanges()).find(otherBody) != std::string::npos);
    }
}

TEST_CASE("New data for a flash descriptor may only differ in its hash")
{
    const std::string old = hashedDescriptor('\xFF');
    std::string changed = old;
    changed[0xD00] = 'n';
    const std::string wanted = hashedDescriptor('n');
    const std::string other = hashedDescriptor('o');
    std::string wrong = wanted;
    wrong[FLASH_DESCRIPTOR_HASH_OFFSET] ^= 1;
    const Parsed before(imageWithDescriptor(old, old));
    const UModelIndex region = before.model.index(0, 0, before.model.index(0, 0));
    ItemChanges parts = replacing(before.model.index(0, 0, region), changed, true);
    const ItemReplacement backup = { before.model.index(1, 0, region), toBytes(changed), true };
    parts.replacements.push_back(backup);
    const std::string whole = imageWithDescriptor(changed, changed).substr(0, 4 * FLASH_DESCRIPTOR_SIZE);
    const ItemChanges changes[] = { parts, replacing(region, whole, true) };
    const std::string inBoth[] = { "Descriptor has another body, at 0h\nDescriptor has another body, at 1000h\n",
                                   "Region has another body, at 0h\n" };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        CHECK(differencesIn(before, Parsed(imageWithDescriptor(wanted, wanted)), changes[i]) == "");
        // A right hash doesn't excuse another byte, and a wrong one isn't what the user gave
        CHECK(differencesIn(before, Parsed(imageWithDescriptor(other, other)), changes[i]) == inBoth[i]);
        CHECK(differencesIn(before, Parsed(imageWithDescriptor(wrong, wrong)), changes[i]) == inBoth[i]);
    }
}

static std::string imageWithRawData(const std::string & data)
{
    return ffsVolume({ ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data)) }, 0x4000);
}

TEST_CASE("New data with a table that was right may only differ in its checksum")
{
    const std::string revision("\x01\0\0\0", 4);
    const std::string table = acpiTable("SSDT", 0x40, 2, "OEMID TABLE_ID", revision, "INTL", revision);
    const std::string start(0x13, '\x22');
    const std::string olds[] = { table, start + videoBiosTable(), start + videoBiosTableBlock() };
    const size_t places[] = { offsetof(EFI_ACPI_DESCRIPTION_HEADER, Checksum), start.size() + 0x1A,
                              start.size() + 0x3A };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string changed = olds[i];
        changed.back() = (char)(changed.back() + 1);
        std::string wanted = changed;
        wanted[places[i]] = (char)(wanted[places[i]] - 1);
        std::string other = wanted; // Adds up to 0 as well
        other[other.size() - 2] = 1;
        other[places[i]] = (char)(other[places[i]] - 1);
        std::string wrong = wanted;
        wrong[places[i]] = (char)(wrong[places[i]] + 2);
        const Parsed before(imageWithRawData(olds[i]));
        const std::string otherBody =
            str(usprintf("Section has another body, at %Xh\n", before.model.base(before.raw('A'))));
        const ItemChanges changes = replacing(before.raw('A'), changed, true);
        CHECK(differencesIn(before, Parsed(imageWithRawData(wanted)), changes) == "");
        CHECK(differencesIn(before, Parsed(imageWithRawData(changed)), changes) == "");
        CHECK(differencesIn(before, Parsed(imageWithRawData(other)), changes) == otherBody);
        CHECK(differencesIn(before, Parsed(imageWithRawData(wrong)), changes) == otherBody);

        // One that was wrong stays as the user made it
        const Parsed wrongBefore(imageWithRawData(wrong));
        const ItemChanges sameChanges = replacing(wrongBefore.raw('A'), changed, true);
        CHECK(differencesIn(wrongBefore, Parsed(imageWithRawData(wanted)), sameChanges) == otherBody);
    }

    // New data for the table alone
    const Parsed before(imageWithRawData(table));
    std::string changed = table;
    changed.back() = (char)(changed.back() + 1);
    std::string wanted = changed;
    wanted[places[0]] = (char)(wanted[places[0]] - 1);
    const UModelIndex index = before.model.index(0, 0, before.raw('A'));
    const std::string body = changed.substr(sizeof(EFI_ACPI_DESCRIPTION_HEADER));
    CHECK(differencesIn(before, Parsed(imageWithRawData(wanted)), replacing(index, body, true)) == "");

    // Several tables, of which two change
    const std::string video = videoBiosTable();
    const size_t videoSum = 0x1A;
    std::string given = start + video + start + video + start + video;
    const Parsed several(imageWithRawData(given));
    CHECK(several.model.rowCount(several.raw('A')) == 6);
    const size_t step = start.size() + video.size();
    given[step - 1] = (char)(given[step - 1] + 1);
    given[3 * step - 1] = (char)(given[3 * step - 1] + 2);
    std::string calculated = given;
    calculated[start.size() + videoSum] = (char)(calculated[start.size() + videoSum] - 1);
    calculated[2 * step + start.size() + videoSum] = (char)(calculated[2 * step + start.size() + videoSum] - 2);
    const ItemChanges changes = replacing(several.raw('A'), given, true);
    CHECK(differencesIn(several, Parsed(imageWithRawData(calculated)), changes) == "");
    calculated[start.size() - 1] = 'x';
    CHECK(differencesIn(several, Parsed(imageWithRawData(calculated)), changes) != "");
}

TEST_CASE("The bytes next to a new hash have to stay")
{
    const HashedImage contents = imageWithThreeFiles();
    const Parsed before(contents.make());
    const ItemChanges changes = replacing(before.raw('A'), std::string(0x100, 'D'), true);
    std::string image = builtWithNewHashes(before, changes);
    // The second hash isn't used where its range has no size
    const size_t sizeOfSecond = HASH_SECTION + 4 + 0x28 + 0x24;
    image[sizeOfSecond + 1] = '\0';
    CHECK(differencesIn(before, Parsed(image), changes) == "Section has another body, at 10060h\n");
}

TEST_CASE("The checksum of a file may differ with a new hash in it, and not without one")
{
    const std::vector<std::string> files(1, fileWith('A', 0x100));
    const Parsed before(imageHashedBy(HASHED_BY_PHOENIX, files));
    const ItemChanges changes = replacing(before.raw('A'), std::string(0x100, 'D'), true);
    const size_t checksum = HASHED_VOLUME_SIZE + 0x48 + 0x11;
    std::string image = builtWithNewHashes(before, changes);
    REQUIRE(image[checksum] != before.bytes.at((int)checksum));
    CHECK(differencesIn(before, Parsed(image), changes) == "");
    std::string onlyChecksum = textOf(before.bytes);
    onlyChecksum[checksum] = image[checksum];
    CHECK(differencesIn(before, Parsed(onlyChecksum), ItemChanges()) == "File has another header\n");
    // Any other byte of the header has to stay
    image[checksum + 1] = (char)EFI_FV_FILETYPE_FREEFORM;
    CHECK(differencesIn(before, Parsed(image), changes) != "");
}

// The differences of two volumes, when the build says that it gave the first one another order. Behind them the
// drivers that changed places, and of how many
static std::string differencesInOrder(const std::string & oldImage, const std::string & newImage,
                                      const bool hasNewStartOrder, const ItemChanges & changes = ItemChanges())
{
    const Parsed before(oldImage);
    const Parsed after(newImage);
    const OtherOrder order = { before.model.parent(before.file('A')), hasNewStartOrder, !hasNewStartOrder };
    TreeComparison comparison(before.model, after.model, changes, inOrder(order));
    const std::vector<TreeDifference> found = comparison.find();
    std::string text;
    for (size_t i = 0; i < found.size(); i++)
        text += str(found[i].text) + "\n";
    const std::vector<StartOrderChange> moved = comparison.startOrderChanges();
    for (size_t i = 0; i < moved.size(); i++) {
        CHECK(moved[i].volume == order.volume);
        text += str(usprintf("%u of %u", moved[i].changed, moved[i].drivers));
    }
    return text;
}

static const char* const OTHER_ORDER = "has its files in an order that nothing explains\n";

TEST_CASE("Files can come in another order only in a volume that the build names")
{
    const Parsed before(volumeInOrder("ABCD"));
    const Parsed after(volumeInOrder("ACBD"));
    CHECK(differencesIn(before, after, ItemChanges()) != "");
    CHECK(differencesInOrder(volumeInOrder("ABCD"), volumeInOrder("ACBD"), true) == "1 of 4");
    CHECK(differencesInOrder(volumeInOrder("ABCD"), volumeInOrder("ABCD"), true) == "");
    CHECK(differencesInOrder(volumeInOrder("ABCD"), volumeInOrder("DC_BA"), true) == "3 of 4");
    // Nothing starts freeform files
    CHECK(differencesInOrder(volumeInOrder("Abcd"), volumeInOrder("Acbd"), true) == "");
}

TEST_CASE("Each file of a volume with another order has to be there with its bytes")
{
    std::string changedByte = volumeInOrder("ACBD");
    const size_t place = changedByte.find("CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC");
    REQUIRE(place != std::string::npos);
    changedByte[place + 0x18] = 'x';
    CHECK(differencesInOrder(volumeInOrder("ABCD"), changedByte, true).find("has another body, at") == 0);
    CHECK(differencesInOrder(volumeInOrder("ABCD"), volumeInOrder("DAB"), true).find("has 3 items, not 4") == 0);
    CHECK(differencesInOrder(volumeInOrder("ABC"), volumeInOrder("CXAB"), true).find("has 4 items, not 3") == 0);
}

TEST_CASE("Drivers that an a priori file lists start in its order wherever they are")
{
    const std::string list = ffsFileWithGuid(textOf(EFI_DXE_APRIORI_FILE_GUID), EFI_FV_FILETYPE_FREEFORM,
                                             ffsSection(EFI_SECTION_RAW, std::string(16, 'B')));
    const std::string a = typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20);
    const std::string b = typedFile('B', EFI_FV_FILETYPE_DRIVER, 0x20);
    const std::string c = typedFile('C', EFI_FV_FILETYPE_DRIVER, 0x20);
    CHECK(differencesInOrder(volumeOf(list, a, b, c), volumeOf(list, b, a, c), true) == "");
    CHECK(differencesInOrder(volumeOf(list, a, b, c), volumeOf(list, c, b, a), true) == "1 of 3");
    // The list itself stays in front with all others that aren't drivers
    CHECK(differencesInOrder(volumeOf(list, a, b, c), volumeOf(a, list, b, c), true) == "");
    const std::string core = typedFile('D', EFI_FV_FILETYPE_DXE_CORE, 0x20);
    CHECK(differencesInOrder(volumeOf(list, core, a), volumeOf(core, list, a), true) == OTHER_ORDER);
}

TEST_CASE("Another a priori file or none can change what firmware starts first")
{
    const auto listOf = [](const std::string & letters) {
        std::string guids;
        for (size_t i = 0; i < letters.size(); i++)
            guids += std::string(16, letters[i]);
        return ffsFileWithGuid(textOf(EFI_DXE_APRIORI_FILE_GUID), EFI_FV_FILETYPE_FREEFORM,
                               ffsSection(EFI_SECTION_RAW, guids));
    };
    const std::string a = typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20);
    const std::string b = typedFile('B', EFI_FV_FILETYPE_DRIVER, 0x20);
    const std::string c = typedFile('C', EFI_FV_FILETYPE_DRIVER, 0x20);
    const struct {
        const char* newList;
        const char* order;
    } lists[] = {
        { "CA", "" },        { "AC", "1 of 3" },
        { "CAB", "1 of 3" }, // It doesn't wait for what it depends on any more
        { "C", "1 of 3" },   { "CX", "1 of 3" },
        { "XCAY", "" }, // The files that no volume holds start nowhere
        { "", "2 of 3" },
    };
    const Parsed before(volumeOf(listOf("CA"), a, b, c));
    const UModelIndex list = before.model.index(0, 0, before.model.parent(before.file('A')));
    for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); i++) {
        CAPTURE(i);
        const std::string newList = listOf(lists[i].newList);
        const Parsed after(volumeOf(newList, a, b, c));
        const ItemChanges changes = replacing(list, newList, false);
        TreeComparison comparison(before.model, after.model, changes);
        CHECK(comparison.find().empty());
        const std::vector<StartOrderChange> moved = comparison.startOrderChanges();
        std::string order;
        if (!moved.empty())
            order = str(usprintf("%u of %u", moved[0].changed, moved[0].drivers));
        CHECK(order == lists[i].order);
    }
    const Parsed after(volumeOf(padFile(listOf("CA").size()), a, b, c));
    const ItemChanges changes = removing(list);
    TreeComparison comparison(before.model, after.model, changes);
    CHECK(comparison.find().empty());
    REQUIRE(comparison.startOrderChanges().size() == 1);
    CHECK(comparison.startOrderChanges()[0].changed == 2);
}

TEST_CASE("Two files with the same GUID never change places")
{
    const std::string shortFile = typedFile('B', EFI_FV_FILETYPE_DRIVER, 0x18);
    const std::string longFile = typedFile('B', EFI_FV_FILETYPE_DRIVER, 0x28);
    const std::string a = typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20);
    CHECK(differencesInOrder(volumeOf(shortFile, a, longFile), volumeOf(a, shortFile, longFile), true)
          == "1 of 3");
    CHECK(differencesInOrder(volumeOf(shortFile, a, longFile), volumeOf(longFile, a, shortFile), true) != "");
    // Of two types they could be told apart, but firmware takes the first one it finds
    CHECK(differencesInOrder(volumeInOrder("AbB"), volumeInOrder("ABb"), true) == OTHER_ORDER);
}

TEST_CASE("A new file is next to the one that the change names, whatever order the others have")
{
    const std::string image = volumeInOrder("ABC");
    const Parsed before(image);
    const std::string file = typedFile('N', EFI_FV_FILETYPE_DRIVER, 0x20);
    const struct {
        UINT8 place;
        const char* order;
        bool isRight;
    } cases[] = {
        { InsertPlaces::Behind, "CANB", true },  { InsertPlaces::Behind, "CA_NB", true },
        { InsertPlaces::Behind, "ACNB", false }, { InsertPlaces::Behind, "NACB", false },
        { InsertPlaces::Before, "CNAB", true },  { InsertPlaces::Before, "NCAB", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed after(volumeInOrder(cases[i].order));
        const OtherOrder order = { before.model.parent(before.file('A')), true, false };
        const ItemChanges changes = inserting(before.file('A'), cases[i].place, file);
        TreeComparison comparison(before.model, after.model, changes, inOrder(order));
        CHECK(comparison.find().empty() == cases[i].isRight);
        CHECK(comparison.inserted(0) == after.file('N'));
    }
    const Parsed after(volumeInOrder("CNBA"));
    const UModelIndex volume = before.model.parent(before.file('A'));
    const OtherOrder order = { volume, true, false };
    const ItemChanges into = inserting(volume, InsertPlaces::Into, file);
    TreeComparison comparison(before.model, after.model, into, inOrder(order));
    CHECK(comparison.find().empty());
}

TEST_CASE("Files that only pass one that has to stay keep their order, and so does what firmware starts")
{
    // The parser pins a file with this mark. Its letter is F
    const std::string pinned = fileWith('F', 0x20, FFS_ATTRIB_FIXED);
    const std::string core = typedFile('F', EFI_FV_FILETYPE_PEI_CORE, 0x20);
    const std::string a = fileWith('A', 0x20);
    const std::string b = fileWith('B', 0x20);
    const std::string driver = typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20);
    const Parsed before(volumeOf(a, pinned, padFile(0x200), b));
    const Parsed after(volumeOf(pinned, a, padFile(0x200), b));
    const OtherOrder order = { before.model.parent(before.file('A')), false, true };
    const LoggedChanges orders = inOrder(order);
    const ItemChanges none;
    TreeComparison passed(before.model, after.model, none, orders);
    const std::vector<TreeDifference> found = passed.find();
    // It isn't where it was, which is a difference of its own, and the only one
    REQUIRE(found.size() == 1);
    CHECK(str(found[0].text).find("has to stay at") == 0);

    // Such a file can also come between a new one and the file that this goes behind
    const ItemChanges behind = inserting(before.file('A'), InsertPlaces::Behind, fileWith('N', 0x20));
    const Parsed apart(volumeOf(a, pinned, fileWith('N', 0x20), b));
    CHECK(TreeComparison(before.model, apart.model, behind, orders).find().empty());
    const Parsed farther(volumeOf(a, pinned, b, fileWith('N', 0x20)));
    CHECK_FALSE(TreeComparison(before.model, farther.model, behind, orders).find().empty());

    CHECK(differencesInOrder(volumeOf(a, b, pinned), volumeOf(b, pinned, a), false).find(OTHER_ORDER) == 0);
    CHECK(differencesInOrder(volumeOf(driver, core, b), volumeOf(core, driver, b), false).find(OTHER_ORDER) == 0);
}

TEST_CASE("A driver that gets other data counts for the start order, and one that goes doesn't")
{
    const Parsed before(volumeInOrder("ABCD"));
    const UModelIndex volume = before.model.parent(before.file('A'));
    const OtherOrder order = { volume, true, false };
    const LoggedChanges orders = inOrder(order);

    const Parsed other(volumeInOrder("ACXD"));
    const ItemChanges replaced = replacing(before.file('B'), typedFile('X', EFI_FV_FILETYPE_DRIVER, 0x20), false);
    TreeComparison comparison(before.model, other.model, replaced, orders);
    CHECK(comparison.find().empty());
    REQUIRE(comparison.startOrderChanges().size() == 1);
    CHECK(comparison.startOrderChanges()[0].changed == 1);
    CHECK(comparison.startOrderChanges()[0].drivers == 4);

    const Parsed fewer(volumeInOrder("ACD"));
    const ItemChanges removed = removing(before.file('B'));
    TreeComparison without(before.model, fewer.model, removed, orders);
    CHECK(without.find().empty());
    CHECK(without.startOrderChanges().empty());
}

TEST_CASE("The log of a build names the volumes that got another order")
{
    const Parsed before(volumeInOrder("ABCD"));
    const UModelIndex volume = before.model.parent(before.file('A'));
    std::vector<BuildLogEntry> log(3);
    log[0].index = before.file('A');
    log[0].result = BuildResults::Moved;
    log[1].index = before.file('B');
    log[1].result = BuildResults::Passed;
    log[2].index = before.file('C');
    log[2].result = BuildResults::Passed;
    CHECK(changesIn(before.model, std::vector<BuildLogEntry>(1, log[0])).otherOrders.empty());
    std::vector<OtherOrder> orders = changesIn(before.model, log).otherOrders;
    REQUIRE(orders.size() == 1);
    CHECK(orders[0].volume == volume);
    CHECK_FALSE(orders[0].hasNewStartOrder);
    CHECK(orders[0].hasPassed);
    log[2].index = volume;
    log[2].result = BuildResults::Reordered;
    orders = changesIn(before.model, log).otherOrders;
    REQUIRE(orders.size() == 1);
    CHECK(orders[0].hasNewStartOrder);
    CHECK(orders[0].hasPassed);
    orders = changesIn(before.model, std::vector<BuildLogEntry>(1, log[2])).otherOrders;
    REQUIRE(orders.size() == 1);
    CHECK_FALSE(orders[0].hasPassed);
}

TEST_CASE("The log of a build names what got another header, and the volumes of another version")
{
    const Parsed before(volumeInOrder("ABC"));
    std::vector<BuildLogEntry> log(3);
    log[0].index = before.file('A');
    log[0].result = BuildResults::OtherHeader;
    log[1].index = before.model.parent(before.file('A'));
    log[1].result = BuildResults::NewVersion;
    log[2].index = before.file('B');
    log[2].result = BuildResults::Changed;
    const LoggedChanges logged = changesIn(before.model, log);
    CHECK(logged.otherHeaders == std::vector<UModelIndex>(1, log[0].index));
    CHECK(logged.newVersions == std::vector<UModelIndex>(1, log[1].index));
    CHECK(logged.otherOrders.empty());
    CHECK(logged.movedCbfsFiles.empty());
}

TEST_CASE("A volume can be one of version 3 only when the build says so, and has to be one then")
{
    const std::string volume = volumeOf(fileWith('A', 0x20), fileWith('B', 0x20));
    const Parsed before(volume);
    const Parsed after(withFileSystem(volume, EFI_FIRMWARE_FILE_SYSTEM3_GUID));
    const UModelIndex index = before.model.parent(before.file('A'));
    ItemChanges kept;
    kept.kept.push_back(index);
    LoggedChanges logged;
    CHECK(differencesIn(before, after, ItemChanges(), logged)
          == "Volume is of another kind\nVolume has to stay at 0h, and isn't there\n");
    logged.newVersions.push_back(index);
    CHECK(differencesIn(before, after, ItemChanges(), logged) == "");
    CHECK(differencesIn(before, after, kept, logged) == "");
    CHECK(differencesIn(before, before, ItemChanges(), logged) != "");
}

// An image of version 3 with a file of a filler and a volume, whose section has a header of either length
static std::string volumeBehindFiller(const std::string & filler, const bool isLong)
{
    static const UINT8 ALIGNED_TO_10H = 0x08;
    const std::string inner = volumeOf(fileWith('I', 0x20), fileWith('J', 0x20));
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner);
    const std::string file = ffsFile(
        'V', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
        ffsSection(EFI_SECTION_RAW, filler) + textOf(withSectionHeader(toBytes(section), isLong)), ALIGNED_TO_10H);
    return withFileSystem(ffsVolume(std::vector<std::string>(1, file), 0x4000), EFI_FIRMWARE_FILE_SYSTEM3_GUID);
}

TEST_CASE("A filler can give bytes to the header behind it only when the build says so")
{
    const std::string eight(8, '\0');
    const std::string four(4, '\0');
    const Parsed before(volumeBehindFiller(eight, false));
    const Parsed after(volumeBehindFiller(four, true));
    const UModelIndex filler = before.model.index(0, 0, before.file('V'));
    const UModelIndex section = before.model.index(1, 0, before.file('V'));
    LoggedChanges logged;
    CHECK(differencesIn(before, after, ItemChanges(), logged) != "");
    logged.otherHeaders.push_back(filler);
    CHECK(differencesIn(before, after, ItemChanges(), logged) != "");
    logged.otherHeaders[0] = section;
    CHECK(differencesIn(before, after, ItemChanges(), logged) != "");
    logged.otherHeaders.push_back(filler);
    CHECK(differencesIn(before, after, ItemChanges(), logged) == "");

    const char* const moved = "Section doesn't keep the volume behind it in its place\n";
    CHECK(differencesIn(before, Parsed(volumeBehindFiller(eight, true)), ItemChanges(), logged) == moved);
    CHECK(differencesIn(before, Parsed(volumeBehindFiller("", true)), ItemChanges(), logged) == moved);
    const Parsed otherBytes(volumeBehindFiller(std::string("\0\0\0\x01", 4), true));
    CHECK(differencesIn(before, otherBytes, ItemChanges(), logged) == "Section is filled with something else\n");

    // The same the other way round, also when nothing was left of the filler
    const Parsed longer(volumeBehindFiller("", true));
    LoggedChanges back;
    back.otherHeaders.push_back(longer.model.index(0, 0, longer.file('V')));
    back.otherHeaders.push_back(longer.model.index(1, 0, longer.file('V')));
    CHECK(differencesIn(longer, Parsed(volumeBehindFiller(four, false)), ItemChanges(), back) == "");
}

TEST_CASE("A new item can have a longer header than the bytes it came as, and nothing else of it can differ")
{
    const std::string file = fileWith('N', 0x20);
    const std::string section = ffsSection(EFI_SECTION_RAW, std::string(0x20, 'n'));
    const std::string longFile = textOf(withFileHeader(toBytes(file), true));
    const std::string longSection = textOf(withSectionHeader(toBytes(section), true));
    const std::string oldFile = fileWith('A', 0x1C);
    const std::string body = oldFile.substr(sizeof(EFI_FFS_FILE_HEADER));
    const std::string fileOfBoth = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, body + longSection);
    const UByteArray version3 = EFI_FIRMWARE_FILE_SYSTEM3_GUID;
    const Parsed before(withFileSystem(volumeOf(oldFile, fileWith('B', 0x20)), version3));
    const Parsed withFile(withFileSystem(volumeOf(oldFile, longFile, fileWith('B', 0x20)), version3));
    const Parsed withSection(withFileSystem(volumeOf(fileOfBoth, fileWith('B', 0x20)), version3));
    std::string otherFile = file;
    otherFile[otherFile.size() - 1] = 'x';
    CHECK(differencesIn(before, withFile, inserting(before.file('A'), InsertPlaces::Behind, file)) == "");
    CHECK(differencesIn(before, withFile, inserting(before.file('A'), InsertPlaces::Behind, longFile)) == "");
    CHECK(differencesIn(before, withFile, inserting(before.file('A'), InsertPlaces::Behind, otherFile)) != "");
    CHECK(differencesIn(before, withSection, inserting(before.file('A'), InsertPlaces::Into, section)) == "");
}

TEST_CASE("The comparison stops after 20 differences")
{
    std::vector<std::string> files;
    std::vector<std::string> others;
    for (char letter = 'A'; letter < 'A' + 30; letter++) {
        files.push_back(fileWith(letter, 0x20));
        others.push_back(
            ffsFile((UINT8)letter, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(0x20, '.'))));
    }
    const Parsed before(ffsVolume(files));
    const Parsed after(ffsVolume(others));
    CHECK(TreeComparison(before.model, after.model, ItemChanges()).find().size() == 20);
}

TEST_SUITE_END();

}
