/* buildoutcome_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of what is refused, asked and noted about a build.
 */

#include <string>
#include <vector>

#include "../../common/buildoutcome.h"
#include "../../common/buildsession.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/intel/intel_microcode.h"
#include "../../common/formats/microsoft/microsoft_slic.h"
#include "../../common/formats/misc/fasr_manifest.h"
#include "../../common/formats/uefi/uefi_capsule.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/messages.h"
#include "../../common/records.h"
#include "../../common/types.h"
#include "hashed_images.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("build outcome");

static const std::vector<BuildLogEntry> noLog;

// The questions by their risks and numbers of items, and the refusals by their kinds
static std::string summary(const BuildOutcome & outcome)
{
    std::string text;
    for (size_t i = 0; i < outcome.refusals.size(); i++)
        text += "refused " + std::to_string((unsigned)outcome.refusals[i].kind) + " ";
    for (size_t i = 0; i < outcome.questions.size(); i++)
        text += str(riskName(outcome.questions[i].risk))
            + " "
            + std::to_string(outcome.questions[i].items.size())
            + " ";
    return text;
}

// What changes to an image lead to, which has to be possible to build
static BuildOutcome outcomeOf(const Parsed & before, const ItemChanges & changes)
{
    std::string image;
    std::vector<BuildLogEntry> log;
    REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
    const Parsed after(image);
    return judgeBuild(before.image(), after.image(), changes, log);
}

// The same for a tree made by hand, with other bytes and messages after it
static BuildOutcome outcomeOf(const PlainImage & image, const UINT32 changedAt,
                              const std::vector<Message> & messages = std::vector<Message>())
{
    UByteArray changed = image.bytes;
    changed[(int)changedAt] = 'X';
    const ParsedImage before = { image.bytes, image.model, image.messages };
    const ParsedImage after = { changed, image.model, messages };
    return judgeBuild(before, after, ItemChanges(), noLog);
}

static bool holds(const UString & text, const std::string & part)
{
    return str(text).find(part) != std::string::npos;
}

TEST_CASE("Each risk has a name that a user can allow it by")
{
    CHECK(riskName(RiskKinds::BrokenHash) == UString("broken-hash"));
    CHECK(riskName(RiskKinds::UnverifiedHash) == UString("unverified-hash"));
    CHECK(riskName(RiskKinds::Recovery) == UString("recovery"));
    CHECK(riskName(RiskKinds::MovedTarget) == UString("moved-target"));
    CHECK(riskName(RiskKinds::WrongChecksum) == UString("wrong-checksum"));
    CHECK(riskName(RiskKinds::OwnFile) == UString("own-file"));
    CHECK(riskName(RiskKinds::StartOrder) == UString("start-order"));
    CHECK(riskName(RiskKinds::VolumeVersion) == UString("volume-version"));
    CHECK(riskName(RiskKinds::LargerWindow) == UString("larger-window"));
    CHECK((UINT8)RiskKinds::Last == (UINT8)RiskKinds::LargerWindow);
}

TEST_CASE("A change that nothing stands against can be saved, and one that changes nothing can't")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const BuildOutcome changed = outcomeOf(before, replacing(before.raw('A'), std::string(0x20, 'Z'), true));
    CHECK(summary(changed) == "");
    CHECK(changed.isChanged);
    CHECK(changed.canBeSaved());
    CHECK(changed.image.size() == before.bytes.size());
    CHECK(changed.image != before.bytes);
    CHECK_FALSE(changed.log.empty());

    const BuildOutcome same = outcomeOf(before, replacing(before.raw('A'), std::string(0x20, 'A'), true));
    CHECK(summary(same) == "");
    CHECK_FALSE(same.isChanged);
    CHECK_FALSE(same.canBeSaved());
}

// The files of the images below, the first one with other data than the image had
static std::vector<std::string> twoFiles(const char firstData)
{
    std::vector<std::string> files;
    files.push_back(
        ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(0x100, firstData))));
    files.push_back(fileWith('B', 0x100));
    return files;
}

TEST_CASE("Hashes that were calculated anew are a note and no question")
{
    const std::string notes[HASH_FORMATS] = {
        "1 hash calculated anew: Phoenix protected range hash over 0h to 10000h",
        "1 hash calculated anew: Insyde flash map hash over 0h to 10000h",
        "1 hash calculated anew: AMI v3 protected range hash over 8000h to 10000h and 1 more range",
        "1 hash calculated anew: AMI v2 protected range hash over 0h to 10000h",
        "4 hashes calculated anew, the first one: Dell volume hash over 0h to 10000h",
        "1 hash calculated anew: Lenovo OBB digest over 0h to 10000h",
    };
    for (size_t i = 0; i < HASH_FORMATS; i++) {
        CAPTURE(i);
        const Parsed before(imageHashedBy(i, twoFiles('A')));
        const BuildOutcome outcome = outcomeOf(before, replacing(before.raw('A'), std::string(0x100, 'D'), true));
        CHECK(textOf(outcome.image) == imageHashedBy(i, twoFiles('D')));
        CHECK(outcome.canBeSaved());
        REQUIRE(outcome.notes.size() == 1);
        CHECK(str(outcome.notes[0].text) == notes[i]);
        CHECK(countRightHashes(before) == countRightHashes(Parsed(textOf(outcome.image))));
        // Insyde's map lies in no volume that the machine starts from
        const bool isInBootVolume = before.model.type(outcome.notes[0].index) != Types::InsydeFlashDeviceMapEntry;
        if (!isInBootVolume) {
            CHECK(summary(outcome) == "");
            continue;
        }
        REQUIRE(summary(outcome) == "recovery 1 ");
        CHECK(holds(outcome.questions[0].items[0].text,
                    "Volume with the reset vector on the recovery path changed"));
        CHECK(holds(outcome.questions[0].items[0].text, ", as a hash in it was calculated anew"));
    }
}

TEST_CASE("A hash that stands for two volumes is asked about when only one of them has the change")
{
    const std::vector<std::string> volumes(2, ffsVolume(twoFiles('A'), HASHED_VOLUME_SIZE));
    const std::string images[] = { dellImage(volumes), lenovoImage(volumes) };
    const std::string names[] = { "Dell volume hash", "Lenovo OBB digest" };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const Parsed before(images[i]);
        const UModelIndex first = before.raw('A');
        const UINT32 place = before.model.base(first) + before.model.headerSize(first);
        const BuildOutcome outcome = outcomeOf(before, replacing(first, std::string(0x100, 'D'), true));
        CHECK(outcome.notes.empty());
        REQUIRE(summary(outcome) == "broken-hash 1 ");
        CHECK(
            str(outcome.questions[0].items[0].text)
            == names[i]
                + str(usprintf(" covers the change at %Xh. It stands for the volume at 10000h too, which doesn't "
                               "have this change",
                               place)));
    }
}

TEST_CASE("A new flash descriptor gets its hash, and needs the same change in its backup copy")
{
    const std::string old = hashedDescriptor('\xFF');
    std::string changed = old;
    changed[0xD00] = 'n';
    const Parsed before(imageWithDescriptor(old, old));
    const UModelIndex region = before.model.index(0, 0, before.model.index(0, 0));
    const ItemReplacement first = { before.model.index(0, 0, region), toBytes(changed), true };
    const ItemReplacement second = { before.model.index(1, 0, region), toBytes(changed), true };

    ItemChanges changes;
    changes.replacements.push_back(first);
    BuildOutcome outcome = outcomeOf(before, changes);
    REQUIRE(outcome.refusals.size() == 1);
    CHECK(outcome.refusals[0].kind == RefusalKinds::NewMessage);
    CHECK(str(outcome.refusals[0].waysOut) == "Make the same change in the backup copy at 1000h");

    changes.replacements.push_back(second);
    outcome = outcomeOf(before, changes);
    CHECK(summary(outcome) == "recovery 1 ");
    CHECK(str(outcome.questions[0].items[0].text) == "Flash descriptor on the recovery path changed at 320h");
    REQUIRE(outcome.notes.size() == 1);
    CHECK(str(outcome.notes[0].text)
          == "2 hashes calculated anew, the first one: Flash descriptor hash over 0h to 1000h");
    CHECK((textOf(outcome.image) == imageWithDescriptor(hashedDescriptor('n'), hashedDescriptor('n'))));

    changes.replacements.erase(changes.replacements.begin());
    outcome = outcomeOf(before, changes);
    REQUIRE(outcome.refusals.size() == 1);
    CHECK(str(outcome.refusals[0].waysOut) == "Make the same change in the descriptor at 0h");
}

TEST_CASE("The corrected checksums of tables are one note")
{
    const std::string revision("\x01\0\0\0", 4);
    const std::string table = acpiTable("SSDT", 0x40, 2, "OEMID TABLE_ID", revision, "INTL", revision);
    std::string changed = table;
    changed.back() = 'b';
    std::string video = videoBiosTable();
    const Parsed before(ffsVolume({ ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, table)),
                                    ffsFile('B', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, video)) },
                                  0x4000));
    ItemChanges changes = replacing(before.raw('A'), changed, true);
    BuildOutcome outcome = outcomeOf(before, changes);
    CHECK(summary(outcome).empty());
    REQUIRE(outcome.notes.size() == 1);
    CHECK(str(outcome.notes[0].text) == "1 checksum corrected: ACPI table SSDT TABLE_ID");

    video.back() = 'b';
    const ItemReplacement second = { before.raw('B'), toBytes(video), true };
    changes.replacements.push_back(second);
    outcome = outcomeOf(before, changes);
    CHECK(summary(outcome).empty());
    REQUIRE(outcome.notes.size() == 1);
    CHECK(str(outcome.notes[0].text) == "2 checksums corrected, the first one: ACPI table SSDT TABLE_ID");

    // A section of the user's own isn't corrected
    outcome = outcomeOf(before, replacing(before.raw('A'), ffsSection(EFI_SECTION_RAW, changed), false));
    CHECK(summary(outcome) == "wrong-checksum 1 ");
    CHECK(outcome.notes.empty());
}

