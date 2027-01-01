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

#include "hashed_images.h"
#include "image_helpers.h"
#include "parsed_image.h"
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

TEST_CASE("A change that begins in front of a hash is told by the first byte the hash covers")
{
    PlainImage image;
    image.addHash(IntegrityResults::Valid, 0x08, 0x10);
    const UINT32 offsets[] = { 6, 7, 8, 9 };
    const std::vector<BuildEffect> found = image.changedAt(std::vector<UINT32>(offsets, offsets + 4));
    REQUIRE(found.size() == 1);
    CHECK(found[0].text == UString("Dell protected range hash covers the change at 8h"));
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

TEST_CASE("A stored hash that is right again after a change under it isn't broken")
{
    PlainImage before;
    before.addHash(IntegrityResults::Valid, 0x00, 0x10);
    before.addStoredHash(1);
    CHECK(before.changedAt(0x08).empty());

    UByteArray bytes = before.bytes;
    bytes[8] = 'X';
    const UINT8 results[] = { IntegrityResults::Invalid, IntegrityResults::NotVerified };
    for (size_t i = 0; i < sizeof(results) / sizeof(results[0]); i++) {
        CAPTURE(i);
        PlainImage changed;
        changed.addHash(results[i], 0x00, 0x10);
        changed.addStoredHash(1);
        const ParsedImage after = { bytes, changed.model, changed.messages };
        const std::vector<BuildEffect> found = effectsOf(before.image(), after);
        REQUIRE(found.size() == 1);
        CHECK(found[0].kind == BuildEffectKinds::BreaksHash);
        CHECK(found[0].text == UString("Dell protected range hash covers the change at 8h"));
    }
    // It can also be gone
    const PlainImage without;
    const ParsedImage after = { bytes, without.model, without.messages };
    CHECK(effectsOf(before.image(), after).size() == 1);
}

TEST_CASE("A hash that stands for two places names the one without the change")
{
    const std::string text = "Dell protected range hash covers the change at 4h";
    const std::string other = ". It stands for the volume at 8h too, which doesn't have this change";
    const struct {
        std::vector<UINT32> changes;
        bool isSigned;
        std::string text;
    } cases[] = {
        { { 0x04 }, false, text + other },
        { { 0x04, 0x0D }, false, text + other },
        { { 0x04, 0x0C }, false, text }, // Both have it
        { { 0x04 }, true, text },        // The same change in the other one wouldn't help
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        PlainImage before;
        before.addHash(IntegrityResults::Valid, 0x00, 0x08, 1);
        before.addHash(IntegrityResults::Valid, 0x08, 0x08, 2);
        before.addStoredHash(1);
        before.addStoredHash(2);
        if (cases[i].isSigned)
            before.addHash(IntegrityResults::Valid, 0x20, 0x10, 3, IntegrityMechanisms::BootPolicySignature);
        UByteArray bytes = before.bytes;
        for (size_t k = 0; k < cases[i].changes.size(); k++)
            bytes[(int)cases[i].changes[k]] = 'X';
        const PlainImage without;
        const ParsedImage after = { bytes, without.model, without.messages };
        const std::vector<BuildEffect> found = effectsOf(before.image(), after);
        REQUIRE(!found.empty());
        CHECK(str(found[0].text) == cases[i].text);
    }
}

TEST_CASE("One of two hashes over the same bytes that is wrong now is broken")
{
    PlainImage before;
    PlainImage changed;
    for (UINT32 group = 1; group < 3; group++) {
        before.addHash(IntegrityResults::Valid, 0x00, 0x10, group);
        before.addStoredHash(group);
        changed.addStoredHash(group);
    }
    changed.addHash(IntegrityResults::Valid, 0x00, 0x10, 1);
    changed.addHash(IntegrityResults::Invalid, 0x00, 0x10, 2);
    UByteArray bytes = before.bytes;
    bytes[8] = 'X';
    const ParsedImage after = { bytes, changed.model, changed.messages };
    CHECK(effectsOf(before.image(), after).size() == 1);
}

TEST_CASE("A stored hash whose item moved is the same one")
{
    HashedImage contents = imageWithThreeFiles();
    const std::string image = contents.make();
    const Parsed before(image);
    // The hash file goes behind the other one, which the second range doesn't cover then
    const std::string hashFile = image.substr(HASHED_VOLUME_SIZE + 0x48, HASHED_LAST_FILES - HASH_SECTION + 0x18);
    const std::string other = padTo(contents.last[0], ALIGN8(contents.last[0].size()), '\xFF');
    std::string moved = image;
    moved.replace(HASHED_VOLUME_SIZE + 0x48, hashFile.size() + other.size(), other + hashFile);
    const Parsed after(moved);
    const std::vector<BuildEffect> found = effectsOf(before.image(), after.image());
    size_t broken = 0;
    for (size_t i = 0; i < found.size(); i++) {
        if (found[i].kind == BuildEffectKinds::BreaksHash)
            broken++;
    }
    CHECK(broken == 1);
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
    CHECK(image.changedAt(std::vector<UINT32>()).empty());
}

static std::vector<BuildEffect> effects(const PlainImage & before, const PlainImage & after)
{
    const ParsedImage imageBefore = { before.bytes, before.model, before.messages };
    const ParsedImage imageAfter = { after.bytes, after.model, after.messages };
    return effectsOf(imageBefore, imageAfter);
}

TEST_CASE("A change to the bytes of a signature breaks it unless the parser still finds it right")
{
    // Some formats have room next to the signature, which belongs to its bytes as well
    const struct {
        UINT8 before;
        UINT8 after;
        UINT32 offset;
        UINT8 kind;
        const char* text;
    } cases[] = {
        { IntegrityResults::Valid, IntegrityResults::Valid, 0x13, 0, NULL },
        { IntegrityResults::Valid, IntegrityResults::Invalid, 0x13, BuildEffectKinds::BreaksHash,
          "ACM signature is wrong now" },
        { IntegrityResults::Invalid, IntegrityResults::Invalid, 0x13, 0, NULL },
        { IntegrityResults::NotVerified, IntegrityResults::NotVerified, 0x13, BuildEffectKinds::MayBreakHash,
          "ACM signature itself changed at 13h" },
        { IntegrityResults::NotVerified, IntegrityResults::NotVerified, 0x14, 0, NULL },
        // In the bytes of a signature that has no record
        { IntegrityResults::NotVerified, IntegrityResults::NotVerified, 0x18, 0, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        PlainImage images[2];
        for (int j = 0; j < 2; j++) {
            const UINT8 result = j == 0 ? cases[i].before : cases[i].after;
            images[j].addHash(result, 0x00, 0x08, 3, IntegrityMechanisms::AcmSignature);
            SIGNATURE_BLOCK_RECORD blockRecord = { };
            blockRecord.offset = 0x10;
            blockRecord.size = 4;
            blockRecord.group = 3;
            REQUIRE(images[j].model.addRecord(images[j].item, blockRecord));
            blockRecord.offset = 0x18;
            blockRecord.group = 4;
            REQUIRE(images[j].model.addRecord(images[j].item, blockRecord));
        }
        images[1].bytes[(int)cases[i].offset] = 'X';
        const std::vector<BuildEffect> found = effects(images[0], images[1]);
        if (!cases[i].text) {
            CHECK(found.empty());
            continue;
        }
        REQUIRE(found.size() == 1);
        CHECK(found[0].kind == cases[i].kind);
        CHECK(found[0].group == 3);
        CHECK(found[0].text == UString(cases[i].text));
    }
}

TEST_CASE("A hash breaks when its stored value changes, which the parser finds out")
{
    const UINT8 valid = IntegrityResults::Valid;
    const UINT8 invalid = IntegrityResults::Invalid;
    const UINT8 unverified = IntegrityResults::NotVerified;
    const UINT8 none = 0xFF;
    const UINT8 breaks = BuildEffectKinds::BreaksHash;
    const UINT8 mayBreak = BuildEffectKinds::MayBreakHash;
    const char* const wrong = "Dell protected range hash is wrong now";
    const char* const unclear = "Dell protected range hash can't be verified any more";
    const char* const gone = "Dell protected range hash isn't found any more";
    // The results of two hashes over the same bytes, which don't change, and what is said about each
    const struct {
        UINT8 before[2];
        UINT8 after[2];
        UINT8 kinds[2];
        const char* texts[2];
    } cases[] = {
        { { valid, valid }, { valid, valid }, { 0, 0 }, { NULL, NULL } },
        { { valid, valid }, { valid, invalid }, { 0, breaks }, { NULL, wrong } },
        { { valid, valid }, { invalid, valid }, { 0, breaks }, { NULL, wrong } },
        { { valid, valid }, { invalid, invalid }, { breaks, breaks }, { wrong, wrong } },
        { { valid, valid }, { unverified, valid }, { 0, mayBreak }, { NULL, unclear } },
        { { valid, valid }, { valid, none }, { 0, breaks }, { NULL, gone } },
        { { valid, valid }, { none, none }, { breaks, breaks }, { gone, gone } },
        // One that was wrong can't break, and it isn't known whether one was right that couldn't be verified
        { { invalid, invalid }, { none, invalid }, { 0, 0 }, { NULL, NULL } },
        { { valid, invalid }, { invalid, invalid }, { breaks, 0 }, { wrong, NULL } },
        { { valid, unverified }, { valid, valid }, { 0, 0 }, { NULL, NULL } },
        { { valid, unverified }, { valid, unverified }, { 0, 0 }, { NULL, NULL } },
        { { valid, unverified }, { valid, invalid }, { 0, mayBreak }, { NULL, wrong } },
        { { valid, unverified }, { valid, none }, { 0, mayBreak }, { NULL, gone } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        PlainImage before;
        PlainImage after;
        for (UINT32 j = 0; j < 2; j++) {
            before.addHash(cases[i].before[j], 0, 0x10, 1 + j);
            if (cases[i].after[j] != none)
                after.addHash(cases[i].after[j], 0, 0x10, 5 + j);
        }
        const std::vector<BuildEffect> found = effects(before, after);
        size_t next = 0;
        for (UINT32 j = 0; j < 2; j++) {
            if (!cases[i].texts[j])
                continue;
            REQUIRE(next < found.size());
            CHECK(found[next].kind == cases[i].kinds[j]);
            CHECK(found[next].index == before.item);
            CHECK(found[next].group == 1 + j);
            CHECK(found[next].text == UString(cases[i].texts[j]));
            next++;
        }
        CHECK(found.size() == next);
    }
}

TEST_CASE("A hash of the same bytes is another one with another mechanism, algorithm, item or range")
{
    PlainImage before;
    before.addHash(IntegrityResults::Valid, 0, 0x10);
    INTEGRITY_RECORD same = { };
    same.size = 0x10;
    same.group = 1;
    same.mechanism = IntegrityMechanisms::DellRanges;
    same.result = IntegrityResults::Valid;
    for (int i = 0; i < 6; i++) {
        CAPTURE(i);
        INTEGRITY_RECORD integrityRecord = same;
        PlainImage after;
        UModelIndex holder = after.item;
        if (i == 1)
            integrityRecord.mechanism = IntegrityMechanisms::Phoenix;
        else if (i == 2)
            integrityRecord.algorithm = 0x0B;
        else if (i == 3)
            holder = after.root;
        else if (i == 4)
            integrityRecord.offset = 1;
        else if (i == 5)
            integrityRecord.size = 0x11;
        REQUIRE(after.model.addRecord(holder, integrityRecord));
        const std::vector<BuildEffect> found = effects(before, after);
        if (i == 0) {
            CHECK(found.empty());
        }
        else {
            REQUIRE(found.size() == 1);
            CHECK(found[0].text == UString("Dell protected range hash isn't found any more"));
        }
        // One that covers a change is told once
        after.bytes[5] = 'X';
        const std::vector<BuildEffect> foundOver = effects(before, after);
        REQUIRE(foundOver.size() == 1);
        CHECK(foundOver[0].text == UString("Dell protected range hash covers the change at 5h"));
        CHECK(foundOver[0].group == 1);
    }
}

TEST_CASE("A hash is gone with the item that holds it")
{
    PlainImage before;
    before.addHash(IntegrityResults::Valid, 0, 0x10);
    TreeModel modelAfter;
    (void)modelAfter.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(), UString(),
                             UByteArray(), before.bytes, UByteArray());
    const ParsedImage imageBefore = { before.bytes, before.model, before.messages };
    const ParsedImage imageAfter = { before.bytes, modelAfter, before.messages };
    const std::vector<BuildEffect> found = effectsOf(imageBefore, imageAfter);
    REQUIRE(found.size() == 2);
    CHECK(found[0].kind == BuildEffectKinds::BreaksHash);
    CHECK(found[0].index == before.item);
    CHECK(found[1].kind == BuildEffectKinds::OtherTree);
}

TEST_CASE("Any change may break the hashes that were left out of an item with too many of them")
{
    PlainImage image;
    PIN_RECORD pinRecord = { };
    pinRecord.reason = PinReasons::NotUnderstood;
    pinRecord.detail = NotUnderstoodCauses::RecordsDropped;
    REQUIRE(image.model.addRecord(image.item, pinRecord));
    const std::vector<BuildEffect> found = image.changedAt(0x3F);
    REQUIRE(found.size() == 1);
    CHECK(found[0].kind == BuildEffectKinds::MayBreakHash);
    CHECK(found[0].index == image.item);
    CHECK(found[0].text == UString("Hashes left out of the list, as there are too many, can cover the change"));
    CHECK(effects(image, image).empty());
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
                            toBytes("1234"), UByteArray(), image.item);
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

TEST_CASE("The effect of a new message has its number, and one of a hash has none")
{
    const ParsedBytes before(volumeOfThree("fghij"));
    std::vector<std::string> files(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde"));
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, "fghij"));
    files.push_back(ffsFile(0x43, EFI_FV_FILETYPE_RAW, "klmno"));
    const ParsedBytes after(ffsVolume(files));
    const std::vector<BuildEffect> found = effects(before, after);
    REQUIRE(found.size() == 1);
    CHECK(found[0].kind == BuildEffectKinds::NewMessage);
    CHECK(found[0].message == FileMessages::DuplicateGuid);

    PlainImage image;
    image.addHash(IntegrityResults::Valid, 0, 0x40);
    const std::vector<BuildEffect> broken = image.changedAt(0x30);
    REQUIRE(broken.size() == 1);
    CHECK(broken[0].kind == BuildEffectKinds::BreaksHash);
    CHECK(broken[0].message == 0);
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
                            toBytes("1234"), UByteArray(), image.item);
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
                               UByteArray(), toBytes(std::string(0x40, '.')), UByteArray());
    for (size_t i = 0; i + 1 < items.size(); i += 3) {
        const UINT32 offset = (UINT32)(items[i] - '0');
        (void)model.addItem(offset, Types::Padding, (UINT8)(items[i + 1] - 'a'), UString("padding"), UString(),
                            UString(), UByteArray(), toBytes("...."), UByteArray(), holder);
    }
}

