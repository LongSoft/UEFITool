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
#include <string>
#include <vector>

#include "../../common/buildoutcome.h"
#include "../../common/compression/packing.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("room steps");

// Bytes that no packer makes shorter, others for each seed
static std::string noiseOf(const size_t size, const UINT32 seed)
{
    std::string noise;
    UINT32 state = seed;
    while (noise.size() < size) {
        state = state * 1103515245U + 12345U;
        noise += (char)(state >> 16 & 0xFF);
    }
    return noise;
}

static std::string noisyFile(const char letter, const std::string & noise)
{
    return ffsFile((UINT8)letter, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, noise));
}

// Data packed with a window of a size
static std::string packedWith(const std::string & data, const UINT32 window)
{
    std::string settings("\x5D\0\0\0\0", 5);
    put(settings, 1, window, 4);
    const UByteArray stream =
        packLike(toBytes(data), COMPRESSION_ALGORITHM_LZMA, toBytes(settings + std::string(0x20, '\0'))).bytes;
    REQUIRE_FALSE(stream.isEmpty());
    return textOf(stream);
}

static const size_t NOISE_SIZE = 0x10000;

// A volume with a packed one of more than 20000h bytes in it, whose files A and B have the same data. Behind it is
// so much room
static std::string volumeWithPacked(const UINT32 window, const size_t room)
{
    const std::string noise = noiseOf(NOISE_SIZE, 1);
    const std::string inner = ffsVolume({ noisyFile('A', noise), noisyFile('B', noise) }, 0x28000);
    const std::string stream = packedWith(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner), window);
    const std::string file = ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, lzmaSection(stream));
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

static std::string refusalText(const Parsed & before, const ItemChanges & changes, const StepResult & built)
{
    const BuildRefusal refusal = refusalOf(before.model, changes, built.result, built.log);
    return str(refusal.tried.text) + "\n" + str(refusal.inTheWay.text) + "\n" + str(refusal.waysOut);
}

TEST_CASE("Data that lacks room gets a larger window, and only then")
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
          == str(usprintf("Step 1, a larger window: fits, %Xh bytes were lacking\n", today.result.missing)));
    const std::vector<BuildLogEntry> widened = linesOf(built, BuildResults::Widened);
    REQUIRE(widened.size() == 1);
    CHECK(widened[0].index == section);
    CHECK(str(widened[0].text) == "Packed with a window of 16 MB instead of 16 KB");
    CHECK(built.log[0].index == volume);
    const Parsed after(built.image);
    CHECK(after.model.bodySize(after.model.index(0, 0, after.file('N'))) == NOISE_SIZE);
    CHECK(after.model.offset(after.file('W')) == before.model.offset(before.file('W')));
    CHECK(built.image.size() == (size_t)before.bytes.size());
    CHECK(judgeBuild(before.image(), after.image(), changes, built.log).canBeSaved());

    // With all the room it needs, the image is the one of today
    const Parsed roomy(volumeWithPacked(0x4000, 0x20000));
    const ItemChanges same =
        inserting(roomy.model.parent(roomy.file('A')), InsertPlaces::Into, noisyFile('N', noiseOf(NOISE_SIZE, 1)));
    const StepResult withSteps = builtUpTo(roomy, same, RoomSteps::Order);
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
          == str(usprintf("Step 1, a larger window: lacks %Xh bytes, %Xh before\n", built.result.missing,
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
        CHECK(built.steps == "Step 1, a larger window: nothing here gains from it\n");
        CHECK(built.log.size() == today.log.size() + 1);
        CHECK(built.result.missing == today.result.missing);
        CHECK(refusalText(*images[i], changes[i], built) == refusalText(*images[i], changes[i], today));
    }
}

TEST_CASE("What fails for another reason than room takes no steps")
{
    const Parsed before(volumeWithPacked(0x4000, 0x100));
    ItemChanges twice = replacing(before.raw('A'), "x", true);
    twice.replacements.push_back(twice.replacements[0]);
    const StepResult built = builtUpTo(before, twice, RoomSteps::Order);
    CHECK(built.result.error == ReplaceErrors::Overlapping);
    CHECK(built.steps.empty());
}

TEST_SUITE_END();

} // namespace