TEST_CASE("Several new hashes are one note")
{
    HashedImage contents = imageWithThreeFiles();
    const Parsed before(contents.make());
    const std::string other(0x100, 'D');
    ItemChanges changes = replacing(before.raw('A'), other, true);
    const ItemReplacement second = { before.raw('C'), toBytes(other), true };
    changes.replacements.push_back(second);
    const BuildOutcome outcome = outcomeOf(before, changes);
    CHECK(summary(outcome) == "recovery 1 ");
    // What the user changed there is why the question is asked
    CHECK_FALSE(holds(outcome.questions[0].items[0].text, "anew"));
    REQUIRE(outcome.notes.size() == 1);
    CHECK(str(outcome.notes[0].text)
          == "2 hashes calculated anew, the first one: AMI v2 protected range hash over 0h to 10000h");
}

TEST_CASE("Only a signature over a change is asked about, next to a hash that was calculated anew")
{
    const struct {
        UINT8 result;
        const char* questions;
    } cases[] = {
        { IntegrityResults::Valid, "broken-hash 1 recovery 1 " },
        { IntegrityResults::NotVerified, "unverified-hash 1 recovery 1 " },
        { IntegrityResults::Invalid, "recovery 1 " },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        Parsed before(imageWithThreeFiles().make());
        INTEGRITY_RECORD record = { };
        record.offset = before.model.base(before.file('A'));
        record.size = before.model.fullSize(before.file('A'));
        record.group = 100;
        record.mechanism = IntegrityMechanisms::HpRanges;
        record.result = cases[i].result;
        REQUIRE(before.model.addRecord(before.model.index(0, 0), record));
        const BuildOutcome outcome = outcomeOf(before, replacing(before.raw('A'), std::string(0x100, 'D'), true));
        CHECK(summary(outcome) == cases[i].questions);
        REQUIRE(outcome.notes.size() == 1);
        CHECK(holds(outcome.notes[0].text, "1 hash calculated anew: AMI v2"));
        if (record.result != IntegrityResults::Invalid)
            CHECK(holds(outcome.questions[0].items[0].text,
                        str(integrityMechanismToUString(IntegrityMechanisms::HpRanges))));
    }
}

TEST_CASE("A hash that was wrong before a change has no note and no question")
{
    std::string image = imageWithThreeFiles().make();
    image[HASH_SECTION + 4] = (char)(image[HASH_SECTION + 4] ^ 1);
    const Parsed before(image);
    const BuildOutcome outcome = outcomeOf(before, replacing(before.raw('A'), std::string(0x100, 'D'), true));
    CHECK(summary(outcome) == "");
    CHECK(outcome.notes.empty());
}

TEST_CASE("Items that no change explains are refused, with the first of them and a word on reporting it")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const Parsed after(volumeOf(fileWith('A', 0x20), ""));
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), ItemChanges(), noLog);
    REQUIRE(summary(outcome) == "refused 3 ");
    CHECK(outcome.refusals[0].tried.index == before.model.parent(before.file('A')));
    CHECK(holds(outcome.refusals[0].tried.text, "has 1 items, not 2"));
    CHECK(holds(outcome.refusals[0].waysOut, "report"));
    CHECK_FALSE(outcome.canBeSaved());
}

TEST_CASE("New data that tells where other items are can be the reason for others, which is no fault to report")
{
    const std::string data(0x100, 'x');
    const std::string file = fileWith('A', 0x20);
    const Parsed before(data + volumeOf(file, fileWith('B', 0x20)));
    const Parsed after(data + volumeOf(file, ""));
    const UModelIndex first = before.model.index(0, 0, before.model.index(0, 0));
    REQUIRE(before.model.type(first) == Types::Padding);
    const ItemChanges changes = replacing(first, data, true);
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, noLog);
    REQUIRE(summary(outcome) == "refused 3 ");
    CHECK(holds(outcome.refusals[0].tried.text, "has 1 items, not 2"));
    CHECK(outcome.refusals[0].inTheWay.index == first);
    CHECK(str(outcome.refusals[0].inTheWay.text) == "The new data of Padding can be the reason");
    CHECK(str(outcome.refusals[0].waysOut)
          == "Use data that fits the rest of the image. If it does, please report this with the log");
}

TEST_CASE("All hashes that break are one question, and so are those that can't be verified")
{
    PlainImage image;
    image.addHash(IntegrityResults::Valid, 0, 0x40, 1);
    image.addHash(IntegrityResults::NotVerified, 0, 0x40, 2);
    image.addHash(IntegrityResults::Valid, 0x10, 0x30, 3);
    image.addHash(IntegrityResults::Valid, 0x20, 0x20, 4);
    image.addHash(IntegrityResults::Invalid, 0x20, 0x20, 5);
    RECOVERY_PATH_RECORD pathRecord = { };
    pathRecord.reason = RecoveryPathReasons::Fit;
    REQUIRE(image.model.addRecord(image.item, pathRecord));
    const BuildOutcome outcome = outcomeOf(image, 0x28);
    // Three hashes that nothing tells apart are one line
    REQUIRE(summary(outcome) == "broken-hash 1 unverified-hash 1 recovery 1 ");
    CHECK(holds(outcome.questions[0].items[0].text, "covers the change at 28h (3 times)"));
    CHECK_FALSE(holds(outcome.questions[1].items[0].text, "times"));
    CHECK(outcome.canBeSaved());
    for (size_t i = 0; i < outcome.questions.size(); i++) {
        CHECK_FALSE(outcome.questions[i].text.isEmpty());
        CHECK(outcome.questions[i].items[0].index == image.item);
    }
    CHECK(holds(outcome.questions[0].items[0].text, "Dell"));
    CHECK(holds(outcome.questions[2].items[0].text, "FIT"));
}

TEST_CASE("Hashes of the same kind in several items are told apart by where the items are")
{
    PlainImage image;
    image.addHash(IntegrityResults::Valid, 0, 0x40);
    INTEGRITY_RECORD other = { };
    other.size = 0x40;
    other.group = 1;
    other.mechanism = IntegrityMechanisms::DellRanges;
    other.result = IntegrityResults::Valid;
    REQUIRE(image.model.addRecord(image.root, other));
    const BuildOutcome outcome = outcomeOf(image, 0x28);
    REQUIRE(summary(outcome) == "broken-hash 2 ");
    CHECK(holds(outcome.questions[0].items[0].text, "covers the change at 28h (0 at 0h)"));
    CHECK(holds(outcome.questions[0].items[1].text, "covers the change at 28h (0.0 at 20h)"));
}

TEST_CASE("An address that leads to something else is a question")
{
    const UByteArray bytes = toBytes(std::string(0x100, '.'));
    const std::vector<Message> messages;
    TreeModel oldModel;
    TreeModel newModel;
    addReferencedItems(oldModel, 0x20, Types::IntelMicrocode);
    addReferencedItems(newModel, 0x20, Types::IntelMicrocode, "third");
    const ParsedImage before = { bytes, oldModel, messages };
    const ParsedImage after = { bytes, newModel, messages };
    const BuildOutcome outcome = judgeBuild(before, after, ItemChanges(), noLog);
    REQUIRE(summary(outcome) == "moved-target 1 ");
    CHECK(outcome.questions[0].items[0].index == oldModel.index(0, 0, oldModel.index(0, 0)));
    CHECK(holds(outcome.questions[0].items[0].text, "third"));
}

TEST_CASE("A checksum that is wrong now and has no message is a question")
{
    const UByteArray bytes = toBytes(std::string(0x40, '.'));
    const std::vector<Message> messages;
    TreeModel models[2];
    const char* const infos[] = { "Checksum: 12h, valid", "Checksum: 12h, invalid, should be 34h" };
    for (size_t i = 0; i < 2; i++) {
        const UModelIndex image = models[i].addItem(0, Types::Image, Subtypes::UefiImage, UString("image"),
                                                    UString(), UString(), UByteArray(), bytes, UByteArray());
        (void)models[i].addItem(0, Types::AcpiTable, 0, UString("DSDT"), UString(), UString(infos[i]),
                                UByteArray(), bytes, UByteArray(), image);
    }
    const ParsedImage before = { bytes, models[0], messages };
    const ParsedImage after = { bytes, models[1], messages };
    const BuildOutcome outcome = judgeBuild(before, after, ItemChanges(), noLog);
    REQUIRE(summary(outcome) == "wrong-checksum 1 ");
    CHECK(outcome.questions[0].items[0].index == models[0].index(0, 0, models[0].index(0, 0)));
    CHECK(str(outcome.questions[0].items[0].text) == "Checksum of \"DSDT\": 12h, invalid, should be 34h");
    CHECK(summary(judgeBuild(before, before, ItemChanges(), noLog)) == "");
}

TEST_CASE("A change to the copy of the volume with the reset vector is a question like one to the volume itself")
{
    const UINT32 size = 0x20;
    TreeModel model;
    const UByteArray bytes = toBytes(std::string(4 * size, '.'));
    const UString name("part");
    const UString none;
    const UByteArray empty;
    const UModelIndex root =
        model.addItem(0, Types::Image, Subtypes::UefiImage, name, none, none, empty, bytes, empty);
    UModelIndex volumes[4];
    for (UINT32 i = 0; i < 4; i++) {
        volumes[i] = model.addItem(i * size, Types::Volume, Subtypes::Ffs2Volume, name, none, none, empty,
                                   bytes.left((int)size), empty, root);
    }
    RECOVERY_PATH_RECORD pathRecord = { };
    pathRecord.reason = RecoveryPathReasons::ResetVectorVolume;
    REQUIRE(model.addRecord(volumes[3], pathRecord));
    VOLUME_COPY_RECORD copyRecord = { };
    copyRecord.base = size;
    REQUIRE(model.addRecord(volumes[3], copyRecord));
    copyRecord.base = 0;
    REQUIRE(model.addRecord(volumes[2], copyRecord));
    const std::vector<Message> messages;
    const ParsedImage before = { bytes, model, messages };
    const char* const questions[] = { "", "recovery 1 ", "", "recovery 1 " };
    for (UINT32 i = 0; i < 4; i++) {
        CAPTURE(i);
        UByteArray changed = bytes;
        changed[(int)(i * size + 3)] = 'X';
        const ParsedImage after = { changed, model, messages };
        const BuildOutcome outcome = judgeBuild(before, after, ItemChanges(), noLog);
        CHECK(summary(outcome) == questions[i]);
        if (!outcome.questions.empty()) {
            CHECK(outcome.questions[0].items[0].index == volumes[i]);
        }
    }
}

// Four parts of which firmware copies the third over the second, or back
static void addCopiedRanges(TreeModel & model, const UModelIndex & index, const bool isCertain,
                            const UINT32 size = 0x10)
{
    COPIED_RANGES_RECORD ranges = { };
    ranges.first = 0x10;
    ranges.second = 0x20;
    ranges.size = size;
    ranges.certain = isCertain;
    REQUIRE(model.addRecord(index, ranges));
}

