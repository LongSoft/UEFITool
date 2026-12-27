/* hashbuild_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of builds with changes under vendor hashes that no signature covers, which are calculated anew.
 */

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../common/buildoutcome.h"
#include "../../common/buildsession.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/ami/ami_hash_file.h"
#include "../../common/formats/intel/intel_flash_descriptor.h"
#include "../../common/formats/qualcomm/qualcomm_hash_segment.h"
#include "../../common/formats/qualcomm/qualcomm_image.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "hashed_images.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "qualcomm_images.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("hash build");

// Adds a hash or signature over the whole of an item to the tree
static void cover(Parsed & parsed, const UModelIndex & index, const UINT8 mechanism, const UINT8 result)
{
    INTEGRITY_RECORD record = { };
    record.offset = parsed.model.base(index);
    record.size = parsed.model.fullSize(index);
    record.group = 100;
    record.algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
    record.mechanism = mechanism;
    record.result = result;
    REQUIRE(parsed.model.addRecord(parsed.model.index(0, 0), record));
}

TEST_CASE("A hash over a change is calculated anew, and the others keep their bytes")
{
    HashedImage contents = imageWithThreeFiles();
    const Parsed before(contents.make());
    CHECK(countRightHashes(before) == 2);
    const std::string other(0x100, 'D');
    std::vector<BuildLogEntry> log;

    std::string image = builtWithNewHashes(before, replacing(before.raw('A'), other, true), &log);
    HashedImage wanted = contents;
    wanted.first[0] = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other));
    CHECK(image == wanted.make());
    std::vector<BuildLogEntry> renewed = entriesOf(log, BuildResults::Renewed);
    REQUIRE(renewed.size() == 1);
    CHECK((renewed[0].index == before.model.findByBase(HASH_SECTION)));

    image = builtWithNewHashes(before, replacing(before.raw('C'), other, true), &log);
    wanted = contents;
    wanted.last[0] = ffsFile('C', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other));
    CHECK(image == wanted.make());
    CHECK(entriesOf(log, BuildResults::Renewed).size() == 1);
}

TEST_CASE("The hashes of every vendor follow a change")
{
    std::vector<std::string> files;
    files.push_back(fileWith('A', 0x100));
    files.push_back(fileWith('B', 0x100));
    const std::string other(0x100, 'D');
    std::vector<std::string> wanted = files;
    wanted[0] = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other));
    for (size_t i = 0; i < HASH_FORMATS; i++) {
        CAPTURE(i);
        const Parsed before(imageHashedBy(i, files));
        std::vector<BuildLogEntry> log;
        const std::string image = builtWithNewHashes(before, replacing(before.raw('A'), other, true), &log);
        CHECK(image == imageHashedBy(i, wanted));
        CHECK(entriesOf(log, BuildResults::Renewed).size() == hashesOfFormat(i));
    }
}

// The formats that give their ranges by address or offset, so that a copy of the BIOS has the same ones
static const size_t FORMATS_WITH_PLACES[] = { HASHED_BY_PHOENIX, HASHED_BY_INSYDE, HASHED_BY_AMI_V3,
                                              HASHED_BY_AMI_V2 };
static const size_t PLACED_FORMATS = sizeof(FORMATS_WITH_PLACES) / sizeof(FORMATS_WITH_PLACES[0]);

static size_t countMismatches(const Parsed & parsed)
{
    size_t count = 0;
    for (size_t i = 0; i < parsed.messages.size(); i++) {
        if (parsed.messages[i].find("mismatch") != std::string::npos)
            count++;
    }
    return count;
}

TEST_CASE("The table in a copy of the BIOS is about that copy")
{
    const std::vector<std::string> files = { fileWith('A', 0x100), fileWith('B', 0x100) };
    const std::vector<std::string> others = { fileWith('C', 0x100), fileWith('B', 0x100) };
    const std::string other(0x100, 'D');
    std::vector<std::string> changed = files;
    changed[0] = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other));
    std::vector<std::string> changedOthers = others;
    changedOthers[0] = ffsFile('C', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other));
    for (size_t i = 0; i < PLACED_FORMATS; i++) {
        CAPTURE(i);
        const size_t format = FORMATS_WITH_PLACES[i];
        const std::string first = imageHashedBy(format, files);
        const std::string second = imageHashedBy(format, others);
        const size_t hashes = countRightHashes(Parsed(first));

        // Two copies with the same bytes. The message about them goes away with the change
        const Parsed equal(first + first);
        CHECK(countRightHashes(equal) == 2 * hashes);
        std::string image;
        REQUIRE(built(equal, replacing(equal.raw('A'), other, true), image).error == ReplaceErrors::None);
        CHECK((image == imageHashedBy(format, changed) + first));

        // Two versions
        const Parsed versions(first + second);
        CHECK(countRightHashes(versions) == 2 * hashes);
        CHECK(countMismatches(versions) == 0);
        image = builtWithNewHashes(versions, replacing(versions.raw('C'), other, true));
        CHECK((image == first + imageHashedBy(format, changedOthers)));
    }
}