TEST_CASE("A message of an item that moved isn't new, and one of another item in its place is")
{
    const UByteArray bytes = toBytes(std::string(0x40, '.'));
    const struct {
        UINT32 place;
        const char* name;
        size_t effects;
    } cases[] = { { 0x20, "module", 0 }, { 0x28, "module", 0 }, { 0x28, "other", 1 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel models[2];
        std::vector<Message> messages[2];
        for (size_t k = 0; k < 2; k++) {
            const UINT32 place = k == 0 ? 0x20 : cases[i].place;
            const char* const nameText = k == 0 ? "module" : cases[i].name;
            const UString name(nameText);
            const UModelIndex root = models[k].addItem(0, Types::Image, Subtypes::UefiImage, UString("image"),
                                                       UString(), UString(), UByteArray(), bytes, UByteArray());
            const UModelIndex item =
                models[k].addItem(place, Types::File, EFI_FV_FILETYPE_PEIM, name, UString(), UString(),
                                  UByteArray(), bytes.left(0x10), UByteArray(), root);
            const Message message = { MessageLevels::Warning, FileMessages::DuplicateGuid, UString("a"), item };
            messages[k].push_back(message);
        }
        const ParsedImage before = { bytes, models[0], messages[0] };
        const ParsedImage after = { bytes, models[1], messages[1] };
        const std::vector<BuildEffect> found = effectsOf(before, after);
        const size_t count = (size_t)std::count_if(found.begin(), found.end(), [](const BuildEffect & effect) {
            return effect.kind == BuildEffectKinds::NewMessage;
        });
        CHECK(count == cases[i].effects);
    }
}

TEST_CASE("The new message of a copy is the copy's, also where the copy takes the place of an item that moved")
{
    // Files with a section of an unknown type each, and a copy of the third behind it, with another name
    const char* const bodies[] = { "aaaa", "bbbb", "cccc", "dddd" };
    std::vector<std::string> files;
    for (size_t i = 0; i < 4; i++)
        files.push_back(ffsFile((UINT8)(0x41 + i), EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, bodies[i])));
    std::vector<std::string> doubled = files;
    doubled.insert(doubled.begin() + 3, ffsFile(0x45, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, "cccc")));
    const ParsedBytes before(ffsVolume(files, 0x200));
    const ParsedBytes after(ffsVolume(doubled, 0x200));
    REQUIRE(after.messages.size() == before.messages.size() + 1);
    std::vector<BuildEffect> found = effects(before, after);
    found.erase(
        std::remove_if(found.begin(), found.end(),
                       [](const BuildEffect & effect) { return effect.kind != BuildEffectKinds::NewMessage; }),
        found.end());
    REQUIRE(found.size() == 1);
    const UModelIndex volume = after.model.index(0, 0, after.model.index(0, 0));
    CHECK(found[0].index == after.model.index(0, 0, after.model.index(3, 0, volume)));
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