TEST_CASE("A change to one of two ranges that firmware copies over each other is noted")
{
    PlainImage image;
    image.bytes[0x15] = 'o'; // They differ here already
    addCopiedRanges(image.model, image.root, false);
    const std::string note =
        "After an update, the firmware may copy the boot block at 20h over its backup at 10h, "
        "or back. They differ in more places now, so that can undo a change";
    const std::pair<UINT32, size_t> places[] = { { 0x0F, 0 }, { 0x10, 1 }, { 0x15, 0 }, { 0x25, 0 },
                                                 { 0x1F, 1 }, { 0x20, 1 }, { 0x2F, 1 }, { 0x30, 0 } };
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        CAPTURE(i);
        const BuildOutcome outcome = outcomeOf(image, places[i].first);
        CHECK(summary(outcome).empty());
        REQUIRE(outcome.notes.size() == places[i].second);
        if (!outcome.notes.empty()) {
            CHECK(str(outcome.notes[0].text) == note);
            CHECK(outcome.notes[0].index == image.root);
        }
    }
}

TEST_CASE("The same change in both ranges that firmware copies over each other isn't noted")
{
    PlainImage image;
    addCopiedRanges(image.model, image.root, true);
    UByteArray changed = image.bytes;
    changed[0x11] = 'X';
    changed[0x21] = 'X';
    const ParsedImage before = { image.bytes, image.model, image.messages };
    const ParsedImage after = { changed, image.model, image.messages };
    CHECK(judgeBuild(before, after, ItemChanges(), noLog).notes.empty());
}

TEST_CASE("Two ranges that several items name are noted once, by one that is certain")
{
    PlainImage image;
    const UString none;
    std::vector<UModelIndex> items;
    for (UINT32 i = 0; i < 4; i++) {
        items.push_back(image.model.addItem(i, Types::BiosGuardScript, 0, UString("script"), none, none,
                                            UByteArray(), image.bytes.left(1), UByteArray(), image.root));
        addCopiedRanges(image.model, items[i], i == 1 || i == 2);
    }
    const BuildOutcome outcome = outcomeOf(image, 0x21);
    REQUIRE(outcome.notes.size() == 1);
    CHECK(outcome.notes[0].index == items[1]);
    CHECK(holds(outcome.notes[0].text, "the firmware copies the boot block at 20h over its backup at 10h"));
}

TEST_CASE("Ranges that run past the image are not compared")
{
    PlainImage image;
    addCopiedRanges(image.model, image.root, true, 0x21);
    CHECK(outcomeOf(image, 0x21).notes.empty());
}

TEST_CASE("A change to a boot block that firmware writes anew from a signed copy is noted")
{
    PlainImage image;
    BOOT_BLOCK_COPY_RECORD bootBlock = { };
    bootBlock.offset = 0x20;
    bootBlock.size = 0x10;
    REQUIRE(image.model.addRecord(image.root, bootBlock));
    const std::string note =
        "At the next start, the firmware writes the boot block at 20h anew from its signed copy, "
        "which undoes the changes there";
    const std::pair<UINT32, size_t> places[] = { { 0x1F, 0 }, { 0x20, 1 }, { 0x2F, 1 }, { 0x30, 0 } };
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        CAPTURE(i);
        const BuildOutcome outcome = outcomeOf(image, places[i].first);
        CHECK(summary(outcome).empty());
        REQUIRE(outcome.notes.size() == places[i].second);
        if (!outcome.notes.empty()) {
            CHECK(str(outcome.notes[0].text) == note);
            CHECK(outcome.notes[0].index == image.root);
        }
    }

    // Firmware doesn't use a copy that the changes broke, or one for another place
    PlainImage other;
    for (UINT32 i = 0; i < 2; i++) {
        CAPTURE(i);
        UByteArray changed = image.bytes;
        changed[0x20] = 'X';
        const ParsedImage before = { image.bytes, image.model, image.messages };
        const ParsedImage after = { changed, other.model, other.messages };
        CHECK(judgeBuild(before, after, ItemChanges(), noLog).notes.empty());
        bootBlock.offset = 0x10;
        REQUIRE(other.model.addRecord(other.root, bootBlock));
    }
}

TEST_CASE("A core of the firmware that isn't there any more is a question")
{
    const std::string core =
        ffsFile('D', EFI_FV_FILETYPE_DXE_CORE, ffsSection(EFI_SECTION_RAW, std::string(8, 'D')));
    const std::string inner = volumeOf(core, fileWith('B', 0x20));
    const Parsed plain(volumeOf(core, fileWith('A', 0x20)));
    const Parsed nested(volumeOf(
        ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner)),
        fileWith('A', 0x20), padFile(0x400)));
    const Parsed* const images[] = { &plain, &nested };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const BuildOutcome outcome = outcomeOf(*images[i], removing(images[i]->file('D')));
        CHECK(summary(outcome) == "recovery 1 ");
        REQUIRE(outcome.questions.size() == 1);
        CHECK(outcome.questions[0].items[0].index == images[i]->file('D'));
        CHECK(holds(outcome.questions[0].items[0].text, "a core of the firmware, isn't there any more"));
        CHECK(summary(outcomeOf(*images[i], removing(images[i]->file('A')))) == "");
        // Another core in its place is what people build
        CHECK(summary(outcomeOf(*images[i], replacing(images[i]->raw('D'), "another ", true))) == "");
    }
    // The core goes with the file or the data that holds it
    CHECK(summary(outcomeOf(nested, removing(nested.file('P')))) == "recovery 1 ");
    const std::string without = volumeOf(fileWith('C', 0x20), fileWith('B', 0x20));
    CHECK(summary(outcomeOf(nested, replacing(nested.raw('P'), without, true))) == "recovery 1 ");
    CHECK(summary(outcomeOf(nested, replacing(nested.raw('P'), inner + std::string(8, '\xFF'), true))) == "");
}

// A section with an executable image for a processor
static std::string codeFor(const UINT16 machine)
{
    std::string section = pe32Section(0, 0x2022, 0);
    const size_t fileHeader = sizeof(EFI_COMMON_SECTION_HEADER) + 0x44;
    put(section, fileHeader + offsetof(EFI_IMAGE_FILE_HEADER, Machine), machine, 2);
    return section;
}

TEST_CASE("Code for another processor in place of the old one, or none in a core, is a question")
{
    const std::string code = codeFor(EFI_IMAGE_FILE_MACHINE_AMD64);
    const std::string other = codeFor(EFI_IMAGE_FILE_MACHINE_I386);
    std::string same = code;
    same[same.size() - 1] = '\x90';
    const std::string bytecode = codeFor(EFI_IMAGE_FILE_MACHINE_EBC);
    const std::string text = ffsSection(EFI_SECTION_USER_INTERFACE, std::string("n\0\0\0", 4));
    const size_t header = sizeof(EFI_COMMON_SECTION_HEADER);
    const struct {
        UINT8 type;
        const char* lostCode; // The question when the code goes, and when it is for another processor
        const char* otherCode;
    } files[] = {
        { EFI_FV_FILETYPE_DXE_CORE, "recovery 1 ", "recovery 1 " },
        { EFI_FV_FILETYPE_DRIVER, "", "own-file 1 " },
    };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const Parsed before(volumeOf(ffsFile('D', files[i].type, text + code), fileWith('A', 0x20)));
        const UModelIndex file = before.file('D');
        const UModelIndex section = before.model.index(1, 0, file);
        REQUIRE(before.model.subtype(section) == EFI_SECTION_PE32);
        CHECK(summary(outcomeOf(before, removing(section))) == files[i].lostCode);
        CHECK(summary(outcomeOf(before, replacing(section, text, false))) == files[i].lostCode);
        CHECK(summary(outcomeOf(before, replacing(file, ffsFile('D', files[i].type, text), false)))
              == files[i].lostCode);

        const std::string newFile = ffsFile('D', files[i].type, text + other);
        const BuildOutcome outcomes[] = {
            outcomeOf(before, replacing(section, other, false)),
            outcomeOf(before, replacing(section, other.substr(header), true)),
            outcomeOf(before, replacing(file, newFile, false)),
        };
        for (size_t k = 0; k < 3; k++) {
            CAPTURE(k);
            CHECK(summary(outcomes[k]) == files[i].otherCode);
            REQUIRE(outcomes[k].questions.size() == 1);
            CHECK(outcomes[k].questions[0].items[0].index == file);
            CHECK(holds(outcomes[k].questions[0].items[0].text, "has code for x86 now, and had it for x86-64"));
        }

        // The same processor, or code that any one runs
        CHECK(summary(outcomeOf(before, replacing(section, same, false))) == "");
        CHECK(summary(outcomeOf(before, replacing(section, bytecode, false))) == "");
    }
}

TEST_CASE("A microcode update for another CPU than the old one is noted")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    std::string other = update;
    const UINT32 cpuId = 0x906EA;
    const size_t checksum = offsetof(INTEL_MICROCODE_HEADER, Checksum);
    const UINT32 sum = littleEndianValue<UINT32>(reinterpret_cast<const uint8_t*>(&update[checksum]));
    put(other, offsetof(INTEL_MICROCODE_HEADER, ProcessorSignature), cpuId, 4);
    put(other, checksum, sum + 0x906A3 - cpuId, 4);
    std::string newer = update;
    put(newer, offsetof(INTEL_MICROCODE_HEADER, UpdateRevision), 2, 4);
    put(newer, checksum, sum - 2, 4);

    const Parsed before(volumeOf(ffsFile('U', EFI_FV_FILETYPE_RAW, update), fileWith('A', 0x20)));
    const UModelIndex item = firstItem(before.model, Types::IntelMicrocode);
    REQUIRE(item.isValid());
    const BuildOutcome outcome = outcomeOf(before, replacing(item, other, false));
    CHECK(summary(outcome) == "");
    REQUIRE(outcome.notes.size() == 1);
    CHECK(outcome.notes[0].index == item);
    CHECK(str(outcome.notes[0].text) == "The microcode update for CPU 906A3 is one for CPU 906EA now");
    CHECK(outcomeOf(before, replacing(item, newer, false)).notes.empty());
}