TEST_CASE("A copy of the BIOS that was changed is reported, although the other one is right")
{
    const std::vector<std::string> files = { fileWith('A', 0x100), fileWith('B', 0x100) };
    const std::string other(0x100, 'D');
    std::vector<std::string> changed = files;
    changed[0] = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other));
    std::vector<std::string> changedLater = files;
    changedLater[0] = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(0x100, 'E')));
    for (size_t i = 0; i < PLACED_FORMATS; i++) {
        CAPTURE(i);
        const size_t format = FORMATS_WITH_PLACES[i];
        const std::string right = imageHashedBy(format, files);
        const size_t hashes = countRightHashes(Parsed(right));
        const std::string wrong = ffsVolume(changed, HASHED_VOLUME_SIZE) + right.substr(HASHED_VOLUME_SIZE);
        const Parsed before(wrong + right);
        CHECK(countMismatches(before) == 1);
        CHECK(countRightHashes(before) == 2 * hashes - 1);

        // A change to the other copy leaves the table of this one alone
        const UModelIndex copied = before.model.findByBase((UINT32)wrong.size());
        const UModelIndex section = before.model.index(0, 0, before.model.index(0, 0, copied));
        REQUIRE(before.model.type(section) == Types::Section);
        std::string image;
        const ItemChanges changes = replacing(section, std::string(0x100, 'E'), true);
        REQUIRE(built(before, changes, image).error == ReplaceErrors::None);
        CHECK((image == wrong + imageHashedBy(format, changedLater)));
    }
}

TEST_CASE("The table in a copy of the boot block is about the main BIOS for what the copy doesn't have")
{
    const std::vector<std::string> files = { fileWith('A', 0x100), fileWith('B', 0x100) };
    const std::string other(0x100, 'D');
    std::vector<std::string> changed = files;
    changed[0] = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other));
    for (size_t i = 0; i < PLACED_FORMATS; i++) {
        CAPTURE(i);
        const size_t format = FORMATS_WITH_PLACES[i];
        const Parsed before(imageHashedBy(format, files, 2));
        CHECK(countMismatches(before) == 0);
        std::vector<BuildLogEntry> log;
        const std::string image = builtWithNewHashes(before, replacing(before.raw('A'), other, true), &log);
        CHECK((image == imageHashedBy(format, changed, 2)));
        CHECK(entriesOf(log, BuildResults::Renewed).size() == 2);
    }
}

TEST_CASE("A signature over the boot block keeps the hashes in its backup too")
{
    const std::vector<std::string> files = { fileWith('A', 0x100), fileWith('B', 0x100) };
    const std::string other(0x100, 'D');
    const std::string changed =
        ffsVolume({ ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other)), files[1] },
                  HASHED_VOLUME_SIZE);
    for (size_t i = 0; i < PLACED_FORMATS; i++) {
        CAPTURE(i);
        std::string bytes = imageHashedBy(FORMATS_WITH_PLACES[i], files, 2);
        const size_t block = (bytes.size() - HASHED_VOLUME_SIZE) / 2;
        // A byte in the free space of the backup, so that it isn't an equal copy
        bytes[HASHED_VOLUME_SIZE + block - 0x1000] = 'x';
        Parsed before(bytes);
        INTEGRITY_RECORD record = { };
        record.offset = (UINT32)(bytes.size() - block);
        record.size = (UINT32)block;
        record.group = 100;
        record.mechanism = IntegrityMechanisms::BootGuardIbb;
        record.result = IntegrityResults::Valid;
        REQUIRE(before.model.addRecord(before.model.index(0, 0), record));
        std::string image;
        const ReplaceResult result = built(before, replacing(before.raw('A'), other, true), image);
        REQUIRE(result.error == ReplaceErrors::None);
        CHECK((image == changed + bytes.substr(HASHED_VOLUME_SIZE)));
    }
}

// Images with the hashes of a volume that is there twice, by Dell and by Lenovo
static std::string imageOfTwo(const bool isDell, const std::string & first, const std::string & second)
{
    const std::vector<std::string> volumes = { first, second };
    return isDell ? dellImage(volumes) : lenovoImage(volumes);
}

TEST_CASE("Hashes that stand for two volumes follow a change that both of them get")
{
    const std::string other(0x100, 'D');
    const std::string volume = ffsVolume({ fileWith('A', 0x100), fileWith('B', 0x100) }, HASHED_VOLUME_SIZE);
    const std::string changed = ffsVolume(
        { ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other)), fileWith('B', 0x100) },
        HASHED_VOLUME_SIZE);
    for (int isDell = 0; isDell < 2; isDell++) {
        CAPTURE(isDell);
        const Parsed before(imageOfTwo(isDell != 0, volume, volume));
        const UModelIndex first = before.raw('A');
        const UModelIndex second = before.model.findByBase(before.model.base(first) + HASHED_VOLUME_SIZE);
        ItemChanges changes = replacing(first, other, true);
        const ItemReplacement same = { second, toBytes(other), true };
        changes.replacements.push_back(same);
        const std::string image = builtWithNewHashes(before, changes);
        CHECK(image == imageOfTwo(isDell != 0, changed, changed));

        // In one of them alone, the hashes go on standing for the other one
        std::string single;
        std::vector<BuildLogEntry> log;
        REQUIRE(built(before, replacing(second, other, true), single, &log).error == ReplaceErrors::None);
        CHECK(entriesOf(log, BuildResults::Renewed).empty());
        const std::string tail = textOf(before.bytes).substr(2 * HASHED_VOLUME_SIZE);
        CHECK(single == volume + changed + tail);
    }
}