TEST_CASE("A reference that leads to something else now is an effect of the change")
{
    const struct {
        UINT32 firstSize;
        UINT8 secondType;
        const char* text; // NULL for no effect
    } cases[] = {
        { 0x20, Types::IntelMicrocode, NULL },
        { 0x10, Types::IntelMicrocode,
          "Address FFFFFF60h led to \"second\", and leads into \"second\" at 10h now" },
        { 0x30, Types::IntelMicrocode,
          "Address FFFFFF60h led to \"second\", and leads into \"first\" at 20h now" },
        { 0x20, Types::Padding, "Address FFFFFF60h led to \"second\", and leads to \"second\" now" },
        { 0x18, Types::IntelMicrocode,
          "Address FFFFFF60h led to \"second\", and leads into \"second\" at 8h now" },
    };
    const UByteArray bytes = toBytes(std::string(0x100, '.'));
    const std::vector<Message> messages;
    TreeModel oldModel;
    addReferencedItems(oldModel, 0x20, Types::IntelMicrocode);
    const ParsedImage before = { bytes, oldModel, messages };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel newModel;
        addReferencedItems(newModel, cases[i].firstSize, cases[i].secondType);
        const ParsedImage after = { bytes, newModel, messages };
        const std::vector<BuildEffect> found = effectsOf(before, after);
        std::vector<BuildEffect> references;
        for (size_t k = 0; k < found.size(); k++) {
            if (found[k].kind == BuildEffectKinds::OtherTarget)
                references.push_back(found[k]);
        }
        const size_t expected = cases[i].text ? 1 : 0;
        REQUIRE(references.size() == expected);
        if (!cases[i].text)
            continue;
        CHECK(references[0].text == UString(cases[i].text));
        CHECK(references[0].index == oldModel.index(0, 0, oldModel.index(0, 0)));
    }

    // Another item of the same kind at the same place
    TreeModel otherModel;
    addReferencedItems(otherModel, 0x20, Types::IntelMicrocode, "third");
    const ParsedImage withOther = { bytes, otherModel, messages };
    const std::vector<BuildEffect> others = effectsOf(before, withOther);
    REQUIRE(others.size() == 1);
    CHECK(others[0].kind == BuildEffectKinds::OtherTarget);
    CHECK(others[0].text == UString("Address FFFFFF60h led to \"second\", and leads to \"third\" now"));

    // Free space holds nothing an address could lead to, wherever it starts
    TreeModel freeBefore;
    addReferencedItems(freeBefore, 0x20, Types::FreeSpace);
    TreeModel freeAfter;
    addReferencedItems(freeAfter, 0x10, Types::FreeSpace);
    const ParsedImage withFreeSpace = { bytes, freeBefore, messages };
    const ParsedImage withLessFreeSpace = { bytes, freeAfter, messages };
    const std::vector<BuildEffect> found = effectsOf(withFreeSpace, withLessFreeSpace);
    for (size_t k = 0; k < found.size(); k++)
        CHECK(found[k].kind != BuildEffectKinds::OtherTarget);
}