// What comes of an image with one of its updates replaced
static BuildOutcome outcomeOfUpdate(const Parsed & before, const UINT32 place, const std::string & bytes,
                                    const UINT8 kind = ChangeKinds::Replace)
{
    const UModelIndex update = before.model.findByBase(MICROCODE_FILE_BODY + place);
    REQUIRE(before.model.type(update) == Types::IntelMicrocode);
    const ImageChange change = { kind, update, toBytes(bytes), UString() };
    return tryChanges(before.image(), std::vector<ImageChange>(1, change));
}

TEST_CASE("A larger microcode update that moves others only asks about the FIT that follows them")
{
    const std::string first = microcodeFor(0x906EA, 0x400);
    const std::string second = microcodeFor(0x906EB, 0x400);
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const Parsed before(microcodeImage({ first, second }, 0x800, false, { 0, 0x400 }));
    const BuildOutcome moved = outcomeOfUpdate(before, 0, larger);
    CHECK(summary(moved) == "recovery 2 ");
    CHECK(holds(moved.questions[0].items[0].text, "Volume with the reset vector")); // It holds the updates
    CHECK(holds(moved.questions[0].items[1].text, "FIT on the recovery path changed"));
    CHECK(moved.canBeSaved());
    CHECK(textOf(moved.image) == microcodeImage({ larger, second }, 0x400, false, { 0, 0x800 }));
    REQUIRE(moved.notes.size() == 1);
    CHECK(str(moved.notes[0].text) == "1 microcode update moved from 418h to 818h");

    // The last one moves nothing
    const BuildOutcome last = outcomeOfUpdate(before, 0x400, microcodeFor(0x906EB, 0x800));
    CHECK(summary(last) == "recovery 1 ");
    CHECK(last.notes.empty());

    // The file grows into the pad file behind it
    const BuildOutcome grown = outcomeOfUpdate(before, 0, microcodeFor(0x906EA, 0x1000));
    CHECK(summary(grown) == "recovery 2 ");
    REQUIRE(grown.notes.size() == 2);
    CHECK(str(grown.notes[0].text) == "1 microcode update moved from 418h to 1018h");
    CHECK(str(grown.notes[1].text) == "1 file with microcode grew from 1000h to 1400h");
}

TEST_CASE("A FIT entry for an empty place is no question when the place stays empty")
{
    const std::string updates[] = { microcodeFor(0x906EA, 0x400), microcodeFor(0x906EB, 0x400) };
    const Parsed before(microcodeImage({ updates[0], updates[1] }, 0x1000, false, { 0, 0x400, 0x1000 }));
    CHECK(summary(outcomeOfUpdate(before, 0, microcodeFor(0x906EA, 0x800))) == "recovery 2 ");
}

TEST_CASE("A smaller update can leave room in front of data that the parser doesn't know")
{
    const std::string updates[] = { microcodeFor(0x906EA, 0x400), microcodeFor(0x906EB, 0x800) };
    const std::string data(0x200, '\xAA');
    const Parsed before(microcodeImage({ updates[0], updates[1], data }, 0x400, false, { 0, 0x400 }));
    CHECK(summary(outcomeOfUpdate(before, 0x400, microcodeFor(0x906EB, 0x400))) == "recovery 1 ");
}

TEST_CASE("Unknown data that is to be kept in place has its bytes there behind a smaller update")
{
    const std::string updates[] = { microcodeFor(0x906EA, 0x400), microcodeFor(0x906EB, 0x800) };
    const std::string data(0x200, '\xAA');
    const Parsed before(microcodeImage({ updates[0], updates[1], data }, 0x400, false, { 0, 0x400 }));
    const UModelIndex kept = before.model.findByBase(MICROCODE_FILE_BODY + 0xC00);
    REQUIRE(before.model.type(kept) == Types::Padding);
    std::vector<ImageChange> changes = {
        { ChangeKinds::Replace, before.model.findByBase(MICROCODE_FILE_BODY + 0x400),
          toBytes(microcodeFor(0x906EB, 0x400)), UString() },
        { ChangeKinds::Keep, kept, UByteArray(), UString() },
    };
    const BuildOutcome smaller = tryChanges(before.image(), changes);
    CHECK(summary(smaller) == "recovery 1 ");
    CHECK(textOf(smaller.image)
          == microcodeImage({ updates[0], microcodeFor(0x906EB, 0x400), std::string(0x400, '\xFF') + data }, 0x400,
                            false, { 0, 0x400 }));
}

TEST_CASE("The old update fits again where a smaller one left room in front of unknown data")
{
    const std::string updates[] = { microcodeFor(0x906EA, 0x400), microcodeFor(0x906EB, 0x800) };
    const std::string data(0x200, '\xAA');
    const Parsed before(microcodeImage({ updates[0], updates[1], data }, 0x400, false, { 0, 0x400 }));
    const BuildOutcome smaller = outcomeOfUpdate(before, 0x400, microcodeFor(0x906EB, 0x400));
    REQUIRE(smaller.refusals.empty());
    const Parsed between(textOf(smaller.image));
    const BuildOutcome again = outcomeOfUpdate(between, 0x400, updates[1]);
    CHECK(summary(again) == "recovery 1 ");
    CHECK(again.image == before.bytes);
}

TEST_CASE("An address of unknown data is no question when only the room in front of the data has another size")
{
    const UINT32 dataPlace = 0x1000; // Behind an update of 800h bytes and the room
    const Parsed before(imageWithPointer(microcodeFor(0x906EA, 0x800), dataPlace));
    const UINT32 sizes[] = { 0x400, 0xC00, 0x1000 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(sizes[i]);
        const ImageChange change = { ChangeKinds::Replace, firstItem(before.model, Types::IntelMicrocode),
                                     toBytes(microcodeFor(0x906EA, sizes[i])), UString() };
        const BuildOutcome outcome = tryChanges(before.image(), std::vector<ImageChange>(1, change));
        CHECK(summary(outcome) == "");
    }
}

TEST_CASE("The table at the end of a file with updates moves along without a note")
{
    const std::string updates[] = { microcodeFor(0x906EA, 0x400), microcodeFor(0x906EB, 0x400) };
    const Parsed before(microcodeImage({ updates[0], updates[1] }, 0x400, true, { 0, 0x400 }));
    const BuildOutcome grown = outcomeOfUpdate(before, 0, microcodeFor(0x906EA, 0xC00));
    REQUIRE(grown.notes.size() == 2);
    CHECK(holds(grown.notes[0].text, "1 microcode update moved"));
    CHECK(holds(grown.notes[1].text, "1 file with microcode grew"));
}

TEST_CASE("A gap in front of an update that no FIT leads to is noted")
{
    const std::string first = microcodeFor(0x906EA, 0x800);
    const std::string smaller = microcodeFor(0x906EA, 0x400);
    const std::string second = microcodeFor(0x906EB, 0x400);
    const Parsed unnamed(microcodeImage({ first, second }, 0x800, false, { 0 }));
    const BuildOutcome noted = outcomeOfUpdate(unnamed, 0, smaller);
    CHECK(summary(noted) == "recovery 1 ");
    REQUIRE(noted.notes.size() == 1);
    CHECK(noted.notes[0].index == unnamed.model.findByBase(MICROCODE_FILE_BODY + 0x800));
    CHECK(str(noted.notes[0].text)
          == "There is a gap in front of the update for CPU 906EB now, and no FIT leads "
             "to it. Firmware that goes from one update to the next may not find it");
    CHECK(outcomeOfUpdate(unnamed, 0, first).notes.empty());
    // The same when the gap is made of the new data
    CHECK(outcomeOfUpdate(unnamed, 0, smaller + std::string(0x400, '\xFF')).notes.size() == 1);

    const Parsed named(microcodeImage({ first, second }, 0x800, false, { 0, 0x800 }));
    CHECK(outcomeOfUpdate(named, 0, smaller).notes.empty());
    // Nothing follows the last one
    CHECK(outcomeOfUpdate(unnamed, 0x800, microcodeFor(0x906EB, 0x800)).notes.empty());
}

TEST_CASE("A gap is noted for the first update behind it that no FIT leads to")
{
    const std::string first = microcodeFor(0x906EA, 0x800);
    const std::string smaller = microcodeFor(0x906EA, 0x400);
    const std::string second = microcodeFor(0x906EB, 0x400);
    const std::string third = microcodeFor(0x906EC, 0x400);
    const std::string gap(0x400, '\xFF');
    const Parsed lastUnnamed(microcodeImage({ first, second, third, third }, 0x800, false, { 0, 0x800 }));
    const BuildOutcome noted = outcomeOfUpdate(lastUnnamed, 0, smaller);
    size_t count = 0;
    for (size_t i = 0; i < noted.notes.size(); i++) {
        if (!holds(noted.notes[i].text, "There is a gap in front of the update for CPU 906EC now"))
            continue;
        CHECK(noted.notes[i].index == lastUnnamed.model.findByBase(MICROCODE_FILE_BODY + 0xC00));
        count++;
    }
    CHECK(count == 1);

    // The gap was there before
    const Parsed withGap(microcodeImage({ first, second, gap, third }, 0x400, false, { 0, 0x800 }));
    const BuildOutcome old = outcomeOfUpdate(withGap, 0, smaller);
    for (size_t i = 0; i < old.notes.size(); i++)
        CHECK_FALSE(holds(old.notes[i].text, "There is a gap"));

    // Something else points at the second update too, so it stays, but the FIT leads to it
    std::string image = microcodeImage({ first, second }, 0x800, false, { 0, 0x800, 0x800 });
    const size_t type = image.find("_FIT_   ") + 3 * sizeof(INTEL_FIT_ENTRY) + offsetof(INTEL_FIT_ENTRY, Type);
    REQUIRE(image[type] == INTEL_FIT_TYPE_MICROCODE);
    image[type] = INTEL_FIT_TYPE_BIOS_STARTUP_MODULE;
    CHECK(outcomeOfUpdate(Parsed(image), 0, smaller).notes.empty());
}

