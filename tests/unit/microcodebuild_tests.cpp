/* microcodebuild_tests.cpp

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
#include <utility>
#include <vector>

#include "../../common/ffsbuilder.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("microcode build");

static const UINT32 IMAGE_SIZE = 0x10000;
static const UINT32 UPDATE_HEADER_SIZE = 0x30;

static const std::string first = microcodeFor(0x906EA, 0x400);
static const std::string second = microcodeFor(0x906EB, 0x400);
static const std::string third = microcodeFor(0x906EC, 0x400);

// What became of an image with some of its updates replaced. They are given by their places
struct Rebuilt {
    Parsed before;
    ReplaceResult result;
    std::string image;
    std::vector<BuildLogEntry> log;

    Rebuilt(const std::string & bytes, const UINT32 place, const std::string & update, const UINT32 otherPlace = 0,
            const std::string & otherUpdate = std::string())
        : before(bytes)
    {
        ItemChanges changes = replacing(updateAt(place), update, false);
        if (!otherUpdate.empty()) {
            const ItemReplacement other = { updateAt(otherPlace), toBytes(otherUpdate), false };
            changes.replacements.push_back(other);
        }
        result = built(before, changes, image, &log);
    }

    UModelIndex updateAt(const UINT32 place) const
    {
        const UModelIndex update = before.model.findByBase(place);
        REQUIRE(before.model.type(update) == Types::IntelMicrocode);
        return update;
    }

    // The lines of the log with a text
    std::vector<BuildLogEntry> linesWith(const std::string & text) const
    {
        std::vector<BuildLogEntry> lines;
        for (size_t i = 0; i < log.size(); i++) {
            if (str(log[i].text).find(text) != std::string::npos)
                lines.push_back(log[i]);
        }
        return lines;
    }

    // The image has to be right, and like the one that would have been made with these updates
    void check(const std::string & wanted) const
    {
        REQUIRE(result.error == ReplaceErrors::None);
        REQUIRE(image.size() == before.model.full(before.model.index(0, 0)).size());
        const Parsed after(image);
        CHECK(after.messages == before.messages);
        CHECK(image == wanted);
    }

    // The same for an image with a copy of what changes, which the parser tells only while both are the same
    void checkBytes(const std::string & wanted) const
    {
        REQUIRE(result.error == ReplaceErrors::None);
        CHECK(image == wanted);
    }
};

static std::string imageOf(const std::vector<std::string> & parts, const UINT32 room,
                           const std::vector<UINT32> & entryOffsets, const bool hasTable = false)
{
    return microcodeImage(parts, room, hasTable, entryOffsets);
}

// The headers of the updates that the entries of a FIT lead to, read from the bytes alone. A top swap exchanges
// the two blocks below 4 GB
static std::vector<std::string> updatesOfFit(const std::string & image, const size_t fit,
                                             const size_t swappedSize = 0)
{
    std::vector<std::string> headers;
    const size_t count = (UINT8)image[fit + offsetof(INTEL_FIT_ENTRY, Size)];
    const UINT32 lowest = topAddress(image.size(), 0);
    for (size_t i = 1; i < count; i++) {
        const uint8_t* const entry = reinterpret_cast<const uint8_t*>(&image[fit + i * sizeof(INTEL_FIT_ENTRY)]);
        size_t place = littleEndianValue<UINT32>(entry) - lowest;
        if (place >= image.size() - swappedSize)
            place -= swappedSize;
        else if (place >= image.size() - 2 * swappedSize)
            place += swappedSize;
        headers.push_back(image.substr(place, UPDATE_HEADER_SIZE));
    }
    return headers;
}

static std::string headerOf(const std::string & update)
{
    return update.substr(0, UPDATE_HEADER_SIZE);
}

// The image with a checksum in its FIT that counts, right or wrong by a number
static std::string withFitChecksum(std::string image, const UINT8 wrongBy = 0)
{
    const size_t fit = image.find("_FIT_   ");
    const size_t size = (size_t)(UINT8)image[fit + offsetof(INTEL_FIT_ENTRY, Size)] * sizeof(INTEL_FIT_ENTRY);
    image[fit + offsetof(INTEL_FIT_ENTRY, Type)] = (char)INTEL_FIT_CHECKSUM_VALID_BIT;
    image[fit + offsetof(INTEL_FIT_ENTRY, Checksum)] = 0;
    image[fit + offsetof(INTEL_FIT_ENTRY, Checksum)] = (char)(wrongBy - sumOfBytes(image, fit, size));
    return image;
}

TEST_CASE("The updates behind a larger one move, and the FIT follows them")
{
    const std::string larger = microcodeFor(0x906EA, 0x800);
    for (int hasTable = 0; hasTable < 2; hasTable++) {
        CAPTURE(hasTable);
        const std::string image = imageOf({ first, second, third }, 0x800, { 0, 0x400, 0x800 }, hasTable != 0);
        const Rebuilt rebuilt(image, MICROCODE_FILE_BODY, larger);
        rebuilt.check(imageOf({ larger, second, third }, 0x400, { 0, 0x800, 0xC00 }, hasTable != 0));

        const std::vector<BuildLogEntry> moved = rebuilt.linesWith("Moved from ");
        REQUIRE(moved.size() == 2);
        CHECK(moved[0].index == rebuilt.updateAt(MICROCODE_FILE_BODY + 0x400));
        CHECK(str(moved[0].text) == "Moved from 418h to 818h");
        const std::vector<BuildLogEntry> addresses = rebuilt.linesWith("Address: ");
        REQUIRE(addresses.size() == 2);
        CHECK(addresses[0].index == fitEntry(rebuilt.before.model, 2));
        CHECK(addresses[0].result == BuildResults::Changed);
        CHECK(str(addresses[0].text) == "Address: 00000000FFFF1800h, was 00000000FFFF1400h");
        REQUIRE(addresses[0].causes.size() == 1);
        CHECK(addresses[0].causes[0] == rebuilt.updateAt(MICROCODE_FILE_BODY));
        REQUIRE(addresses[0].written.size() == 1);
        CHECK(addresses[0].written[0].first == rebuilt.before.model.base(addresses[0].index));
        CHECK(addresses[0].written[0].second == addresses[0].written[0].first + 8);
    }
}

TEST_CASE("The FIT stays as it is when no update moves")
{
    const std::string image = imageOf({ first, second, third }, 0x800, { 0, 0x400, 0x800 });
    const std::string smaller = microcodeFor(0x906EC, 0x800);
    const Rebuilt last(image, MICROCODE_FILE_BODY + 0x800, smaller);
    last.check(imageOf({ first, second, smaller }, 0x400, { 0, 0x400, 0x800 }));
    CHECK(last.linesWith("Address: ").empty());

    const std::string roomy = imageOf({ microcodeFor(0x906EA, 0x800), second }, 0x400, { 0, 0x800 });
    const Rebuilt shrunk(roomy, MICROCODE_FILE_BODY, first);
    shrunk.check(imageOf({ first, std::string(0x400, '\xFF'), second }, 0x400, { 0, 0x800 }));
    CHECK(shrunk.linesWith("Moved from ").empty());
}

TEST_CASE("Several updates are replaced in one build")
{
    const std::string image = imageOf({ first, second, third }, 0x800, { 0, 0x400, 0x800 });
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const std::string last = microcodeFor(0x906EC, 0x800);
    Rebuilt(image, MICROCODE_FILE_BODY, larger, MICROCODE_FILE_BODY + 0x800, last)
        .check(imageOf({ larger, second, last }, 0, { 0, 0x800, 0xC00 }));
    // The second one is smaller, and moves itself
    const std::string roomy = imageOf({ first, microcodeFor(0x906EB, 0x800), third }, 0x800, { 0, 0x400, 0xC00 });
    Rebuilt(roomy, MICROCODE_FILE_BODY, larger, MICROCODE_FILE_BODY + 0x400, second)
        .check(imageOf({ larger, second, third }, 0x800, { 0, 0x800, 0xC00 }));
}

TEST_CASE("The file with the updates grows when it has too little room")
{
    const std::string image = imageOf({ first, second }, 0x400, { 0, 0x400 });
    const std::string larger = microcodeFor(0x906EA, 0xC00);
    const Rebuilt rebuilt(image, MICROCODE_FILE_BODY, larger);
    const std::vector<std::string> behind = { padFile(0x400), fileWith('M', 0x100) };
    rebuilt.check(microcodeImageWith({ larger, second }, 0, false, { 0, 0xC00 }, behind));
    CHECK(rebuilt.linesWith("Body grown from C00h to 1000h").size() == 1);

    // AMI's table stays at the end of it
    const std::string withTable = imageOf({ first, second }, 0x400, { 0, 0x400 }, true);
    Rebuilt(withTable, MICROCODE_FILE_BODY, larger)
        .check(microcodeImageWith({ larger, second }, 0, true, { 0, 0xC00 }, behind));

    // The FIT behind it stays, and so nothing more is there to take
    const Rebuilt tooLarge(image, MICROCODE_FILE_BODY, microcodeFor(0x906EA, 0x1400));
    CHECK(tooLarge.result.error == ReplaceErrors::NoRoom);
    CHECK(tooLarge.result.missing == 0x400);
    CHECK(tooLarge.result.blockedBy == tooLarge.before.file('F'));
}

// The files behind one with updates: a module that runs in place, and room behind it
static std::vector<std::string> moduleBehind(const UINT32 updatesSize, const UINT8 type, const size_t room)
{
    const UINT32 file = MICROCODE_FILE_BODY + updatesSize;
    const UINT32 headers = (UINT32)(sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER));
    std::vector<std::string> files;
    files.push_back(ffsFile('M', type, teLinkedFor(topAddress(IMAGE_SIZE, file + headers))));
    files.push_back(padFile(room));
    return files;
}

TEST_CASE("Code that runs in place behind a file with updates is linked anew when that grows")
{
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const std::string image = microcodeImageWith({ first, second }, 0, false, { 0, 0x400 },
                                                 moduleBehind(0x800, EFI_FV_FILETYPE_PEIM, 0x800));
    const Rebuilt rebuilt(image, MICROCODE_FILE_BODY, larger);
    rebuilt.check(microcodeImageWith({ larger, second }, 0, false, { 0, 0x800 },
                                     moduleBehind(0xC00, EFI_FV_FILETYPE_PEIM, 0x400)));
    CHECK(rebuilt.linesWith("Linked for an address 400h further up").size() == 1);

    const std::string core = microcodeImageWith({ first, second }, 0, false, { 0, 0x400 },
                                                moduleBehind(0x800, EFI_FV_FILETYPE_PEI_CORE, 0x800));
    const Rebuilt refused(core, MICROCODE_FILE_BODY, larger);
    CHECK(refused.result.error == ReplaceErrors::NoRoom);
    CHECK(refused.result.missing == 0x400);
    CHECK(refused.result.blockedBy == refused.before.file('M'));
    CHECK(refused.image.empty());
}

// A volume of 8000h bytes with nothing but a file with updates, whose body lies at 60h, in front of one with a FIT
static std::string volumeAndFit(const std::string & updates, const std::vector<UINT32> & entryOffsets)
{
    const UINT32 volumeSize = 0x8000;
    std::vector<std::pair<UINT64, UINT8>> entries;
    for (size_t i = 0; i < entryOffsets.size(); i++)
        entries.push_back(std::make_pair((UINT64)topAddress(volumeSize + IMAGE_SIZE, 0x60 + entryOffsets[i]),
                                         (UINT8)INTEL_FIT_TYPE_MICROCODE));
    return ffsVolume(std::vector<std::string>(1, ffsFile('U', EFI_FV_FILETYPE_RAW, updates)), volumeSize)
        + topVolume(std::vector<std::string>(1, ffsFile('F', EFI_FV_FILETYPE_RAW, fitTable(entries))),
                    topAddress(IMAGE_SIZE, 0x60));
}

TEST_CASE("A file with updates grows into the free space, but not over a place that a FIT entry leads to")
{
    const std::string larger = microcodeFor(0x906EA, 0x1000);
    Rebuilt(volumeAndFit(first + second, { 0, 0x400 }), 0x60, larger)
        .check(volumeAndFit(larger + second, { 0, 0x1000 }));
    Rebuilt(volumeAndFit(first + second, { 0, 0x400, 0x1400 }), 0x60, larger)
        .check(volumeAndFit(larger + second, { 0, 0x1000, 0x1400 }));

    const Rebuilt refused(volumeAndFit(first + second, { 0, 0x400, 0x1000 }), 0x60, larger);
    CHECK(refused.result.error == ReplaceErrors::NoRoom);
    CHECK(refused.result.missing == 0x400);
    CHECK(refused.result.blockedBy == fitEntry(refused.before.model, 3));
}

// The updates given, and behind them an empty pad file up to 2000h. An entry of the FIT leads to 1000h in it
static std::string imageWithSlotInPadFile(const std::string & firstUpdate, const UINT32 secondPlace)
{
    const UINT32 updatesSize = (UINT32)firstUpdate.size() + 0x400;
    return microcodeImageWith({ firstUpdate, second }, 0, false, { 0, secondPlace, 0x1000 },
                              { padFile(0x2000 - updatesSize) });
}

TEST_CASE("The file with the updates grows into a pad file up to a place that a FIT entry leads to")
{
    const Rebuilt grown(imageWithSlotInPadFile(first, 0x400), MICROCODE_FILE_BODY, microcodeFor(0x906EA, 0x800));
    grown.check(imageWithSlotInPadFile(microcodeFor(0x906EA, 0x800), 0x800));
    CHECK(grown.linesWith("Gives 400h bytes of room in front of what something points at").size() == 1);

    // The header of the pad file needs a place in front of the slot too
    const Rebuilt refused(imageWithSlotInPadFile(first, 0x400), MICROCODE_FILE_BODY, microcodeFor(0x906EA, 0xC00));
    CHECK(refused.result.error == ReplaceErrors::NoRoom);
    CHECK(refused.result.missing == 0x18);
    CHECK(refused.before.model.subtype(refused.result.blockedBy) == EFI_FV_FILETYPE_PAD);

    // The size named is the most that fits in the larger file, and nothing says what the volume has room for
    const Rebuilt atSlot(imageWithSlotInPadFile(first, 0x400), MICROCODE_FILE_BODY, microcodeFor(0x906EA, 0x1800));
    CHECK(atSlot.result.error == ReplaceErrors::NoRoom);
    CHECK(atSlot.before.model.type(atSlot.result.blockedBy) == Types::IntelFitEntry);
    CHECK(atSlot.result.largest == 0xC00);
}

TEST_CASE("The log says how many empty bytes in front of unknown data an update takes")
{
    const std::string data(0x200, '\xAA');
    const std::string image = imageOf({ first, second, std::string(0x800, '\xFF') + data }, 0x200, { 0, 0x400 });
    const std::string line = "of the 800h empty bytes in front of its data";
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const Rebuilt rebuilt(image, MICROCODE_FILE_BODY, larger);
    rebuilt.check(imageOf({ larger, second, std::string(0x400, '\xFF') + data }, 0x200, { 0, 0x800 }));
    REQUIRE(rebuilt.linesWith(line).size() == 1);
    CHECK(str(rebuilt.linesWith(line)[0].text) == "Gives 400h " + line);
    CHECK(rebuilt.before.model.type(rebuilt.linesWith(line)[0].index) == Types::Padding);

    CHECK(Rebuilt(image, MICROCODE_FILE_BODY, microcodeFor(0x906EC, 0x400)).linesWith(line).empty());
    CHECK(Rebuilt(imageOf({ microcodeFor(0x906EA, 0x800), second, std::string(0x800, '\xFF') + data }, 0x200,
                          { 0, 0x800 }),
                  MICROCODE_FILE_BODY, first)
              .linesWith(line)
              .empty());
}

TEST_CASE("An update that nothing leads to is in the way of a larger one")
{
    const std::string image = imageOf({ first, second, third }, 0x800, { 0, 0x400 });
    const Rebuilt refused(image, MICROCODE_FILE_BODY, microcodeFor(0x906EA, 0x800));
    CHECK(refused.result.error == ReplaceErrors::HasToStay);
    CHECK(refused.result.index == refused.updateAt(MICROCODE_FILE_BODY + 0x800));
    CHECK(refused.result.missing == 0x400);
    CHECK(refused.image.empty());

    const std::string larger = microcodeFor(0x906EC, 0x800);
    Rebuilt(image, MICROCODE_FILE_BODY + 0x800, larger)
        .check(imageOf({ first, second, larger }, 0x400, { 0, 0x400 }));
}

TEST_CASE("The checksum of a FIT follows its entries, and a wrong one becomes right with them")
{
    const std::string image = imageOf({ first, second }, 0x800, { 0, 0x400 });
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const std::string wanted = imageOf({ larger, second }, 0x400, { 0, 0x800 });
    Rebuilt(withFitChecksum(image), MICROCODE_FILE_BODY, larger).check(withFitChecksum(wanted));

    const Rebuilt corrected(withFitChecksum(image, 0x80), MICROCODE_FILE_BODY, larger);
    REQUIRE(corrected.result.error == ReplaceErrors::None);
    CHECK(corrected.image == withFitChecksum(wanted));
    CHECK(Parsed(corrected.image).messages.size() == corrected.before.messages.size() - 1);

    // Without an entry that changes, it stays as wrong as it was
    const std::string other = microcodeFor(0x906ED, 0x400);
    Rebuilt(withFitChecksum(image, 0x80), MICROCODE_FILE_BODY, other)
        .check(withFitChecksum(imageOf({ other, second }, 0x800, { 0, 0x400 }), 0x80));
}

TEST_CASE("The checksum over the data of a file with a FIT follows the entries")
{
    std::string image = imageOf({ first, second }, 0x800, { 0, 0x400 });
    const size_t file = image.find("_FIT_   ") - sizeof(EFI_FFS_FILE_HEADER);
    const size_t body = 3 * sizeof(INTEL_FIT_ENTRY);
    const std::string checked = ffsFile(
        'F', EFI_FV_FILETYPE_RAW, image.substr(file + sizeof(EFI_FFS_FILE_HEADER), body), FFS_ATTRIB_CHECKSUM);
    image.replace(file, checked.size(), checked);
    const size_t place = file + offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.File);
    image[place] = (char)(0 - sumOfBytes(image, file + sizeof(EFI_FFS_FILE_HEADER), body));
    const Rebuilt rebuilt(image, MICROCODE_FILE_BODY, microcodeFor(0x906EA, 0x800));
    REQUIRE(rebuilt.result.error == ReplaceErrors::None);
    CHECK(Parsed(rebuilt.image).messages == rebuilt.before.messages);
    CHECK(rebuilt.image[place] != image[place]);
    CHECK((UINT8)(rebuilt.image[place] + sumOfBytes(rebuilt.image, file + sizeof(EFI_FFS_FILE_HEADER), body))
          == 0);
}

// Two boot blocks with two updates and a FIT each, with entries for the updates of the topmost block, as each
// block is there when the processor reads its FIT
static std::string twoBootBlocks(const std::string & updatesOfSecond, const std::vector<UINT32> & secondOffsets,
                                 const std::string & updatesOfTop, const std::vector<UINT32> & topOffsets)
{
    return microcodeImage(std::vector<std::string>(1, updatesOfSecond), 0x800, false, secondOffsets)
        + microcodeImage(std::vector<std::string>(1, updatesOfTop), 0x800, false, topOffsets);
}

TEST_CASE("Each of two FITs follows the updates that it leads to when the processor reads it")
{
    const std::string image = twoBootBlocks(first + second, { 0, 0x400 }, first + second, { 0, 0x400 });
    const std::string larger = microcodeFor(0x906ED, 0x800);
    const size_t secondFit = image.find("_FIT_   ");
    const size_t topFit = image.find("_FIT_   ", secondFit + 1);
    const std::vector<std::string> changedHeaders = { headerOf(larger), headerOf(second) };
    const std::vector<std::string> oldHeaders = { headerOf(first), headerOf(second) };
    REQUIRE(updatesOfFit(image, secondFit, IMAGE_SIZE) == oldHeaders);

    const Rebuilt inSecond(image, MICROCODE_FILE_BODY, larger);
    REQUIRE(inSecond.result.error == ReplaceErrors::None);
    CHECK(updatesOfFit(inSecond.image, secondFit, IMAGE_SIZE) == changedHeaders);
    CHECK(updatesOfFit(inSecond.image, topFit) == oldHeaders);
    CHECK(inSecond.image.substr(IMAGE_SIZE) == image.substr(IMAGE_SIZE));

    const Rebuilt inTop(image, IMAGE_SIZE + MICROCODE_FILE_BODY, larger);
    REQUIRE(inTop.result.error == ReplaceErrors::None);
    CHECK(updatesOfFit(inTop.image, secondFit, IMAGE_SIZE) == oldHeaders);
    CHECK(updatesOfFit(inTop.image, topFit) == changedHeaders);
    CHECK(inTop.image.substr(0, IMAGE_SIZE) == image.substr(0, IMAGE_SIZE));
}

TEST_CASE("A copy of the FIT that nothing points to follows the updates too")
{
    std::string image = imageOf({ first, second }, 0x800, { 0, 0x400 });
    const size_t fit = image.find("_FIT_   ");
    const size_t copy = image.find(std::string(0x400, '\xFF'), fit) + 0x100;
    image.replace(copy, 3 * sizeof(INTEL_FIT_ENTRY), image.substr(fit, 3 * sizeof(INTEL_FIT_ENTRY)));
    // The copy lies in a pad file, which isn't empty any more
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const Rebuilt rebuilt(image, MICROCODE_FILE_BODY, larger);
    REQUIRE(rebuilt.result.error == ReplaceErrors::None);
    const std::vector<std::string> wanted = { headerOf(larger), headerOf(second) };
    CHECK(updatesOfFit(rebuilt.image, fit) == wanted);
    CHECK(updatesOfFit(rebuilt.image, copy) == wanted);
}

TEST_CASE("The FIT in a copy of the whole BIOS belongs to the updates of the copy")
{
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const std::string bios = imageOf({ first, second, third }, 0x800, { 0, 0x400, 0x800 });
    const std::string changed = imageOf({ larger, second, third }, 0x400, { 0, 0x800, 0xC00 });
    const std::string between(2 * IMAGE_SIZE, '\xFF');
    const std::string image = bios + between + bios;
    const UINT32 inCopy = MICROCODE_FILE_BODY;
    const UINT32 inMain = 3 * IMAGE_SIZE + MICROCODE_FILE_BODY;
    Rebuilt(image, inMain, larger).checkBytes(bios + between + changed);
    Rebuilt(image, inCopy, larger).checkBytes(changed + between + bios);
    Rebuilt(image, inMain, larger, inCopy, larger).check(changed + between + changed);
}

TEST_CASE("The FIT in a copy of the whole BIOS leads to the empty places of the copy too")
{
    const std::string bios = imageOf({ first, second }, 0x1000, { 0, 0x400, 0x1000 });
    const std::string image = bios + std::string(2 * IMAGE_SIZE, '\xFF') + bios;
    const std::string larger = microcodeFor(0x906EA, 0xC00);
    const std::string changed = imageOf({ larger, second }, 0x800, { 0, 0xC00, 0x1000 });
    const std::string tooLarge = microcodeFor(0x906EA, 0x1000); // The other update would be at the empty place
    for (UINT32 start = 0; start <= 3 * IMAGE_SIZE; start += 3 * IMAGE_SIZE) {
        CAPTURE(start);
        std::string wanted = image;
        Rebuilt(image, start + MICROCODE_FILE_BODY, larger)
            .checkBytes(wanted.replace(start, bios.size(), changed));
        const Rebuilt refused(image, start + MICROCODE_FILE_BODY, tooLarge);
        CHECK(refused.result.error == ReplaceErrors::NoRoom);
        CHECK(refused.before.model.type(refused.result.blockedBy) == Types::IntelFitEntry);
    }
}

TEST_CASE("The FITs in a copy of two boot blocks belong to the updates of the copy")
{
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const std::string blocks = twoBootBlocks(first + second, { 0, 0x400 }, first + second, { 0, 0x400 });
    const std::string changedSecond = Rebuilt(blocks, MICROCODE_FILE_BODY, larger).image;
    const std::string changedTop = Rebuilt(blocks, IMAGE_SIZE + MICROCODE_FILE_BODY, larger).image;
    REQUIRE(changedSecond.size() == blocks.size());
    REQUIRE(changedTop.size() == blocks.size());
    const std::string between(4 * IMAGE_SIZE, '\xFF');
    const std::string image = blocks + between + blocks;
    const UINT32 main = 6 * IMAGE_SIZE;
    Rebuilt(image, main + MICROCODE_FILE_BODY, larger).checkBytes(blocks + between + changedSecond);
    Rebuilt(image, main + IMAGE_SIZE + MICROCODE_FILE_BODY, larger).checkBytes(blocks + between + changedTop);
    Rebuilt(image, MICROCODE_FILE_BODY, larger).checkBytes(changedSecond + between + blocks);
    Rebuilt(image, IMAGE_SIZE + MICROCODE_FILE_BODY, larger).checkBytes(changedTop + between + blocks);
}

TEST_CASE("Both FITs of a copy lead to its updates, also where these lie in front of the boot blocks")
{
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const std::string room(0x1000, '\xFF');
    const std::string filler(IMAGE_SIZE - room.size() - 0x800, 'x');
    const std::vector<std::pair<UINT64, UINT8>> entries = {
        { topAddress(3 * IMAGE_SIZE, 0), (UINT8)INTEL_FIT_TYPE_MICROCODE },
        { topAddress(3 * IMAGE_SIZE, 0x400), (UINT8)INTEL_FIT_TYPE_MICROCODE }
    };
    const std::vector<std::string> files(1, ffsFile('F', EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const UINT32 fitPlace = (UINT32)topVolume(files, 0, IMAGE_SIZE).find("_FIT_   ");
    const std::string block = topVolume(files, topAddress(IMAGE_SIZE, fitPlace), IMAGE_SIZE);
    const std::string bios = first + second + room + filler + block + block;
    const std::string changed = Rebuilt(bios, 0, larger).image;
    REQUIRE(changed.size() == bios.size());
    const std::string between(3 * IMAGE_SIZE, '\xFF');
    const std::string image = bios + between + bios;
    Rebuilt(image, 6 * IMAGE_SIZE, larger).checkBytes(bios + between + changed);
    Rebuilt(image, 0, larger).checkBytes(changed + between + bios);
}

TEST_CASE("An entry in a copy of the boot block that leads out of the copy follows the update there")
{
    // The updates lie in front of what was copied
    const std::string bios = imageOf({ first, second }, 0x800, { 0, 0x400 });
    const size_t copied = MICROCODE_FILE_BODY + 0x1000;
    const std::string copy = bios.substr(copied);
    const std::string image = std::string(copied, '\xFF') + copy + std::string(2 * IMAGE_SIZE, '\xFF') + bios;
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const Rebuilt rebuilt(image, 3 * IMAGE_SIZE + MICROCODE_FILE_BODY, larger);
    REQUIRE(rebuilt.result.error == ReplaceErrors::None);
    const std::vector<std::string> wanted = { headerOf(larger), headerOf(second) };
    const size_t fit = image.find("_FIT_   ");
    CHECK(updatesOfFit(rebuilt.image, fit) == wanted);
    CHECK(updatesOfFit(rebuilt.image, fit + 3 * IMAGE_SIZE) == wanted);
}

TEST_CASE("Updates directly in the image move up to the next item, and the image doesn't grow")
{
    const UINT32 size = 2 * IMAGE_SIZE;
    const std::vector<std::pair<UINT64, UINT8>> entries = {
        { topAddress(size, 0), (UINT8)INTEL_FIT_TYPE_MICROCODE },
        { topAddress(size, 0x400), (UINT8)INTEL_FIT_TYPE_MICROCODE }
    };
    std::string image = first + second + std::string(0x800, '\xFF') + fitTable(entries);
    image += std::string(IMAGE_SIZE - image.size(), '\xFF');
    image += topVolume(std::vector<std::string>(), topAddress(size, 0x1000));
    const std::string larger = microcodeFor(0x906EA, 0xC00);
    const Rebuilt rebuilt(image, 0, larger);
    REQUIRE(rebuilt.result.error == ReplaceErrors::None);
    CHECK(rebuilt.image.size() == image.size());
    CHECK(Parsed(rebuilt.image).messages == rebuilt.before.messages);
    CHECK(updatesOfFit(rebuilt.image, 0x1000) == std::vector<std::string>({ headerOf(larger), headerOf(second) }));

    const Rebuilt tooLarge(image, 0, microcodeFor(0x906EA, 0x1000));
    CHECK(tooLarge.result.error == ReplaceErrors::NoRoom);
    CHECK(tooLarge.result.index == tooLarge.before.model.index(0, 0));
    CHECK(tooLarge.result.missing == 0x400);
    CHECK(tooLarge.before.model.type(tooLarge.result.blockedBy) == Types::IntelFit);
}

// Two updates with 400h bytes of room behind them, up to a second boot block with a FIT pointer of its own. That
// block begins with empty bytes, and the one below 4 GB follows it
static const UINT32 UPDATES_IN_FRONT = IMAGE_SIZE - 0xC00;

static std::string imageWithSecondBlock(const std::string & updates, const UINT32 secondPlace,
                                        const bool hasPointer)
{
    const UINT32 size = 3 * IMAGE_SIZE;
    const std::vector<std::pair<UINT64, UINT8>> entries = {
        { topAddress(size, UPDATES_IN_FRONT), (UINT8)INTEL_FIT_TYPE_MICROCODE },
        { topAddress(size, UPDATES_IN_FRONT + secondPlace), (UINT8)INTEL_FIT_TYPE_MICROCODE }
    };
    std::string image = std::string(UPDATES_IN_FRONT, '\xFF') + updates;
    image += std::string(IMAGE_SIZE + 0x1000 - image.size(), '\xFF') + fitTable(entries);
    image += std::string(2 * IMAGE_SIZE - image.size(), '\xFF');
    if (hasPointer)
        put(image, image.size() - INTEL_FIT_POINTER_OFFSET, topAddress(size, IMAGE_SIZE + 0x1000), 4);
    const std::vector<std::string> files(1, ffsFile('F', EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const UINT32 fitPlace = (UINT32)topVolume(files, 0, IMAGE_SIZE).find("_FIT_   ");
    return image + topVolume(files, topAddress(IMAGE_SIZE, fitPlace), IMAGE_SIZE);
}

TEST_CASE("Updates don't get into a block that a top swap exchanges")
{
    const std::string image = imageWithSecondBlock(first + second, 0x400, true);
    const std::string larger = microcodeFor(0x906EA, 0x800);
    Rebuilt(image, UPDATES_IN_FRONT, larger).check(imageWithSecondBlock(larger + second, 0x800, true));

    // The one behind it would move into the block, or a larger one would lie across its start
    const Rebuilt moved(image, UPDATES_IN_FRONT, microcodeFor(0x906EA, 0xC00));
    CHECK(moved.result.error == ReplaceErrors::OtherBootBlock);
    CHECK(moved.result.index == moved.before.model.index(0, 0));
    CHECK(moved.result.missing == 0x400);
    CHECK(moved.result.largest == 0x800);
    const Rebuilt across(image, UPDATES_IN_FRONT + 0x400, microcodeFor(0x906EB, 0xC00));
    CHECK(across.result.error == ReplaceErrors::OtherBootBlock);
    CHECK(across.result.missing == 0x400);
    CHECK(across.result.largest == 0x800);

    // Without a second pointer the processor never reads that block's FIT
    const std::string single = imageWithSecondBlock(first + second, 0x400, false);
    CHECK(Rebuilt(single, UPDATES_IN_FRONT, microcodeFor(0x906EA, 0xC00)).result.error == ReplaceErrors::None);
    // An update that lies across the start of the block already can go on doing so
    const std::string old = imageWithSecondBlock(first + microcodeFor(0x906EB, 0xC00), 0x400, true);
    CHECK(Rebuilt(old, UPDATES_IN_FRONT + 0x400, microcodeFor(0x906EB, 0x1000)).result.error
          == ReplaceErrors::None);
}

TEST_CASE("An update doesn't move when the file with its FIT entry gets other data in the same build")
{
    const Parsed before(imageOf({ first, second }, 0x800, { 0, 0x400 }));
    const UModelIndex file = before.file('F');
    ItemChanges changes =
        replacing(before.model.findByBase(MICROCODE_FILE_BODY), microcodeFor(0x906EA, 0x800), false);
    const ItemReplacement other = { file, before.model.full(file), false };
    changes.replacements.push_back(other);
    std::string image;
    const ReplaceResult result = built(before, changes, image);
    CHECK(result.error == ReplaceErrors::HasToStay);
    CHECK(result.index == before.model.findByBase(MICROCODE_FILE_BODY + 0x400));
    CHECK(result.blockedBy == fitEntry(before.model, 2));
    CHECK(image.empty());
}

TEST_CASE("Updates in items that can't move them keep their size")
{
    const struct {
        UINT8 holder;
        UINT8 subtype;
        UINT8 update;
        bool isCompressed;
        UINT32 size;
        UINT8 error;
    } cases[] = {
        { Types::File, EFI_FV_FILETYPE_RAW, Types::IntelMicrocode, false, 0x800, ReplaceErrors::None },
        // The header of a coreboot file isn't one that the builder can correct
        { Types::CbfsFile, 0, Types::IntelMicrocode, false, 0x800, ReplaceErrors::OtherSize },
        // What follows in an executable would be at other addresses
        { Types::Section, EFI_SECTION_PE32, Types::AmdMicrocode, false, 0x800, ReplaceErrors::OtherSize },
        { Types::Section, EFI_SECTION_PE32, Types::AmdMicrocode, false, 0x200, ReplaceErrors::OtherSize },
        { Types::Section, EFI_SECTION_PE32, Types::AmdMicrocode, false, 0x400, ReplaceErrors::None },
        { Types::File, EFI_FV_FILETYPE_RAW, Types::AmdMicrocode, false, 0x800, ReplaceErrors::OtherSize },
        // Nothing tells how firmware finds the updates behind it
        { Types::File, EFI_FV_FILETYPE_RAW, Types::IntelMicrocode, true, 0x800, ReplaceErrors::OtherSize },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        Parsed before(imageOf({ first, second }, 0x800, { 0, 0x400 }));
        const UModelIndex update = before.model.findByBase(MICROCODE_FILE_BODY);
        const UModelIndex holder = before.model.parent(update);
        before.model.setType(update, cases[i].update);
        before.model.setType(holder, cases[i].holder);
        before.model.setSubtype(holder, cases[i].subtype);
        before.model.setCompressed(holder, cases[i].isCompressed);
        std::string image;
        const std::string other = microcodeFor(0x906EA, 0x800).substr(0, cases[i].size);
        const ReplaceResult result = built(before, replacing(update, other, false), image);
        CHECK(result.error == cases[i].error);
        if (cases[i].error != ReplaceErrors::None)
            CHECK(result.index == update);
    }
}

TEST_SUITE_END();

}