// A padding in an image of 100h bytes, which ends at a place, and an address that leads to 80h
static void addPaddingWithAddress(TreeModel & model, const UINT8 subtype, const std::string & bytes,
                                  const UINT32 end)
{
    const UINT32 imageSize = 0x100;
    const UINT32 start = end - (UINT32)bytes.size();
    const UByteArray behind = toBytes(std::string(imageSize - end, '.'));
    const UByteArray before = toBytes(std::string(start, '.'));
    const UModelIndex root =
        model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(), UString(), UByteArray(),
                      before + toBytes(bytes) + behind, UByteArray());
    const ADDRESS_MAPPING_RECORD mappingRecord = { 0x100000000ULL - imageSize };
    REQUIRE(model.addRecord(root, mappingRecord));
    const UModelIndex table = model.addItem(0, Types::IntelMicrocode, 0, UString("table"), UString(), UString(),
                                            UByteArray(), before, UByteArray(), root);
    REFERENCE_RECORD reference = { };
    reference.value = mappingRecord.addressDiff + 0x80;
    reference.width = sizeof(UINT32);
    reference.encoding = ReferenceEncodings::PhysicalAddress;
    REQUIRE(model.addRecord(table, reference));
    model.addItem(start, Types::Padding, subtype, UString("Padding"), UString(), UString(), UByteArray(),
                  toBytes(bytes), UByteArray(), root);
    if (!behind.isEmpty())
        model.addItem(end, Types::IntelMicrocode, 0, UString("behind"), UString(), UString(), UByteArray(), behind,
                      UByteArray(), root);
}

