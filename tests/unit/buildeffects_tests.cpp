/* buildeffects_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What a change to an image breaks, apart from the bytes it was made for.
 */

#include <string>
#include <vector>

#include "image_helpers.h"
#include "unit_tests.h"
#include "../../common/buildeffects.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/records.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"
#include "../../common/utility.h"

namespace {

// An image of 40h bytes with a padding of 10h bytes at 20h, whose records the cases set
struct PlainImage {
    PlainImage()
        : bytes(toBytes(std::string(0x40, '.'))),
          root(model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(), UString(),
                             UByteArray(), bytes, UByteArray(), Fixed)),
          item(model.addItem(0x20, Types::Padding, 0, UString("padding"), UString(), UString(), UByteArray(),
                             bytes.mid(0x20, 0x10), UByteArray(), Fixed, root))
    { }
    // What changes at an offset do, with the same tree and messages after it
    std::vector<BuildEffect> changedAt(const std::vector<UINT32> & offsets) const
    {
        UByteArray changed = bytes;
        for (size_t i = 0; i < offsets.size(); i++)
            changed[(int)offsets[i]] = 'X';
        const ParsedImage before = { bytes, model, messages };
        const ParsedImage after = { changed, model, messages };
        return effectsOf(before, after);
    }
    std::vector<BuildEffect> changedAt(const UINT32 offset) const
    {
        return changedAt(std::vector<UINT32>(1, offset));
    }
    void addHash(const UINT8 result, const UINT32 offset, const UINT32 size, const UINT32 group = 1,
                 const UINT8 mechanism = IntegrityMechanisms::DellRanges)
    {
        INTEGRITY_RECORD integrityRecord = { };
        integrityRecord.offset = offset;
        integrityRecord.size = size;
        integrityRecord.group = group;
        integrityRecord.mechanism = mechanism;
        integrityRecord.result = result;
        REQUIRE(model.addRecord(item, integrityRecord));
    }
    TreeModel model;
    UByteArray bytes;
    UModelIndex root;
    UModelIndex item;
    std::vector<Message> messages;
};

// An image and what the parser makes of it
struct ParsedBytes {
    explicit ParsedBytes(const std::string & image) : bytes(toBytes(image))
    {
        FfsParser parser(&model);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        messages = parser.getMessages();
    }
    UByteArray bytes;
    TreeModel model;
    std::vector<Message> messages;
};

static std::vector<BuildEffect> effects(const ParsedBytes & before, const ParsedBytes & after)
{
    const ParsedImage imageBefore = { before.bytes, before.model, before.messages };
    const ParsedImage imageAfter = { after.bytes, after.model, after.messages };
    return effectsOf(imageBefore, imageAfter);
}