TEST_CASE("The hashes of a volume are calculated anew in each of Dell's tables")
{
    const std::vector<std::string> volumes(1, ffsVolume({ fileWith('A', 0x100) }, HASHED_VOLUME_SIZE));
    const std::string other(0x100, 'D');
    const Parsed before(dellImage(volumes, 2));
    std::vector<BuildLogEntry> log;
    const std::string image = builtWithNewHashes(before, replacing(before.raw('A'), other, true), &log);
    CHECK(entriesOf(log, BuildResults::Renewed).size() == 8);
    const std::string file = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other));
    CHECK(image == dellImage(std::vector<std::string>(1, ffsVolume({ file }, HASHED_VOLUME_SIZE)), 2));
}

// What becomes of an image with a descriptor and its backup copy when both or one of them are replaced
static std::string withDescriptors(const std::string & image, const std::string & descriptor,
                                   const std::string & backup, size_t & renewed)
{
    const Parsed before(image);
    const UModelIndex region = before.model.index(0, 0, before.model.index(0, 0));
    ItemChanges changes;
    if (!descriptor.empty())
        changes = replacing(before.model.index(0, 0, region), descriptor, true);
    if (!backup.empty()) {
        const ItemReplacement second = { before.model.index(1, 0, region), toBytes(backup), true };
        changes.replacements.push_back(second);
    }
    std::string result;
    std::vector<BuildLogEntry> log;
    REQUIRE(built(before, changes, result, &log).error == ReplaceErrors::None);
    renewed = entriesOf(log, BuildResults::Renewed).size();
    return result;
}

TEST_CASE("The hash of a new flash descriptor is calculated, also in a backup copy with the same bytes")
{
    const std::string old = hashedDescriptor('\xFF');
    const std::string wanted = hashedDescriptor('n');
    const std::string noHash(FLASH_DESCRIPTOR_HASH_SIZE, '\0');
    std::string changed = old; // With the old hash
    changed[0xD00] = 'n';
    std::string withoutHash = changed;
    withoutHash.replace(FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE, noHash);
    std::string wrong = old;
    wrong[FLASH_DESCRIPTOR_HASH_OFFSET] ^= 1;
    std::string changedWrong = changed;
    changedWrong[FLASH_DESCRIPTOR_HASH_OFFSET] ^= 1;
    const struct {
        std::string old;
        std::string descriptor; // The new data, empty for a part that stays
        std::string backup;
        std::string wantedDescriptor;
        std::string wantedBackup;
        size_t renewed;
    } cases[] = {
        { old, changed, changed, wanted, wanted, 2 },
        { old, changedWrong, changedWrong, wanted, wanted, 2 },
        { old, wanted, wanted, wanted, wanted, 0 },
        { old, changed, "", wanted, old, 1 },
        { old, "", changed, old, changed, 0 },
        { old, changed, changedWrong, wanted, changedWrong, 1 },
        // The user wants none
        { old, withoutHash, withoutHash, withoutHash, withoutHash, 0 },
        // It was wrong before, so nobody needs it
        { wrong, changedWrong, changedWrong, changedWrong, changedWrong, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        size_t renewed = 0;
        const std::string image = withDescriptors(imageWithDescriptor(cases[i].old, cases[i].old),
                                                  cases[i].descriptor, cases[i].backup, renewed);
        CHECK((image == imageWithDescriptor(cases[i].wantedDescriptor, cases[i].wantedBackup)));
        CHECK(renewed == cases[i].renewed);
    }
}

TEST_CASE("The hash of a flash descriptor is calculated in new data for its whole region too")
{
    std::string changed = hashedDescriptor('\xFF');
    const Parsed before(imageWithDescriptor(changed, changed));
    const std::string wanted = imageWithDescriptor(hashedDescriptor('n'), hashedDescriptor('n'));
    changed[0xD00] = 'n';
    const std::string region = imageWithDescriptor(changed, changed).substr(0, 4 * FLASH_DESCRIPTOR_SIZE);
    const UModelIndex index = before.model.index(0, 0, before.model.index(0, 0));
    CHECK((builtWithNewHashes(before, replacing(index, region, true)) == wanted));
}

TEST_CASE("A flash descriptor of the 4 KB layout has no hash to calculate")
{
    const Parsed before(intelImage(false));
    const UModelIndex region = before.model.index(0, 0, before.model.index(0, 0));
    std::string descriptor = textOf(before.bytes).substr(0, FLASH_DESCRIPTOR_SIZE);
    descriptor[0xD00] = 'n';
    std::string image;
    REQUIRE(built(before, replacing(region, descriptor, true), image).error == ReplaceErrors::None);
    CHECK((image == descriptor + textOf(before.bytes).substr(FLASH_DESCRIPTOR_SIZE)));
}

TEST_CASE("The log says what a hash was and is, and what changed under it")
{
    const Parsed before(imageWithThreeFiles().make());
    std::vector<BuildLogEntry> log;
    const std::string image =
        builtWithNewHashes(before, replacing(before.raw('A'), std::string(0x100, 'D'), true), &log);
    const std::vector<BuildLogEntry> renewed = entriesOf(log, BuildResults::Renewed);
    REQUIRE(renewed.size() == 1);
    const UINT32 place = HASH_SECTION + 4;
    const std::string text = "AMI v2 protected range hash: calculated anew, "
        + str(UString(toBytes(image.substr(place, 4)).toHex().constData()))
        + "..., was "
        + str(UString(before.bytes.mid((int)place, 4).toHex().constData()))
        + "...";
    CHECK(str(renewed[0].text) == text);
    REQUIRE(renewed[0].causes.size() == 1);
    CHECK((renewed[0].causes[0] == before.raw('A')));
    REQUIRE(renewed[0].written.size() == 1);
    CHECK(renewed[0].written[0] == std::make_pair((UINT64)place, (UINT64)place + SHA256_HASH_SIZE));
}

TEST_CASE("The checksums over a new hash follow it")
{
    HashedImage contents = imageWithThreeFiles();
    contents.isSummed = true;
    const Parsed before(contents.make());
    const std::string other(0x100, 'D');
    const std::string image = builtWithNewHashes(before, replacing(before.raw('A'), other, true));
    contents.first[0] = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other));
    CHECK(image == contents.make());
}

