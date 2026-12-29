/* roomsteps_tests.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../common/buildoutcome.h"
#include "../../common/compression/packing.h"
#include "../../common/compression/tiano.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("room steps");

static std::string noisyFile(const char letter, const std::string & noise)
{
    return ffsFile((UINT8)letter, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, noise));
}

static const size_t NOISE_SIZE = 0x10000;

// A volume with a packed one of more than 20000h bytes in it, whose files A and B have the same data. Behind it is
// so much room
static std::string volumeWithPacked(const UINT32 window, const size_t room)
{
    const std::string noise = noiseOf(NOISE_SIZE, 1);
    const std::string file = lzmaVolume({ noisyFile('A', noise), noisyFile('B', noise) }, window, 0x28000);
    const std::string next = fileWith('W', 0x100);
    const size_t size = 0x48 + file.size() + next.size() + room;
    return ffsVolume({ file, next }, (size + 0xFFF) & ~(size_t)0xFFF);
}

struct StepResult {
    ReplaceResult result;
    std::vector<BuildLogEntry> log;
    std::string image;
    std::string steps; // The lines about them
};

static StepResult builtUpTo(const Parsed & before, const ItemChanges & changes, const UINT8 lastStep)
{
    FfsBuilder builder(&before.model);
    builder.setLastRoomStep(lastStep);
    StepResult built;
    UByteArray image;
    built.result = builder.build(before.model.index(0, 0), changes, image);
    built.log = builder.log();
    built.image = textOf(image);
    for (size_t i = 0; i < built.log.size(); i++) {
        const std::string text = str(built.log[i].text);
        if (text.find("Step ") == 0)
            built.steps += text + "\n";
    }
    return built;
}

static std::vector<BuildLogEntry> linesOf(const StepResult & built, const UINT8 result)
{
    std::vector<BuildLogEntry> lines;
    for (size_t i = 0; i < built.log.size(); i++) {
        if (built.log[i].result == result)
            lines.push_back(built.log[i]);
    }
    return lines;
}

static bool isNoted(const BuildOutcome & outcome, const std::string & begin)
{
    for (size_t i = 0; i < outcome.notes.size(); i++) {
        if (str(outcome.notes[i].text).find(begin) == 0)
            return true;
    }
    return false;
}

static std::string refusalText(const Parsed & before, const ItemChanges & changes, const StepResult & built)
{
    const BuildRefusal refusal = refusalOf(before.model, changes, built.result, built.log);
    return str(refusal.tried.text) + "\n" + str(refusal.inTheWay.text) + "\n" + str(refusal.waysOut);
}

// What the first step says where no file has to stay. The one for drivers says nothing without any
static const char* const NOTHING_STAYS = "Step 1, files pass those that stay: nothing stays there\n";

TEST_CASE("Data that lacks room gets a larger window, only then and only with an answer")
{
    const Parsed before(volumeWithPacked(0x4000, 0x100));
    const UModelIndex inner = before.model.parent(before.file('A'));
    const UModelIndex section = before.model.index(0, 0, before.file('P'));
    const UModelIndex volume = before.model.parent(before.file('P'));
    const ItemChanges changes = inserting(inner, InsertPlaces::Into, noisyFile('N', noiseOf(NOISE_SIZE, 1)));
    const StepResult today = builtUpTo(before, changes, RoomSteps::None);
    REQUIRE(today.result.error == ReplaceErrors::NoRoom);
    CHECK(today.steps.empty());

    const StepResult built = builtUpTo(before, changes, RoomSteps::Window);
    REQUIRE(built.result.error == ReplaceErrors::None);
    CHECK(built.steps
          == NOTHING_STAYS
              + str(usprintf("Step 3, a larger window: fits, %Xh bytes were lacking\n", today.result.missing)));
    const std::vector<BuildLogEntry> widened = linesOf(built, BuildResults::Widened);
    REQUIRE(widened.size() == 1);
    CHECK(widened[0].index == section);
    CHECK(str(widened[0].text) == "Packed with a window of 16 MB instead of 16 KB");
    CHECK(built.log[0].index == volume);
    const Parsed after(built.image);
    CHECK(after.model.bodySize(after.model.index(0, 0, after.file('N'))) == NOISE_SIZE);
    CHECK(after.model.offset(after.file('W')) == before.model.offset(before.file('W')));
    CHECK(built.image.size() == (size_t)before.bytes.size());
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
    CHECK(outcome.canBeSaved());
    REQUIRE(outcome.questions.size() == 1);
    CHECK(outcome.questions[0].risk == RiskKinds::LargerWindow);
    // Nothing gets a larger window before the last step
    CHECK(builtUpTo(before, changes, RoomSteps::Order).result.error == ReplaceErrors::NoRoom);

    // With all the room it needs, the build takes none of the steps
    const Parsed roomy(volumeWithPacked(0x4000, 0x20000));
    const ItemChanges same =
        inserting(roomy.model.parent(roomy.file('A')), InsertPlaces::Into, noisyFile('N', noiseOf(NOISE_SIZE, 1)));
    const StepResult withSteps = builtUpTo(roomy, same, RoomSteps::Window);
    REQUIRE(withSteps.result.error == ReplaceErrors::None);
    CHECK(withSteps.steps.empty());
    CHECK(linesOf(withSteps, BuildResults::Widened).empty());
    CHECK(withSteps.image == builtUpTo(roomy, same, RoomSteps::None).image);
}

TEST_CASE("A volume that lacks room even with a larger window says what it lacks then")
{
    const Parsed before(volumeWithPacked(0x4000, 0x100));
    const UModelIndex inner = before.model.parent(before.file('A'));
    const std::string data = noiseOf(NOISE_SIZE, 1) + noiseOf(3 * NOISE_SIZE, 7);
    const ItemChanges changes = inserting(inner, InsertPlaces::Into, noisyFile('N', data));
    const StepResult today = builtUpTo(before, changes, RoomSteps::None);
    const StepResult built = builtUpTo(before, changes, RoomSteps::Window);
    CHECK(built.result.error == ReplaceErrors::NoRoom);
    CHECK(built.result.index == before.model.parent(before.file('P')));
    CHECK(built.result.missing + NOISE_SIZE < today.result.missing);
    CHECK(built.result.missing > 0);
    CHECK(built.image.empty());
    CHECK(built.steps
          == NOTHING_STAYS
              + str(usprintf("Step 3, a larger window: lacks %Xh bytes, %Xh before\n", built.result.missing,
                             today.result.missing)));
    // The log is the one of the build that lacked less
    const std::vector<BuildLogEntry> failed = linesOf(built, BuildResults::Failed);
    REQUIRE(failed.size() == 1);
    CHECK(str(failed[0].text).find(str(usprintf("Lacks %Xh bytes", built.result.missing))) == 0);
    CHECK(linesOf(built, BuildResults::Widened).size() == 1);
}

TEST_CASE("Where nothing can get a larger window, the build fails as it did without the step")
{
    const Parsed largest(volumeWithPacked(LARGEST_LZMA_WINDOW, 0x100));
    const Parsed plain(volumeOf(fileWith('A', 0x100), fileWith('B', 0x100)));
    const ItemChanges changes[] = {
        inserting(largest.model.parent(largest.file('A')), InsertPlaces::Into,
                  noisyFile('N', noiseOf(2 * NOISE_SIZE, 7))),
        inserting(plain.file('A'), InsertPlaces::Before, fileWith('N', 0x1000)),
    };
    const Parsed* const images[] = { &largest, &plain };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const StepResult today = builtUpTo(*images[i], changes[i], RoomSteps::None);
        const StepResult built = builtUpTo(*images[i], changes[i], RoomSteps::Window);
        REQUIRE(today.result.error == ReplaceErrors::NoRoom);
        CHECK(built.steps == std::string(NOTHING_STAYS) + "Step 3, a larger window: nothing here gains from it\n");
        CHECK(built.log.size() == today.log.size() + 2);
        CHECK(built.result.missing == today.result.missing);
        CHECK(refusalText(*images[i], changes[i], built) == refusalText(*images[i], changes[i], today));
    }
}

TEST_CASE("What fails for another reason than room takes no steps")
{
    const Parsed before(volumeWithPacked(0x4000, 0x100));
    ItemChanges twice = replacing(before.raw('A'), "x", true);
    twice.replacements.push_back(twice.replacements[0]);
    const StepResult built = builtUpTo(before, twice, RoomSteps::Window);
    CHECK(built.result.error == ReplaceErrors::Overlapping);
    CHECK(built.steps.empty());
}

static ItemChanges keeping(ItemChanges changes, const UModelIndex & index)
{
    changes.kept.push_back(index);
    return changes;
}

static ItemChanges larger(const Parsed & before, const char letter, const size_t size)
{
    return replacing(before.raw(letter), std::string(size, letter), true);
}

// What a build up to the first step says about it. Without the step, and where it isn't tried or gains nothing,
// the build fails like before
static std::string whyNotPassed(const Parsed & before, const ItemChanges & changes, const bool isTried)
{
    const StepResult today = builtUpTo(before, changes, RoomSteps::None);
    const StepResult built = builtUpTo(before, changes, RoomSteps::Passing);
    CHECK(today.result.error == ReplaceErrors::NoRoom);
    CHECK_FALSE(today.result.hasOtherOrders);
    CHECK(built.result.error == ReplaceErrors::NoRoom);
    CHECK(built.result.missing == today.result.missing);
    CHECK(built.result.blockedBy == today.result.blockedBy);
    CHECK(built.result.hasOtherOrders == isTried);
    return built.steps;
}

TEST_CASE("A file passes one that has to stay when it has no other place")
{
    const Parsed before(ffsVolume({ fileWith('A', 0x100), fileWith('W', 0x100), fileWith('B', 0x20) }, 0x1000));
    const UModelIndex volume = before.model.parent(before.file('A'));
    REQUIRE(letters(before, volume) == "AWB.");
    const ItemChanges changes = keeping(larger(before, 'A', 0x11C), before.file('W'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Passing);
    REQUIRE(built.result.error == ReplaceErrors::None);
    CHECK(built.steps == "Step 1, files pass those that stay: fits, 18h bytes were lacking\n");
    const Parsed after(built.image);
    CHECK(letters(after, after.model.parent(after.file('A'))) == "_WAB.");
    CHECK(after.place('W') == before.place('W'));
    CHECK(after.dataSize('A') == 0x11C);
    CHECK(after.messages == before.messages);

    const std::vector<BuildLogEntry> passed = linesOf(built, BuildResults::Passed);
    REQUIRE(passed.size() == 1);
    CHECK(passed[0].index == before.file('A'));
    CHECK(passed[0].causes == std::vector<UModelIndex>(1, before.file('W')));
    CHECK(str(passed[0].text) == str(usprintf("Moved from 48h to %Xh, behind one that stays", after.place('A'))));
    CHECK(linesOf(built, BuildResults::Moved).size() == 1);

    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
    CHECK(outcome.canBeSaved());
    CHECK(outcome.questions.empty());
    CHECK(isNoted(outcome, "Moved behind "));

    // Where a smaller file fits in front, nothing passes
    const StepResult fits =
        builtUpTo(before, keeping(larger(before, 'A', 0xE0), before.file('W')), RoomSteps::Passing);
    CHECK(fits.result.error == ReplaceErrors::None);
    CHECK(fits.steps.empty());
}

TEST_CASE("A file behind one that stays goes in front of it when the end lacks room")
{
    const std::string wall = fileWith('W', 0x100);
    const size_t gap = 0x200;
    const size_t size = 0x48 + gap + ALIGN8(wall.size()) + ALIGN8(fileWith('A', 0x100).size()) + 0x20;
    const Parsed before(ffsVolume({ padFile(gap), wall, fileWith('A', 0x100) }, size));
    const ItemChanges changes = keeping(larger(before, 'A', 0x180), before.file('W'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Passing);
    REQUIRE(built.result.error == ReplaceErrors::None);
    const Parsed after(built.image);
    CHECK(letters(after, after.model.parent(after.file('A'))) == "A_W.");
    const std::vector<BuildLogEntry> passed = linesOf(built, BuildResults::Passed);
    REQUIRE(passed.size() == 1);
    CHECK(str(passed[0].text).find("in front of one that stays") != std::string::npos);
    CHECK(judgeBuild(before.image(), after.image(), changes, built.log).canBeSaved());
}

TEST_CASE("Files don't pass those that firmware finds or starts by their order")
{
    const std::string same = "Step 1, files pass those that stay: lacks 18h bytes, 18h before\n";
    const size_t size = 0x11C;
    const std::string b = fileWith('B', 0x20);
    const Parsed drivers(
        volumeOf(typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x100), typedFile('W', EFI_FV_FILETYPE_DRIVER, 0x100), b));
    CHECK(whyNotPassed(drivers, keeping(larger(drivers, 'A', size), drivers.file('W')), true) == same);

    // The second one with the GUID stays, and firmware would find it first
    const Parsed twins(volumeOf(fileWith('A', 0x100), fileWith('A', 0x100), b));
    const UModelIndex second = twins.model.index(1, 0, twins.model.parent(twins.file('A')));
    CHECK(whyNotPassed(twins, keeping(larger(twins, 'A', size), second), true) == same);

    const Parsed core(
        volumeOf(fileWith('A', 0x100), fileWith('W', 0x100), typedFile('B', EFI_FV_FILETYPE_PEI_CORE, 0x20)));
    CHECK(whyNotPassed(core, keeping(larger(core, 'A', size), core.file('W')), false)
          == "Step 1, files pass those that stay: not in a volume with a SEC or PEI core\n");

    const Parsed free(volumeOf(fileWith('A', 0x100), b));
    CHECK(whyNotPassed(free, larger(free, 'A', 0x1000), false)
          == "Step 1, files pass those that stay: nothing stays there\n");

    // A driver of another type that takes the place of a file counts as what it is now
    const Parsed mixed(volumeOf(fileWith('A', 0x100), typedFile('W', EFI_FV_FILETYPE_DRIVER, 0x100), b));
    const ItemChanges driver = replacing(mixed.file('A'), typedFile('A', EFI_FV_FILETYPE_DRIVER, size), false);
    CHECK(whyNotPassed(mixed, keeping(driver, mixed.file('W')), true) == same);
    CHECK(builtUpTo(mixed, keeping(larger(mixed, 'A', size), mixed.file('W')), RoomSteps::Passing).result.error
          == ReplaceErrors::None);
}

TEST_CASE("An empty pad file that has to stay does so when files pass it")
{
    const std::string b = fileWith('B', 0x20);
    const Parsed kept(ffsVolume({ fileWith('A', 0x100), padFile(0x40), b }, 0x1000));
    const UModelIndex pad = kept.model.index(1, 0, kept.model.parent(kept.file('A')));
    const std::string fixedPad = ffsFile(0xFF, EFI_FV_FILETYPE_PAD, std::string(0x28, '\xFF'), FFS_ATTRIB_FIXED);
    const Parsed fixed(ffsVolume({ fileWith('A', 0x100), fixedPad, b }, 0x1000));
    const Parsed* const images[] = { &kept, &fixed };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const Parsed & image = *images[i];
        ItemChanges changes = larger(image, 'A', 0x200);
        if (i == 0)
            changes = keeping(changes, pad);
        const StepResult built = builtUpTo(image, changes, RoomSteps::Passing);
        REQUIRE(built.result.error == ReplaceErrors::None);
        CHECK(linesOf(built, BuildResults::Passed).size() >= 1);
        const Parsed after(built.image);
        CHECK(after.place('A') > image.model.base(image.model.index(1, 0, image.model.parent(image.file('A')))));
        CHECK(judgeBuild(image.image(), after.image(), changes, built.log).canBeSaved());
    }
}

TEST_CASE("The refusal says how many bytes are lacking on the side of a staying file that needs the fewest")
{
    const std::string files[] = { fileWith('A', 0x400), fileWith('W', 0x100) };
    const size_t used = 0x48 + ALIGN8(files[0].size()) + ALIGN8(files[1].size());
    const Parsed before(ffsVolume({ files[0], files[1] }, used + 0x6F0));
    const ItemChanges changes = keeping(larger(before, 'A', 0x6E0), before.file('W'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    CAPTURE(built.steps);
    REQUIRE(built.result.error == ReplaceErrors::NoRoom);
    CHECK(built.result.missing <= 0x20);
    CHECK(refusalText(before, changes, built).find(" lacks 2E0h ") == std::string::npos);
    const StepResult smaller = builtUpTo(
        before, keeping(larger(before, 'A', 0x6E0 - built.result.missing), before.file('W')), RoomSteps::Order);
    CHECK(smaller.result.error == ReplaceErrors::None);
}

TEST_CASE("The log tells a volume next to the one that has room now from one around it")
{
    const std::string b = fileWith('B', 0x20);
    const std::string d = fileWith('D', 0x20);
    const Parsed before(ffsVolume({ fileWith('A', 0x100), fileWith('W', 0x100), b }, 0x1000)
                        + ffsVolume({ fileWith('C', 0x100), fileWith('X', 0x100), d }, 0x1000));
    const ItemChanges changes =
        keeping(keeping(together(larger(before, 'A', 0x11C), larger(before, 'C', 0x140)), before.file('W')),
                before.file('X'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Passing);
    CAPTURE(built.steps);
    REQUIRE(built.result.error == ReplaceErrors::None);
    CHECK(built.steps.find("fits here, but another volume lacks ") != std::string::npos);
    CHECK(built.steps.find("around it") == std::string::npos);
}

TEST_CASE("A new file with the GUID of an old one can go into a volume whose files pass one that stays")
{
    // Without free space it goes where the largest pad file is, so in front of the old one
    const std::vector<std::string> files = { fileWith('A', 0x400), fileWith('W', 0x100), padFile(0x200),
                                             fileWith('X', 0x100) };
    size_t used = 0x48;
    for (size_t i = 0; i < files.size(); i++)
        used += ALIGN8(files[i].size());
    const Parsed before(ffsVolume(files, used));
    const UModelIndex volume = before.model.parent(before.file('A'));
    const std::string added[] = { fileWith('X', 0x240), typedFile('X', EFI_FV_FILETYPE_DRIVER, 0x240) };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const ItemChanges changes =
            keeping(together(larger(before, 'A', 0x40), inserting(volume, InsertPlaces::Into, added[i])),
                    before.file('W'));
        const StepResult built = builtUpTo(before, changes, RoomSteps::Passing);
        REQUIRE(built.result.error == ReplaceErrors::None);
        CHECK(linesOf(built, BuildResults::Passed).size() == 1);
        const Parsed after(built.image);
        const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
        for (size_t k = 0; k < outcome.refusals.size(); k++)
            CHECK(outcome.refusals[k].kind != RefusalKinds::OtherTree);
    }
}

TEST_CASE("Data behind the free space can be replaced in a volume whose files pass one that stays")
{
    std::string image = ffsVolume({ fileWith('A', 0x100), fileWith('W', 0x100) }, 0x1000);
    const std::string data(0x40, 'T');
    image.replace(image.size() - data.size(), data.size(), data);
    const Parsed before(image);
    const UModelIndex volume = before.model.parent(before.file('A'));
    const UModelIndex tail = before.model.index(before.model.rowCount(volume) - 1, 0, volume);
    REQUIRE(before.model.type(tail) == Types::Padding);
    const std::string other(before.model.fullSize(tail), 'U');
    const ItemChanges changes =
        keeping(together(larger(before, 'A', 0x200), replacing(tail, other, false)), before.file('W'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Passing);
    REQUIRE(built.result.error == ReplaceErrors::None);
    REQUIRE(linesOf(built, BuildResults::Passed).size() == 1);
    const Parsed after(built.image);
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
    for (size_t i = 0; i < outcome.refusals.size(); i++)
        CHECK(outcome.refusals[i].kind != RefusalKinds::OtherTree);
}

TEST_CASE("Nothing passes the end of the files")
{
    const std::string data = "TAILDATA";
    std::string image = volumeOf(fileWith('A', 0x100), fileWith('W', 0x100));
    image.replace(image.size() - data.size(), data.size(), data);
    const Parsed behind(image);
    const std::string steps = whyNotPassed(behind, keeping(larger(behind, 'A', 0x400), behind.file('W')), true);
    CHECK(steps.find("Step 1, files pass those that stay: lacks ") == 0);

    std::string last = fileWith('V', 0x20);
    last.replace(0, 16, std::string(EFI_FFS_VOLUME_TOP_FILE_GUID.constData(), 16));
    const std::string first = fileWith('A', 0x100);
    const std::string pad = padFile(0x40);
    const size_t size = 0x48 + ALIGN8(first.size()) + pad.size() + last.size();
    REQUIRE(last.size() % 8 == 4);
    const Parsed top(ffsVolume({ first, pad, last }, size + 4));
    whyNotPassed(top, larger(top, 'A', 0x200), false);
}

TEST_CASE("A new file stays next to the one it was inserted at, with all that have to stay between them")
{
    const std::string wall = fileWith('W', 0x100);
    const std::string a = fileWith('A', 0x20);
    const size_t gap = 0x200;
    const size_t size = 0x48 + gap + ALIGN8(wall.size()) + ALIGN8(a.size()) + 0x20;
    // The only room is in front of the wall, and the new file is to be behind it
    const Parsed before(ffsVolume({ padFile(gap), wall, a }, size));
    const std::string file = fileWith('N', 0x100);
    const UModelIndex w = before.file('W');
    whyNotPassed(before, keeping(inserting(w, InsertPlaces::Behind, file), w), true);
    // Behind another file it can be in front of the wall, together with that one
    const ItemChanges behind = keeping(inserting(before.file('A'), InsertPlaces::Behind, file), w);
    const StepResult built = builtUpTo(before, behind, RoomSteps::Passing);
    REQUIRE(built.result.error == ReplaceErrors::None);
    const Parsed after(built.image);
    CHECK(letters(after, after.model.parent(after.file('A'))) == "AN_W.");
    CHECK(judgeBuild(before.image(), after.image(), behind, built.log).canBeSaved());

    // The new file can pass alone, and the log has to say so
    const Parsed front(volumeOf(fileWith('A', 0x100), wall, fileWith('B', 0x20)));
    const ItemChanges alone = keeping(inserting(front.file('A'), InsertPlaces::Behind, file), front.file('W'));
    const StepResult passed = builtUpTo(front, alone, RoomSteps::Passing);
    REQUIRE(passed.result.error == ReplaceErrors::None);
    const Parsed afterAlone(passed.image);
    CHECK(letters(afterAlone, afterAlone.model.parent(afterAlone.file('A'))) == "AWNB.");
    const BuildOutcome outcome = judgeBuild(front.image(), afterAlone.image(), alone, passed.log);
    CHECK(outcome.canBeSaved());
    CHECK(outcome.questions.empty());
    CHECK(isNoted(outcome, "New file placed past "));
    // Nothing gets between a wall and the new file behind it
    whyNotPassed(front,
                 keeping(together(inserting(front.file('W'), InsertPlaces::Behind, fileWith('N', 0x20)),
                                  larger(front, 'A', 0x11C)),
                         front.file('W')),
                 true);
}

TEST_CASE("Code that runs in place is linked for its place behind the file that it passed")
{
    const UINT32 address = 0x820000;
    const Parsed before(roomyVolumeWithModules(address));
    const UModelIndex volume = before.model.parent(before.file('A'));
    REQUIRE(letters(before, volume) == "AMNC.");
    // Both modules have to go behind the file that is kept, as the first file takes their place
    const ItemChanges changes = keeping(larger(before, 'A', 0x180), before.file('C'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Passing);
    REQUIRE(built.result.error == ReplaceErrors::None);
    const Parsed after(built.image);
    CHECK(letters(after, after.model.parent(after.file('A'))) == "AM_CN.");
    CHECK(linesOf(built, BuildResults::Linked).size() == 2);
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
    CHECK(outcome.canBeSaved());
}

TEST_CASE("Room in a volume in packed data is followed by room in the volume around it")
{
    // What is kept in packed data keeps the packed file too, but not those behind it
    const std::string inner = withSmallBlocks(volumeOf(fileWith('A', 0x100), fileWith('W', 0x100)));
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner);
    const UByteArray stream = tianoCompress(toBytes(section), COMPRESSION_ALGORITHM_TIANO);
    const std::string file =
        ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, compressedSection(stream, (UINT32)section.size()));
    const std::string wall = fileWith('X', 0x20, FFS_ATTRIB_FIXED);
    const Parsed before(ffsVolume({ file, fileWith('Y', 0x600), wall }, 0x2000));
    const ItemChanges changes = keeping(replacing(before.raw('A'), noiseOf(0x500, 1), true), before.file('W'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Passing);
    CAPTURE(built.steps);
    CHECK(built.steps.find("Step 1, files pass those that stay: fits here, but the volume around it lacks ")
          != std::string::npos);
    REQUIRE(built.result.error == ReplaceErrors::None);
    const Parsed after(built.image);
    CHECK(letters(after, after.model.parent(after.file('A'))) == "_WA.");
    CHECK(letters(after, after.model.parent(after.file('P'))) == "P_XY.");
    CHECK(judgeBuild(before.image(), after.image(), changes, built.log).canBeSaved());
}

TEST_CASE("The refusal names the fewest bytes of all volumes that lacked room")
{
    // A needs 8 bytes more than there are in front of the file that stays. Behind that one there is room only when
    // the volume grows, and the one around it has none for that
    const std::string inner = withSmallBlocks(ffsVolume({ fileWith('A', 0x400), fileWith('W', 0x100) }, 0x600));
    const std::string file =
        ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner));
    const Parsed before(volumeAround(file, 0x20));
    const ItemChanges changes = keeping(larger(before, 'A', 0x408), before.file('W'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    CAPTURE(built.steps);
    CHECK(built.steps.find("Step 1, files pass those that stay: fits here, but the volume around it lacks ")
          != std::string::npos);
    REQUIRE(built.result.error == ReplaceErrors::NoRoom);
    CHECK(built.result.index == before.model.parent(before.file('A')));
    CHECK(built.result.missing == 8);
    // In another order, that volume had room
    CHECK_FALSE(built.result.hasOtherOrders);
    CHECK(refusalText(before, changes, built).find(" lacks 8h bytes\n") != std::string::npos);
}

static const UINT8 DRIVER = EFI_FV_FILETYPE_DRIVER;

// The lines about the second step alone
static std::string orderSteps(const StepResult & built)
{
    const std::string steps = built.steps.substr(0, built.steps.find("Step 3, "));
    const size_t start = steps.find("Step 2, ");
    return start == std::string::npos ? std::string() : steps.substr(start);
}

// Whether each file has the bytes it had, wherever it is
static bool haveSameBytes(const Parsed & before, const Parsed & after, const std::string & files)
{
    for (size_t i = 0; i < files.size(); i++) {
        if (before.model.full(before.file(files[i])) != after.model.full(after.file(files[i])))
            return false;
    }
    return true;
}

static std::string orderAround(const Parsed & parsed, const char letter)
{
    return letters(parsed, parsed.model.parent(parsed.file(letter)));
}

// A driver whose bytes no other one has
static std::string newDriver(const char letter)
{
    return noisyDriver(letter, noiseOf(0x1000, letter));
}

TEST_CASE("Drivers get another order when files that pass others don't make room, and that is a question")
{
    const Parsed before(volumeAround(packedVolume('P', pairedDrivers()), 0x200));
    const UModelIndex inner = before.model.parent(before.file('A'));
    REQUIRE(letters(before, inner) == "ABCD.");
    const ItemChanges changes = inserting(inner, InsertPlaces::Into, newDriver('N'));
    const StepResult today = builtUpTo(before, changes, RoomSteps::Passing);
    REQUIRE(today.result.error == ReplaceErrors::NoRoom);
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    REQUIRE(built.result.error == ReplaceErrors::None);
    CHECK(orderSteps(built)
          == str(usprintf("Step 2, another order of drivers (by likeness): fits, %Xh bytes were lacking\n",
                          today.result.missing)));
    const Parsed after(built.image);
    CHECK(orderAround(after, 'A') == "ACBDN.");
    CHECK(haveSameBytes(before, after, "ABCDW"));
    const std::vector<BuildLogEntry> reordered = linesOf(built, BuildResults::Reordered);
    REQUIRE(reordered.size() == 1);
    CHECK(reordered[0].index == inner);
    CHECK(str(reordered[0].text) == "Files in another order, by likeness: 1 of 5 changes places");
    CHECK(reordered[0].causes == std::vector<UModelIndex>(1, inner));

    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
    CHECK(outcome.canBeSaved());
    REQUIRE(outcome.questions.size() == 1);
    CHECK(outcome.questions[0].risk == RiskKinds::StartOrder);
    // The same changes give the same image again
    CHECK(builtUpTo(before, changes, RoomSteps::Order).image == built.image);
}

TEST_CASE("In another order a new file stays next to its neighbour, and files with one GUID keep their order")
{
    std::vector<std::string> files = pairedDrivers();
    files.push_back(typedFile('T', DRIVER, 0x20));
    files.push_back(typedFile('T', DRIVER, 0x40));
    const Parsed before(volumeAround(packedVolume('P', files), 0x200));
    const struct {
        char neighbour;
        UINT8 place;
        const char* order;
    } cases[] = {
        { 'B', InsertPlaces::Behind, "TTACBND." },
        { 'C', InsertPlaces::Before, "TTANCBD." },
        { 'T', InsertPlaces::Behind, "TNTACBD." },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ItemChanges changes = inserting(before.file(cases[i].neighbour), cases[i].place, newDriver('N'));
        const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
        REQUIRE(built.result.error == ReplaceErrors::None);
        const Parsed after(built.image);
        CHECK(orderAround(after, 'A') == cases[i].order);
        CHECK(after.dataSize('T') == 0x20); // The first of both
        CHECK(judgeBuild(before.image(), after.image(), changes, built.log).canBeSaved());
    }
}

// Drivers in a packed volume that ends with a volume top file, and the room in front of that
static std::string packedVolumeWithTop(const std::vector<std::string> & drivers)
{
    std::vector<std::string> files = drivers;
    const std::string last = ffsFileWithGuid(textOf(EFI_FFS_VOLUME_TOP_FILE_GUID), EFI_FV_FILETYPE_FREEFORM,
                                             ffsSection(EFI_SECTION_RAW, std::string(0x24, 'V')));
    size_t used = 0x48;
    for (size_t i = 0; i < files.size(); i++)
        used += ALIGN8(files[i].size());
    const size_t size = (used + 0x2000 + ALIGN8(last.size()) + 0xFFF) & ~(size_t)0xFFF;
    files.push_back(padFile(size - used - ALIGN8(last.size())));
    files.push_back(last);
    return packedVolume('P', files, size);
}

TEST_CASE("A new file in front of the last one of a volume stays there in another order")
{
    // The new driver has much in common with A, which would put it next to that one
    const Parsed before(volumeAround(packedVolumeWithTop(pairedDrivers()), 0x200));
    const UModelIndex inner = before.model.parent(before.file('A'));
    const UModelIndex top = before.model.index(before.model.rowCount(inner) - 1, 0, inner);
    const ItemChanges changes =
        inserting(top, InsertPlaces::Before, noisyDriver('N', noiseOf(0x1000, 1) + noiseOf(0x900, 'N')));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    CAPTURE(built.steps);
    REQUIRE(built.result.error == ReplaceErrors::None);
    REQUIRE(linesOf(built, BuildResults::Reordered).size() == 1);
    const Parsed after(built.image);
    const std::string order = orderAround(after, 'A');
    CAPTURE(order);
    CHECK(order.find('N') > order.find('B'));
    CHECK(order.find('N') > order.find('D'));
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
    CHECK(outcome.canBeSaved());
    REQUIRE(outcome.questions.size() == 1);
    CHECK(outcome.questions[0].risk == RiskKinds::StartOrder);
}

TEST_CASE("Another order of files that an a priori file lists is only noted")
{
    std::string list;
    for (char letter = 'A'; letter <= 'D'; letter++)
        list += std::string(16, letter);
    std::vector<std::string> files = pairedDrivers();
    files.push_back(ffsFileWithGuid(textOf(EFI_DXE_APRIORI_FILE_GUID), EFI_FV_FILETYPE_FREEFORM,
                                    ffsSection(EFI_SECTION_RAW, list)));
    const Parsed before(volumeAround(packedVolume('P', files), 0x200));
    const ItemChanges changes =
        inserting(before.model.parent(before.file('A')), InsertPlaces::Into, newDriver('N'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    REQUIRE(built.result.error == ReplaceErrors::None);
    const Parsed after(built.image);
    // The a priori file goes first
    CHECK(orderAround(after, 'A').substr(1) == "ACBDN.");
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
    CHECK(outcome.canBeSaved());
    CHECK(outcome.questions.empty());
    CHECK(isNoted(outcome, "Files got another order"));
}

// Four drivers like the usual ones, but with other letters and data
static std::vector<std::string> otherPairedDrivers()
{
    std::vector<std::string> files;
    for (char letter = 'E'; letter <= 'H'; letter++) {
        const UINT32 pair = (UINT32)(letter - 'E') % 2 + 11;
        files.push_back(noisyDriver(letter, noiseOf(0x1000, pair) + noiseOf(0x100, (UINT32)letter)));
    }
    return files;
}

static ItemChanges intoVolumeOf(const Parsed & image, const char letter, const std::string & file)
{
    return inserting(image.model.parent(image.file(letter)), InsertPlaces::Into, file);
}

static std::string bothFiles(std::string first, const std::string & second)
{
    first.resize(ALIGN8(first.size()), '\xFF');
    return first + second;
}

TEST_CASE("Of two packed volumes, the larger one gets another order first")
{
    // Both grow by about as much, and another order of either makes up for that
    const std::string files =
        bothFiles(packedVolume('Q', otherPairedDrivers(), 0x8000), packedVolume('P', pairedDrivers(), 0x10000));
    const Parsed before(volumeAround(files, 0xA00));
    const ItemChanges changes = together(intoVolumeOf(before, 'E', noisyDriver('M', noiseOf(0x800, 'M'))),
                                         intoVolumeOf(before, 'A', noisyDriver('N', noiseOf(0x800, 'N'))));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    CAPTURE(built.steps);
    REQUIRE(built.result.error == ReplaceErrors::None);
    const Parsed after(built.image);
    CHECK(orderAround(after, 'A') == "ACBDN.");
    CHECK(orderAround(after, 'E') == "EFGHM.");
    CHECK(linesOf(built, BuildResults::Reordered).size() == 1);
    CHECK(judgeBuild(before.image(), after.image(), changes, built.log).canBeSaved());
}

TEST_CASE("A volume that gains nothing from another order keeps its own when the next one does")
{
    // The first and the third one begin alike, but even side by side that is too far away for the packer
    std::vector<std::string> plain;
    for (char letter = 'I'; letter <= 'L'; letter++) {
        std::string data = noiseOf(0x400, (UINT32)(letter - 'I') % 2 + 21);
        data += noiseOf(0x2400 + (size_t)(letter - 'I') * 0x100, (UINT32)letter);
        plain.push_back(noisyDriver(letter, data));
    }
    const std::string files =
        bothFiles(packedVolume('P', pairedDrivers(), 0x8000), packedVolume('Q', plain, 0x10000));
    const Parsed before(volumeAround(files, 0x200));
    const ItemChanges changes = together(intoVolumeOf(before, 'I', noisyDriver('M', noiseOf(0x80, 'M'))),
                                         intoVolumeOf(before, 'A', newDriver('N')));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    CAPTURE(built.steps);
    REQUIRE(built.result.error == ReplaceErrors::None);
    const Parsed after(built.image);
    CHECK(orderAround(after, 'A') == "ACBDN.");
    CHECK(orderAround(after, 'I') == "IJKLM.");
    CHECK(linesOf(built, BuildResults::Reordered).size() == 1);
}

TEST_CASE("An order that a volume needs is kept when the one around it lacks room too")
{
    const std::string wall = typedFile('K', DRIVER, 0x20);
    const std::string first = packedVolume('P', pairedDrivers());
    const std::string second = packedVolume('Q', otherPairedDrivers(), 0x6000);
    const size_t used = ffsVolume({ first, padFile(0x200), wall, second }).size();
    const std::string middle =
        packedVolume('M', { first, padFile(0x200), wall, second }, (used + 0x2000) & ~(size_t)0xFFF);
    const Parsed before(volumeAround(middle, 0x1800));
    const ItemChanges changes =
        keeping(together(intoVolumeOf(before, 'A', newDriver('N')),
                         intoVolumeOf(before, 'E', noisyDriver('O', noiseOf(0x3400, 'O')))),
                before.file('K'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    CAPTURE(built.steps);
    REQUIRE(built.result.error == ReplaceErrors::None);
    const Parsed after(built.image);
    CHECK(orderAround(after, 'A') == "ACBDN.");
    CHECK(orderAround(after, 'E') == "EGFHO.");
    CHECK(built.steps.find("fits here, but the volume around it lacks ") != std::string::npos);
    CHECK(judgeBuild(before.image(), after.image(), changes, built.log).canBeSaved());
}

TEST_CASE("Files of one volume can pass one that stays, and its drivers get another order as well")
{
    std::vector<std::string> files;
    files.push_back(typedFile('R', EFI_FV_FILETYPE_RAW, 0x100));
    files.push_back(typedFile('W', EFI_FV_FILETYPE_RAW, 0x100));
    const std::vector<std::string> drivers = pairedDrivers();
    files.insert(files.end(), drivers.begin(), drivers.end());
    const std::string section =
        ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, withSmallBlocks(ffsVolume(files, 0x4900)));
    const UByteArray stream = tianoCompress(toBytes(section), COMPRESSION_ALGORITHM_EFI11);
    const std::string file =
        ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, compressedSection(stream, (UINT32)section.size()));
    const Parsed before(volumeAround(file, 0x418));
    const ItemChanges changes = keeping(replacing(before.raw('R'), noiseOf(0x1000, 99), true), before.file('W'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    CAPTURE(built.steps);
    REQUIRE(built.result.error == ReplaceErrors::None);
    CHECK(linesOf(built, BuildResults::Passed).size() >= 1);
    CHECK(linesOf(built, BuildResults::Reordered).size() == 1);
    const Parsed after(built.image);
    CHECK(judgeBuild(before.image(), after.image(), changes, built.log).canBeSaved());
}

// Drivers of two kinds of data in turns, each with 16 byte values of its own. A packer learns them anew each time
// the kind changes, however large its window is. Those of the second kind are larger
static std::vector<std::string> driversOfTwoKinds()
{
    std::vector<std::string> files;
    for (size_t i = 0; i < 24; i++) {
        std::string data = noiseOf(0x600 + i % 2 * 0x100, (UINT32)i + 1);
        for (size_t j = 0; j < data.size(); j++)
            data[j] = (char)(((UINT8)data[j] & 0xF) * 0x11 ^ i % 2 * 0x35);
        files.push_back(noisyDriver((char)('a' + i), data));
    }
    return files;
}

TEST_CASE("Orders are packed with the settings that were best, and with the old window")
{
    const std::string file = lzmaVolume(driversOfTwoKinds(), 0x4000, 0x10000);
    const std::string added = newDriver('N');
    const Parsed tight(volumeAround(file, 0x100));
    const StepResult today = builtUpTo(
        tight, inserting(tight.model.parent(tight.file('a')), InsertPlaces::Into, added), RoomSteps::Passing);
    REQUIRE(today.result.error == ReplaceErrors::NoRoom);

    // So much room that few bytes are lacking
    const Parsed before(volumeAround(file, 0x100 + (today.result.missing - 0x80) / 8 * 8));
    const UModelIndex section = before.model.index(0, 0, before.file('P'));
    const ItemChanges changes = inserting(before.model.parent(before.file('a')), InsertPlaces::Into, added);
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    CAPTURE(built.steps);
    REQUIRE(built.result.error == ReplaceErrors::None);
    CHECK(orderSteps(built).find("(by size): fits, ") != std::string::npos);
    size_t attempts = 0;
    for (size_t i = 0; i < built.log.size(); i++) {
        if (built.log[i].index == section && str(built.log[i].text).find("Packing with ") == 0)
            attempts++;
    }
    CHECK(attempts == 1);
    CHECK(linesOf(built, BuildResults::Widened).empty());
    const Parsed after(built.image);
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
    CHECK(outcome.canBeSaved());
    REQUIRE(outcome.questions.size() == 1);
    CHECK(outcome.questions[0].risk == RiskKinds::StartOrder);
    CHECK(builtUpTo(before, changes, RoomSteps::Window).image == built.image);

    // Where all orders lack some, the one that lacks the fewest gets all settings
    const ItemChanges larger = inserting(before.model.parent(before.file('a')), InsertPlaces::Into,
                                         noisyDriver('N', noiseOf(0x1C00, 'N')));
    const StepResult failed = builtUpTo(before, larger, RoomSteps::Order);
    CAPTURE(failed.steps);
    CHECK(failed.result.error == ReplaceErrors::NoRoom);
    CHECK(orderSteps(failed).find("(by size, with all settings): lacks ") != std::string::npos);
    CHECK(failed.result.missing < builtUpTo(before, larger, RoomSteps::Passing).result.missing);
    CHECK(linesOf(failed, BuildResults::Reordered).size() == 1);
}

static const char* const WINDOW_ALONE = "Step 3, a larger window and the old order of drivers";

// How many bytes a step lacked, by the line about it
static UINT32 lackingAfter(const StepResult & built, const std::string & step)
{
    const std::string words = step + ": lacks ";
    const size_t start = built.steps.find(words);
    REQUIRE(start != std::string::npos);
    return (UINT32)std::strtoul(built.steps.c_str() + start + words.size(), NULL, 16);
}

TEST_CASE("Drivers keep their order when a larger window alone makes room, so that only one question is left")
{
    // The first and the third one are alike, and near enough to each other only in another order. The last two are
    // so large that only a larger window reaches from one to the other
    std::vector<std::string> files;
    files.push_back(noisyDriver('A', noiseOf(0x1800, 1)));
    files.push_back(noisyDriver('B', noiseOf(0x3000, 2)));
    files.push_back(noisyDriver('C', noiseOf(0x1800, 1)));
    files.push_back(noisyDriver('D', noiseOf(0x5000, 3)));
    files.push_back(noisyDriver('E', noiseOf(0x5000, 3)));
    const Parsed before(volumeAround(lzmaVolume(files, 0x4000, 0x18000), 0x100));
    const ItemChanges changes = inserting(before.model.parent(before.file('A')), InsertPlaces::Into,
                                          noisyDriver('N', noiseOf(0x2000, 'N')));
    const StepResult reordered = builtUpTo(before, changes, RoomSteps::Order);
    REQUIRE(reordered.result.error == ReplaceErrors::NoRoom);
    REQUIRE(linesOf(reordered, BuildResults::Reordered).size() == 1);

    const StepResult built = builtUpTo(before, changes, RoomSteps::Window);
    CAPTURE(built.steps);
    REQUIRE(built.result.error == ReplaceErrors::None);
    CHECK(built.steps.find(std::string(WINDOW_ALONE) + ": fits, ") != std::string::npos);
    CHECK(linesOf(built, BuildResults::Reordered).empty());
    CHECK(linesOf(built, BuildResults::Widened).size() == 1);
    const Parsed after(built.image);
    CHECK(orderAround(after, 'A') == "ABCDEN.");
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
    CHECK(outcome.canBeSaved());
    REQUIRE(outcome.questions.size() == 1);
    CHECK(outcome.questions[0].risk == RiskKinds::LargerWindow);
}

TEST_CASE("Drivers in another order get a larger window as well when neither alone makes room")
{
    std::vector<std::string> files = driversOfTwoKinds();
    files.push_back(noisyDriver('X', noiseOf(0x5000, 3)));
    files.push_back(noisyDriver('Y', noiseOf(0x5000, 3)));
    const std::string file = lzmaVolume(files, 0x4000, 0x20000);
    const std::string added = noisyDriver('N', noiseOf(0x6000, 'N'));
    const Parsed tight(volumeAround(file, 0x100));
    const StepResult failed = builtUpTo(
        tight, inserting(tight.model.parent(tight.file('a')), InsertPlaces::Into, added), RoomSteps::Window);
    CAPTURE(failed.steps);
    REQUIRE(failed.result.error == ReplaceErrors::NoRoom);
    const UINT32 lacking = lackingAfter(failed, "Step 3, a larger window");
    CHECK(failed.result.missing == lacking);
    REQUIRE(lacking + 8 < lackingAfter(failed, WINDOW_ALONE));

    const Parsed before(volumeAround(file, 0x100 + ALIGN8(lacking)));
    const ItemChanges changes = inserting(before.model.parent(before.file('a')), InsertPlaces::Into, added);
    const StepResult built = builtUpTo(before, changes, RoomSteps::Window);
    CAPTURE(built.steps);
    REQUIRE(built.result.error == ReplaceErrors::None);
    CHECK(linesOf(built, BuildResults::Reordered).size() == 1);
    CHECK(linesOf(built, BuildResults::Widened).size() == 1);
    const Parsed after(built.image);
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, built.log);
    CHECK(outcome.canBeSaved());
    REQUIRE(outcome.questions.size() == 2);
    CHECK(outcome.questions[0].risk == RiskKinds::StartOrder);
    CHECK(outcome.questions[1].risk == RiskKinds::LargerWindow);
}

TEST_CASE("An order that gains nothing isn't kept, and the refusal tells of it")
{
    const Parsed before(volumeAround(packedVolume('P', pairedDrivers()), 0x200));
    const ItemChanges changes = inserting(before.model.parent(before.file('A')), InsertPlaces::Into,
                                          noisyDriver('N', noiseOf(0x8000, 'N')));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    REQUIRE(built.result.error == ReplaceErrors::NoRoom);
    CHECK(built.result.hasOtherOrders);
    const std::string steps = orderSteps(built);
    CHECK(steps.find("Step 2, another order of drivers (by likeness): lacks ") == 0);
    CHECK(steps.find("\nStep 2, another order of drivers (by size): lacks ") != std::string::npos);
    CHECK(steps.find("\nStep 2, another order of drivers (by type and size): lacks ") != std::string::npos);
    CHECK(steps.find("with all settings") == std::string::npos);
    // The first order was the best one, and the refusal has its number
    CHECK(steps.find(str(
              usprintf("Step 2, another order of drivers (by likeness): lacks %Xh bytes", built.result.missing)))
          == 0);
    const std::string lacks =
        str(usprintf(" lacks %Xh bytes, also with its files in another order\n", built.result.missing));
    CHECK(refusalText(before, changes, built).find(lacks) != std::string::npos);

    // Nothing in common, so that no order is better than the old one
    std::vector<std::string> plain(1, newDriver('A'));
    plain.push_back(newDriver('B'));
    const Parsed same(volumeAround(packedVolume('P', plain), 0x200));
    const ItemChanges large =
        inserting(same.model.parent(same.file('A')), InsertPlaces::Into, noisyDriver('N', noiseOf(0x4000, 'N')));
    const StepResult today = builtUpTo(same, large, RoomSteps::None);
    const StepResult failed = builtUpTo(same, large, RoomSteps::Order);
    CHECK(failed.result.error == ReplaceErrors::NoRoom);
    CHECK(failed.result.missing <= today.result.missing);
    CHECK(linesOf(failed, BuildResults::Reordered).size() <= 1);
}

TEST_CASE("Only volumes with drivers in packed data get another order")
{
    std::vector<std::string> files = pairedDrivers();
    files.push_back(typedFile('X', EFI_FV_FILETYPE_PEI_CORE, 0x20));
    const Parsed core(volumeAround(packedVolume('P', files), 0x200));
    std::vector<std::string> data;
    data.push_back(noisyFile('A', noiseOf(0x1000, 1)));
    data.push_back(noisyFile('B', noiseOf(0x1000, 2)));
    data.push_back(noisyFile('C', noiseOf(0x1000, 1)));
    const Parsed noDrivers(volumeAround(packedVolume('P', data), 0x200));
    const Parsed unpacked(ffsVolume(pairedDrivers()));
    const Parsed* const images[] = { &core, &noDrivers, &unpacked };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        const Parsed & before = *images[i];
        const ItemChanges changes =
            inserting(before.model.parent(before.file('A')), InsertPlaces::Into, newDriver('N'));
        const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
        CHECK(built.result.error == ReplaceErrors::NoRoom);
        CHECK(orderSteps(built).empty());
        CHECK_FALSE(built.result.hasOtherOrders);
    }
}

TEST_CASE("In another order, a file that has to stay does so")
{
    std::vector<std::string> files = pairedDrivers();
    files.insert(files.begin() + 1, typedFile('K', DRIVER, 0x20));
    const Parsed before(volumeAround(packedVolume('P', files), 0x200));
    const ItemChanges changes = keeping(
        inserting(before.model.parent(before.file('A')), InsertPlaces::Into, newDriver('N')), before.file('K'));
    const StepResult built = builtUpTo(before, changes, RoomSteps::Order);
    REQUIRE(built.result.error == ReplaceErrors::None);
    const Parsed after(built.image);
    CHECK(after.place('K') == before.place('K'));
    CHECK(haveSameBytes(before, after, "ABCDKW"));
    CHECK(linesOf(built, BuildResults::Reordered).size() == 1);
    CHECK(judgeBuild(before.image(), after.image(), changes, built.log).canBeSaved());
}

TEST_SUITE_END();

} // namespace