TEST_CASE("An address into a padding leads to the same when the bytes from there on are the same")
{
    const UINT8 empty = Subtypes::OnePadding;
    const UINT8 data = Subtypes::DataPadding;
    const std::string room(0x40, '\xFF');
    const std::string half(0x40, 'D');
    const struct {
        UINT8 oldSubtype;
        std::string oldBytes; // Up to the end of the image
        UINT8 newSubtype;
        std::string newBytes;
        UINT32 newEnd;
        bool isSame;
    } cases[] = {
        { data, half + half, data, room + half + half, 0x100, true },
        { data, room + half + half, data, half + half, 0x100, true },
        { data, half + half, data, room + "d" + std::string(0x7F, 'D'), 0x100, false },
        { data, half + half, data, room + std::string(0x7F, 'D') + "d", 0x100, false },
        { data, half + half + half, data, std::string(0xA0, 'D'), 0xC0, false }, // Less of the same bytes
        { empty, room + room, empty, room + room + room, 0x100, true },
        { empty, room + room, Subtypes::ZeroPadding, std::string(0xC0, '\0'), 0x100, false },
        { empty, room + room, data, room + half + half, 0x100, false },
    };
    const UByteArray bytes = toBytes(std::string(0x100, '.'));
    const std::vector<Message> messages;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel oldModel;
        TreeModel newModel;
        addPaddingWithAddress(oldModel, cases[i].oldSubtype, cases[i].oldBytes, 0x100);
        addPaddingWithAddress(newModel, cases[i].newSubtype, cases[i].newBytes, cases[i].newEnd);
        const ParsedImage before = { bytes, oldModel, messages };
        const ParsedImage after = { bytes, newModel, messages };
        const std::vector<BuildEffect> found = effectsOf(before, after);
        size_t count = 0;
        for (size_t k = 0; k < found.size(); k++) {
            if (found[k].kind == BuildEffectKinds::OtherTarget)
                count++;
        }
        const size_t expected = cases[i].isSame ? 0 : 1;
        CHECK(count == expected);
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
                                toBytes(cases[i].header), toBytes(cases[i].body), toBytes(cases[i].tail));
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

