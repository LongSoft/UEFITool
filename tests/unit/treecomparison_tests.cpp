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

#include "../../common/bytereader.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/intel/intel_flash_descriptor.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/intel/intel_microcode.h"
#include "../../common/formats/uefi/uefi_acpi.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/treecomparison.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "hashed_images.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("tree comparison");

// The changes of several lists in one, for the same image
static ItemChanges together(const ItemChanges & first, const ItemChanges & second)
{
    ItemChanges all = first;
    all.replacements.insert(all.replacements.end(), second.replacements.begin(), second.replacements.end());
    all.insertions.insert(all.insertions.end(), second.insertions.begin(), second.insertions.end());
    all.removals.insert(all.removals.end(), second.removals.begin(), second.removals.end());
    all.kept.insert(all.kept.end(), second.kept.begin(), second.kept.end());
    return all;
}

// The differences, one line for each, with the type of the item from before if there is one
static std::string differencesIn(const Parsed & before, const Parsed & after, const ItemChanges & changes)
{
    TreeComparison comparison(before.model, after.model, changes);
    const std::vector<TreeDifference> found = comparison.find();
    std::string text;
    for (size_t i = 0; i < found.size(); i++) {
        if (found[i].before.isValid())
            text += str(itemTypeToUString(before.model.type(found[i].before))) + " ";
        text += str(found[i].text) + "\n";
    }
    return text;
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