static std::string volumeOfThree(const std::string & data, const UINT8 type = EFI_FV_FILETYPE_RAW)
{
    std::vector<std::string> files(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde"));
    files.push_back(ffsFile(0x42, type, data));
    files.push_back(ffsFile(0x43, EFI_FV_FILETYPE_RAW, "klmno"));
    return ffsVolume(files);
}

TEST_CASE("A change that nothing covers has no effects")
{
    const ParsedBytes before(volumeOfThree("fghij"));
    const ParsedBytes after(volumeOfThree("FGHIJ"));
    REQUIRE(before.model.rowCount(before.model.index(0, 0, before.model.index(0, 0))) >= 3);
    CHECK(effects(before, after).empty());
    CHECK(effects(before, before).empty());
}

TEST_CASE("A change breaks every hash and signature that covers it and was right")
{
    PlainImage image;
    image.addHash(IntegrityResults::Valid, 0x00, 0x10);
    image.addHash(IntegrityResults::Valid, 0x18, 0x08);
    const struct {
        UINT32 offset;
        bool breaks;
    } cases[] = {
        { 0x00, true }, { 0x0F, true }, { 0x10, false }, { 0x17, false },
        { 0x18, true }, { 0x1F, true }, { 0x30, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<BuildEffect> found = image.changedAt(cases[i].offset);
        if (!cases[i].breaks) {
            CHECK(found.empty());
            continue;
        }
        REQUIRE(found.size() == 1);
        CHECK(found[0].kind == BuildEffectKinds::BreaksHash);
        CHECK(found[0].index == image.item);
        CHECK(found[0].text
              == usprintf("Dell protected range hash covers the change at %Xh", (unsigned)cases[i].offset));
    }
}

TEST_CASE("Several changes break a hash once, and each hash on its own")
{
    PlainImage image;
    image.addHash(IntegrityResults::Valid, 0x00, 0x08, 1);
    image.addHash(IntegrityResults::Valid, 0x04, 0x08, 2);
    const UINT32 offsets[] = { 2, 5, 7, 0x3F };
    const std::vector<BuildEffect> found = image.changedAt(std::vector<UINT32>(offsets, offsets + 4));
    REQUIRE(found.size() == 2);
    CHECK(found[0].text == UString("Dell protected range hash covers the change at 2h"));
    CHECK(found[1].text == UString("Dell protected range hash covers the change at 5h"));
}

TEST_CASE("A hash that can't be verified may break, and one that is wrong can't")
{
    PlainImage unverified;
    unverified.addHash(IntegrityResults::NotVerified, 0x00, 0x10);
    REQUIRE(unverified.changedAt(5).size() == 1);
    CHECK(unverified.changedAt(5)[0].kind == BuildEffectKinds::MayBreakHash);
    CHECK(unverified.changedAt(0x10).empty());

    PlainImage wrong;
    wrong.addHash(IntegrityResults::Invalid, 0x00, 0x10);
    CHECK(wrong.changedAt(5).empty());
    CHECK(wrong.changedAt(0x25).empty());
}

TEST_CASE("A hash that names no range may break with any change")
{
    PlainImage image;
    image.addHash(IntegrityResults::NotVerified, 0, 0, 1, IntegrityMechanisms::BootGuardObb);
    const std::vector<BuildEffect> found = image.changedAt(0x3F);
    REQUIRE(found.size() == 1);
    CHECK(found[0].kind == BuildEffectKinds::MayBreakHash);
    CHECK(found[0].text == UString("Boot Guard OBB hash doesn't say what it covers"));
}

TEST_CASE("A change to the bytes of a signature breaks it as one to the bytes it covers")
{
    PlainImage image;
    image.addHash(IntegrityResults::Valid, 0x00, 0x08, 3, IntegrityMechanisms::AcmSignature);
    SIGNATURE_BLOCK_RECORD blockRecord = { };
    blockRecord.offset = 0x10;
    blockRecord.size = 4;
    blockRecord.group = 3;
    REQUIRE(image.model.addRecord(image.item, blockRecord));
    blockRecord.offset = 0x18;
    blockRecord.group = 4; // Of no hash
    REQUIRE(image.model.addRecord(image.item, blockRecord));
    REQUIRE(image.changedAt(0x13).size() == 1);
    CHECK(image.changedAt(0x13)[0].kind == BuildEffectKinds::BreaksHash);
    CHECK(image.changedAt(0x18).empty());
}

TEST_CASE("A hash breaks when its stored value changes, which the parser finds out")
{
    // Two hashes over the same bytes, which don't change. The results are those after the change
    const struct {
        UINT8 first;
        UINT8 second;
        UINT8 secondMechanism;
        size_t broken;
    } cases[] = {
        { IntegrityResults::Valid, IntegrityResults::Valid, IntegrityMechanisms::DellRanges, 0 },
        { IntegrityResults::Valid, IntegrityResults::Invalid, IntegrityMechanisms::DellRanges, 1 },
        { IntegrityResults::Invalid, IntegrityResults::Invalid, IntegrityMechanisms::DellRanges, 2 },
        // What can't be verified now may still be right, and another hash isn't the one that was there
        { IntegrityResults::NotVerified, IntegrityResults::Valid, IntegrityMechanisms::DellRanges, 0 },
        { IntegrityResults::Valid, IntegrityResults::Invalid, IntegrityMechanisms::Phoenix, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        PlainImage before;
        before.addHash(IntegrityResults::Valid, 0, 0x10, 1);
        before.addHash(IntegrityResults::Valid, 0, 0x10, 2);
        PlainImage after;
        after.addHash(cases[i].first, 0, 0x10, 5);
        after.addHash(cases[i].second, 0, 0x10, 6, cases[i].secondMechanism);
        const ParsedImage parsedBefore = { before.bytes, before.model, before.messages };
        const ParsedImage parsedAfter = { after.bytes, after.model, after.messages };
        const std::vector<BuildEffect> found = effectsOf(parsedBefore, parsedAfter);
        REQUIRE(found.size() == cases[i].broken);
        for (size_t j = 0; j < found.size(); j++) {
            CHECK(found[j].kind == BuildEffectKinds::BreaksHash);
            CHECK(found[j].index == before.item);
            CHECK(found[j].text == UString("Dell protected range hash isn't right any more"));
        }
        // One that covers the change is told once
        UByteArray changed = after.bytes;
        changed[5] = 'X';
        const ParsedImage changedAfter = { changed, after.model, after.messages };
        CHECK(effectsOf(parsedBefore, changedAfter).size() == 2);
    }
    PlainImage before;
    before.addHash(IntegrityResults::Valid, 0, 0x10);
    const PlainImage after;
    const ParsedImage parsedBefore = { before.bytes, before.model, before.messages };
    const ParsedImage parsedAfter = { after.bytes, after.model, after.messages };
    CHECK(effectsOf(parsedBefore, parsedAfter).empty());
}

TEST_CASE("A change to an item on a recovery path is named with each of its reasons")
{
    PlainImage image;
    RECOVERY_PATH_RECORD pathRecord = { };
    pathRecord.reason = RecoveryPathReasons::BootBlock;
    REQUIRE(image.model.addRecord(image.item, pathRecord));
    pathRecord.reason = RecoveryPathReasons::Fit;
    REQUIRE(image.model.addRecord(image.item, pathRecord));
    const std::vector<BuildEffect> found = image.changedAt(0x20);
    REQUIRE(found.size() == 2);
    CHECK(found[0].kind == BuildEffectKinds::RecoveryPath);
    CHECK(found[0].index == image.item);
    CHECK(found[0].text == UString("Boot block on the recovery path changed at 20h"));
    CHECK(found[1].text == UString("FIT on the recovery path changed at 20h"));
    CHECK(image.changedAt(0x1F).empty());
    CHECK(image.changedAt(0x30).empty());

    // Unpacked data counts its offsets from its own start, so one in it lies at no place of the image
    const UModelIndex unpacked =
        image.model.addItem(0, Types::Padding, 0, UString("unpacked"), UString(), UString(), UByteArray(),
                            toBytes("1234"), UByteArray(), Fixed, image.item);
    image.model.setCompressed(image.item, true);
    image.model.setCompressed(unpacked, true);
    REQUIRE(image.model.addRecord(unpacked, pathRecord));
    CHECK(image.changedAt(0x20).size() == 2);
}

TEST_CASE("Only new warnings and errors are effects of a change, not those the image had")
{
    const std::string right = volumeOfThree("fghij");
    std::string wrong = right;
    wrong[wrong.find(std::string(16, 'B')) + 16] += 1;
    const ParsedBytes before(right);
    const ParsedBytes after(wrong);
    REQUIRE(after.messages.size() == before.messages.size() + 1);
    const std::vector<BuildEffect> found = effects(before, after);
    REQUIRE(found.size() == 1);
    CHECK(found[0].kind == BuildEffectKinds::NewMessage);
    CHECK(found[0].index == after.model.index(1, 0, after.model.index(0, 0, after.model.index(0, 0))));
    // With its level, number and place
    const std::vector<Message> & messages = after.messages;
    for (size_t i = 0; i < messages.size(); i++)
        CHECK(
            (messages[i].index != found[0].index || found[0].text == messageToUString(&after.model, messages[i])));
    CHECK(effects(after, before).empty());

    // The same message with another value in it isn't new, and one at another item is
    std::string other = wrong;
    other[other.find(std::string(16, 'B')) + 16] += 1;
    CHECK(effects(after, ParsedBytes(other)).empty());
    std::string elsewhere = right;
    elsewhere[elsewhere.find(std::string(16, 'C')) + 16] += 1;
    CHECK(effects(after, ParsedBytes(elsewhere)).size() == 1);
}

TEST_CASE("Information messages are no effects of a change, and a second message of one kind is")
{
    PlainImage image;
    const Message info = { MessageLevels::Info, 1, UString("info"), image.item };
    const Message error = { MessageLevels::Error, 2, UString("error"), image.item };
    const std::vector<Message> one(1, error);
    std::vector<Message> more(2, error);
    more.push_back(info);
    const ParsedImage before = { image.bytes, image.model, one };
    const ParsedImage after = { image.bytes, image.model, more };
    CHECK(effectsOf(before, after).size() == 1);
    CHECK(effectsOf(after, before).empty());
    CHECK(effectsOf(after, after).empty());
}

TEST_CASE("A message is another one with another number, at another item, or in unpacked data")
{
    PlainImage image;
    const UModelIndex unpacked =
        image.model.addItem(0, Types::Padding, 0, UString("unpacked"), UString(), UString(), UByteArray(),
                            toBytes("1234"), UByteArray(), Fixed, image.item);
    image.model.setCompressed(image.item, true);
    image.model.setCompressed(unpacked, true);
    const struct {
        UINT32 number;
        UModelIndex index;
        size_t expected;
    } cases[] = {
        { 2, image.item, 0 },
        { 3, image.item, 1 },
        { 2, image.root, 1 },
        { 2, unpacked, 1 },
    };
    const Message error = { MessageLevels::Error, 2, UString("error"), image.item };
    const std::vector<Message> known(1, error);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Message other = { MessageLevels::Error, cases[i].number, UString("other"), cases[i].index };
        const std::vector<Message> messages(1, other);
        const ParsedImage before = { image.bytes, image.model, known };
        const ParsedImage after = { image.bytes, image.model, messages };
        CHECK(effectsOf(before, after).size() == cases[i].expected);
    }
}

// Items of 4 bytes in an image, as their offsets with a letter for their subtype: "0a 4b"
static void addItems(TreeModel & model, const std::string & items, const UModelIndex & parent = UModelIndex())
{
    UModelIndex holder = parent;
    if (!holder.isValid())
        holder = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(), UString(),
                               UByteArray(), toBytes(std::string(0x40, '.')), UByteArray(), Fixed);
    for (size_t i = 0; i + 1 < items.size(); i += 3) {
        const UINT32 offset = (UINT32)(items[i] - '0');
        (void)model.addItem(offset, Types::Padding, (UINT8)(items[i + 1] - 'a'), UString("padding"), UString(),
                            UString(), UByteArray(), toBytes("...."), UByteArray(), Fixed, holder);
    }
}

TEST_CASE("All items that differ in one parent are one effect, on the first one from before the change")
{
    const struct {
        const char* before;
        const char* after;
        int row; // Of the item named, or -1 for the parent
        const char* text;
    } cases[] = {
        { "0a 4a 8a", "0a 4a 8a", 0, "" },
        { "0a 4a 8a", "0a 4b 8a", 1, "1 item differs" },
        { "0a 4a 8a", "0b 4b 8b", 0, "3 items differ" },
        // Gone, also at the end
        { "0a 4a 8a", "0a 8a", 1, "1 item differs" },
        { "0a 4a 8a", "0a", 1, "2 items differ" },
        { "0a 4a 8a", "", 0, "3 items differ" },
        // New, also at the end. Only the parent was there before
        { "0a 8a", "0a 4a 8a", -1, "1 item differs" },
        { "", "0a 4a", -1, "2 items differ" },
        { "0a 8a", "0a 4a 8b", 1, "2 items differ" },
    };
    const UByteArray bytes = toBytes(std::string(0x40, '.'));
    const std::vector<Message> messages;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel oldModel;
        TreeModel newModel;
        addItems(oldModel, cases[i].before);
        addItems(newModel, cases[i].after);
        const ParsedImage before = { bytes, oldModel, messages };
        const ParsedImage after = { bytes, newModel, messages };
        const std::vector<BuildEffect> found = effectsOf(before, after);
        if (cases[i].text[0] == '\0') {
            CHECK(found.empty());
            continue;
        }
        REQUIRE(found.size() == 1);
        CHECK(found[0].kind == BuildEffectKinds::OtherTree);
        CHECK(found[0].text == UString(cases[i].text));
        const UModelIndex root = oldModel.index(0, 0);
        const UModelIndex expected = cases[i].row < 0 ? root : oldModel.index(cases[i].row, 0, root);
        CHECK(found[0].index == expected);
    }
}