TEST_CASE("New data of another size has to be one microcode update")
{
    const std::string first = microcodeFor(0x906EA, 0x400);
    const std::string second = microcodeFor(0x906EB, 0x400);
    const Parsed before(microcodeImage({ first, second }, 0x800, false, { 0, 0x400 }));
    std::string wrongSize = first;
    put(wrongSize, offsetof(INTEL_MICROCODE_HEADER, TotalSize), 0x800, 4);
    const std::string cases[] = { first + second, first + std::string(0x10, '\xFF'), first.substr(0, 0x200), "",
                                  wrongSize + "0123" };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const BuildOutcome outcome = outcomeOfUpdate(before, 0, cases[i]);
        REQUIRE(outcome.refusals.size() == 1);
        const BuildRefusal & refusal = outcome.refusals[0];
        CHECK(refusal.kind == RefusalKinds::Build);
        CHECK(refusal.error == ReplaceErrors::OtherSize);
        CHECK(refusal.tried.index == before.model.findByBase(MICROCODE_FILE_BODY));
        CHECK(str(refusal.tried.text)
              == "The new data isn't a single microcode update of the size its header states");
        CHECK(holds(refusal.waysOut, "Empty bytes behind it can fill it up to the old size of 400h bytes"));
    }
    // The header that stays states the old size
    const BuildOutcome body = outcomeOfUpdate(before, 0, std::string(0x500, 'x'), ChangeKinds::ReplaceBody);
    REQUIRE(body.refusals.size() == 1);
    CHECK(holds(body.refusals[0].tried.text, "isn't a single microcode update"));
}

TEST_CASE("New data of the old size has to be one microcode update too, or empty")
{
    const std::string first = microcodeFor(0x906EA, 0x800);
    const std::string second = microcodeFor(0x906EB, 0x400);
    const Parsed before(microcodeImage({ first, second }, 0x400, false, { 0, 0x800 }));
    const std::string smaller = microcodeFor(0x906EA, 0x400);
    std::string wrongSize = first;
    put(wrongSize, offsetof(INTEL_MICROCODE_HEADER, TotalSize), 0x1000, 4);
    const std::string wrong[] = {
        smaller + microcodeFor(0x906EC, 0x400),         smaller + std::string(0x400, 'x'),
        smaller + std::string(0x3FF, '\xFF') + "x",     wrongSize,
        microcodeFor(0x906EA, 0x1000).substr(0, 0x800), std::string(0x800, 'x')
    };
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        CAPTURE(i);
        const BuildOutcome outcome = outcomeOfUpdate(before, 0, wrong[i]);
        REQUIRE(outcome.refusals.size() == 1);
        CHECK(outcome.refusals[0].error == ReplaceErrors::OtherSize);
        CHECK(holds(outcome.refusals[0].tried.text, "isn't a single microcode update"));
    }
    const std::string right[] = { microcodeFor(0x906EA, 0x800), smaller + std::string(0x400, '\xFF'),
                                  smaller + std::string(0x400, '\0'), std::string(0x800, '\xFF'),
                                  std::string(0x800, '\0') };
    for (size_t i = 0; i < sizeof(right) / sizeof(right[0]); i++) {
        CAPTURE(i);
        CHECK(outcomeOfUpdate(before, 0, right[i]).refusals.empty());
    }
}

TEST_CASE("A new message is refused, unless a question names the hash it is about")
{
    const struct {
        UINT32 number;
        bool isOnRoot;
        const char* withHash;
    } cases[] = {
        { ProtectedRangeMessages::IbbHashInvalid, true, "broken-hash 2 " },
        { ImageMessages::VolumeNotCovered, true, "broken-hash 2 " },
        { ImageMessages::UncoveredRoomForFile, true, "broken-hash 2 " },
        { ImageMessages::OtherVolumesNotCovered, true, "broken-hash 2 " },
        { ImageMessages::HashesNotSigned, true, "broken-hash 2 " },
        { DellMessages::SignatureInvalid, false, "broken-hash 1 " }, // The question names it already
        { DellMessages::VolumeHashesMatchNothing, false, "broken-hash 1 " },
        { SlicMessages::MarkerSignatureInvalid, false, "broken-hash 1 " },
        { ControllerMessages::ThunderboltSignatureInvalid, false, "broken-hash 1 " },
        { FasrMessages::PcrValueDiffers, false, "broken-hash 1 " },
        { FasrMessages::MeasuredVolumeMissing, false, "broken-hash 1 " },
        { DellMessages::SignatureInvalid, true, "refused 4 broken-hash 1 " },
        { VolumeMessages::HeaderChecksumInvalid, false, "refused 4 broken-hash 1 " },
        { FileMessages::HeaderChecksumInvalid, false, "refused 4 broken-hash 1 " },
        { FileMessages::SizeInvalid, false, "refused 4 broken-hash 1 " },
        { CpdMessages::BootPolicyHashInvalid, true, "broken-hash 2 " }, // At the item a hash in another one covers
        { MeCodeMessages::ModuleHashInvalid, true, "broken-hash 2 " },
        { CapsuleMessages::AptioSignatureInvalid, true, "broken-hash 2 " }, // A capsule is the root itself
        { CapsuleMessages::AptioRootSignatureInvalid, true, "broken-hash 2 " },
        { CapsuleMessages::AptioSignatureNotVerified, true, "broken-hash 2 " },
        { CapsuleMessages::AmiImageSizeInvalid, true, "refused 4 broken-hash 1 " },
        { CpdMessages::BootPolicyHashInvalid + 100, true, "refused 4 broken-hash 1 " },
        { ImageMessages::VolumeTopFileMissing, true, "refused 4 broken-hash 1 " },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        PlainImage image;
        const UModelIndex place = cases[i].isOnRoot ? image.root : image.item;
        const Message message = { MessageLevels::Warning, cases[i].number, UString("Something is odd"), place };
        const std::vector<Message> messages(1, message);
        const BuildOutcome refused = outcomeOf(image, 0x28, messages);
        REQUIRE(summary(refused) == "refused 4 ");
        CHECK(refused.refusals[0].tried.index == place);
        CHECK(holds(refused.refusals[0].tried.text, "Something is odd"));
        image.addHash(IntegrityResults::Valid, 0, 0x40);
        const BuildOutcome outcome = outcomeOf(image, 0x28, messages);
        CHECK(summary(outcome) == cases[i].withHash);
        // What the parser says is there to read, in the question or in the refusal
        const std::vector<OutcomeLine> & lines = outcome.questions[0].items;
        if (cases[i].isOnRoot && outcome.refusals.empty()) {
            REQUIRE(lines.size() == 2);
            CHECK(holds(lines[1].text, "Something is odd"));
        }
    }
}

TEST_CASE("A volume that loses the protection of its copy, only because both differ now, is noted")
{
    const UINT32 numbers[] = { ImageMessages::VolumeNotCovered, ImageMessages::HashesNotSigned,
                               ImageMessages::OtherVolumesNotCovered, ImageMessages::UncoveredRoomForFile };
    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++) {
        const UINT32 number = numbers[i];
        CAPTURE(number);
        PlainImage image;
        const Message message = { MessageLevels::Warning, number, UString("Volume isn't covered"), image.item };
        const std::vector<Message> messages(1, message);
        CHECK(summary(outcomeOf(image, 0x28, messages)) == "refused 4 ");
        VOLUME_COPY_RECORD copyRecord = { };
        REQUIRE(image.model.addRecord(image.item, copyRecord));
        const BuildOutcome outcome = outcomeOf(image, 0x28, messages);
        if (number != ImageMessages::VolumeNotCovered && number != ImageMessages::HashesNotSigned) {
            CHECK(summary(outcome) == "refused 4 ");
            continue;
        }
        CHECK(summary(outcome) == "");
        REQUIRE(outcome.notes.size() == 1);
        CHECK(outcome.notes[0].index == image.item);
        CHECK(holds(outcome.notes[0].text, "Volume isn't covered, as it differs from its copy now"));
    }
}

TEST_CASE("Messages about new data are a question, whatever they say")
{
    const std::string a = fileWith('A', 0x20);
    const std::string b = fileWith('B', 0x20);
    const Parsed before(volumeOf(a, b, padFile(0x400), fileWith('C', 0x20)));
    const UModelIndex volume = before.model.parent(before.file('A'));
    // A second file of a GUID, in front of the first one and behind it
    CHECK(summary(outcomeOf(before, inserting(before.file('A'), InsertPlaces::Before, b))) == "own-file 1 ");
    CHECK(summary(outcomeOf(before, inserting(before.file('B'), InsertPlaces::Behind, b))) == "own-file 1 ");
    const BuildOutcome copy = outcomeOf(before, inserting(volume, InsertPlaces::Into, fileWith('B', 0x30)));
    REQUIRE(summary(copy) == "own-file 1 ");
    CHECK(copy.questions[0].items[0].index.isValid());
    CHECK(copy.canBeSaved());

    // A file with a section that states more than there is
    std::string section = ffsSection(EFI_SECTION_RAW, std::string(0x20, 'X'));
    put(section, 0, 0x100, 3);
    const std::string broken = ffsFile('X', EFI_FV_FILETYPE_FREEFORM, section);
    const BuildOutcome inserted = outcomeOf(before, inserting(before.file('B'), InsertPlaces::Behind, broken));
    CHECK(summary(inserted) == "own-file 1 ");
    CHECK(inserted.questions[0].items[0].index == volume);
    const BuildOutcome replaced = outcomeOf(before, replacing(before.file('B'), broken, false));
    CHECK(summary(replaced) == "own-file 1 ");
    CHECK(replaced.questions[0].items[0].index == before.file('B'));
    // The same message about a file that nobody changed
    const Parsed after(
        volumeOf(a, ffsFile('B', EFI_FV_FILETYPE_FREEFORM, section), padFile(0x400), fileWith('C', 0x20)));
    CHECK(summary(judgeBuild(before.image(), after.image(), ItemChanges(), noLog)) == "refused 3 refused 4 ");
}

TEST_CASE("Messages that the image had before are nobody's fault, also when their item moves")
{
    std::string wrong = fileWith('B', 0x20);
    wrong[16] = (char)(wrong[16] + 1);
    const Parsed before(volumeOf(fileWith('A', 0x20), wrong, padFile(0x400), fileWith('C', 0x20)));
    REQUIRE(before.messages.size() >= 1);
    const BuildOutcome outcome = outcomeOf(before, replacing(before.raw('A'), std::string(0x40, 'A'), true));
    CHECK(summary(outcome) == "");
    CHECK(outcome.canBeSaved());
}

// A file with a PE32 image, or with what isn't one, and a raw section it is found by
static std::string fileWithImage(const char letter, const std::string & image)
{
    std::string sections = ffsSection(EFI_SECTION_PE32, image);
    sections.resize(ALIGN4(sections.size()), '\0');
    sections += ffsSection(EFI_SECTION_RAW, std::string(0x20, letter));
    return ffsFile((UINT8)letter, EFI_FV_FILETYPE_FREEFORM, sections);
}