TEST_CASE("Hashes follow files that are removed, inserted or get another size")
{
    const Parsed before(imageWithThreeFiles().make());
    (void)builtWithNewHashes(before, removing(before.file('A')));
    (void)builtWithNewHashes(before, removing(before.file('C')));
    (void)builtWithNewHashes(before, inserting(before.file('B'), InsertPlaces::Behind, fileWith('E', 0x80)));
    (void)builtWithNewHashes(before, replacing(before.raw('A'), std::string(0x500, 'A'), true));
}

// Three files under a hash that ends behind them, as AMI's tool puts it
static HashedImage imageHashedToItsFiles(const std::vector<std::string> & files)
{
    HashedImage image = imageWithThreeFiles();
    image.first = files;
    UINT32 end = sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY);
    for (size_t i = 0; i < files.size(); i++)
        end = (UINT32)ALIGN8(end) + (UINT32)files[i].size();
    const UINT32 step = 0x200;
    image.hashedSize = (end + step - 1) / step * step + step;
    return image;
}

static std::string refusalsOf(const BuildOutcome & outcome)
{
    std::string texts;
    for (size_t i = 0; i < outcome.refusals.size(); i++)
        texts += str(outcome.refusals[i].tried.text) + ": " + str(outcome.refusals[i].inTheWay.text) + "\n";
    return texts;
}

TEST_CASE("The range of AMI's hash grows with the files of its volume")
{
    const std::vector<std::string> files = { fileWith('A', 0x100), fileWith('B', 0x100) };
    // The last ones end in the same 200h bytes as before, at the end of the range, and behind it
    const UINT32 sizes[] = { 0x10, 0x80, 0x200, 0x3000 };
    for (size_t blocks = 1; blocks <= 2; blocks++) {
        CAPTURE(blocks);
        HashedImage contents = imageHashedToItsFiles(files);
        contents.blocks = blocks;
        const Parsed before(contents.make());
        REQUIRE(countRightHashes(before) == 2 * blocks);
        for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
            CAPTURE(i);
            std::vector<std::string> wanted = files;
            wanted.push_back(fileWith('D', sizes[i]));
            HashedImage grown = imageHashedToItsFiles(wanted);
            grown.blocks = blocks;
            const ItemChanges insertion = inserting(before.file('B'), InsertPlaces::Behind, wanted.back());
            std::vector<BuildLogEntry> log;
            const Parsed after(builtWithNewHashes(before, insertion, &log));
            CHECK((textOf(after.bytes) == grown.make()));
            CHECK(entriesOf(log, BuildResults::Renewed).size() == blocks);
            const BuildOutcome outcome = judgeBuild(before.image(), after.image(), insertion, log);
            CHECK(refusalsOf(outcome) == "");

            wanted = files;
            wanted[1] = ffsFile('B', EFI_FV_FILETYPE_FREEFORM,
                                ffsSection(EFI_SECTION_RAW, std::string(0x100 + sizes[i], 'E')));
            grown.first = wanted;
            grown.hashedSize = imageHashedToItsFiles(wanted).hashedSize;
            const std::string body(0x100 + sizes[i], 'E');
            CHECK((builtWithNewHashes(before, replacing(before.raw('B'), body, true)) == grown.make()));
        }
    }
}

TEST_CASE("A range of AMI's hash that begins in a volume grows with its files too")
{
    const std::vector<std::string> files = { fileWith('A', 0x100), fileWith('B', 0x100) };
    HashedImage contents = imageHashedToItsFiles(files);
    contents.hashedStart = 0x164; // Behind the first file, whose alignment bytes begin there
    contents.hashedSize -= contents.hashedStart;
    const Parsed before(contents.make());
    HashedImage grown = imageHashedToItsFiles({ files[0], files[1], fileWith('D', 0x3000) });
    grown.hashedStart = contents.hashedStart;
    grown.hashedSize -= grown.hashedStart;
    const ItemChanges insertion = inserting(before.file('B'), InsertPlaces::Behind, grown.first.back());
    std::vector<BuildLogEntry> log;
    const Parsed after(builtWithNewHashes(before, insertion, &log));
    CHECK((textOf(after.bytes) == grown.make()));
    CHECK(refusalsOf(judgeBuild(before.image(), after.image(), insertion, log)) == "");
}

