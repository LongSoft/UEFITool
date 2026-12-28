/* microcodecount_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of builds that give microcode updates another size, and of the FITs that follow them.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../common/bytereader.h"
#include "../../common/buildoutcome.h"
#include "../../common/buildsession.h"
#include "../../common/ffsbuilder.h"
#include "../../common/fitentries.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/intel/intel_microcode.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/treecomparison.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "cbfs_images.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("microcode count");

static const UINT32 ENTRY_SIZE = sizeof(INTEL_FIT_ENTRY);
static const UINT32 UPDATE_SIZE = 0x400;
static const UINT32 ROOM_FOR_ENTRIES = 0x40;
static const UINT32 UNUSED = 0xFFFFFFFF; // In place of the offset that an entry leads to

static const std::string first = microcodeFor(0x906EA, UPDATE_SIZE);
static const std::string second = microcodeFor(0x906EB, UPDATE_SIZE);
static const std::string third = microcodeFor(0x906EC, UPDATE_SIZE);
static const std::string added = microcodeFor(0x906ED, UPDATE_SIZE);

// A FIT whose entries lead to these offsets in the file with the updates. Its checksum counts and is right, and
// empty bytes fill it up
static std::string fitOf(const std::vector<UINT32> & offsets, const UINT32 size, const UINT32 statedSize = 0,
                         const UINT32 firstAddress = topAddress(0x10000, MICROCODE_FILE_BODY))
{
    std::vector<std::pair<UINT64, UINT8>> entries;
    for (size_t i = 0; i < offsets.size(); i++) {
        const bool isUnused = offsets[i] == UNUSED;
        const UINT64 address = isUnused ? 0 : firstAddress + offsets[i];
        const UINT8 type = isUnused ? INTEL_FIT_TYPE_EMPTY : INTEL_FIT_TYPE_MICROCODE;
        entries.push_back(std::make_pair(address, type));
    }
    std::string fit = fitTable(entries, statedSize);
    fit[offsetof(INTEL_FIT_ENTRY, Type)] = (char)INTEL_FIT_CHECKSUM_VALID_BIT;
    fit[offsetof(INTEL_FIT_ENTRY, Checksum)] = (char)(0 - sumOfBytes(fit, 0, fit.size()));
    REQUIRE(fit.size() <= size);
    return fit + std::string(size - fit.size(), '\xFF');
}

// An image of three blocks of 64 KB. The first one ends with the updates. The second one, a boot block that a top
// swap exchanges with the last one, has a FIT beside them, and the last one has its own in a file
static const UINT32 BLOCK_SIZE = 0x10000;
static const UINT32 UPDATES_IN_FRONT = BLOCK_SIZE - 0xC00;

static std::string imageWithTwoBlocks(const std::string & updates, const std::vector<UINT32> & offsets)
{
    const UINT32 size = 3 * BLOCK_SIZE;
    const UINT32 fitPlace = BLOCK_SIZE + 0x1000;
    const std::string fit = fitOf(offsets, 0x50, 0, topAddress(size, UPDATES_IN_FRONT));
    std::string image = std::string(UPDATES_IN_FRONT, '\xFF') + updates;
    image += std::string(fitPlace - image.size(), '\xFF') + fit;
    image += std::string(2 * BLOCK_SIZE - image.size(), '\xFF');
    put(image, image.size() - INTEL_FIT_POINTER_OFFSET, topAddress(size, fitPlace), 4);
    const std::vector<std::string> files(1, ffsFile('F', EFI_FV_FILETYPE_RAW, fit));
    const UINT32 placeInFile = (UINT32)topVolume(files, 0, BLOCK_SIZE).find("_FIT_   ");
    return image + topVolume(files, topAddress(BLOCK_SIZE, placeInFile), BLOCK_SIZE);
}

// A FIT in a volume without files, with an update behind it that it doesn't list. The block in front ends with the
// updates it does list
static std::string imageWithFitInVolume(const std::string & updates, const std::vector<UINT32> & offsets)
{
    const UINT32 size = 3 * BLOCK_SIZE;
    const UINT32 fitPlace = 0x1000;
    const UINT32 dataPlace = 0x2000;
    const std::string fit = fitOf(offsets, 0x50, 0, topAddress(size, UPDATES_IN_FRONT));
    std::string volume = ffsVolume(std::vector<std::string>(), BLOCK_SIZE);
    volume.replace(fitPlace, fit.size(), fit);
    volume.replace(dataPlace, third.size(), third);
    return std::string(UPDATES_IN_FRONT, '\xFF')
        + updates
        + volume
        + topVolume(std::vector<std::string>(), topAddress(size, BLOCK_SIZE + fitPlace), BLOCK_SIZE);
}

// A block with updates and a FIT, twice. The entries of both lead into the second one, which the firmware uses
static std::string imageWithCopiedBlock(const std::string & updates, const std::string & updatesInCopy)
{
    const UINT32 fitPlace = 0x2000;
    const UINT32 size = 3 * BLOCK_SIZE;
    const std::string fit = fitOf({ 0, 0x400, 0x1000 }, 0x50, 0, topAddress(size, BLOCK_SIZE));
    std::string blocks;
    const std::string both[] = { updatesInCopy, updates };
    for (size_t i = 0; i < sizeof(both) / sizeof(both[0]); i++) {
        std::string block = both[i];
        block += std::string(fitPlace - block.size(), '\xFF') + fit;
        blocks += block + std::string(BLOCK_SIZE - block.size(), '\xFF');
    }
    return blocks + topVolume(std::vector<std::string>(), topAddress(size, BLOCK_SIZE + fitPlace), BLOCK_SIZE);
}

static std::string imageOf(const std::vector<std::string> & updates, const UINT32 room, const std::string & fit)
{
    return microcodeImageWithFit(updates, room, fit);
}

// An image after some changes to the number of its updates, which are given by their offsets in the file
struct Recounted {
    Parsed before;
    ItemChanges changes;
    ReplaceResult result;
    std::string image;
    std::vector<BuildLogEntry> log;

    explicit Recounted(const std::string & bytes) : before(bytes), result() { }

    UModelIndex updateAt(const UINT32 offset) const
    {
        const UModelIndex update = before.model.findByBase(MICROCODE_FILE_BODY + offset);
        REQUIRE(before.model.type(update) == Types::IntelMicrocode);
        return update;
    }

    Recounted & insert(const UINT32 offset, const UINT8 place, const std::string & update)
    {
        const ItemInsertion insertion = { updateAt(offset), place, toBytes(update) };
        changes.insertions.push_back(insertion);
        return *this;
    }

    Recounted & remove(const UINT32 offset)
    {
        changes.removals.push_back(updateAt(offset));
        return *this;
    }

    Recounted & build()
    {
        result = built(before, changes, image, &log);
        return *this;
    }

    // The image has to be like the one that would have been made with these updates
    void check(const std::string & wanted)
    {
        build();
        REQUIRE(result.error == ReplaceErrors::None);
        CHECK(image == wanted);
        const Parsed after(image);
        CHECK(after.messages == before.messages);
    }
};

TEST_CASE("A new update gets an entry in the FIT, behind or in front of the one of its neighbour")
{
    const std::string image =
        imageOf({ first, second, third }, 0x800, fitOf({ 0, 0x400, 0x800 }, 0x40 + ROOM_FOR_ENTRIES));
    const std::string fit = fitOf({ 0, 0x400, 0x800, 0xC00 }, 0x40 + ROOM_FOR_ENTRIES);
    Recounted(image)
        .insert(0, InsertPlaces::Behind, added)
        .check(imageOf({ first, added, second, third }, 0x400, fit));
    Recounted(image)
        .insert(0, InsertPlaces::Before, added)
        .check(imageOf({ added, first, second, third }, 0x400, fit));
    Recounted(image)
        .insert(0x800, InsertPlaces::Behind, added)
        .check(imageOf({ first, second, third, added }, 0x400, fit));
    const std::string fitOfFive = fitOf({ 0, 0x400, 0x800, 0xC00, 0x1000 }, 0x40 + ROOM_FOR_ENTRIES);
    const std::string another = microcodeFor(0x906EE, UPDATE_SIZE);
    Recounted(image)
        .insert(0, InsertPlaces::Behind, added)
        .insert(0, InsertPlaces::Behind, another)
        .check(imageOf({ first, added, another, second, third }, 0, fitOfFive));
}

TEST_CASE("The entry of an update that goes leaves its FIT, and the ones behind it follow")
{
    const UINT32 size = 0x40 + ROOM_FOR_ENTRIES;
    const std::string image = imageOf({ first, second, third }, 0x400, fitOf({ 0, 0x400, 0x800 }, size));
    const std::string fit = fitOf({ 0, 0x400 }, size);
    Recounted(image).remove(0).check(imageOf({ second, third }, 0x800, fit));
    Recounted(image).remove(0x400).check(imageOf({ first, third }, 0x800, fit));
    Recounted(image).remove(0x800).check(imageOf({ first, second }, 0x800, fit));
    Recounted(image).remove(0).remove(0x800).check(imageOf({ second }, 0xC00, fitOf({ 0 }, size)));
    // Without empty bytes behind the table, those of the entry are empty like the flash
    Recounted(imageOf({ first, second }, 0, fitOf({ 0, 0x400 }, 0x30)))
        .remove(0)
        .check(imageOf({ second }, 0x400, fitOf({ 0 }, 0x30)));
}

TEST_CASE("An unused entry gives its place to a new one, and the FIT keeps its size")
{
    const std::string image = imageOf({ first, second }, 0x800, fitOf({ 0, 0x400, UNUSED, UNUSED }, 0x50));
    Recounted(image)
        .insert(0, InsertPlaces::Behind, added)
        .check(imageOf({ first, added, second }, 0x400, fitOf({ 0, 0x400, 0x800, UNUSED }, 0x50)));
    // An update that goes in the same build leaves room as well
    const std::string full = imageOf({ first, second }, 0x800, fitOf({ 0, 0x400 }, 0x30));
    Recounted(full)
        .insert(0x400, InsertPlaces::Behind, added)
        .remove(0)
        .check(imageOf({ second, added }, 0x800, fitOf({ 0, 0x400 }, 0x30)));
}

TEST_CASE("A FIT with nothing but data behind it takes no new entry")
{
    const std::string fit = fitOf({ 0, 0x400 }, 0x30) + std::string(ENTRY_SIZE, 'x');
    Recounted refused(imageOf({ first, second }, 0x800, fit));
    refused.insert(0, InsertPlaces::Behind, added).build();
    CHECK(refused.result.error == ReplaceErrors::NoRoom);
    CHECK(refused.result.index == firstItem(refused.before.model, Types::IntelFit));
    CHECK(refused.result.missing == ENTRY_SIZE);
    CHECK(refused.image.empty());
}

TEST_CASE("A new entry states the size of its update if the one of its neighbour does")
{
    const UINT32 unit = 0x10;
    const std::string larger = microcodeFor(0x906ED, 0x800);
    const std::string image = imageOf({ first }, 0x800, fitOf({ 0 }, 0x40, UPDATE_SIZE / unit));
    Recounted sized(image);
    sized.insert(0, InsertPlaces::Behind, larger).build();
    REQUIRE(sized.result.error == ReplaceErrors::None);
    const Parsed after(sized.image);
    const UModelIndex entry = fitEntry(after.model, 2);
    INTEL_FIT_ENTRY fitEntryBytes = { };
    const UByteArray bytes = after.model.header(entry);
    REQUIRE(ByteReader(bytes).read(0, fitEntryBytes));
    CHECK(fitEntryBytes.Size == larger.size() / unit);
    CHECK(fitEntryBytes.Address == topAddress(0x10000, MICROCODE_FILE_BODY + UPDATE_SIZE));
}

TEST_CASE("A new update next to one that no FIT leads to changes no FIT")
{
    const std::string fit = fitOf({ 0 }, 0x40);
    Recounted(imageOf({ first, second }, 0x800, fit))
        .insert(0x400, InsertPlaces::Behind, added)
        .check(imageOf({ first, second, added }, 0x400, fit));
}

TEST_CASE("A new update at a place that the FIT lists already needs no new entry")
{
    const std::string fit = fitOf({ 0, 0x400, 0xC00 }, 0x50);
    const std::string empty(0x400, '\xFF');
    const std::string image = imageOf({ first, second }, 0x800, fit);
    Recounted(image)
        .insert(0, InsertPlaces::Behind, added)
        .check(imageOf({ first, second, empty, added }, 0, fit));
    // The second one gets an entry of its own
    Recounted(image)
        .insert(0x400, InsertPlaces::Behind, added)
        .insert(0x400, InsertPlaces::Behind, third)
        .check(imageOf({ first, second, third, added }, 0, fitOf({ 0, 0x400, 0x800, 0xC00 }, 0x50)));
}

TEST_CASE("The FIT of each boot block follows if it lists the neighbour")
{
    const UINT32 offset = UPDATES_IN_FRONT - MICROCODE_FILE_BODY;
    const std::string image = imageWithTwoBlocks(first + second, { 0, 0x400 });
    const std::string wanted = imageWithTwoBlocks(first + added + second, { 0, 0x400, 0x800 });
    Recounted(image).insert(offset, InsertPlaces::Behind, added).check(wanted);
    Recounted(wanted).remove(offset + 0x400).check(image);
    // The one behind it would get into the block that a top swap exchanges
    Recounted across(image);
    across.insert(offset, InsertPlaces::Behind, microcodeFor(0x906ED, 0x800)).build();
    CHECK(across.result.error == ReplaceErrors::OtherBootBlock);
    CHECK(across.result.missing == 0x400);
    CHECK(across.result.largest == UPDATE_SIZE);
}

TEST_CASE("A FIT among other data in a volume without files stays where it is with more or fewer entries")
{
    const UINT32 offset = UPDATES_IN_FRONT - MICROCODE_FILE_BODY;
    const std::string empty(UPDATE_SIZE, '\xFF');
    const std::string image = imageWithFitInVolume(first + second + empty, { 0, 0x400 });
    const std::string wanted = imageWithFitInVolume(first + added + second, { 0, 0x400, 0x800 });
    Recounted(image).insert(offset, InsertPlaces::Behind, added).check(wanted);
    Recounted(wanted).remove(offset + 0x400).check(image);
}

TEST_CASE("A new update isn't put at an empty place that only the FIT of a copy lists")
{
    const std::string empty(0x800, '\xFF');
    const std::string updates = first + second;
    const std::string image = imageWithCopiedBlock(updates, updates);
    Recounted(image)
        .insert(BLOCK_SIZE - MICROCODE_FILE_BODY, InsertPlaces::Behind, added)
        .check(imageWithCopiedBlock(updates + empty + added, updates));
}

TEST_CASE("An update that no FIT leads to can't go")
{
    Recounted unnamed(imageOf({ first, second }, 0x400, fitOf({ 0 }, 0x40)));
    unnamed.remove(0x400).build();
    CHECK(unnamed.result.error == ReplaceErrors::HasToStay);
    CHECK(unnamed.result.index == unnamed.updateAt(0x400));
    CHECK(unnamed.image.empty());
}

TEST_CASE("A FIT that gets other bytes in the same build can't follow an update")
{
    const std::string fit = fitOf({ 0, 0x400 }, 0x40);
    for (int isRemoved = 0; isRemoved < 2; isRemoved++) {
        Recounted both(imageOf({ first, second }, 0x800, fit));
        const UModelIndex table = firstItem(both.before.model, Types::IntelFit);
        const ItemReplacement same = { table, both.before.model.full(table), false };
        both.changes.replacements.push_back(same);
        if (isRemoved != 0)
            both.remove(0x400);
        else
            both.insert(0, InsertPlaces::Behind, added);
        both.build();
        CHECK(both.result.error == ReplaceErrors::HasToStay);
        CHECK(both.image.empty());
    }
}

TEST_CASE("New updates and other data of another size don't fit the same item")
{
    const std::string data(0x20, 'x');
    Recounted both(imageOf({ first, second, data }, 0x400, fitOf({ 0, 0x400 }, 0x40)));
    const UModelIndex other = both.before.model.findByBase(MICROCODE_FILE_BODY + 0x800);
    const ItemReplacement larger = { other, toBytes(std::string(0x500, 'y')), false };
    both.changes.replacements.push_back(larger);
    both.insert(0, InsertPlaces::Behind, added).build();
    CHECK(both.result.error == ReplaceErrors::OtherSize);
    CHECK(both.result.index == both.updateAt(0));
    CHECK(both.image.empty());
}

TEST_CASE("What is no microcode update gets no place among them, and the checks say so before the build")
{
    Recounted small(imageOf({ first }, 0x400, fitOf({ 0 }, 0x40)));
    small.insert(0, InsertPlaces::Behind, std::string(sizeof(INTEL_MICROCODE_HEADER) - 1, 'x')).build();
    CHECK(small.result.error == ReplaceErrors::NotPlaceable);
    Recounted into(imageOf({ first }, 0x400, fitOf({ 0 }, 0x40)));
    into.insert(0, InsertPlaces::Into, added).build();
    CHECK(into.result.error == ReplaceErrors::NotPlaceable);
    Recounted twice(imageOf({ first, second }, 0x400, fitOf({ 0, 0x400 }, 0x40)));
    twice.remove(0).remove(0).build();
    CHECK(twice.result.error == ReplaceErrors::Overlapping);
}

TEST_CASE("A new entry has the checksum of its update if the one of its neighbour has one")
{
    std::string entry(ENTRY_SIZE, '\0');
    entry[offsetof(INTEL_FIT_ENTRY, Type)] = (char)(INTEL_FIT_CHECKSUM_VALID_BIT | INTEL_FIT_TYPE_MICROCODE);
    UByteArray bytes = toBytes(entry);
    std::string update(0x20, '\0');
    update[3] = 5;
    describeMicrocode(bytes, toBytes(update));
    INTEL_FIT_ENTRY fields = { };
    REQUIRE(ByteReader(bytes).read(0, fields));
    CHECK(fields.Checksum == 0xFB);
    CHECK(fields.Size == 0);
}

// What the comparison says about another image than the one that was built
static std::string differencesTo(const Recounted & recounted, const std::string & image)
{
    const Parsed after(image);
    TreeComparison comparison(recounted.before.model, after.model, recounted.changes);
    const std::vector<TreeDifference> found = comparison.find();
    std::string text;
    for (size_t i = 0; i < found.size(); i++)
        text += str(found[i].text) + "\n";
    return text;
}

TEST_CASE("The new tree has the new updates and entries, and each leads to its update")
{
    const std::string image = imageOf({ first, second }, 0x800, fitOf({ 0, 0x400, UNUSED }, 0x50));
    const std::string fit = fitOf({ 0, 0x400, 0x800 }, 0x50);
    Recounted inserted(image);
    inserted.insert(0, InsertPlaces::Behind, added);
    CHECK(differencesTo(inserted, imageOf({ first, added, second }, 0x400, fit)) == "");
    // In another order, with another update, without the entry, or with one that leads elsewhere
    CHECK(differencesTo(inserted, imageOf({ added, first, second }, 0x400, fit)) != "");
    CHECK(differencesTo(inserted, imageOf({ first, third, second }, 0x400, fit)) != "");
    CHECK(differencesTo(inserted, imageOf({ first, added, second }, 0x400, fitOf({ 0, 0x800, UNUSED }, 0x50)))
          != "");
    CHECK(differencesTo(inserted, imageOf({ first, added, second }, 0x400, fitOf({ 0, 0xC00, 0x800 }, 0x50)))
          == "doesn't lead to the new update\n");
    CHECK(differencesTo(inserted, imageOf({ first, added, second }, 0x400, fitOf({ 0, 0, 0x800 }, 0x50)))
          == "doesn't lead to the new update\n");
    CHECK(differencesTo(inserted, imageOf({ first, added, second }, 0x400, fitOf({ 0, 0x400, 0x400 }, 0x50)))
          == "leads to something else than its old update\n");

    Recounted removed(image);
    removed.remove(0);
    CHECK(differencesTo(removed, imageOf({ second }, 0xC00, fitOf({ 0, UNUSED }, 0x50))) == "");
    CHECK(differencesTo(removed, imageOf({ second }, 0xC00, fitOf({ 0, 0x400, UNUSED }, 0x50))) != "");
    CHECK(differencesTo(removed, imageOf({ first }, 0xC00, fitOf({ 0, UNUSED }, 0x50))) != "");
}

TEST_CASE("The FIT follows an update that stays between one that comes and one that goes")
{
    // All have the same size, so the FIT has the same bytes as before, and its entries lead to other updates
    const std::string fit = fitOf({ 0, 0x400, 0x800 }, 0x50);
    const std::string image = imageOf({ first, second, third }, 0x400, fit);
    Recounted later(image);
    later.remove(0x800).insert(0x400, InsertPlaces::Before, added);
    const std::string laterImage = imageOf({ first, added, second }, 0x400, fit);
    later.check(laterImage);
    CHECK(differencesTo(later, laterImage) == "");

    Recounted earlier(image);
    earlier.remove(0).insert(0x800, InsertPlaces::Behind, added);
    const std::string earlierImage = imageOf({ second, third, added }, 0x400, fit);
    earlier.check(earlierImage);
    CHECK(differencesTo(earlier, earlierImage) == "");
    CHECK(differencesTo(earlier, imageOf({ third, second, added }, 0x400, fit)) != "");
    CHECK(differencesTo(earlier, imageOf({ second, third, added }, 0x400, fitOf({ 0x400, 0, 0x800 }, 0x50)))
          != "");
}

TEST_CASE("A new update can be at an empty place that the FIT lists, and at no other one")
{
    const std::string empty(0x400, '\xFF');
    const std::string fit = fitOf({ 0, 0x400, 0xC00 }, 0x50);
    Recounted inserted(imageOf({ first, second }, 0x800, fit));
    inserted.insert(0, InsertPlaces::Behind, added);
    CHECK(differencesTo(inserted, imageOf({ first, second, empty, added }, 0, fit)) == "");
    CHECK(differencesTo(inserted, imageOf({ first, second, added }, 0x400, fit)) != "");
}

TEST_CASE("Several new updates can go to the empty places that the FIT lists, whatever they are put next to")
{
    const std::vector<std::string> news = { added, third };
    const std::string image = imageOf({ first, second }, 0x1000, fitOf({ 0, 0x400, 0x800, 0xC00 }, 0x50));
    const UINT32 places[] = { 0, UPDATE_SIZE };
    const UINT8 sides[] = { InsertPlaces::Before, InsertPlaces::Behind };
    for (int i = 0; i < 16; i++) {
        CAPTURE(i);
        Recounted inserted(image);
        inserted.insert(places[i & 1], sides[(i >> 1) & 1], news[0]);
        inserted.insert(places[(i >> 2) & 1], sides[(i >> 3) & 1], news[1]);
        inserted.build();
        REQUIRE(inserted.result.error == ReplaceErrors::None);
        CHECK(differencesTo(inserted, inserted.image) == "");
        std::string wrong = inserted.image;
        wrong[MICROCODE_FILE_BODY + 2 * UPDATE_SIZE + ENTRY_SIZE * 4] ^= 1;
        CHECK(differencesTo(inserted, wrong) != "");
    }
}

TEST_CASE("The only update of a file can go")
{
    const std::vector<std::string> behind(1, ffsFile('V', EFI_FV_FILETYPE_RAW, second));
    for (int hasTable = 0; hasTable < 2; hasTable++) {
        CAPTURE(hasTable);
        const std::string plain = microcodeImageWith({ first }, 0, hasTable != 0, { 0 }, behind);
        const UINT32 other = (UINT32)plain.find(second) - MICROCODE_FILE_BODY;
        Recounted removed(microcodeImageWith({ first }, 0, hasTable != 0, { 0, other }, behind));
        removed.remove(0).build();
        REQUIRE(removed.result.error == ReplaceErrors::None);
        CHECK(removed.image.substr(MICROCODE_FILE_BODY, UPDATE_SIZE) == std::string(UPDATE_SIZE, '\xFF'));
        CHECK(differencesTo(removed, removed.image) == "");
        std::string wrong = removed.image;
        wrong[MICROCODE_FILE_BODY + ENTRY_SIZE] = 'x';
        CHECK(differencesTo(removed, wrong) != "");
    }
}

TEST_CASE("The place of an update that goes can become one with the data in front of it")
{
    // In slots with gaps the other updates stay where they are
    const std::string gap(UPDATE_SIZE, '\xFF');
    const std::string data(UPDATE_SIZE, 'd');
    const std::string fit = fitOf({ UPDATE_SIZE, 3 * UPDATE_SIZE }, 0x40);
    Recounted removed(imageOf({ data, first, gap, second, gap }, 0, fit));
    removed.remove(UPDATE_SIZE).build();
    REQUIRE(removed.result.error == ReplaceErrors::None);
    const std::string fitAfter = fitOf({ 3 * UPDATE_SIZE }, 0x40);
    CHECK(removed.image == imageOf({ data, gap, gap, second, gap }, 0, fitAfter));
    CHECK(differencesTo(removed, removed.image) == "");
    std::string otherData = data;
    otherData[UPDATE_SIZE - 1] = 'x';
    CHECK(differencesTo(removed, imageOf({ otherData, gap, gap, second, gap }, 0, fitAfter)) != "");
    CHECK(differencesTo(removed, imageOf({ data, data, gap, second, gap }, 0, fitAfter)) != "");
    CHECK(differencesTo(removed, imageOf({ gap, data, gap, second, gap }, 0, fitAfter)) != "");
}

TEST_CASE("Only data behind a FIT with more or fewer entries can have other empty bytes in front of it")
{
    // The parser puts the empty bytes behind the table and the data into one item
    const std::string behind = std::string(0x20, '\xFF') + "data that nobody knows. ";
    Recounted inserted(imageOf({ first }, 0x400, fitOf({ 0 }, 0x20) + behind));
    inserted.insert(0, InsertPlaces::Behind, added);
    const std::string taken = std::string(0x10, '\xFF') + "data that nobody knows. ";
    CHECK(differencesTo(inserted, imageOf({ first, added }, 0, fitOf({ 0, 0x400 }, 0x30) + taken)) == "");
    const std::string other = std::string(0x10, '\xFF') + "data that nobody wants. ";
    CHECK(differencesTo(inserted, imageOf({ first, added }, 0, fitOf({ 0, 0x400 }, 0x30) + other)) != "");
}

// The refusals and notes of changes, as a user reads them
static std::string outcomeTextOf(const Recounted & recounted)
{
    std::vector<ImageChange> list;
    for (size_t i = 0; i < recounted.changes.removals.size(); i++) {
        const ImageChange change = { ChangeKinds::Remove, recounted.changes.removals[i], UByteArray(), UString() };
        list.push_back(change);
    }
    for (size_t i = 0; i < recounted.changes.insertions.size(); i++) {
        const ItemInsertion & insertion = recounted.changes.insertions[i];
        UINT8 kind = ChangeKinds::InsertBehind;
        if (insertion.place == InsertPlaces::Before)
            kind = ChangeKinds::InsertBefore;
        const ImageChange change = { kind, insertion.index, insertion.bytes, UString() };
        list.push_back(change);
    }
    const BuildOutcome outcome = tryChanges(recounted.before.image(), list);
    std::string text;
    for (size_t i = 0; i < outcome.refusals.size(); i++) {
        const BuildRefusal & refusal = outcome.refusals[i];
        text += "refused: "
            + str(refusal.tried.text)
            + ". "
            + str(refusal.inTheWay.text)
            + ". "
            + str(refusal.waysOut)
            + "\n";
    }
    for (size_t i = 0; i < outcome.questions.size(); i++) {
        for (size_t k = 0; k < outcome.questions[i].items.size(); k++)
            text +=
                str(riskName(outcome.questions[i].risk)) + ": " + str(outcome.questions[i].items[k].text) + "\n";
    }
    for (size_t i = 0; i < outcome.notes.size(); i++)
        text += "note: " + str(outcome.notes[i].text) + "\n";
    return text;
}

TEST_CASE("Another number of updates is a question about the FIT, and the user is told what else to know")
{
    const std::string fit = fitOf({ 0, 0x400 }, 0x40);
    const std::string volume = "recovery: Volume with the reset vector on the recovery path changed at ";
    const std::string table = "recovery: FIT on the recovery path changed at 2020h\n";
    Recounted inserted(imageOf({ first, second }, 0x800, fit));
    inserted.insert(0x400, InsertPlaces::Behind, added);
    CHECK(outcomeTextOf(inserted)
          == volume
              + "1800h\n"
              + table
              + "note: New microcode update for CPU 906ED\nnote: FIT: Number of entries: 3, was 2\n");
    Recounted removed(imageOf({ first, second }, 0x800, fit));
    removed.remove(0x400);
    CHECK(outcomeTextOf(removed)
          == volume
              + "1400h\n"
              + table
              + "note: The microcode update for CPU 906EB is gone. That CPU gets none from the image\n"
                "note: FIT: Number of entries: 1, was 2\n");

    // One for a CPU that has one already, and one that no FIT names
    Recounted twice(imageOf({ first, second }, 0x800, fitOf({ 0 }, 0x40)));
    twice.insert(0x400, InsertPlaces::Behind, first);
    CHECK(
        outcomeTextOf(twice)
        == volume
            + "1800h\n"
              "note: New microcode update for CPU 906EA, which the image has another one for\n"
              "note: No FIT leads to the new microcode update for CPU 906EA, as none leads to the one beside it. "
              "Firmware may not find it\n");
}

// The image with another GUID for its volume top file, so that nothing tells its address
static std::string withoutTopFile(std::string image)
{
    const size_t topFile = image.size() - 0x100;
    image[topFile] = (char)(image[topFile] + 1);
    const size_t checksum = topFile + offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck);
    image[checksum] = (char)(image[checksum] - 1);
    return image;
}

TEST_CASE("The user is told when nothing says where the entries of a FIT lead")
{
    const std::string fit = fitOf({ 0, 0x400, 0x800 }, 0x50);
    Recounted inserted(withoutTopFile(imageOf({ first, second, third }, 0x800, fit)));
    REQUIRE(firstItem(inserted.before.model, Types::IntelFit).isValid());
    inserted.insert(0x800, InsertPlaces::Behind, added);
    CHECK(outcomeTextOf(inserted)
          == "note: New microcode update for CPU 906ED\n"
             "note: Nothing tells whether the FIT leads to the new microcode update for CPU 906ED, as the address "
             "of the image isn't known. Firmware may not find it\n");

    // The same for an update that has a gap in front of it once the one there is smaller
    const std::vector<std::string> updates = { microcodeFor(0x906EA, 0x800), second };
    const Parsed before(withoutTopFile(imageOf(updates, 0x800, fitOf({ 0, 0x800 }, 0x40))));
    const ImageChange change = { ChangeKinds::Replace, firstItem(before.model, Types::IntelMicrocode),
                                 toBytes(microcodeFor(0x906EA, 0x400)), UString() };
    const BuildOutcome smaller = tryChanges(before.image(), std::vector<ImageChange>(1, change));
    REQUIRE(smaller.notes.size() == 1);
    CHECK(str(smaller.notes[0].text)
          == "There is a gap in front of the update for CPU 906EB now, and nothing tells whether the FIT leads to "
             "it. Firmware that goes from one update to the next may not find it");
}

TEST_CASE("The user is told why an update can't come or go")
{
    const std::string fit = fitOf({ 0, 0x400 }, 0x40);
    Recounted last(imageOf({ first }, 0x800, fitOf({ 0 }, 0x40)));
    last.remove(0);
    CHECK(outcomeTextOf(last)
          == "refused: The microcode update for CPU 906EA can't be removed. It is the last one that the FIT leads "
             "to, and some machines don't start without one. Insert another one beside it in the same go\n");
    last.insert(0, InsertPlaces::Behind, added);
    CHECK(outcomeTextOf(last).find("refused") == std::string::npos);

    Recounted unnamed(imageOf({ first, second }, 0x800, fitOf({ 0 }, 0x40)));
    unnamed.remove(0x400);
    CHECK(
        outcomeTextOf(unnamed)
        == "refused: The microcode update for CPU 906EB can't be removed. Nothing in the image says how firmware "
           "finds it. Replace it with another one instead\n");

    std::string wrong = added;
    wrong[wrong.size() - 1] ^= 1;
    const struct {
        std::string data;
        const char* text;
    } cases[] = {
        { wrong,
          "refused: The checksum of the new microcode update is wrong. A CPU doesn't take such an update. "
          "Use one that is whole\n" },
        { added + added,
          "refused: The new data isn't a single microcode update of the size its header states. "
          "Firmware takes only one update from each place, by the size in its header. "
          "Use one update with its header\n" }
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        Recounted inserted(imageOf({ first, second }, 0x1000, fit));
        inserted.insert(0, InsertPlaces::Behind, cases[i].data);
        CHECK(outcomeTextOf(inserted) == cases[i].text);
    }

    Recounted full(imageOf({ first, second }, 0x800, fitOf({ 0, 0x400 }, 0x30) + std::string(0x10, 'x')));
    full.insert(0, InsertPlaces::Behind, added);
    CHECK(outcomeTextOf(full)
          == "refused: FIT lacks 10h bytes. Padding is behind it, and the FIT has no unused entry. "
             "Replace an update that the FIT leads to instead\n");
}

TEST_CASE("A list of changes takes updates that come and go, and says what is wrong with others")
{
    const Parsed before(imageOf({ first, second }, 0x800, fitOf({ 0, 0x400 }, 0x40)));
    BuildSession session(&before.model);
    const UModelIndex update = before.model.findByBase(MICROCODE_FILE_BODY);
    const UINT8 kinds[] = { ChangeKinds::Replace, ChangeKinds::InsertBefore, ChangeKinds::InsertBehind,
                            ChangeKinds::Remove };
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        CAPTURE(i);
        CHECK(session.allows(update, kinds[i]));
        CHECK_FALSE(session.allows(fitEntry(before.model, 1), kinds[i]));
    }
    CHECK_FALSE(session.allows(update, ChangeKinds::InsertInto));

    UString problem;
    const ImageChange good = { ChangeKinds::InsertBehind, update, toBytes(added), UString() };
    CHECK(session.add(good, problem) == 1);
    const ImageChange small = { ChangeKinds::InsertBehind, update, toBytes(std::string(0x18, 'x')), UString() };
    CHECK(session.add(small, problem) == 0);
    CHECK(str(problem) == "The new data isn't a single microcode update of the size its header states");
    const ImageChange file = { ChangeKinds::InsertBehind, update,
                               toBytes(ffsFile('A', EFI_FV_FILETYPE_RAW, std::string(0x100, 'x'))), UString() };
    CHECK(session.add(file, problem) == 0);
    CHECK(str(problem) == "The new data isn't a single microcode update of the size its header states");
}

TEST_CASE("Microcode in a file of coreboot takes no other update beside it")
{
    const UByteArray image =
        imageWithControllerFirmware(aligned(cbfsFile(CBFS_FILE_MICROCODE, "microcode", first)));
    const Parsed before(std::string(image.constData(), (size_t)image.size()));
    BuildSession session(&before.model);
    const UModelIndex update = firstItem(before.model, Types::IntelMicrocode);
    REQUIRE(update.isValid());
    CHECK_FALSE(session.allows(update, ChangeKinds::InsertBehind));
    UString problem;
    const ImageChange change = { ChangeKinds::InsertBehind, update, toBytes(added), UString() };
    CHECK(session.add(change, problem) == 0);
    CHECK(str(problem)
          == "Nothing can be inserted at Intel microcode, as the item around it has no place for another");
}

TEST_CASE("The log names the new and the removed entries of a FIT")
{
    Recounted changed(imageOf({ first, second }, 0x800, fitOf({ 0, 0x400 }, 0x50)));
    changed.insert(0x400, InsertPlaces::Behind, added).build();
    REQUIRE(changed.result.error == ReplaceErrors::None);
    const std::string address = str(usprintf("%016llXh", (unsigned long long)topAddress(0x10000, 0x1800)));
    size_t entries = 0;
    size_t counts = 0;
    for (size_t i = 0; i < changed.log.size(); i++) {
        const std::string text = str(changed.log[i].text);
        if (text == "New entry behind it, with the address " + address) {
            entries++;
            CHECK(changed.log[i].result == BuildResults::Inserted);
            CHECK(changed.log[i].index == fitEntry(changed.before.model, 2));
        }
        if (text == "Number of entries: 3, was 2") {
            counts++;
            CHECK(changed.log[i].result == BuildResults::Changed);
            CHECK(changed.log[i].index == firstItem(changed.before.model, Types::IntelFit));
        }
    }
    CHECK(entries == 1);
    CHECK(counts == 1);
}

TEST_SUITE_END();

} // namespace