// A table whose info says something about its checksum
static UModelIndex addTable(TreeModel & model, const char* name, const char* info)
{
    if (!model.index(0, 0).isValid())
        (void)model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(), UString(),
                            UByteArray(), toBytes(std::string(0x40, '.')), UByteArray());
    const UModelIndex image = model.index(0, 0);
    const UINT32 offset = (UINT32)model.rowCount(image) * 0x10;
    return model.addItem(offset, Types::AcpiTable, 0, UString(name), UString(), UString(info), UByteArray(),
                         toBytes(std::string(0x10, '.')), UByteArray(), image);
}

TEST_CASE("A checksum that is wrong only after a change is an effect of it")
{
    const char* const right = "Size: 10h\nChecksum: 12h, valid";
    const char* const wrong = "Size: 10h\nChecksum: 12h, invalid, should be 34h";
    const char* const other = "Size: 10h\nChecksum: 12h, invalid, should be 56h";
    const char* const third = "Size: 10h\nChecksum: 12h, invalid, should be 78h";
    const struct {
        const char* before[3];
        const char* after[3];
        int row; // Of the table with an effect, -1 for none
    } cases[] = {
        { { right, right, right }, { right, right, right }, -1 },
        { { right, right, right }, { right, wrong, right }, 1 },
        { { right, wrong, right }, { right, wrong, right }, -1 }, // As it was
        { { right, wrong, right }, { right, other, right }, -1 }, // Wrong before, too
        { { right, wrong, right }, { right, right, right }, -1 },
        { { wrong, right, right }, { wrong, right, other }, 2 }, // The one of another table is still there
        // The last one was wrong before, whatever it says now, and the first one wasn't
        { { right, right, wrong }, { other, right, wrong }, 0 },
        { { right, right, wrong }, { wrong, right, wrong }, 0 },
        { { right, right, wrong }, { other, right, third }, 0 },
    };
    const char* const names[] = { "DSDT", "SSDT", "DSDT" };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray bytes = toBytes(std::string(0x40, '.'));
        const std::vector<Message> messages;
        TreeModel oldModel;
        TreeModel newModel;
        for (size_t row = 0; row < 3; row++) {
            (void)addTable(oldModel, names[row], cases[i].before[row]);
            (void)addTable(newModel, names[row], cases[i].after[row]);
        }
        const ParsedImage before = { bytes, oldModel, messages };
        const ParsedImage after = { bytes, newModel, messages };
        const std::vector<BuildEffect> found = effectsOf(before, after);
        if (cases[i].row < 0) {
            CHECK(found.empty());
            continue;
        }
        REQUIRE(found.size() == 1);
        CHECK(found[0].kind == BuildEffectKinds::WrongChecksum);
        CHECK(found[0].index == newModel.index(cases[i].row, 0, newModel.index(0, 0)));
        CHECK(str(found[0].text).find("Checksum of \"") == 0);
    }
}

