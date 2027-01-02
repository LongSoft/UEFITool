/* insyde_sbb_digest_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests for Insyde's digest of the firmware in front of the boot block and its backup.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/hashed_images.h"
#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsbuilder.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../intel/intel_boot_guard.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "insyde_flash_device_map.h"
#include "insyde_sbb_digest.h"

namespace {

TEST_SUITE_BEGIN("insyde_sbb_digest");

static const size_t AREA_SIZE = 0x1000;
static const size_t BOOT_BLOCK_SIZE = 0x10000;
static const size_t UNLISTED_SIZE = 0x1000; // In front of the first area

// The kind tells what the digest does with the area: always blank, controller or small, or hashed
struct TestArea {
    std::string guid;
    std::string id;
    char kind;
    std::string data;
};

static const std::string NO_ID(16, '\0');
static const std::string FACTORY_ID = std::string("\x00\xC0", 2) + std::string(14, '\0');
static const std::string OTHER_AREA(16, 'o');
static const std::string VARIABLES("\x74\x53\x3C\x77\xD1\x81\x43\x4D\xB2\x93\xF3\xD7\x4F\x18\x1D\x6B", 16);
static const std::string PASSWORD("\x82\xB5\x92\xF3\x08\x1F\x95\x4E\xB5\x1D\x59\x8B\x19\xF6\x99\x3F", 16);
static const std::string DEFAULTS("\xA2\xAC\xDD\xD9\x16\x08\xF3\x48\xAD\xED\x6B\x71\x65\x6B\x24\x8A", 16);
static const std::string CONTROLLER("\xBF\xF3\x3E\xA7\xCC\x33\xA9\x43\xB3\x9C\xA9\x12\xC7\x48\x9A\x57", 16);
static const std::string SMBIOS_UPDATE("\xDC\xFE\x64\x89\xE7\x6F\x1E\x4E\xA5\x5E\xFF\x82\x1D\x71\xFF\xCF", 16);
static const std::string MSDM_TABLE("\x1A\xEB\x44\xB3\x7E\xF9\x14\x4F\xA1\xE1\x7E\x63\xBC\x40\xC8\xCE", 16);
static const std::string SECOND_RUN("\x1C\xA8\x2D\x3E\x01\xE4\x6B\x4B\xB8\xA4\x50\x95\xDA\x69\x0D\xDD", 16);
static const std::string FIRMWARE("\x58\xE7\xE8\xB5\xE6\xA7\x8B\x4C\xAB\x85\xFF\x2A\x95\x9B\x99\xBA", 16);
static const std::string UNNAMED("\xE5\x65\x1D\x20\x23\xBE\x75\x48\x80\xF8\xB1\xD4\x79\x5E\x7E\x08", 16);

static std::vector<TestArea> usualAreas()
{
    const std::string data(AREA_SIZE, 'a');
    return { { VARIABLES, NO_ID, 'b', ffsVolume({ fileWith('V', 0x100) }, AREA_SIZE) },
             { OTHER_AREA, NO_ID, 'h', ffsVolume({ fileWith('H', 0x100) }, AREA_SIZE) },
             { DEFAULTS, NO_ID, 'h', data },
             { DEFAULTS, FACTORY_ID, 'b', data },
             { CONTROLLER, NO_ID, 'c', data },
             { SMBIOS_UPDATE, NO_ID, 's', data },
             { UNNAMED, NO_ID, 's', data },
             { UNNAMED, NO_ID, 'h', data + data },
             { PASSWORD, NO_ID, 'b', data } };
}

static std::string dataOf(const std::vector<TestArea> & areas, const std::string & blank)
{
    std::string data;
    for (size_t i = 0; i < areas.size(); i++) {
        if (blank.find(areas[i].kind) == std::string::npos)
            data += areas[i].data;
        else
            data += std::string(areas[i].data.size(), '\xFF');
    }
    return data;
}

// An entry that says nothing of its own hash
static std::string entryOf(const TestArea & area, const size_t offset)
{
    std::string entry(sizeof(INSYDE_FLASH_DEVICE_MAP_ENTRY) + SHA256_HASH_SIZE, '\0');
    entry.replace(0, sizeof(EFI_GUID), area.guid);
    entry.replace(offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, RegionId), sizeof(EFI_GUID), area.id);
    put(entry, offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, RegionOffset), offset, 8);
    put(entry, offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, RegionSize), area.data.size(), 8);
    put(entry, offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, Attributes),
        INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE, 4);
    return entry;
}

static std::string digestFile(const std::string & digest)
{
    return ffsFileWithGuid(std::string(INSYDE_SBB_DIGEST_FILE_GUID.constData(), sizeof(EFI_GUID)),
                           EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, digest));
}

// The boot block, which has the map in front of its files
static std::string bootBlock(const std::string & map, const std::vector<std::string> & files)
{
    return padTo(map, AREA_SIZE, '\xFF') + topVolume(files, 0, BOOT_BLOCK_SIZE - AREA_SIZE);
}

struct DigestImage {
    std::vector<TestArea> areas = usualAreas();
    std::string blank = "bs"; // What the digest takes as FFh
    std::string digest;       // Another one than the right one
    bool hasMap = true;
    bool hasBackup = true;
    std::vector<std::string> otherFiles; // Of the boot block and the backup
    std::vector<std::string> backupFiles; // Of the backup alone, in front of the digest
    std::string behind;                  // The boot block

    std::string make() const
    {
        const std::string data = dataOf(areas, "");
        const size_t imageSize = UNLISTED_SIZE + data.size() + 2 * BOOT_BLOCK_SIZE;
        std::string entries;
        size_t offset = UNLISTED_SIZE;
        for (size_t i = 0; i < areas.size(); i++) {
            entries += entryOf(areas[i], offset);
            offset += areas[i].data.size();
        }
        const TestArea bootArea = { OTHER_AREA, NO_ID, 'h', std::string(2 * BOOT_BLOCK_SIZE, 'a') };
        entries += entryOf(bootArea, offset);
        const TestArea outside = { OTHER_AREA, NO_ID, 'h', std::string(AREA_SIZE, 'a') };
        entries += entryOf(outside, 0 - AREA_SIZE); // In front of the image
        std::string map(sizeof(INSYDE_FLASH_DEVICE_MAP_HEADER), '\0');
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Signature), INSYDE_FLASH_DEVICE_MAP_SIGNATURE, 4);
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Size), map.size() + entries.size(), 4);
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, DataOffset), map.size(), 4);
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, EntrySize), entries.size() / (areas.size() + 2), 4);
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Revision), INSYDE_FLASH_DEVICE_MAP_MAX_REVISION, 1);
        put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, FdBaseAddress), topAddress(imageSize, 0), 8);
        map += entries;
        if (!hasMap)
            map.clear();
        const std::string right = digest.empty() ? sha2(dataOf(areas, blank), false) : digest;
        std::vector<std::string> files(1, digestFile(right));
        files.insert(files.end(), otherFiles.begin(), otherFiles.end());
        const std::string block = bootBlock(map, files);
        files.insert(files.begin(), backupFiles.begin(), backupFiles.end());
        if (!hasBackup)
            files.clear();
        const std::string backup = bootBlock(map, files);
        return std::string(UNLISTED_SIZE, 'x') + data + backup + block + behind;
    }
};

static void findDigests(const TreeModel & model, const UModelIndex & index, std::vector<UModelIndex> & found)
{
    if (model.type(index) == Types::Section && str(model.info(index)).find("SHA-256 hash: ") != std::string::npos)
        found.push_back(index);
    for (int i = 0; i < model.rowCount(index); i++)
        findDigests(model, model.index(i, 0, index), found);
}

TEST_CASE("The digest of the firmware in front of the boot blocks is verified, with some areas taken as FFh")
{
    const std::string blankAreas[] = { "bs", "bsc", "b" };
    const std::string covered[] = { " 2000h+2000h 5000h+1000h 8000h+2000h", " 2000h+2000h 8000h+2000h",
                                    " 2000h+2000h 5000h+5000h" };
    for (size_t i = 0; i < sizeof(blankAreas) / sizeof(blankAreas[0]); i++) {
        CAPTURE(i);
        DigestImage made;
        made.blank = blankAreas[i];
        const UByteArray image = toBytes(made.make());
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        std::vector<UModelIndex> digests;
        findDigests(model, model.index(0, 0), digests);
        REQUIRE(digests.size() == 2);
        for (size_t d = 0; d < digests.size(); d++) {
            CAPTURE(d);
            const std::string info = str(model.info(digests[d])) + "\n";
            CAPTURE(info);
            CHECK(info.find("\nHash: valid\nHashed addresses: FFFD6000h-FFFDFFFFh\n") != std::string::npos);
            CHECK(storedHashes(model, digests[d], image)
                  == "SHA-256 at 4h over" + covered[i] + " in 1000h+A000h: right\n");
            const std::vector<INTEGRITY_RECORD> records = integrityOf(model, digests[d]);
            REQUIRE(!records.empty());
            CHECK(records[0].mechanism == IntegrityMechanisms::InsydeSbbDigest);
            CHECK(records[0].result == IntegrityResults::Valid);
        }
    }
}

// The variables and what follows them are a run of blank areas, and what lies in front of the main firmware is
// another one
static std::vector<TestArea> areasInRuns()
{
    const std::string data(AREA_SIZE, 'a');
    const std::string large(0x10000, 'l');
    return { { UNNAMED, NO_ID, 'h', large },       { CONTROLLER, NO_ID, '3', data },
             { UNNAMED, NO_ID, '2', data + data }, { UNNAMED, NO_ID, '1', data },
             { VARIABLES, NO_ID, 'b', data },      { DEFAULTS, FACTORY_ID, 'b', data },
             { SMBIOS_UPDATE, NO_ID, 'h', data },  { MSDM_TABLE, NO_ID, 'b', data },
             { UNNAMED, NO_ID, 'h', large },       { UNNAMED, NO_ID, '5', data + data },
             { UNNAMED, NO_ID, '4', data },        { SECOND_RUN, NO_ID, 'b', data },
             { FIRMWARE, FACTORY_ID, 'b', data },  { FIRMWARE, NO_ID, 'h', data + data } };
}

TEST_CASE("The digest is verified with two runs of areas taken as FFh, wherever they start")
{
    const struct {
        const char* blank;
        bool isKnown;
    } cases[] = { { "b", true },    { "b1", true },     { "b123", true },    { "b4", true },   { "b45", true },
                  { "b145", true }, { "b12345", true }, { "b2", false },     { "b12", false }, { "b5", false },
                  { "b13", false }, { "", false },      { "123b45h", false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        DigestImage made;
        made.areas = areasInRuns();
        made.blank = cases[i].blank;
        const UByteArray image = toBytes(made.make());
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        std::vector<UModelIndex> digests;
        findDigests(model, model.index(0, 0), digests);
        REQUIRE(digests.size() == 2);
        const std::string info = str(model.info(digests[0]));
        CHECK((info.find("\nHash: valid") != std::string::npos) == cases[i].isKnown);
        CHECK((info.find("\nHash: not verified, no known choice of areas has it") == std::string::npos)
              == cases[i].isKnown);
        const std::string stored = storedHashes(model, digests[0], image);
        CHECK((stored.find(": right\n") != std::string::npos) == cases[i].isKnown);
    }
}

TEST_CASE("The runs of areas are looked for only in a map that has both")
{
    const std::string removed[] = { VARIABLES, DEFAULTS, SECOND_RUN, FIRMWARE };
    for (size_t i = 0; i < sizeof(removed) / sizeof(removed[0]); i++) {
        CAPTURE(i);
        DigestImage made;
        made.areas = areasInRuns();
        made.blank = "b1";
        for (size_t a = 0; a < made.areas.size(); a++) {
            if (made.areas[a].guid == removed[i])
                made.areas[a].guid = OTHER_AREA;
        }
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(made.make())) == U_SUCCESS);
        std::vector<UModelIndex> digests;
        findDigests(model, model.index(0, 0), digests);
        REQUIRE(digests.size() == 2);
        CHECK(str(model.info(digests[0])).find("\nHash: not verified, no known choice of areas has it")
              != std::string::npos);
    }
}

TEST_CASE("The digest of older firmware goes over the main firmware alone")
{
    DigestImage made;
    made.areas = areasInRuns();
    made.digest = sha2(made.areas.back().data, false);
    const UByteArray image = toBytes(made.make());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    std::vector<UModelIndex> digests;
    findDigests(model, model.index(0, 0), digests);
    REQUIRE(digests.size() == 2);
    CHECK((str(model.info(digests[0])) + "\n").find("\nHash: valid\nHashed addresses: FFFDE000h-FFFDFFFFh\n")
          != std::string::npos);
    CHECK(storedHashes(model, digests[0], image).find(": right\n") != std::string::npos);
}

TEST_CASE("A digest at another place of the backup doesn't move the backup")
{
    DigestImage made;
    made.backupFiles.push_back(fileWith('B', 0x310));
    const UByteArray image = toBytes(made.make());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    std::vector<UModelIndex> digests;
    findDigests(model, model.index(0, 0), digests);
    REQUIRE(digests.size() == 2);
    REQUIRE(model.base(digests[1]) - model.base(digests[0]) != BOOT_BLOCK_SIZE);
    COPIED_RANGES_RECORD ranges = { };
    REQUIRE(model.record(digests[1], ranges));
    CHECK(ranges.first == (UINT32)image.size() - 2 * BOOT_BLOCK_SIZE);
    CHECK(ranges.size == BOOT_BLOCK_SIZE);
    CHECK(str(model.info(digests[1])).find("\nHash: valid") != std::string::npos);
}

TEST_CASE("Only the digests in the boot block and its backup tell where these are")
{
    DigestImage made;
    const std::string digest = digestFile(sha2(dataOf(made.areas, made.blank), false));
    const std::string packed = packedVolume('P', { digest }, 0x1000);
    made.otherFiles.push_back(packed);
    made.behind = ffsVolume({ digest }, AREA_SIZE);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(made.make())) == U_SUCCESS);
    std::vector<UModelIndex> digests;
    findDigests(model, model.index(0, 0), digests);
    REQUIRE(digests.size() == 5);
    for (size_t i = 0; i < digests.size(); i++) {
        CAPTURE(i);
        const bool isInImage = model.inImage(digests[i]);
        const std::string info = str(model.info(digests[i]));
        CHECK((info.find("\nHash: valid") != std::string::npos) == isInImage);
        CHECK((info.find("\nHash: not verified, it lies in packed data") == std::string::npos) == isInImage);
        CHECK(hasUnplacedHash(model, digests[i], IntegrityMechanisms::InsydeSbbDigest) != isInImage);
    }
}

TEST_CASE("The digest tells which ranges the firmware may copy over each other, also when it can't be verified")
{
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        DigestImage made;
        if (i == 1)
            made.digest = std::string(SHA256_HASH_SIZE, 'x');
        made.hasBackup = i != 2;
        const UByteArray image = toBytes(made.make());
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        std::vector<UModelIndex> digests;
        findDigests(model, model.index(0, 0), digests);
        REQUIRE(!digests.empty());
        for (size_t d = 0; d < digests.size(); d++) {
            COPIED_RANGES_RECORD ranges = { };
            REQUIRE(model.record(digests[d], ranges) == made.hasBackup);
            if (!made.hasBackup)
                continue;
            CHECK(ranges.first == (UINT32)image.size() - 2 * BOOT_BLOCK_SIZE);
            CHECK(ranges.second == (UINT32)image.size() - BOOT_BLOCK_SIZE);
            CHECK(ranges.size == BOOT_BLOCK_SIZE);
            CHECK_FALSE(ranges.certain);
        }
    }
}

TEST_CASE("Two digests in one boot block don't stand for a backup")
{
    DigestImage made;
    const std::string digest = digestFile(sha2(dataOf(made.areas, made.blank), false));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(dataOf(made.areas, "") + bootBlock("", { digest, digest }))) == U_SUCCESS);
    std::vector<UModelIndex> digests;
    findDigests(model, model.index(0, 0), digests);
    REQUIRE(digests.size() == 2);
    CHECK(str(model.info(digests[0])).find("\nHash: not verified, the boot block has no backup")
          != std::string::npos);
}

TEST_CASE("A digest that fits nothing is not verified, and the info says why")
{
    DigestImage images[6];
    images[0].blank = "bc"; // No firmware known leaves out only these
    images[1].hasMap = false;
    images[2].hasBackup = false;
    images[3].digest = std::string(SHA256_HASH_SIZE, 'z');
    images[4].areas.erase(images[4].areas.begin(), images[4].areas.end());
    images[5].digest = std::string(SHA256_HASH_SIZE, '\xFF');
    const char* const lines[] = { "\nHash: not verified, no known choice of areas has it\n",
                                  "\nHash: not verified, there is no flash device map\n",
                                  "\nHash: not verified, the boot block has no backup\n",
                                  "\nHash: not verified, no known choice of areas has it\n",
                                  "\nHash: not verified, no area lies in front of the backup\n",
                                  "\nSHA-256 hash: not set\n" };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(images[i].make());
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        std::vector<UModelIndex> digests;
        findDigests(model, model.index(0, 0), digests);
        const size_t copies = images[i].hasBackup ? 2 : 1;
        REQUIRE(digests.size() == copies);
        const std::string info = str(model.info(digests[0])) + "\n";
        CAPTURE(info);
        CHECK(info.find(lines[i]) != std::string::npos);
        const bool isSet = i != 5;
        CHECK(hasUnplacedHash(model, digests[0], IntegrityMechanisms::InsydeSbbDigest) == isSet);
        CHECK(integrityOf(model, digests[0]).empty() != isSet);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messageCount(parser, "digest") == 0);
    }
}

TEST_CASE("Only a raw section of the right size in the file of the digest is one")
{
    const std::string digest(SHA256_HASH_SIZE, 'z');
    const std::string files[] = { digestFile(digest + "x"), digestFile(digest.substr(1)),
                                  ffsFile('q', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, digest)) };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(topVolume(std::vector<std::string>(1, files[i])))) == U_SUCCESS);
        std::vector<UModelIndex> digests;
        findDigests(model, model.index(0, 0), digests);
        CHECK(digests.empty());
    }
}

TEST_CASE("The digest isn't verified when there is too much to hash")
{
    const UByteArray image = toBytes(DigestImage().make());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    std::vector<UModelIndex> digests;
    findDigests(model, model.index(0, 0), digests);
    REQUIRE(digests.size() == 2);
    ParserContext context(&model);
    context.imageState.addressDiff = 0x100000000ULL - image.size();
    context.verifyLater(ItemLists::InsydeSbbDigests, digests[0]);
    context.verifyLater(ItemLists::InsydeSbbDigests, digests[1]);
    context.verifyLater(ItemLists::InsydeFlashDeviceMaps, firstItem(model, Types::InsydeFlashDeviceMapStore));
    context.hashingBudget = 0x9FFF;
    verifyInsydeSbbDigests(context);
    CHECK((str(model.info(digests[0])) + "\n").find("\nHash: not verified, there is too much to hash\n")
          != std::string::npos);
}

TEST_CASE("Both copies of the digest follow a change, unless it is in an area they leave out")
{
    const std::string other(0x100, 'D');
    const std::string changed =
        ffsVolume({ ffsFile('H', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other)) }, AREA_SIZE);
    const std::string changedVariables =
        ffsVolume({ ffsFile('V', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other)) }, AREA_SIZE);
    const Parsed before(DigestImage().make());
    std::vector<BuildLogEntry> log;

    DigestImage wanted;
    wanted.areas[1].data = changed;
    CHECK(builtWithNewHashes(before, replacing(before.raw('H'), other, true), &log) == wanted.make());
    CHECK(entriesOf(log, BuildResults::Renewed).size() == 2);

    wanted = DigestImage();
    wanted.areas[0].data = changedVariables;
    CHECK(builtWithNewHashes(before, replacing(before.raw('V'), other, true), &log) == wanted.make());
    CHECK(entriesOf(log, BuildResults::Renewed).empty());
}

TEST_SUITE_END();

}