TEST_CASE("A message about new data isn't taken for the same one about another item")
{
    const std::string good = peWithSection();
    const std::string bad(good.size(), 'x');
    const Parsed before(
        volumeOf(fileWith('A', 0x20), fileWithImage('B', bad), fileWithImage('C', good), padFile(0x400)));
    ItemChanges changes = replacing(before.model.index(0, 0, before.file('C')), bad, true);
    CHECK(summary(outcomeOf(before, changes)) == "own-file 1 ");
    // The item that had the message is repaired or gone
    ItemChanges both = changes;
    const ItemReplacement repaired = { before.model.index(0, 0, before.file('B')), toBytes(good), true };
    both.replacements.push_back(repaired);
    const BuildOutcome outcome = outcomeOf(before, both);
    REQUIRE(summary(outcome) == "own-file 1 ");
    CHECK(outcome.questions[0].items[0].index == changes.replacements[0].index);
    changes.removals.push_back(before.file('B'));
    CHECK(summary(outcomeOf(before, changes)) == "own-file 1 ");
    // A new file that takes the place of the one with the message
    const std::string other = fileWithImage('D', bad);
    CHECK(summary(outcomeOf(before, inserting(before.file('B'), InsertPlaces::Before, other))) == "own-file 1 ");
    // The one with the message gets the same data once more
    CHECK(summary(outcomeOf(before, replacing(before.file('B'), fileWithImage('B', bad), false))) == "");
}

TEST_CASE("A new list of the files to start first is the user's own when its size is wrong")
{
    const std::string guid(EFI_PEI_APRIORI_FILE_GUID.constData(), sizeof(EFI_GUID));
    const std::string file = ffsFileWithGuid(guid, EFI_FV_FILETYPE_FREEFORM,
                                             ffsSection(EFI_SECTION_RAW, std::string(2 * sizeof(EFI_GUID), 'A')));
    const Parsed before(volumeOf(fileWith('A', 0x20), file));
    const UModelIndex list =
        before.model.index(0, 0, before.model.index(1, 0, before.model.parent(before.file('A'))));
    const BuildOutcome outcome = outcomeOf(before, replacing(list, std::string(sizeof(EFI_GUID) + 1, 'A'), true));
    REQUIRE(summary(outcome) == "own-file 1 ");
    CHECK(outcome.questions[0].items[0].index == list);
}

TEST_CASE("New data that reads as another item is refused with a word on what to use instead")
{
    const std::string inner = volumeOf(fileWith('C', 0x20), "");
    const std::string file =
        ffsFile('F', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner));
    const Parsed before(ffsVolume(std::vector<std::string>(1, file), 0x4000));
    const UModelIndex volume = before.model.parent(before.file('C'));
    const std::string garbage(inner.size(), 'x');
    const BuildOutcome outcome = outcomeOf(before, replacing(volume, garbage, false));
    REQUIRE(!outcome.refusals.empty());
    CHECK(outcome.refusals[0].kind == RefusalKinds::OtherTree);
    CHECK(outcome.refusals[0].tried.index == volume);
    CHECK(holds(outcome.refusals[0].waysOut, "same kind"));
    CHECK_FALSE(holds(outcome.refusals[0].waysOut, "report"));
}

TEST_CASE("New code that can't run at its place is refused")
{
    const Parsed before(roomyVolumeWithModules(0x820000));
    const std::string file = ffsFile('X', EFI_FV_FILETYPE_PEIM, teLinkedFor(0x1000, false));
    const BuildOutcome outcome = outcomeOf(before, inserting(before.file('A'), InsertPlaces::Behind, file));
    REQUIRE(summary(outcome) == "refused 5 ");
    CHECK(outcome.refusals[0].tried.index == before.file('A'));
    CHECK(holds(outcome.refusals[0].tried.text, "can't be linked"));
    CHECK(holds(outcome.refusals[0].waysOut, "relocations"));
}

TEST_CASE("What a build did besides the changes is noted, one line for each kind")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), fileWith('C', 0x20), padFile(0x400)));
    const BuildOutcome outcome = outcomeOf(before, replacing(before.raw('A'), std::string(0x40, 'A'), true));
    REQUIRE(outcome.notes.size() == 1);
    CHECK(outcome.notes[0].index == before.file('B'));
    CHECK(str(outcome.notes[0].text) == "2 files moved, the first one from 88h to A8h");

    const Parsed modules(roomyVolumeWithModules(0x820000));
    const BuildOutcome linked = outcomeOf(modules, replacing(modules.raw('A'), std::string(0x180, 'A'), true));
    REQUIRE(linked.notes.size() == 2);
    CHECK(holds(linked.notes[0].text, "3 files moved"));
    CHECK(holds(linked.notes[1].text, "2 executables"));
    CHECK(outcomeOf(before, replacing(before.raw('A'), std::string(0x20, 'Z'), true)).notes.empty());
}

// What the log of a build says about an item
static BuildLogEntry logged(const UINT8 result, const UModelIndex & index, const std::string & text = "",
                            const UModelIndex & cause = UModelIndex())
{
    BuildLogEntry entry = { };
    entry.index = index;
    entry.result = result;
    entry.text = UString(text.c_str());
    if (cause.isValid())
        entry.causes.push_back(cause);
    return entry;
}

// What a build that makes a volume of one with other letters leads to, by the log it wrote
static BuildOutcome outcomeInOrder(const Parsed & before, const std::string & letters,
                                   const std::vector<BuildLogEntry> & log)
{
    const Parsed after(volumeInOrder(letters));
    return judgeBuild(before.image(), after.image(), ItemChanges(), log);
}

TEST_CASE("Drivers that start in another order are a question, by the trees and not by the log")
{
    const Parsed before(volumeInOrder("ABCDe"));
    const UModelIndex volume = before.model.parent(before.file('A'));
    const std::vector<BuildLogEntry> log(1, logged(BuildResults::Reordered, volume));

    const BuildOutcome one = outcomeInOrder(before, "BCDAe", log);
    REQUIRE(summary(one) == "start-order 1 ");
    CHECK(str(one.questions[0].text)
          == "Drivers start in another order than before. Most firmware doesn't count on that order, but nothing "
             "here can tell");
    CHECK(one.questions[0].items[0].index == volume);
    CHECK(str(one.questions[0].items[0].text)
          == str(nameOf(before.model, volume)) + ": 1 of 4 drivers changes places");
    CHECK(one.notes.empty());
    CHECK(one.canBeSaved());

    const BuildOutcome more = outcomeInOrder(before, "DCeBA", log);
    REQUIRE(summary(more) == "start-order 1 ");
    CHECK(holds(more.questions[0].items[0].text, ": 3 of 4 drivers change places"));

    const BuildOutcome none = outcomeInOrder(before, "eABCD", log);
    CHECK(summary(none) == "");
    REQUIRE(none.notes.size() == 1);
    CHECK(none.notes[0].index == volume);
    CHECK(str(none.notes[0].text)
          == "Files got another order, as there was too little room. What firmware starts keeps its own");

    CHECK(summary(outcomeInOrder(before, "ABCDe", log)) == "");
    CHECK(summary(outcomeInOrder(before, "BCDAe", noLog)) == "refused 3 ");
}

TEST_CASE("A volume that becomes one of version 3 is a question, with what needs it")
{
    const std::string cores =
        volumeOf(coreFile('P', EFI_FV_FILETYPE_PEI_CORE), coreFile('D', EFI_FV_FILETYPE_DXE_CORE));
    const std::string volume = volumeOf(fileWith('A', 0x20), fileWith('B', 0x20));
    const Parsed before(cores + volume);
    const Parsed after(cores + withFileSystem(volume, EFI_FIRMWARE_FILE_SYSTEM3_GUID));
    const UModelIndex index = before.model.parent(before.file('A'));
    const UModelIndex causes[] = { before.file('B'), UModelIndex() };
    const std::string reasons[] = { str(nameOf(before.model, before.file('B'))), "a new item" };
    for (size_t i = 0; i < sizeof(causes) / sizeof(causes[0]); i++) {
        CAPTURE(i);
        const std::vector<BuildLogEntry> log(1, logged(BuildResults::NewVersion, index, "", causes[i]));
        const BuildOutcome outcome = judgeBuild(before.image(), after.image(), ItemChanges(), log);
        REQUIRE(summary(outcome) == "volume-version 1 ");
        CHECK(str(outcome.questions[0].text)
              == "A volume changes from FFSv2 to FFSv3, as something in it gets larger than 16 MB. Only a start "
                 "shows whether all of the firmware can read it");
        CHECK(outcome.questions[0].items[0].index == index);
        CHECK(str(outcome.questions[0].items[0].text) == str(nameOf(before.model, index)) + ", for " + reasons[i]);
        CHECK(outcome.notes.empty());
        CHECK(outcome.canBeSaved());
    }
}

TEST_CASE("Files that moved past one that has to stay are one note, and another start order is a fault then")
{
    const Parsed before(volumeInOrder("abFcd"));
    const UModelIndex wall = before.file('F');
    std::vector<BuildLogEntry> log(1, logged(BuildResults::Passed, before.file('B'), "", wall));
    const BuildOutcome one = outcomeInOrder(before, "aFbcd", log);
    // It isn't kept by anything here, which only the builder knows
    CHECK(summary(one) == "refused 3 ");
    REQUIRE(one.notes.size() == 1);
    CHECK(one.notes[0].index == before.file('B'));
    const std::string name = str(nameOf(before.model, wall));
    CHECK(str(one.notes[0].text) == "Moved behind " + name + ", which has to stay, as there was too little room");

    log[0] = logged(BuildResults::Passed, before.file('C'), "", wall);
    const BuildOutcome inFront = outcomeInOrder(before, "abcFd", log);
    REQUIRE(inFront.notes.size() == 1);
    CHECK(str(inFront.notes[0].text)
          == "Moved in front of " + name + ", which has to stay, as there was too little room");

    log[0] = logged(BuildResults::Passed, before.file('A'), "", wall);
    log.push_back(logged(BuildResults::Passed, before.file('B'), "", wall));
    const BuildOutcome two = outcomeInOrder(before, "Fabcd", log);
    REQUIRE(two.notes.size() == 1);
    CHECK(two.notes[0].index == before.file('A'));
    CHECK(str(two.notes[0].text)
          == "2 files moved past others that have to stay, the first one behind "
              + name
              + ", as there was too little room");
}