TEST_CASE("The log and the note say how the range of AMI's hash grew")
{
    const Parsed before(imageHashedToItsFiles({ fileWith('A', 0x100), fileWith('B', 0x100) }).make());
    const ItemChanges insertion = inserting(before.file('B'), InsertPlaces::Behind, fileWith('D', 0x3000));
    std::vector<BuildLogEntry> log;
    const Parsed after(builtWithNewHashes(before, insertion, &log));
    const std::vector<BuildLogEntry> renewed = entriesOf(log, BuildResults::Renewed);
    REQUIRE(renewed.size() == 1);
    CHECK(str(renewed[0].text).find(", size 3600h, was 600h") != std::string::npos);
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), insertion, log);
    bool isNoted = false;
    for (size_t i = 0; i < outcome.notes.size(); i++)
        isNoted = isNoted || str(outcome.notes[i].text).find("over 0h to 600h, now to 3600h") != std::string::npos;
    CHECK(isNoted);
}

TEST_CASE("The range of AMI's hash doesn't shrink, and one that ends elsewhere keeps its size")
{
    std::string driver = pe32Section(0, 0, 0) + ffsSection(EFI_SECTION_RAW, std::string(0x1000, 'm'));
    const size_t optionalHeader = driver.find("PE") + sizeof(UINT32) + sizeof(EFI_IMAGE_FILE_HEADER);
    put(driver, optionalHeader + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, Subsystem),
        EFI_IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER, sizeof(UINT16));
    const HashedImage contents =
        imageHashedToItsFiles({ ffsFile('A', EFI_FV_FILETYPE_DRIVER, driver), fileWith('B', 0x3000) });
    const Parsed before(contents.make());
    HashedImage wanted = contents;
    wanted.first.pop_back();
    CHECK((builtWithNewHashes(before, removing(before.file('B'))) == wanted.make()));

    // The firmware would run what comes behind the range without a hash over it, so that is refused
    for (int distance = -0x200; distance <= 0x200; distance += 0x400) {
        CAPTURE(distance);
        HashedImage other = contents;
        other.hashedSize += distance;
        const Parsed otherwise(other.make());
        const ItemChanges insertion =
            inserting(otherwise.file('B'), InsertPlaces::Behind, ffsFile('M', EFI_FV_FILETYPE_DRIVER, driver));
        std::string image;
        std::vector<BuildLogEntry> log;
        REQUIRE(built(otherwise, insertion, image, &log).error == ReplaceErrors::None);
        other.first.push_back(ffsFile('M', EFI_FV_FILETYPE_DRIVER, driver));
        CHECK((image == other.make()));
        const Parsed after(image);
        const BuildOutcome outcome = judgeBuild(otherwise.image(), after.image(), insertion, log);
        CHECK(refusalsOf(outcome).find("Volume has room for another executable") != std::string::npos);
    }
}

TEST_CASE("A change in packed data is one under the hash over the packed bytes")
{
    HashedImage contents = imageWithThreeFiles();
    const std::string sections = ffsSection(EFI_SECTION_RAW, std::string(0x200, 'P'));
    contents.first.push_back(ffsFile('P', EFI_FV_FILETYPE_FREEFORM, zlibSection(sections)));
    const Parsed before(contents.make());
    const UModelIndex packed = before.model.index(0, 0, before.raw('P'));
    REQUIRE(before.model.subtype(packed) == EFI_SECTION_RAW);
    std::vector<BuildLogEntry> log;
    const std::string other = std::string(0x100, 'P') + std::string(0x100, 'Q');
    (void)builtWithNewHashes(before, replacing(packed, other, true), &log);
    CHECK(entriesOf(log, BuildResults::Renewed).size() == 1);
    // The packed bytes come from the round before, and the log has all about them
    CHECK(entriesOf(log, BuildResults::Packed).size() == 1);
    CHECK_FALSE(entriesOf(log, BuildResults::Tried).empty());
}

TEST_CASE("A hash goes over code that was linked for its new place")
{
    HashedImage contents;
    contents.first.push_back(fileWith('B', 0x100));
    contents.range = std::make_pair(HASHED_LAST_FILES, 0x8000u);
    contents.last.push_back(fileWith('A', 0x100));
    const UINT32 module = HASHED_LAST_FILES + (UINT32)ALIGN8(contents.last[0].size());
    const UINT32 code = module + (UINT32)(sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER));
    contents.last.push_back(ffsFile('M', EFI_FV_FILETYPE_PEIM, teLinkedFor(topAddress(HASHED_IMAGE_SIZE, code))));
    const Parsed before(contents.make());
    std::vector<BuildLogEntry> log;
    const Parsed after(
        builtWithNewHashes(before, replacing(before.raw('A'), std::string(0x180, 'A'), true), &log));
    CHECK(entriesOf(log, BuildResults::Linked).size() == 1);
    CHECK(entriesOf(log, BuildResults::Renewed).size() == 1);
    CHECK(after.place('M') == before.place('M') + 0x80);
    const std::string moved = teLinkedFor(topAddress(HASHED_IMAGE_SIZE, code + 0x80));
    CHECK(textOf(after.model.full(after.raw('M'))) == moved);
}