TEST_CASE("A wrong checksum with a new message about its item is told once")
{
    const UByteArray bytes = toBytes(std::string(0x40, '.'));
    TreeModel oldModel;
    TreeModel newModel;
    (void)addTable(oldModel, "DSDT", "Checksum: 12h, valid");
    const UModelIndex table = addTable(newModel, "DSDT", "Checksum: 12h, invalid, should be 34h");
    const Message message = { MessageLevels::Error, PspMessages::TableChecksumInvalid, UString("Wrong"), table };
    const std::vector<Message> none;
    const std::vector<Message> messages(1, message);
    const ParsedImage before = { bytes, oldModel, none };
    const ParsedImage after = { bytes, newModel, messages };
    const std::vector<BuildEffect> found = effectsOf(before, after);
    REQUIRE(found.size() == 1);
    CHECK(found[0].kind == BuildEffectKinds::NewMessage);
}

TEST_CASE("A new message names its item where that is, also when another one came in front of it later")
{
    const UByteArray bytes = toBytes(std::string(0x40, '.'));
    TreeModel oldModel;
    TreeModel newModel;
    (void)addTable(oldModel, "DSDT", "");
    const UModelIndex table = addTable(newModel, "DSDT", "");
    const Message message = { MessageLevels::Error, PspMessages::TableChecksumInvalid, UString("Wrong"), table };
    (void)newModel.addItem(0, Types::Padding, Subtypes::DataPadding, UString("Padding"), UString(), UString(),
                           UByteArray(), toBytes("."), UByteArray(), table, CREATE_MODE_BEFORE);
    const std::vector<Message> none;
    const std::vector<Message> messages(1, message);
    const ParsedImage before = { bytes, oldModel, none };
    const ParsedImage after = { bytes, newModel, messages };
    const std::vector<BuildEffect> found = effectsOf(before, after);
    REQUIRE(!found.empty());
    CHECK(found[0].kind == BuildEffectKinds::NewMessage);
    CHECK(found[0].index.row() == 1);
    CHECK(str(newModel.name(found[0].index)) == "DSDT");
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