TEST_CASE("Files that pass one that has to stay are no fault, but no driver starts earlier or later for it")
{
    const std::string pinned = fileWith('F', 0x20, FFS_ATTRIB_FIXED);
    const std::string room = padFile(0x100 - 0x20);
    const Parsed before(volumeOf(fileWith('A', 0x20), room, pinned, fileWith('B', 0x20)));
    const std::vector<BuildLogEntry> log(1, logged(BuildResults::Passed, before.file('A'), "", before.file('F')));
    // The one that stays is where it was, behind room that takes the place of the file
    const size_t place = before.place('F') - before.place('A');
    const Parsed after(volumeOf(padFile(place), pinned, fileWith('A', 0x20), fileWith('B', 0x20)));
    REQUIRE(after.place('F') == before.place('F'));
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), ItemChanges(), log);
    CHECK(summary(outcome) == "");
    CHECK(outcome.notes.size() == 1);

    const Parsed drivers(volumeInOrder("ABC"));
    const BuildOutcome started = outcomeInOrder(
        drivers, "BAC", std::vector<BuildLogEntry>(1, logged(BuildResults::Passed, drivers.file('A'))));
    CHECK(summary(started) == "refused 3 ");
}

TEST_CASE("Data that is packed with a larger window is a question, with each section")
{
    const Parsed before(volumeInOrder("ABC"));
    const std::string text = "Packed with a window of 16 MB instead of 8 MB";
    std::vector<BuildLogEntry> log(1, logged(BuildResults::Widened, before.raw('A'), text));
    const BuildOutcome one = outcomeInOrder(before, "ABC", log);
    REQUIRE(summary(one) == "larger-window 1 ");
    CHECK(
        str(one.questions[0].text)
        == "Data is packed with a larger LZMA window than before, as nothing else made enough room. Firmware may "
           "not be able to unpack it, and nothing here can tell");
    CHECK(one.questions[0].items[0].index == before.raw('A'));
    CHECK(str(one.questions[0].items[0].text) == str(nameOf(before.model, before.raw('A'))) + ": " + text);
    CHECK(one.notes.empty());
    log.push_back(logged(BuildResults::Widened, before.raw('B'), text));
    const BuildOutcome two = outcomeInOrder(before, "ABC", log);
    REQUIRE(summary(two) == "larger-window 2 ");
    CHECK(two.questions[0].items[1].index == before.raw('B'));
    CHECK(two.notes.empty());
}

TEST_CASE("Nothing in a PFR update capsule can be changed, and the rest of its image can")
{
    TreeModel model;
    const UByteArray bytes = toBytes(std::string(0x40, '.'));
    const UString name("part");
    const UString none;
    const UByteArray empty;
    const UModelIndex root =
        model.addItem(0, Types::Image, Subtypes::UefiImage, name, none, none, empty, bytes, empty);
    const UINT8 subtypes[] = { Subtypes::UpdateCapsulePfrBlock, Subtypes::PlatformManifestPfrBlock };
    for (UINT32 i = 0; i < 2; i++) {
        CAPTURE(i);
        const UModelIndex block = model.addItem(i * 0x20, Types::PfrBlock, subtypes[i], name, none, none, empty,
                                                bytes.left(0x20), empty, root);
        const UModelIndex item =
            model.addItem(0, Types::Padding, 0, name, none, none, empty, bytes.left(0x20), empty, block);
        const std::vector<BuildRefusal> found[] = { refusalsBefore(model, replacing(item, "x", true)),
                                                    refusalsBefore(model, removing(block)),
                                                    refusalsBefore(model, inserting(item, 1, "x")) };
        for (size_t k = 0; k < 3; k++) {
            CAPTURE(k);
            const size_t expected = i == 0 ? 1 : 0;
            REQUIRE(found[k].size() == expected);
            if (i == 0) {
                CHECK(found[k][0].kind == RefusalKinds::PfrCapsule);
                CHECK(found[k][0].inTheWay.index == block);
                CHECK(holds(found[k][0].waysOut, "Open the flash image itself"));
            }
        }
    }
}

TEST_CASE("A capsule in a flash image has the image around it to change instead")
{
    TreeModel model;
    const UByteArray bytes = toBytes(std::string(0x40, '.'));
    const UString name("part");
    const UString none;
    const UByteArray empty;
    const UModelIndex root =
        model.addItem(0, Types::Image, Subtypes::UefiImage, name, none, none, empty, bytes, empty);
    ADDRESS_MAPPING_RECORD mapping = { };
    mapping.addressDiff = 0xFFFF0000;
    ParserContext context(&model);
    REQUIRE(context.addRecord(root, mapping));
    const UModelIndex block = model.addItem(0, Types::PfrBlock, Subtypes::UpdateCapsulePfrBlock, name, none, none,
                                            empty, bytes.left(0x20), empty, root);
    const std::vector<BuildRefusal> found = refusalsBefore(model, removing(block));
    REQUIRE(found.size() == 1);
    CHECK(holds(found[0].waysOut, "Change the flash image around the capsule"));
}

TEST_CASE("An image that only holds a flash image is told by where the reset vector is")
{
    const std::string inner = topVolume(std::vector<std::string>(1, fileWith('A', 0x20)));
    const Parsed flash(inner);
    CHECK(refusalsBefore(flash.model, removing(flash.file('A'))).empty());

    const std::string file =
        ffsFile('F', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner));
    const Parsed holder(ffsVolume(std::vector<std::string>(1, file)));
    const UModelIndex outer = holder.file('F');
    const std::vector<BuildRefusal> found = refusalsBefore(holder.model, removing(outer));
    REQUIRE(found.size() == 1);
    CHECK(found[0].kind == RefusalKinds::Container);
    CHECK(found[0].tried.index == outer);
    CHECK(found[0].inTheWay.index == outer);
    CHECK(holds(found[0].waysOut, "Open the flash image itself"));
    CHECK(refusalsBefore(holder.model, ItemChanges()).empty());
}

TEST_CASE("A flash image can have the volume with the reset vector in a file")
{
    static const size_t FLASH_SIZE = 0x20000;
    const std::string inner = topVolume(std::vector<std::string>(1, fileWith('A', 0x20)), 0xFFFFFFFF, 0x1000);
    const std::string file = ffsFile('F', EFI_FV_FILETYPE_RAW, inner);
    // The file ends with the image, or 100h bytes in front of its end
    const size_t behind[] = { 0, 0x100 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const size_t headers = fileWith('B', 0).size();
        const size_t front = FLASH_SIZE - 0x48 - file.size() - behind[i];
        std::vector<std::string> files(1, fileWith('B', front - headers));
        files.push_back(file);
        const std::string image = ffsVolume(files, FLASH_SIZE);
        REQUIRE(image.size() == FLASH_SIZE);
        const Parsed parsed(image);
        CHECK(countItems(parsed.model, Types::Volume) == 2);
        const std::vector<BuildRefusal> found = refusalsBefore(parsed.model, removing(parsed.file('B')));
        CHECK(found.size() == i);
    }
}

// A volume with a file and the start of the DXE core, which is broken if its header checksum is wrong
static std::string volumeWithCore(const char letter, const bool isBroken)
{
    std::string core = ffsFile((UINT8)letter, EFI_FV_FILETYPE_DXE_CORE, ffsSection(EFI_SECTION_RAW, "core"));
    if (isBroken)
        core[offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck)] ^= 0x55;
    return ffsVolume({ fileWith('y', 0x20), core }, 0x400);
}

TEST_CASE("New data for a padding with items in it can be several items, and all of them are new")
{
    const std::string front = "data in front" + std::string(3, '\x11');
    const std::string right = front + volumeWithCore('P', false) + volumeWithCore('Q', false);
    // In the free space of a volume, where a message says that something is there
    const std::string volume = ffsVolume({ fileWith('A', 0x20) }, 0x2000);
    const size_t place = 0x1000;
    std::string image = volume;
    image.replace(place, right.size(), right);
    const Parsed before(image);
    UModelIndex padding = before.model.findByBase((UINT32)place);
    while (before.model.type(padding) != Types::Padding || before.model.rowCount(padding) == 0)
        padding = before.model.parent(padding);
    const std::string old = textOf(before.model.full(padding));
    REQUIRE(old.find(right) != std::string::npos);
    REQUIRE(before.messages.size() > 0);

    const BuildOutcome same = outcomeOf(before, replacing(padding, old, false));
    CHECK(summary(same) == "");
    CHECK_FALSE(same.isChanged);

    std::string other = old;
    other[other.find("data")] = 'D';
    const BuildOutcome changed = outcomeOf(before, replacing(padding, other, false));
    CHECK(summary(changed) == "");
    CHECK(changed.isChanged);

    // A message about the new data is a question, wherever in it the item lies
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string broken = old;
        broken.replace(old.find(right), right.size(),
                       front + volumeWithCore('P', i == 0) + volumeWithCore('Q', i == 1));
        const BuildOutcome outcome = outcomeOf(before, replacing(padding, broken, false));
        CHECK(outcome.refusals.empty());
        REQUIRE(outcome.questions.size() == 1);
        CHECK(outcome.questions[0].risk == RiskKinds::OwnFile);
    }

    // Both cores have to be somewhere in the new data
    std::string without = old;
    without.replace(old.find(right) + front.size() + 0x400, 0x400, std::string(0x400, '\x22'));
    const BuildOutcome lost = outcomeOf(before, replacing(padding, without, false));
    CHECK(holds(lost.questions[0].items[0].text, "a core of the firmware, isn't there any more"));
}

TEST_CASE("Every reason for a build to fail says what was tried, and what can be done")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    for (UINT8 error = ReplaceErrors::NoSuchItem; error <= ReplaceErrors::NeedsVersion3; error++) {
        CAPTURE((unsigned)error);
        const ReplaceResult result = { error, before.file('B'), 0, UModelIndex(), 0, false };
        const BuildRefusal refusal = refusalOf(before.model, removing(before.file('A')), result, noLog);
        CHECK(refusal.kind == RefusalKinds::Build);
        CHECK(refusal.error == error);
        CHECK(refusal.tried.index == before.file('B'));
        CHECK_FALSE(refusal.tried.text.isEmpty());
        CHECK(refusal.waysOut.isEmpty() == (error == ReplaceErrors::NotPackable));
    }
}