// Three volumes, the second one with a hash over the first one, and the third one with a hash over the second one
static std::string chainOfHashes(const std::string & firstFile)
{
    const std::string first = ffsVolume(std::vector<std::string>(1, firstFile), HASHED_VOLUME_SIZE);
    const std::string blank = hashEntry(std::string(SHA256_HASH_SIZE, 'h'), UINT32_MAX, UINT32_MAX);
    const UINT32 size = 3 * HASHED_VOLUME_SIZE;
    const std::string inner = hashEntry(sha2(first, false), topAddress(size, 0), HASHED_VOLUME_SIZE) + blank;
    const std::string second =
        ffsVolume(std::vector<std::string>(1, withDataChecksum(amiHashFileOf(inner, AMI_VOLUME_HASH_FILE_GUID_0))),
                  HASHED_VOLUME_SIZE);
    const std::string outer =
        hashEntry(sha2(second, false), topAddress(size, HASHED_VOLUME_SIZE), HASHED_VOLUME_SIZE) + blank;
    return first + second + topVolume(std::vector<std::string>(1, amiHashFileOf(outer, AMI_HASH_FILE_GUID)));
}

TEST_CASE("A hash over a volume is right after a file in it passed one that has to stay")
{
    HashedImage contents = imageWithThreeFiles();
    const Parsed before(contents.make());
    ItemChanges changes = replacing(before.raw('A'), std::string(0x180, 'D'), true);
    changes.kept.push_back(before.file('B'));
    std::vector<BuildLogEntry> log;
    const Parsed after(builtWithNewHashes(before, changes, &log));
    CHECK(entriesOf(log, BuildResults::Passed).size() == 1);
    CHECK(entriesOf(log, BuildResults::Renewed).size() == 1);
    CHECK(letters(after, after.model.parent(after.file('B'))).find("_BA") == 0);
    CHECK(judgeBuild(before.image(), after.image(), changes, log).canBeSaved());
}

TEST_CASE("A hash over another hash is calculated behind it")
{
    const Parsed before(chainOfHashes(fileWith('A', 0x100)));
    CHECK(countRightHashes(before) == 2);
    const std::string other(0x100, 'D');
    std::vector<BuildLogEntry> log;
    const std::string image = builtWithNewHashes(before, replacing(before.raw('A'), other, true), &log);
    CHECK(image == chainOfHashes(ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other))));
    CHECK(entriesOf(log, BuildResults::Renewed).size() == 2);
}

TEST_CASE("A hash over the checksum of the file that holds it never comes out right, and the build ends anyway")
{
    // From the header of the hash file, whose checksum covers the hash, to the hash itself
    HashedImage contents = imageWithThreeFiles();
    contents.isSummed = true;
    Parsed before(contents.make());
    const UModelIndex section = before.model.findByBase(HASH_SECTION);
    REQUIRE(before.model.type(section) == Types::Section);
    INTEGRITY_RECORD record = { };
    record.offset = HASHED_VOLUME_SIZE + 0x48;
    record.size = sizeof(EFI_FFS_FILE_HEADER);
    record.group = 100;
    record.algorithm = TCG_HASH_ALGORITHM_ID_SHA1;
    record.mechanism = IntegrityMechanisms::Phoenix;
    record.result = IntegrityResults::Valid;
    REQUIRE(before.model.addRecord(section, record));
    STORED_HASH_RECORD stored = { };
    stored.group = record.group;
    stored.offset = (UINT32)(before.model.fullSize(section) - SHA1_HASH_SIZE);
    stored.algorithm = record.algorithm;
    stored.form = StoredHashForms::Plain;
    REQUIRE(before.model.addRecord(section, stored));
    std::string image;
    const ReplaceResult result = built(before, replacing(before.raw('A'), std::string(0x100, 'D'), true), image);
    CHECK(result.error == ReplaceErrors::None);
    CHECK(image.size() == HASHED_IMAGE_SIZE);
}

// The bytes of the hash file in the images above
static std::string hashFileOf(const std::string & image)
{
    return image.substr(HASHED_VOLUME_SIZE, HASHED_LAST_FILES - HASHED_VOLUME_SIZE);
}

TEST_CASE("A hash that a signature covers keeps its bytes")
{
    const UINT8 results[] = { IntegrityResults::Valid, IntegrityResults::NotVerified, IntegrityResults::Invalid };
    for (size_t i = 0; i < sizeof(results) / sizeof(results[0]); i++) {
        CAPTURE(i);
        Parsed before(imageWithThreeFiles().make());
        cover(before, before.model.findByBase(HASHED_VOLUME_SIZE + 0x48), IntegrityMechanisms::HpRanges,
              results[i]);
        std::string image;
        std::vector<BuildLogEntry> log;
        const ReplaceResult result =
            built(before, replacing(before.raw('A'), std::string(0x100, 'D'), true), image, &log);
        REQUIRE(result.error == ReplaceErrors::None);
        const bool isKept = results[i] != IntegrityResults::Invalid;
        CHECK((hashFileOf(image) == hashFileOf(textOf(before.bytes))) == isKept);
        CHECK(entriesOf(log, BuildResults::Renewed).empty() == isKept);
    }
}

TEST_CASE("The range of AMI's hash stays as it is under a signature")
{
    const std::vector<std::string> files = { fileWith('A', 0x100), fileWith('B', 0x100) };
    Parsed before(imageHashedToItsFiles(files).make());
    const size_t sizeField = 4 + SHA256_HASH_SIZE + sizeof(UINT32); // Behind the header of the section
    for (size_t place = 4; place <= sizeField; place += sizeField - 4) {
        CAPTURE(place);
        Parsed covered(textOf(before.bytes));
        INTEGRITY_RECORD record = { };
        record.offset = HASH_SECTION + (UINT32)place;
        record.size = sizeof(UINT32);
        record.group = 100;
        record.mechanism = IntegrityMechanisms::HpRanges;
        record.result = IntegrityResults::Valid;
        REQUIRE(covered.model.addRecord(covered.model.index(0, 0), record));
        std::string image;
        const ItemChanges insertion = inserting(covered.file('B'), InsertPlaces::Behind, fileWith('D', 0x3000));
        REQUIRE(built(covered, insertion, image).error == ReplaceErrors::None);
        CHECK(hashFileOf(image) == hashFileOf(textOf(before.bytes)));
    }
}