TEST_CASE("Items are the same with their type, subtype and the sizes of their parts")
{
    const struct {
        UINT8 type;
        UINT8 subtype;
        const char* header;
        const char* body;
        const char* tail;
        size_t expected;
    } cases[] = {
        { Types::File, 1, "hh", "bbbb", "tt", 0 },    { Types::File, 1, "HH", "BBBB", "TT", 0 },
        { Types::Padding, 1, "hh", "bbbb", "tt", 1 }, { Types::File, 2, "hh", "bbbb", "tt", 1 },
        { Types::File, 1, "h", "bbbb", "tt", 1 },     { Types::File, 1, "hh", "bbb", "tt", 1 },
        { Types::File, 1, "hh", "bbbb", "t", 1 },
    };
    const UByteArray bytes = toBytes(std::string(0x40, '.'));
    const std::vector<Message> messages;
    const size_t count = sizeof(cases) / sizeof(cases[0]);
    std::vector<TreeModel> models(count);
    for (size_t i = 0; i < count; i++) {
        CAPTURE(i);
        (void)models[i].addItem(0, cases[i].type, cases[i].subtype, UString("item"), UString(), UString(),
                                toBytes(cases[i].header), toBytes(cases[i].body), toBytes(cases[i].tail), Fixed);
        const ParsedImage before = { bytes, models[0], messages };
        const ParsedImage after = { bytes, models[i], messages };
        CHECK(effectsOf(before, after).size() == cases[i].expected);
    }
}