TEST_CASE("An item that gets too large for its header or for its volume is refused with the reason")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const UModelIndex file = before.file('A');
    const std::vector<BuildLogEntry> log(1, logged(BuildResults::Failed, file, "The reason"));
    const ReplaceResult tooLarge = { ReplaceErrors::SizeTooLarge, file, 0, UModelIndex(), 0, false };
    const BuildRefusal forHeader = refusalOf(before.model, ItemChanges(), tooLarge, log);
    const std::string name = str(nameOf(before.model, file));
    CHECK(str(forHeader.tried.text) == name + " gets too large for the size in its header");
    CHECK(forHeader.inTheWay.index == file);
    CHECK(str(forHeader.inTheWay.text) == "The reason");
    CHECK(str(forHeader.waysOut) == "Use a smaller one");

    const ReplaceResult oldVersion = { ReplaceErrors::NeedsVersion3, file, 0, before.file('B'), 0, false };
    const std::string limit = " gets larger than 16 MB, and FFSv2 can't hold that";
    const BuildRefusal forVolume = refusalOf(before.model, ItemChanges(), oldVersion, log);
    CHECK(forVolume.tried.index == file);
    CHECK(str(forVolume.tried.text) == name + limit);
    CHECK(forVolume.inTheWay.index == before.file('B'));
    CHECK(str(forVolume.inTheWay.text) == "The reason");
    CHECK(str(forVolume.waysOut) == "Use a smaller one");

    // The log can only name the item that a new one goes next to
    const ItemChanges insertion = inserting(file, InsertPlaces::Behind, std::string(0x1000000, 'n'));
    CHECK(str(refusalOf(before.model, insertion, oldVersion, log).tried.text) == "The new item" + limit);
    const ItemChanges small = inserting(file, InsertPlaces::Behind, fileWith('N', 0x20));
    CHECK(str(refusalOf(before.model, small, oldVersion, log).tried.text) == name + limit);
}

TEST_CASE("A volume without room names the bytes it lacks, what is in the way and why")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20, FFS_ATTRIB_FIXED), padFile(0x400)));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ItemChanges larger = replacing(before.raw('A'), std::string(0x1A40, 'A'), true);
    const ReplaceResult result = built(before, larger, image, &log);
    REQUIRE(result.error == ReplaceErrors::NoRoom);
    const BuildRefusal refusal = refusalOf(before.model, larger, result, log);
    CHECK(refusal.tried.index == before.model.parent(before.file('A')));
    CHECK(holds(refusal.tried.text, str(usprintf("lacks %Xh bytes", result.missing))));
    CHECK(refusal.inTheWay.index == before.file('B'));
    CHECK(holds(refusal.inTheWay.text, str(before.model.name(before.file('B')))));
    CHECK(holds(refusal.inTheWay.text, "its file attributes say so"));
    CHECK_FALSE(holds(refusal.waysOut, "Let go"));
}

TEST_CASE("Without an item in the way it is the size of the image that a volume can't outgrow")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ItemChanges larger = replacing(before.raw('A'), std::string(0x1A40, 'A'), true);
    const ReplaceResult result = built(before, larger, image, &log);
    REQUIRE(result.error == ReplaceErrors::NoRoom);
    REQUIRE_FALSE(result.blockedBy.isValid());
    const BuildRefusal refusal = refusalOf(before.model, larger, result, log);
    CHECK(refusal.inTheWay.index == before.model.parent(before.file('A')));
    CHECK(str(refusal.inTheWay.text) == "It can't grow, as the image keeps its size");
}

TEST_CASE("An item that is kept in place can be let go of")
{
    const Parsed before(volumeOf(typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20),
                                 typedFile('B', EFI_FV_FILETYPE_DRIVER, 0x20), padFile(0x400)));
    std::string image;
    std::vector<BuildLogEntry> log;
    ItemChanges larger = replacing(before.raw('A'), std::string(0x40, 'A'), true);
    larger.kept.push_back(before.raw('B'));
    const ReplaceResult result = built(before, larger, image, &log);
    REQUIRE(result.error == ReplaceErrors::NoRoom);
    const BuildRefusal refusal = refusalOf(before.model, larger, result, log);
    CHECK(holds(refusal.inTheWay.text, "it is to be kept in place"));
    CHECK(holds(refusal.waysOut, "Let go"));
}

TEST_CASE("An item that something points at names what does, and the one an overlapping change is lost in")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const BuildLogEntry entry = { before.file('A'),
                                  BuildResults::Failed,
                                  UString("Would move, but has to stay, as something points at it"),
                                  std::vector<UModelIndex>(),
                                  ByteRanges(),
                                  0 };
    const ReplaceResult moved = { ReplaceErrors::HasToStay, before.file('A'), 0, before.file('B'), 0, false };
    const BuildRefusal refusal =
        refusalOf(before.model, ItemChanges(), moved, std::vector<BuildLogEntry>(1, entry));
    CHECK(holds(refusal.tried.text, "something points at it"));
    CHECK(refusal.inTheWay.index == before.file('B'));

    const ItemChanges removal = removing(before.file('A'));
    const ReplaceResult lost = { ReplaceErrors::Overlapping, before.raw('A'), 0, UModelIndex(), 0, false };
    CHECK(refusalOf(before.model, removal, lost, noLog).inTheWay.index == before.file('A'));
}

TEST_CASE("A microcode update of another size is refused where the others can't move")
{
    TreeModel model;
    addReferencedItems(model, 0x20, Types::IntelMicrocode);
    const UModelIndex update = model.index(2, 0, model.index(0, 0));
    REQUIRE(model.type(update) == Types::IntelMicrocode);
    const ReplaceResult result = { ReplaceErrors::OtherSize, update, 0, UModelIndex(), 0, false };
    CHECK(str(refusalOf(model, ItemChanges(), result, noLog).waysOut)
          == "The updates in image can't move, so use one of the same size");
}

TEST_CASE("A microcode update without room is refused with what is in the way")
{
    const std::string first = microcodeFor(0x906EA, 0x400);
    const std::string second = microcodeFor(0x906EB, 0x400);
    const std::string larger = microcodeFor(0x906EA, 0x800);

    // The file can't grow far enough
    const Parsed before(microcodeImage({ first, second }, 0x400, false, { 0, 0x400 }));
    const BuildOutcome tooLarge = outcomeOfUpdate(before, 0, microcodeFor(0x906EA, 0x1400));
    REQUIRE(tooLarge.refusals.size() == 1);
    CHECK(tooLarge.refusals[0].error == ReplaceErrors::NoRoom);
    CHECK(holds(tooLarge.refusals[0].tried.text, "lacks 400h bytes"));
    CHECK(tooLarge.refusals[0].inTheWay.index == before.file('F'));
    CHECK(str(tooLarge.refusals[0].waysOut) == "Use a smaller update");

    const Parsed withSlot(microcodeImage({ first, second }, 0x800, false, { 0, 0x400, 0x800 }));
    const BuildOutcome overSlot = outcomeOfUpdate(withSlot, 0, larger);
    REQUIRE(overSlot.refusals.size() == 1);
    CHECK(holds(overSlot.refusals[0].tried.text, "lacks 400h bytes"));
    CHECK(overSlot.refusals[0].inTheWay.index == fitEntry(withSlot.model, 3));
    CHECK(str(overSlot.refusals[0].inTheWay.text) == "An entry of the FIT leads to the empty place there");
    CHECK(str(overSlot.refusals[0].waysOut) == "Use a smaller update, of 400h bytes at most");

    const Parsed unnamed(microcodeImage({ first, second }, 0x800, false, { 0 }));
    const BuildOutcome stays = outcomeOfUpdate(unnamed, 0, larger);
    REQUIRE(stays.refusals.size() == 1);
    CHECK(stays.refusals[0].error == ReplaceErrors::HasToStay);
    CHECK(str(stays.refusals[0].tried.text) == "The update for CPU 906EB would move");
    CHECK(str(stays.refusals[0].inTheWay.text) == "Nothing in the image says how firmware finds it");
    CHECK(str(stays.refusals[0].waysOut) == "Use a smaller update, of 400h bytes at most");
}

TEST_CASE("The size that fits counts the alignment of the updates behind the larger one")
{
    // The second update can only move by 1000h bytes, and the third one, which has to stay, is in the way then
    const std::vector<std::string> updates = { microcodeFor(0x906EA, 0xC00), std::string(0x400, '\xFF'),
                                               microcodeFor(0x906EB, 0x800), std::string(0x800, '\xFF'),
                                               microcodeFor(0x906EC, 0x800) };
    const Parsed before(microcodeImage(updates, 0x800, false, { 0, 0x1000 }));
    const UINT32 sizes[] = { 0x1400, 0x4000 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const BuildOutcome outcome = outcomeOfUpdate(before, 0, microcodeFor(0x906EA, sizes[i]));
        REQUIRE(outcome.refusals.size() == 1);
        CHECK(str(outcome.refusals[0].waysOut) == "Use a smaller update, of 1000h bytes at most");
    }
    CHECK(outcomeOfUpdate(before, 0, microcodeFor(0x906EA, 0x1000)).refusals.empty());
}

TEST_CASE("A refusal says how an entry of the FIT leads to an update that can't move")
{
    const std::string first = microcodeFor(0x906EA, 0x400);
    const std::string second = microcodeFor(0x906EB, 0x400);
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const Parsed before(microcodeImage({ first, second }, 0x800, false, { 0, 0x400, 0x600 }));
    const BuildOutcome middle = outcomeOfUpdate(before, 0, larger);
    REQUIRE(middle.refusals.size() == 1);
    CHECK(middle.refusals[0].inTheWay.index == fitEntry(before.model, 3));
    CHECK(str(middle.refusals[0].inTheWay.text) == "An entry of the FIT leads into the middle of it");

    // An entry of another type is told by what it is for
    std::string image = microcodeImage({ first, second }, 0x800, false, { 0, 0x400, 0x400 });
    const UINT32 lastEntry = Parsed(image).model.base(fitEntry(Parsed(image).model, 3));
    REQUIRE(image[lastEntry + 14] == INTEL_FIT_TYPE_MICROCODE);
    image[lastEntry + 14] = INTEL_FIT_TYPE_BIOS_STARTUP_MODULE;
    const Parsed other(image);
    const BuildOutcome start = outcomeOfUpdate(other, 0, larger);
    REQUIRE(start.refusals.size() == 1);
    CHECK(str(start.refusals[0].inTheWay.text) == "An entry of the FIT leads to it: BIOS Startup Module");
}

TEST_SUITE_END();

}