TEST_CASE("A hash that was wrong stays as it is")
{
    std::string bytes = imageWithThreeFiles().make();
    const size_t firstHash = HASH_SECTION + 4;
    bytes[firstHash] = (char)(bytes[firstHash] ^ 1);
    const Parsed before(bytes);
    std::string image;
    const ReplaceResult result = built(before, replacing(before.raw('A'), std::string(0x100, 'D'), true), image);
    REQUIRE(result.error == ReplaceErrors::None);
    CHECK(hashFileOf(image) == hashFileOf(bytes));
}

TEST_CASE("A hash file that is replaced or removed in the same build isn't written to")
{
    const Parsed before(imageWithThreeFiles().make());
    const UModelIndex section = before.model.findByBase(HASH_SECTION);
    ItemChanges changes = replacing(before.raw('A'), std::string(0x100, 'D'), true);
    const std::string otherHashes(0x50, 'u');
    const ItemReplacement other = { section, toBytes(otherHashes), true };
    changes.replacements.push_back(other);
    std::string image;
    REQUIRE(built(before, changes, image).error == ReplaceErrors::None);
    CHECK(image.substr(HASH_SECTION + 4, 0x50) == otherHashes);

    changes.replacements.pop_back();
    changes.removals.push_back(before.model.parent(section));
    std::vector<BuildLogEntry> log;
    REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
    CHECK(entriesOf(log, BuildResults::Renewed).empty());
}

// Whether the hashes of all segments are right in every ELF file of an image
static bool areSegmentHashesRight(const std::string & image)
{
    const Parsed parsed(image);
    const std::vector<INTEGRITY_RECORD> records =
        integrityOf(parsed.model, parsed.model.index(0, 0), IntegrityMechanisms::QualcommSegmentHash);
    for (size_t i = 0; i < records.size(); i++) {
        if (records[i].result != IntegrityResults::Valid)
            return false;
    }
    return parsed.messagesWith("Hash of segment") == 0;
}

static BuildOutcome outcomeOfOtherFile(const Parsed & before)
{
    const ImageChange change = { ChangeKinds::ReplaceBody, before.raw('A'), toBytes(std::string(0x100, 'D')),
                                 UString() };
    return tryChanges(before.image(), std::vector<ImageChange>(1, change));
}

static const std::string AROUND_ELF(0x100, '\xFF');

TEST_CASE("A changed file in a segment gets the segment a new hash and asks about the signature")
{
    const Parsed before(AROUND_ELF + signedElfWithFiles() + AROUND_ELF);
    REQUIRE(before.messagesWith("signature") == 0);
    const BuildOutcome outcome = outcomeOfOtherFile(before);
    CHECK(outcome.refusals.empty());
    REQUIRE(outcome.questions.size() == 1);
    CHECK(outcome.questions[0].risk == RiskKinds::BrokenHash);
    REQUIRE(outcome.questions[0].items.size() == 1);
    CHECK(outcome.questions[0].items[0].index == firstItem(before.model, Types::QualcommHashSegment));
    CHECK(str(outcome.questions[0].items[0].text).find("Qualcomm image signature") != std::string::npos);
    const std::vector<BuildLogEntry> renewed = entriesOf(outcome.log, BuildResults::Renewed);
    REQUIRE(renewed.size() == 1);
    CHECK(str(renewed[0].text).find("Qualcomm segment hash: calculated anew, ") == 0);
    CHECK(areSegmentHashesRight(textOf(outcome.image)));
}

// What comes out when the hash segment of an image gets these bytes
static BuildOutcome outcomeOfHashSegment(const Parsed & before, const std::string & segment)
{
    const ImageChange change = { ChangeKinds::ReplaceBody, firstItem(before.model, Types::QualcommHashSegment),
                                 toBytes(segment), UString() };
    return tryChanges(before.image(), std::vector<ImageChange>(1, change));
}

TEST_CASE("Another root certificate in a hash segment is asked about, though all signatures are right")
{
    const TestSignedImage right(QUALCOMM_HASH_VERSION_8);
    const Parsed before(AROUND_ELF + right.make() + AROUND_ELF);
    REQUIRE(before.messagesWith("ignature") == 0);

    // The signature of the root is at its end, and nobody vouches for it
    for (int isVendors = 0; isVendors <= 1; isVendors++) {
        CAPTURE(isVendors);
        TestSignedImage other = right;
        std::string & certificates =
            isVendors != 0 ? other.hashes.vendorCertificates : other.hashes.qualcommCertificates;
        certificates[certificates.size() - 1] ^= 1;
        const BuildOutcome outcome = outcomeOfHashSegment(before, other.hashes.make());
        CHECK(outcome.refusals.empty());
        REQUIRE(outcome.questions.size() == 1);
        CHECK(outcome.questions[0].risk == RiskKinds::UnverifiedHash);
        REQUIRE(outcome.questions[0].items.size() == 1);
        CHECK(outcome.questions[0].items[0].index == firstItem(before.model, Types::QualcommHashSegment));
        CHECK(str(outcome.questions[0].items[0].text)
              == "The root certificate is another one now. Devices with the hash of the old one in their fuses "
                 "refuse the image");
        CHECK(Parsed(textOf(outcome.image)).messagesWith("ertificates") == 0);
    }

    CHECK(outcomeOfHashSegment(before, right.hashes.make()).questions.empty());
}