TEST_CASE("Items that differ are found below those that are the same, and not below those that differ")
{
    const UByteArray bytes = toBytes(std::string(0x40, '.'));
    const std::vector<Message> messages;
    TreeModel oldModel;
    TreeModel newModel;
    TreeModel otherModel;
    addItems(oldModel, "0a 4a");
    addItems(newModel, "0a 4a");
    addItems(otherModel, "0a 4b");
    const UModelIndex oldItem = oldModel.index(1, 0, oldModel.index(0, 0));
    addItems(oldModel, "0a", oldItem);
    addItems(newModel, "0b", newModel.index(1, 0, newModel.index(0, 0)));
    addItems(otherModel, "0b", otherModel.index(1, 0, otherModel.index(0, 0)));
    const ParsedImage before = { bytes, oldModel, messages };
    const ParsedImage after = { bytes, newModel, messages };
    const ParsedImage other = { bytes, otherModel, messages };
    REQUIRE(effectsOf(before, after).size() == 1);
    CHECK(effectsOf(before, after)[0].index == oldModel.index(0, 0, oldItem));
    REQUIRE(effectsOf(before, other).size() == 1);
    CHECK(effectsOf(before, other)[0].index == oldItem);
}

TEST_CASE("A file that becomes one of another type is an effect of the change")
{
    const ParsedBytes before(volumeOfThree("fghij"));
    const UModelIndex volume = before.model.index(0, 0, before.model.index(0, 0));
    const ParsedBytes otherKind(volumeOfThree("fghij", EFI_FV_FILETYPE_FREEFORM));
    std::vector<BuildEffect> found = effects(before, otherKind);
    size_t trees = 0;
    for (size_t i = 0; i < found.size(); i++) {
        if (found[i].kind != BuildEffectKinds::OtherTree)
            continue;
        trees++;
        CHECK(found[i].index == before.model.index(1, 0, volume));
        CHECK(found[i].text == UString("1 item differs"));
    }
    CHECK(trees == 1);
}

TEST_CASE("Bytes that only one of the images has are a change")
{
    PlainImage image;
    image.addHash(IntegrityResults::Valid, 0x3E, 2);
    const UByteArray shorter = image.bytes.left(0x3F);
    const ParsedImage before = { image.bytes, image.model, image.messages };
    const ParsedImage after = { shorter, image.model, image.messages };
    REQUIRE(effectsOf(before, after).size() == 1);
    CHECK(effectsOf(before, after)[0].text == UString("Dell protected range hash covers the change at 3Fh"));
}

}