// The same image without its signature
static std::string unsignedElfWithFiles()
{
    TestHashSegment hashes(QUALCOMM_HASH_VERSION_7);
    const std::vector<std::string> files = { fileWith('A', 0x100), fileWith('B', 0x100) };
    return hashedElfFile(elfFileWith(ffsVolume(files, 0x1000)), hashes);
}

TEST_CASE("Nobody is asked about a changed segment that isn't signed")
{
    const BuildOutcome outcome = outcomeOfOtherFile(Parsed(AROUND_ELF + unsignedElfWithFiles()));
    CHECK(outcome.refusals.empty());
    CHECK(outcome.questions.empty());
    CHECK(entriesOf(outcome.log, BuildResults::Renewed).size() == 1);
    CHECK(areSegmentHashesRight(textOf(outcome.image)));
}

TEST_CASE("The hashes of an ELF file in another one and of the one around it are both calculated anew")
{
    TestElfFile outer;
    outer.add(TestSegment(QualcommSegments::Hashes, ""));
    outer.add(TestSegment(QualcommSegments::NestedElf, signedElfWithFiles()));
    const Parsed before(AROUND_ELF + hashedElfFile(outer, TestHashSegment(QUALCOMM_HASH_VERSION_6)));
    REQUIRE(countItems(before.model, Types::QualcommImage) == 2);
    const BuildOutcome outcome = outcomeOfOtherFile(before);
    CHECK(outcome.refusals.empty());
    CHECK(outcome.questions.size() == 1);
    CHECK(entriesOf(outcome.log, BuildResults::Renewed).size() == 2);
    CHECK(areSegmentHashesRight(textOf(outcome.image)));
}

TEST_CASE("Only a signature that covers a part of a segment keeps its hash")
{
    const std::string elf = unsignedElfWithFiles();
    for (int isWhole = 0; isWhole <= 1; isWhole++) {
        CAPTURE(isWhole);
        Parsed before(AROUND_ELF + elf);
        const UModelIndex hashes = firstItem(before.model, Types::QualcommHashSegment);
        const UModelIndex root = before.model.index(0, 0);
        const UModelIndex covered = isWhole != 0 ? root : hashes;
        cover(before, covered, IntegrityMechanisms::FmpSignature, IntegrityResults::NotVerified);
        std::string image;
        std::vector<BuildLogEntry> log;
        const ReplaceResult result =
            built(before, replacing(before.raw('A'), std::string(0x100, 'D'), true), image, &log);
        REQUIRE(result.error == ReplaceErrors::None);
        CHECK(entriesOf(log, BuildResults::Renewed).size() == (size_t)isWhole);
        CHECK(areSegmentHashesRight(image) == (isWhole != 0));
    }
}

TEST_CASE("The wrong hash of a segment stays wrong")
{
    std::string bytes = AROUND_ELF + unsignedElfWithFiles();
    const Parsed right(bytes);
    const UModelIndex segment = firstItem(right.model, Types::QualcommHashSegment);
    bytes[right.model.base(segment) + right.model.fullSize(segment) - 1] ^=
        1; // The last hash is that of the volume
    const Parsed before(bytes);
    REQUIRE(before.messagesWith("Hash of segment 2 is invalid") == 1);
    std::string image;
    REQUIRE(built(before, replacing(before.raw('A'), std::string(0x100, 'D'), true), image).error
            == ReplaceErrors::None);
    CHECK(Parsed(image).messagesWith("Hash of segment 2 is invalid") == 1);
}

TEST_CASE("A segment can be replaced by one of the same size, as any other item in a fixed place")
{
    TestElfFile file = elfFileWith(std::string(0x40, 'a'));
    file.add(TestSegment(QualcommSegments::Data, std::string(0x40, 'b')));
    const Parsed before(AROUND_ELF + hashedElfFile(file, TestHashSegment(QUALCOMM_HASH_VERSION_7)));
    const UModelIndex segment = firstItem(before.model, Types::ElfSegment);
    REQUIRE(segment.isValid());
    std::string image;
    CHECK(built(before, replacing(segment, std::string(0x40, 'c'), false), image).error == ReplaceErrors::None);
    CHECK(areSegmentHashesRight(image));
    CHECK(built(before, replacing(segment, std::string(0x41, 'c'), false), image).error
          == ReplaceErrors::OtherSize);
}

TEST_CASE("A change that no hash covers leaves them all alone")
{
    HashedImage contents = imageWithThreeFiles();
    contents.last.push_back(fileWith('E', 0x100));
    const Parsed before(contents.make());
    std::vector<BuildLogEntry> log;
    const std::string other(0x100, 'D');
    const std::string image = builtWithNewHashes(before, replacing(before.raw('E'), other, true), &log);
    CHECK(entriesOf(log, BuildResults::Renewed).empty());
    contents.last[1] = ffsFile('E', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, other));
    CHECK(image == contents.make());
}

TEST_SUITE_END();

}
