/* intel_fit_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the firmware interface table.
 */

#include <string>
#include <utility>
#include <vector>
#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../resolver.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_capsule.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "../uefi/uefi_volume.h"
#include "intel_acm.h"
#include "intel_boot_guard.h"
#include "intel_fit.h"

namespace {

TEST_SUITE_BEGIN("intel_fit");

TEST_CASE("FIT entries are looked up through the address mapping, the image's first byte included")
{
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(topAddress(0x10000, 0), (UINT8)INTEL_FIT_TYPE_MICROCODE));
    entries.push_back(std::make_pair(topAddress(0x10000, 0x48), (UINT8)INTEL_FIT_TYPE_MICROCODE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files, topAddress(0x10000, 0x48 + 0x18)))) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(volume.isValid());
    CHECK(fitTarget(model, 1) == volume);
    CHECK(fitTarget(model, 2) == model.index(0, 0, volume));
    CHECK_FALSE(hasMessage(parser, "not found in the image"));
}

TEST_CASE("The FIT pointer and the FIT entries are references to their items")
{
    // A data file at 48h with its body at 60h, then the FIT file at 70h with the table in its body at 88h
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, 0x88)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) == 4);
    const UModelIndex dataFile = model.index(0, 0, volume);
    const UModelIndex fitFile = model.index(1, 0, volume);
    const UModelIndex vtf = model.index(3, 0, volume);

    const std::vector<REFERENCE_RECORD> pointer = referencesOf(model, vtf);
    REQUIRE(pointer.size() == 1);
    CHECK(pointer[0].field == 0x18 + 0xE8 - INTEL_FIT_POINTER_OFFSET);
    CHECK(pointer[0].width == 4);
    CHECK(pointer[0].encoding == ReferenceEncodings::PhysicalAddress);
    CHECK(pointer[0].value == topAddress(0x10000, 0x88));
    CHECK(pointer[0].notFound == 0);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, vtf, pointer[0], target));
    const UModelIndex fit = model.index(0, 0, fitFile);
    CHECK(target.item == fit);
    CHECK(target.offset == 0);
    CHECK(str(model.info(fit)).find("FIT address: FFFF0088h") != std::string::npos);
    CHECK(messageLevel(parser, "FIT found at address FFFF0088h") == MessageLevels::Info);
    CHECK_FALSE(hasMessage(parser, "FIT table"));

    const UModelIndex fitEntry = model.index(0, 0, fit);
    const std::vector<REFERENCE_RECORD> fitEntries = referencesOf(model, fitEntry);
    REQUIRE(fitEntries.size() == 1);
    CHECK(fitEntries[0].field == 0);
    CHECK(fitEntries[0].width == 8);
    CHECK(fitEntries[0].encoding == ReferenceEncodings::PhysicalAddress);
    CHECK(fitEntries[0].value == topAddress(0x10000, 0x60));
    CHECK(fitEntries[0].notFound == 0);
    REQUIRE(resolveReference(&model, fitEntry, fitEntries[0], target));
    CHECK(target.item == dataFile);
    CHECK(target.offset == 0x18);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// LZMA data of a raw section that holds a FIT signature, as the code of modules that look for the FIT does
static const char compressedFitSignature[] =
    "\x5D\x00\x00\x01\x00\x44\x00\x00\x00\x00\x00\x00\x00\x00\x22\x00\x2C\x32\x62\x1F\xAB\xB8\x12\xF7"
    "\x01\x41\xC0\x83\x66\x92\x52\xF7\x12\x28\x8C\x9E\xF3\x3B\xEF\x42\x2A\x76\x39\x03\x35\x93\x4B\x97"
    "\xCB\x80\x30\x98\xEC\xCF\xB6\x19\xC4\xE7\xB2\x3F\xB1\xAE\xD5\x66\xEF\x55\x2E\x5F\xE3\x67\xB4\x4E"
    "\xDA\x64\x78\x68\x62\x13\x04\x0C\x2A\x69\xA6\xFF\xF4\xDD\x80\x00";

TEST_CASE("A FIT signature in packed data is no candidate for the FIT")
{
    // Unpacked data has no address that a FIT pointer could hold. The same signature in a raw file has one
    const std::string signature = "_FIT_   " + std::string(0x38, 'x');
    const std::string files[] = {
        ffsFile(0x46, EFI_FV_FILETYPE_FREEFORM,
                lzmaSection(std::string(compressedFitSignature, sizeof(compressedFitSignature) - 1))),
        ffsFile(0x46, EFI_FV_FILETYPE_RAW, signature)
    };
    for (size_t i = 0; i < 2; i++) {
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(topVolume(std::vector<std::string>(1, files[i])))) == U_SUCCESS);
        CHECK(hasMessage(parser, "FIT table candidate found") == (i == 1));
        bool unpacked = false;
        for (int j = 0; i == 0 && j < model.rowCount(model.index(0, 0)); j++)
            unpacked = unpacked || countItems(model, Types::Section, model.index(j, 0, model.index(0, 0))) == 2;
        CHECK(unpacked == (i == 0));
    }
}

// Two boot blocks of 64 KB with a FIT each, at the same offset. The pointer at the end of the first one is given
static UByteArray twoBootBlocks(const UINT32 secondPointer)
{
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair(topAddress(0x10000, 0), (UINT8)INTEL_FIT_TYPE_MICROCODE));
    const std::vector<std::string> files(1, ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    return toBytes(topVolume(files, secondPointer) + topVolume(files, topAddress(0x10000, 0x60)));
}

TEST_CASE("The FIT of the second boot block says which pointer leads to it")
{
    struct {
        UINT32 pointer;
        bool found;
        const char* info;
    } cases[] = { // Linked for the place the block has after a top swap, and for the one it has in the image
                  { topAddress(0x10000, 0x60), true,
                    "\nFIT address: FFFE0060h\nFIT address after a top swap: FFFF0060h\n"
                    "Second boot block's FIT pointer: FFFF0060h\n  Pointer address: FFFEFFC0h" },
                  { topAddress(0x20000, 0x60), true,
                    "\nFIT address: FFFE0060h\nSecond boot block's FIT pointer: FFFE0060h\n"
                    "  Pointer address: FFFEFFC0h" },
                  { topAddress(0x10000, 0x70), false, "Second boot block's FIT pointer" },
                  { 0xFFFFFFFF, false, "Second boot block's FIT pointer" }
    };
    for (const auto & test : cases) {
        CAPTURE(test.pointer);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = twoBootBlocks(test.pointer);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex fit = firstItem(model, Types::IntelFit);
        REQUIRE(fit.isValid());
        CHECK(model.base(fit) == 0x60);
        CHECK((str(model.info(fit)).find(test.info) != std::string::npos) == test.found);
        CHECK(hasMessage(parser, "FIT table candidate found, but not referenced") != test.found);
        // The processor uses the one of the topmost block
        CHECK(hasMessage(parser, "FIT found at address FFFF0060h"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// Four blocks of 64 KB: the manifests of the second boot block, the volume its boot policy covers, the second boot
// block and the topmost one. The policy covers the volume and, by its address after a top swap, the second block
struct SecondPolicyImage {
    // The FIT is in the second boot block, or behind the key manifest in the block of the manifests
    explicit SecondPolicyImage(const bool fitInBlock = true)
        : volume(topVolume(std::vector<std::string>(1, ffsFile(0x46, EFI_FV_FILETYPE_RAW, "backup"))))
    {
        const std::string keyManifest = keyManifestV1(keyManifestSignature65537);
        manifests.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, keyManifest));
        const UINT32 behind = (UINT32)(0x48 + ((manifests[0].size() + 7) & ~(size_t)7) + 0x18);
        std::vector<std::pair<UINT64, UINT8>> entries;
        entries.push_back(
            std::make_pair((UINT64)topAddress(0x40000, 0x60), (UINT8)INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST));
        // The FIT with three entries takes 48h bytes with the header of its file
        const UINT32 policyOffset = fitInBlock ? behind : behind + 0x48;
        entries.push_back(std::make_pair((UINT64)topAddress(0x40000, policyOffset),
                                         (UINT8)INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY));
        const std::string fit = ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries));
        if (fitInBlock) {
            secondBlock = topVolume(std::vector<std::string>(1, fit), topAddress(0x10000, 0x60));
        }
        else {
            manifests.push_back(fit);
            secondBlock = topVolume(std::vector<std::string>(), topAddress(0x40000, behind));
        }
        segments.push_back(std::make_pair(topAddress(0x30000, 0), 0x10000U));
        segments.push_back(std::make_pair(topAddress(0x10000, 0), 0x10000U));
    }

    UByteArray bytes() const
    {
        const std::string covered = volume + secondBlock;
        UINT8 hash[SHA256_HASH_SIZE];
        sha256(covered.data(), (unsigned long)covered.size(), hash);
        const std::string stored(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE);
        const HashList hashes(1, std::make_pair((UINT16)TCG_HASH_ALGORITHM_ID_SHA256, stored));
        const std::string policy = bootPolicyV2(TCG_HASH_ALGORITHM_ID_NULL, std::string(), hashes, segments);
        std::vector<std::string> files = manifests;
        files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, policy));
        return toBytes(topVolume(files) + covered + topVolume(std::vector<std::string>()));
    }

    std::vector<std::string> manifests; // The files in front of the policy
    std::string volume;
    std::string secondBlock;
    SegmentList segments;
};

static std::vector<INTEGRITY_RECORD> recordsOf(const TreeModel & model, const UModelIndex & item,
                                               const UINT8 mechanism)
{
    std::vector<INTEGRITY_RECORD> records;
    const std::vector<INTEGRITY_RECORD> all = integrityOf(model, item);
    for (size_t i = 0; i < all.size(); i++) {
        if (all[i].mechanism == mechanism)
            records.push_back(all[i]);
    }
    return records;
}

static std::vector<INTEGRITY_RECORD> secondIbbRecords(const TreeModel & model)
{
    return recordsOf(model, firstItem(model, Types::BootGuardBootPolicy), IntegrityMechanisms::BootGuardIbb);
}

static const char secondIbbMismatch[] = "Boot Guard IBB hash of the second boot block mismatch";

TEST_CASE("The boot policy of the second boot block covers the bytes that are at its addresses after a top swap")
{
    for (const bool fitInBlock : { true, false }) {
        CAPTURE(fitInBlock);
        const UByteArray image = SecondPolicyImage(fitInBlock).bytes();
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::BootGuardBootPolicy) == 1);
        const std::vector<INTEGRITY_RECORD> records = secondIbbRecords(model);
        REQUIRE(records.size() == 2);
        const UINT32 places[] = { 0x10000, 0x20000 };
        for (size_t i = 0; i < 2; i++) {
            CAPTURE(i);
            CHECK(records[i].mechanism == IntegrityMechanisms::BootGuardIbb);
            CHECK(records[i].result == IntegrityResults::Valid);
            CHECK(records[i].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
            CHECK(records[i].group == records[0].group);
            CHECK(records[i].offset == places[i]);
            CHECK(records[i].size == 0x10000);
        }
        CHECK(str(model.info(firstItem(model, Types::BootGuardBootPolicy)))
                  .find("\nIBB hash after a top swap: valid")
              != std::string::npos);
        CHECK_FALSE(hasMessage(parser, secondIbbMismatch));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The signatures and the keys of the second boot block's manifests are verified too")
{
    const UByteArray image = SecondPolicyImage().bytes();
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex keyManifest = firstItem(model, Types::BootGuardKeyManifest);
    const UModelIndex policy = firstItem(model, Types::BootGuardBootPolicy);
    REQUIRE(keyManifest.isValid());
    REQUIRE(policy.isValid());
    // The key manifest of the test is signed, the policy isn't, and the manifest has the hash of another key
    const std::vector<INTEGRITY_RECORD> manifestRecords =
        recordsOf(model, keyManifest, IntegrityMechanisms::KeyManifestSignature);
    REQUIRE(manifestRecords.size() == 1);
    CHECK(manifestRecords[0].result == IntegrityResults::Valid);
    CHECK(manifestRecords[0].offset == model.base(keyManifest));
    const std::vector<INTEGRITY_RECORD> policyRecords =
        recordsOf(model, policy, IntegrityMechanisms::BootPolicySignature);
    REQUIRE(policyRecords.size() == 1);
    CHECK(policyRecords[0].result == IntegrityResults::Invalid);
    CHECK(str(model.info(keyManifest)).find("\nKey manifest signature: valid") != std::string::npos);
    CHECK(str(model.info(policy)).find("\nBoot policy signature: invalid") != std::string::npos);
    const UModelIndex manifests[] = { keyManifest, policy };
    for (const UModelIndex & manifest : manifests)
        CHECK(str(model.info(manifest)).find("\nBoot policy key hash: invalid") != std::string::npos);
    // The Security tab is about the manifests that the processor reads first
    CHECK(str(parser.getSecurityInfo()).find("chain of trust") == std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A modified backup doesn't match the boot policy of the second boot block")
{
    UByteArray image = SecondPolicyImage().bytes();
    image[0x18000] = '\x5A'; // In the volume's free space
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> records = secondIbbRecords(model);
    REQUIRE(records.size() == 2);
    CHECK(records[0].result == IntegrityResults::Invalid);
    CHECK(records[1].result == IntegrityResults::Invalid);
    CHECK(messageLevel(parser, secondIbbMismatch) == MessageLevels::Warning);
    CHECK(
        str(model.info(firstItem(model, Types::BootGuardBootPolicy))).find("\nIBB hash after a top swap: invalid")
        != std::string::npos);
}

TEST_CASE("Without a backup, the boot policy of the second boot block protects nothing and is no fault")
{
    struct {
        std::string place;                 // What lies where the policy has the volume, or nothing for the volume
        std::pair<UINT32, UINT32> segment; // The first one of the policy
        const char* info;
    } cases[] = {
        { std::string(0x10000, '\xFF'), std::make_pair(topAddress(0x30000, 0), 0x10000U),
          "\nIBB hash after a top swap: not verified\n  no backup at FFFD0000h" },
        { std::string(0x10000, '\x5E'), std::make_pair(topAddress(0x30000, 0), 0x10000U),
          "\nIBB hash after a top swap: not verified\n  no backup at FFFD0000h" },
        // Outside of the image, and across the start of the second boot block, which the swap moves away
        { "", std::make_pair(topAddress(0x100000, 0), 0x10000U),
          "\nIBB hash after a top swap: not verified\n  the segment at FFF00000h isn't whole in the image" },
        { "", std::make_pair(topAddress(0x30000, 0x8000), 0x10000U),
          "\nIBB hash after a top swap: not verified\n  the segment at FFFD8000h isn't whole in the image" },
    };
    for (const auto & test : cases) {
        CAPTURE(test.info);
        SecondPolicyImage blocks;
        blocks.segments[0] = test.segment;
        UByteArray image = blocks.bytes();
        if (!test.place.empty())
            image = image.left(0x10000) + toBytes(test.place) + image.mid(0x20000);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(secondIbbRecords(model).empty());
        CHECK_FALSE(hasMessage(parser, secondIbbMismatch));
        CHECK_FALSE(hasMessage(parser, "IBB protected range"));
        CHECK(str(model.info(firstItem(model, Types::BootGuardBootPolicy))).find(test.info) != std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Too many segments in the boot policy of the second boot block aren't verified")
{
    SecondPolicyImage blocks;
    blocks.segments.insert(blocks.segments.end(), 70, blocks.segments[0]);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(blocks.bytes()) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, secondIbbMismatch));
    CHECK(str(model.info(firstItem(model, Types::BootGuardBootPolicy)))
              .find("\nIBB hash after a top swap: not verified\n  there is too much to hash")
          != std::string::npos);
}

TEST_CASE("A FIT entry outside the image is a reference that leads nowhere, and says so")
{
    // Below the image, above 4 GB, an unused entry, and a placeholder; the FIT file is at 48h
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(0x100000000ULL - 0x20000, (UINT8)INTEL_FIT_TYPE_MICROCODE));
    entries.push_back(std::make_pair(0x100001000ULL, (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    entries.push_back(std::make_pair(0ULL, (UINT8)INTEL_FIT_TYPE_EMPTY));
    entries.push_back(std::make_pair(0xFFFFFFFFULL, (UINT8)INTEL_FIT_TYPE_MICROCODE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, 0x48 + 0x18)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex fit = firstItem(model, Types::IntelFit);
    REQUIRE(model.rowCount(fit) == 4);
    const UINT64 values[] = { 0x100000000ULL - 0x20000, 0x100001000ULL };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::vector<REFERENCE_RECORD> references = referencesOf(model, model.index(i, 0, fit));
        REQUIRE(references.size() == 1);
        CHECK(references[0].field == 0);
        CHECK(references[0].value == values[i]);
        CHECK(references[0].notFound == 1);
    }
    // The unused entry and the placeholder hold no reference
    CHECK(referencesOf(model, model.index(2, 0, fit)).empty());
    CHECK(referencesOf(model, model.index(3, 0, fit)).empty());
    CHECK(hasMessage(parser, "FIT entry #1 of type 01h points to 00000000FFFE0000h, outside of the opened image"));
    CHECK(hasMessage(parser, "FIT entry #2 of type 07h points to 0000000100001000h, outside of the opened image"));
    CHECK(messageCount(parser, "outside of the opened image") == 2);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A FIT entry outside of an update capsule is a warning, as the capsule can have the flash in parts")
{
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(0x100000000ULL - 0x20000, (UINT8)INTEL_FIT_TYPE_MICROCODE));
    const std::vector<std::string> files(1, ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const std::string flash = topVolume(files, topAddress(0x10000, 0x48 + 0x18));
    const std::string capsule = uefiCapsule(std::string(EFI_CAPSULE_GUID.constData(), sizeof(EFI_GUID)), 0, flash);
    const char text[] = "FIT entry #1 of type 01h points to 00000000FFFE0000h, outside of the opened image";
    const std::pair<std::string, int> cases[] = { std::make_pair(flash, (int)MessageLevels::Error),
                                                  std::make_pair(capsule, (int)MessageLevels::Warning) };
    for (const std::pair<std::string, int> & image : cases) {
        CAPTURE(image.second);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image.first)) == U_SUCCESS);
        CHECK(messageLevel(parser, text) == image.second);
    }
}

TEST_CASE("A FIT entry without an address and a size is empty, and leads nowhere")
{
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(0ULL, (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    entries.push_back(std::make_pair(0ULL, (UINT8)INTEL_FIT_TYPE_DIAG_AC_MODULE));
    entries.push_back(std::make_pair(0ULL, (UINT8)INTEL_FIT_TYPE_EMPTY));
    std::string table = fitTable(entries, 0);
    put(table, 2 * sizeof(INTEL_FIT_ENTRY) + offsetof(INTEL_FIT_ENTRY, Size), 0x100, 3);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, table));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, 0x48 + 0x18)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex fit = firstItem(model, Types::IntelFit);
    REQUIRE(model.rowCount(fit) == 3);
    const UModelIndex empty = model.index(0, 0, fit);
    CHECK(str(model.info(empty)).find("Empty: Yes") != std::string::npos);
    CHECK(referencesOf(model, empty).empty());
    const UModelIndex damaged = model.index(1, 0, fit);
    CHECK(str(model.info(damaged)).find("Empty: Yes") == std::string::npos);
    CHECK(referencesOf(model, damaged).size() == 1);
    // The type of an unused entry says so already
    CHECK(str(model.info(model.index(2, 0, fit))).find("Empty: Yes") == std::string::npos);
    CHECK(messageCount(parser, "outside of the opened image") == 1);
    CHECK(hasMessage(parser, "FIT entry #2 of type 03h points to 0000000000000000h, outside of the opened image"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A FIT with more entries than any real one isn't followed")
{
    for (size_t count = 255; count <= 256; count++) {
        CAPTURE(count);
        const std::vector<std::pair<UINT64, UINT8>> entries(
            count, std::make_pair((UINT64)topAddress(0x20000, 0x60), (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
        std::vector<std::string> files;
        files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
        files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
        const UByteArray image = toBytes(topVolume(files, topAddress(0x20000, 0x88), 0x20000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const bool isFollowed = count == 255; // The header is an entry too
        CHECK(hasMessage(parser, "The FIT counts 257 entries, at most 256 are followed") == !isFollowed);
        CHECK(firstItem(model, Types::IntelFit).isValid() == isFollowed);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A FIT pointer at the end of the image goes on the item holding all of it")
{
    // The volume ends two bytes into the pointer 40h before the image's end: its last two bytes hold the low half,
    // the data after it the high half. The FIT file is at 70h, its table at 88h
    const size_t imageSize = 0x10000 + 0x3E;
    const UINT64 imageEndDiff = 0x100000000ULL - imageSize;
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(imageEndDiff + 0x60, (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    std::string volume = topVolume(files);
    const UINT32 fitAddress = (UINT32)(imageEndDiff + 0x88);
    put(volume, volume.size() - 2, fitAddress & 0xFFFF, 2);
    std::string tail(0x3E, '\x5A');
    put(tail, 0, fitAddress >> 16, 2);
    const UByteArray image = toBytes(volume + tail);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(hasMessage(parser, "the image ends at 4 GB"));
    const UModelIndex root = model.index(0, 0);
    const std::vector<REFERENCE_RECORD> pointer = referencesOf(model, root);
    REQUIRE(pointer.size() == 1);
    CHECK(pointer[0].field == imageSize - INTEL_FIT_POINTER_OFFSET);
    CHECK(pointer[0].value == fitAddress);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The pointer at the end of a flash without a volume top file is followed if it leads to a FIT")
{
    // The BIOS region is behind the descriptor and another region. The file with the FIT is the first in its
    // volume, so the table is 60h bytes into the region. The missing volume top file stays an error next to the
    // SEC core
    const UINT32 biosPlace = 0x2000;
    const UINT32 fitPlace = biosPlace + 0x60;
    const UINT32 flashSize = 0x10000;
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 2, 15));
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1,
        std::make_pair((UINT64)topAddress(flashSize, biosPlace + 0x48),
                       (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    files.push_back(ffsFile(0x21, EFI_FV_FILETYPE_SECURITY_CORE, teSection(0, 0, 0)));
    std::string flash = intelDescriptor(regions) + std::string(0x1000, '\x5A') + ffsVolume(files, 0x8000);
    REQUIRE(flash.find("_FIT_   ") == fitPlace);
    flash.resize(flashSize, '\0');
    put(flash, flashSize - INTEL_FIT_POINTER_OFFSET, topAddress(flashSize, fitPlace), 4);
    std::string other = flash;
    put(other, flashSize - INTEL_FIT_POINTER_OFFSET, topAddress(flashSize, fitPlace + 0x10), 4);
    // Only the descriptor says that the file is the whole flash. An update capsule can have it in parts, and then
    // its end tells nothing about the bytes further in front
    const std::string capsule = uefiCapsule(std::string(EFI_CAPSULE_GUID.constData(), sizeof(EFI_GUID)), 0, flash);
    const std::string images[] = { flash, other, flash.substr(biosPlace), capsule };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(images[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const bool isFollowed = i == 0;
        const std::vector<ADDRESS_MAPPING_RECORD> mappings = mappingsOf(model, model.index(0, 0));
        REQUIRE(mappings.empty() != isFollowed);
        if (isFollowed)
            CHECK(mappings[0].addressDiff == 0x100000000ULL - flashSize);
        CHECK(hasMessage(parser, "FIT found at address FFFF2060h") == isFollowed);
        CHECK(hasMessage(parser, "Not a single Volume Top File is found"));
        CHECK(referencesOf(model, firstItem(model, Types::IntelFitEntry)).empty() != isFollowed);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A FIT entry pointing at an area of FFh or 00h bytes finds it empty, not a manifest it can't parse")
{
    const std::vector<size_t> listed(1, 0);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(manifestImage(std::vector<std::string>(1, std::string(0x300, '\xFF')), listed,
                                       INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST))
            == U_SUCCESS);
    CHECK(hasMessage(parser, "Key Manifest area at base 88h is empty (FFh)"));
    CHECK_FALSE(hasMessage(parser, "Unable to parse Key Manifest"));
    CHECK(fitEntryInfo(model, 1).find("\nLocal offset: 00000018h\nArea: empty (FFh)\n") != std::string::npos);

    TreeModel policyModel;
    FfsParser policyParser(&policyModel);
    REQUIRE(policyParser.parse(manifestImage(std::vector<std::string>(1, std::string(0x300, '\0')), listed))
            == U_SUCCESS);
    CHECK(hasMessage(policyParser, "Boot Policy area at base 88h is empty (00h)"));
    CHECK_FALSE(hasMessage(policyParser, "Unable to parse Boot Policy"));

    // Other bytes are still a manifest that can't be parsed
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(manifestImage(std::vector<std::string>(1, std::string(0x300, 'x')), listed,
                                            INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST))
            == U_SUCCESS);
    CHECK(hasMessage(otherParser, "Unable to parse Key Manifest"));
    CHECK_FALSE(hasMessage(otherParser, "is empty"));
}

TEST_CASE("An ACM or Platform Boot Policy entry of a FIT pointing at an empty area says so too")
{
    const std::vector<size_t> listed(1, 0);
    const struct {
        UINT8 type;
        char byte;
        const char* empty;
        const char* unparsed;
    } cases[] = {
        { INTEL_FIT_TYPE_STARTUP_AC_MODULE, '\xFF', "ACM area at base 88h is empty (FFh)", "Unable to parse ACM" },
        { INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY, '\xFF', "Platform Boot Policy area at base 88h is empty (FFh)",
          "Platform Boot Policy doesn't fit in its item" },
        { INTEL_FIT_TYPE_STARTUP_AC_MODULE, '\x00', "ACM area at base 88h is empty (00h)", "Unable to parse ACM" },
        { INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY, '\x00', "Platform Boot Policy area at base 88h is empty (00h)",
          "Platform Boot Policy doesn't fit in its item" },
        { INTEL_FIT_TYPE_STARTUP_AC_MODULE, 'z', NULL, "Unable to parse ACM" },
        { INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY, 'z', NULL, "Platform Boot Policy doesn't fit in its item" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(manifestImage(std::vector<std::string>(1, std::string(0x300, cases[i].byte)), listed,
                                           cases[i].type))
                == U_SUCCESS);
        CHECK(hasMessage(parser, cases[i].unparsed) == (cases[i].empty == NULL));
        if (cases[i].empty != NULL)
            CHECK(hasMessage(parser, cases[i].empty));
        CHECK((fitEntryInfo(model, 1).find("\nArea: empty (") != std::string::npos) == (cases[i].empty != NULL));
    }
}

TEST_CASE("An ACM entry of a FIT that leads to a volume or to a FIT says that there is no ACM")
{
    const std::string filler(0x300, 'z');
    std::string volume = filler;
    put(volume, EFI_FV_SIGNATURE_OFFSET, EFI_FV_SIGNATURE, 4);
    std::string table = filler;
    put(table, 0, INTEL_FIT_SIGNATURE, 8);
    std::string damaged = filler;
    put(damaged, EFI_FV_SIGNATURE_OFFSET + 1, EFI_FV_SIGNATURE, 4);
    const struct {
        std::string area;
        const char* text; // Or NULL for a module that can't be read
    } cases[] = {
        { volume, "ACM entry of the FIT leads to a volume at base 88h, and there is no ACM" },
        { table, "ACM entry of the FIT leads to a FIT at base 88h, and there is no ACM" },
        { damaged, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(manifestImage(std::vector<std::string>(1, cases[i].area), std::vector<size_t>(1, 0),
                                           INTEL_FIT_TYPE_STARTUP_AC_MODULE))
                == U_SUCCESS);
        const bool other = cases[i].text != NULL;
        CHECK(hasMessage(parser, "Unable to parse ACM") == !other);
        CHECK((fitEntryInfo(model, 1).find(", no ACM") != std::string::npos) == other);
        if (other)
            CHECK(hasMessage(parser, cases[i].text));
    }
}

TEST_CASE("The area of a FIT entry shorter than 1000h bytes is empty whatever follows it")
{
    const std::vector<size_t> listed(1, 0);
    const std::vector<std::string> areas(1, std::string(0x200, '\xFF') + std::string(0x100, 'x'));
    const UINT8 types[] = { INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST, INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY };
    const char* names[] = { "Key Manifest", "Boot Policy" };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(manifestImage(areas, listed, types[i], 0x200)) == U_SUCCESS);
        CHECK(hasMessage(parser, (std::string(names[i]) + " area at base 88h is empty (FFh)").c_str()));

        // An entry that covers the other bytes doesn't point at an empty area
        TreeModel longModel;
        FfsParser longParser(&longModel);
        REQUIRE(longParser.parse(manifestImage(areas, listed, types[i], 0x201)) == U_SUCCESS);
        CHECK(hasMessage(longParser, (std::string("Unable to parse ") + names[i]).c_str()));
    }
}

TEST_CASE("A FIT listing one Boot Policy twice is wrong, and the policy is checked once")
{
    const UByteArray image =
        manifestImage(std::vector<std::string>(1, ibbPolicy(1, true)), std::vector<size_t>(2, 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> integrity = ibbRecords(model, 1);
    REQUIRE(integrity.size() == 1);
    CHECK(integrity[0].offset == 0x60);
    CHECK(integrity[0].size == 0x10);
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK(hasMessage(parser, "The FIT lists 2 Boot Policies where one is allowed"));
    CHECK_FALSE(hasMessage(parser, "they differ"));
    CHECK_FALSE(hasMessage(parser, "hash mismatch"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Two copies of one Boot Policy the FIT lists are checked once")
{
    std::vector<size_t> listed;
    listed.push_back(0);
    listed.push_back(1);
    const UByteArray image = manifestImage(std::vector<std::string>(2, ibbPolicy(1, true)), listed);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ibbRecords(model, 1).size() == 1);
    CHECK(integrityOf(model, fitTarget(model, 2)).empty());
    CHECK(hasMessage(parser, "The FIT lists 2 Boot Policies where one is allowed"));
    CHECK_FALSE(hasMessage(parser, "they differ"));
    CHECK_FALSE(hasMessage(parser, "hash mismatch"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Of two different Boot Policies the FIT lists, none is checked")
{
    // Which one the ACM and CSME take is theirs to decide, so neither the wrong hash nor the right one counts
    std::vector<std::string> policies;
    policies.push_back(ibbPolicy(1, false));
    policies.push_back(ibbPolicy(1, true));
    std::vector<size_t> listed;
    listed.push_back(0);
    listed.push_back(1);
    const UByteArray image = manifestImage(policies, listed);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(integrityOf(model, fitTarget(model, 1)).empty());
    CHECK(integrityOf(model, fitTarget(model, 2)).empty());
    CHECK(hasMessage(parser,
                     "The FIT lists 2 Boot Policies where one is allowed, and they differ, so none is "
                     "checked"));
    CHECK_FALSE(hasMessage(parser, "hash mismatch"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Manifests the FIT lists with a wrong size are compared as a whole")
{
    const std::string manifest = keyManifestV2();
    std::string other = manifest;
    other[0x24] ^= 1; // The hash in it
    const std::string seconds[] = { manifest, other };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::vector<std::string> manifests = { manifest, seconds[i] };
        // The size ends in front of the hash
        const UByteArray image = manifestImage(manifests, { 0, 1 }, INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST, 0x10);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(hasMessage(parser, "The FIT lists 2 Key Manifests where one is allowed"));
        CHECK(hasMessage(parser, "they differ") == (i == 1));
    }
}

TEST_CASE("A FIT entry that leads into a manifest lists another one than that at its start")
{
    UByteArray image = manifestImage(std::vector<std::string>(1, keyManifestV2()), { 0, 0 },
                                     INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST);
    const int fit = image.indexOf(UByteArray("_FIT_   "));
    REQUIRE(fit >= 0);
    const int secondAddress = fit + 2 * (int)sizeof(INTEL_FIT_ENTRY);
    image[secondAddress] = (char)(image.at(secondAddress) + 0x10);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(model.type(fitTarget(model, 2)) == Types::BootGuardKeyManifest);
    CHECK(hasMessage(parser, "they differ"));
}

TEST_CASE("A FIT listing more than one Key Manifest is wrong, whether they are the same or not")
{
    const std::string manifest = keyManifestV2();
    std::string other = manifest;
    other[0x24] ^= 1; // The hash in it
    const std::string several = "The FIT lists 2 Key Manifests where one is allowed";
    const struct {
        std::string second;
        std::vector<size_t> listed;
        const char* messages; // About the FIT, the first one says where it is
        std::string text;
    } cases[] = {
        { manifest, { 0 }, "FIT-014 info\n", "" },
        { manifest, { 0, 0 }, "FIT-014 info\nFIT-007 error\n", several },
        { manifest, { 0, 1 }, "FIT-014 info\nFIT-007 error\n", several },
        { other, { 0, 1 }, "FIT-014 info\nFIT-007 error\n", several + ", and they differ, so none is checked" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::vector<std::string> manifests(1, manifest);
        manifests.push_back(cases[i].second);
        const UByteArray image = manifestImage(manifests, cases[i].listed, INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messagesAbout(parser, firstItem(model, Types::IntelFit)) == cases[i].messages);
        CHECK(hasMessage(parser, "they differ") == (i == 3));
        if (!cases[i].text.empty())
            CHECK(hasMessage(parser, cases[i].text));
        // Every entry leads to its manifest all the same
        for (size_t k = 0; k < cases[i].listed.size(); k++)
            CHECK(model.type(fitTarget(model, (int)k + 1)) == Types::BootGuardKeyManifest);
    }
}

// A volume ending at 4 GB: a data file with the body given at 60h, a Boot Guard v2 policy file whose PMDA lists
// that body under the tag given, and a FIT listing the policy, an OEM entry of type 4Eh at the body and of its
// size, and one of type 4Fh at the policy
static UByteArray pmdaRegionImage(const std::string & tag, const std::string & body)
{
    const std::string policy =
        bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA384, std::string(48, 'Z'), HashList(), SegmentList(),
                     pmdaElement(tag, topAddress(0x10000, 0x60), (UINT32)body.size()));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, body));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, policy));
    const size_t policyOffset = 0x48 + ((0x18 + body.size() + 7) & ~(size_t)7) + 0x18;
    const size_t fitOffset = policyOffset + ((policy.size() + 7) & ~(size_t)7) + 0x18;
    const UINT8 policyType = INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY;
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, policyOffset), policyType));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)0x4E));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, policyOffset), (UINT8)0x4F));
    std::string fit = fitTable(entries, (UINT32)policy.size());
    put(fit, 16 * 2 + 8, body.size(), 3);
    put(fit, 16 * 3 + 8, 0x10, 3);
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fit));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("An OEM FIT entry is named after the PMDA region at its address and size, or by its type's range")
{
    const UByteArray image = pmdaRegionImage("_DXE", std::string(16, 'x'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(model.name(fitEntry(model, 2)) == UString("PMDA region _DXE"));
    CHECK(commonResult(model, IntegrityMechanisms::MicrosoftPmda) == IntegrityResults::Invalid);
    CHECK(fitEntryInfo(model, 2).find("\nType: 4Eh\n") != std::string::npos);
    CHECK(fitEntryInfo(model, 2).find("\nLocal offset: 00000018h\n") != std::string::npos);
    CHECK(model.name(fitEntry(model, 3)) == UString("Platform Manufacturer 4Fh"));
    CHECK(fitEntryInfo(model, 3).find("\nLocal offset: 00000000h\n") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A FIT in a raw area is a table with an item for each entry")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, update));
    const size_t fitOffset = 0x48 + ((files[0].size() + 7) & ~(size_t)7) + 0x18 + 0x10;
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_MICROCODE));
    entries.push_back(std::make_pair((UINT64)0, (UINT8)INTEL_FIT_TYPE_EMPTY));
    // The pointer leads to the first table, nothing to the second
    const std::string table = fitTable(entries);
    files.push_back(
        ffsFile(0x46, EFI_FV_FILETYPE_RAW, std::string(0x10, '\x5A') + table + std::string(8, '\x3C')));
    files.push_back(ffsFile(0x45, EFI_FV_FILETYPE_RAW, table + std::string(8, '\x3C')));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    const UModelIndex volume = firstItem(model, Types::Volume);
    const UModelIndex fitFile = model.index(1, 0, volume);
    REQUIRE(model.rowCount(fitFile) == 3);
    const UModelIndex tableItem = model.index(1, 0, fitFile);
    CHECK(model.type(tableItem) == Types::IntelFit);
    CHECK(model.name(tableItem) == UString("FIT"));
    CHECK(model.text(tableItem).isEmpty());
    CHECK(model.header(tableItem).size() == 0x10);
    CHECK(str(model.info(tableItem)).find("Entry count: 2\n") != std::string::npos);
    REQUIRE(model.rowCount(tableItem) == 2);
    const UModelIndex entryItem = model.index(0, 0, tableItem);
    CHECK(model.type(entryItem) == Types::IntelFitEntry);
    CHECK(model.name(entryItem) == UString("Microcode"));
    CHECK(str(model.info(entryItem)).find(str(usprintf("Address: %016" PRIX64 "h", entries[0].first)))
          != std::string::npos);

    // The entry leads to the update, and shows its fields and its size, which the entry itself leaves out
    CHECK(model.type(fitTarget(model, 1)) == Types::IntelMicrocode);
    const std::string entryInfo = fitEntryInfo(model, 1);
    CHECK(entryInfo.find("\nSize: 1h (1)\n") != std::string::npos);
    CHECK(entryInfo.find("\nComponent size: 400h (1024)\n"
                         "CPU signature: 000906A3h\nRevision: 00000000h\nDate: 2020-06-15\n")
          != std::string::npos);
    // An entry that leads nowhere shows only its own fields
    CHECK(fitEntryInfo(model, 2).find("\nChecksum: 00h, not used\n") != std::string::npos);
    CHECK(fitEntryInfo(model, 2).find("Local offset") == std::string::npos);
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, entryItem);
    REQUIRE(references.size() == 1);
    CHECK(references[0].field == 0);

    // The table nothing points to is shown the same way
    const UModelIndex otherFile = model.index(2, 0, volume);
    REQUIRE(model.rowCount(otherFile) == 2);
    CHECK(model.type(model.index(0, 0, otherFile)) == Types::IntelFit);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A FIT is shown outside of files and in a padding file")
{
    const std::vector<std::pair<UINT64, UINT8>> entries(1, std::make_pair((UINT64)0, (UINT8)INTEL_FIT_TYPE_EMPTY));
    const std::string table = fitTable(entries);
    const std::vector<std::string> files(1, ffsFile(0x22, EFI_FV_FILETYPE_PAD, table + std::string(8, '\x3C')));
    const UByteArray image =
        toBytes(table + std::string(0x1000 - table.size(), '\xFF') + ffsVolume(files, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::IntelFit) == 2);
    const UModelIndex second = firstItem(model, Types::IntelFit, firstItem(model, Types::Volume));
    const UModelIndex tables[] = { firstItem(model, Types::IntelFit), second };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        REQUIRE(tables[i].isValid());
        const int tableBase = i == 0 ? 0 : 0x1000 + 0x48 + 0x18;
        CHECK(model.base(tables[i]) == tableBase);
    }
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The FIT signature alone makes no table")
{
    std::vector<std::pair<UINT64, UINT8>> entries(2, std::make_pair((UINT64)0, (UINT8)INTEL_FIT_TYPE_EMPTY));
    const std::string table = fitTable(entries);
    std::string version = table;
    std::string type = table;
    std::string size = table;
    std::string header = table;
    std::string count = table;
    put(version, 12, 0x4C3B, 2);
    version.append(16, '\0');
    type[14] = 0x0D;
    put(size, 8, 5, 3);
    header[0x1E] = 0;
    put(count, 8, 1, 3);
    // More entries than any real table has would only fill the tree
    const std::string large = fitTable(std::vector<std::pair<UINT64, UINT8>>(256, entries[0]));
    const std::string broken[] = { version, type, size, header, count, large };
    for (size_t i = 0; i < sizeof(broken) / sizeof(broken[0]); i++) {
        CAPTURE(i);
        const std::vector<std::string> files(1, ffsFile(0x46, EFI_FV_FILETYPE_RAW, broken[i]));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume(files, 0x2000))) == U_SUCCESS);
        CHECK(countItems(model, Types::IntelFit) == 0);
    }
}

// A boot block of 64 KB with an update at 60h and a FIT at 478h, which has an entry with the address given
static std::string blockWithMicrocode(const UINT32 entryAddress, const UINT32 pointer)
{
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair((UINT64)entryAddress, (UINT8)INTEL_FIT_TYPE_MICROCODE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, microcodeUpdate(0x3D0, 0x400)));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    return topVolume(files, pointer);
}

// Two such blocks, with the pointer at the end of the first one
static UByteArray twoBlocksWithMicrocode(const UINT32 entryAddress, const UINT32 secondPointer,
                                         const UINT32 topEntryAddress)
{
    return toBytes(blockWithMicrocode(entryAddress, secondPointer)
                   + blockWithMicrocode(topEntryAddress, topAddress(0x10000, 0x478)));
}

TEST_CASE("The entries of a FIT that the processor doesn't read by itself lead to their updates too")
{
    const UINT32 inTopBlock = topAddress(0x10000, 0x60);
    const UINT32 inSecondBlock = topAddress(0x20000, 0x60);
    const struct {
        UINT32 entry;
        UINT32 pointer;
        UINT32 topEntry; // Of the FIT that the processor reads
        UINT8 encoding;  // Of both references, 0 for none of the pointer
        UINT32 target;   // In the image
        size_t pins;     // Of the update in the second block
        size_t paths;    // Of the FIT there
    } cases[] = {
        // The processor reads this FIT after a top swap only, and finds the second block's update then
        { inTopBlock, topAddress(0x10000, 0x478), inTopBlock, ReferenceEncodings::SwappedPhysicalAddress, 0x60, 0,
          1 },
        { inSecondBlock, topAddress(0x10000, 0x478), inSecondBlock, ReferenceEncodings::SwappedPhysicalAddress,
          0x10060, 0, 1 },
        { inTopBlock, topAddress(0x20000, 0x478), inTopBlock, ReferenceEncodings::PhysicalAddress, 0x10060, 1, 1 },
        { inSecondBlock, topAddress(0x20000, 0x478), inSecondBlock, ReferenceEncodings::PhysicalAddress, 0x60, 0,
          1 },
        // Nothing points to this one, but it lies in a copy of the top block and belongs to the update there
        { inTopBlock, 0, inTopBlock, 0, 0x60, 0, 0 },
        // Nothing tells who reads this one, so it doesn't tell how firmware finds an update either
        { inSecondBlock, 0, inTopBlock, 0, 0x60, 1, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = twoBlocksWithMicrocode(cases[i].entry, cases[i].pointer, cases[i].topEntry);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex fit = firstItem(model, Types::IntelFit);
        REQUIRE(model.base(fit) == 0x478);
        const UModelIndex entry = model.index(0, 0, fit);
        const std::vector<REFERENCE_RECORD> references = referencesOf(model, entry);
        REQUIRE(references.size() == 1);
        ReferenceTarget target;
        REQUIRE(resolveReference(&model, entry, references[0], target));
        CHECK(model.type(target.item) == Types::IntelMicrocode);
        CHECK(model.base(target.item) == cases[i].target);
        CHECK(target.offset == 0);
        CHECK(recoveryPathCount(model, fit, RecoveryPathReasons::Fit) == cases[i].paths);
        const UModelIndex update = firstItem(model, Types::IntelMicrocode);
        REQUIRE(model.base(update) == 0x60);
        CHECK(pinCount(model, update, PinReasons::NotUnderstood, NotUnderstoodCauses::UnknownPointer)
              == cases[i].pins);

        const UModelIndex vtf = model.findByBase(0xFFC0);
        const std::vector<REFERENCE_RECORD> pointers = referencesOf(model, vtf);
        const size_t pointerCount = cases[i].encoding == 0 ? 0 : 1;
        REQUIRE(pointers.size() == pointerCount);
        if (!pointers.empty()) {
            CHECK(references[0].encoding == cases[i].encoding);
            CHECK(pointers[0].encoding == cases[i].encoding);
            CHECK(pointers[0].purpose == ReferencePurposes::FitPointer);
            CHECK(pointers[0].field == 0xFFC0 - model.base(vtf));
            REQUIRE(resolveReference(&model, vtf, pointers[0], target));
            CHECK(target.item == fit);
            CHECK(target.offset == 0);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A FIT that nothing points to has references only to whole updates")
{
    const UINT32 addresses[] = { topAddress(0x20000, 0x60), topAddress(0x20000, 0xA0), topAddress(0x20000, 0x900),
                                 0x1000, 0xFFFFFFFF };
    for (size_t i = 0; i < sizeof(addresses) / sizeof(addresses[0]); i++) {
        CAPTURE(i);
        const UByteArray image = twoBlocksWithMicrocode(addresses[i], 0, addresses[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex entry = fitEntry(model, 1);
        const size_t expected = i == 0 ? 1 : 0;
        CHECK(referencesOf(model, entry).size() == expected);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Microcode that no FIT entry names is pinned, as nothing tells how firmware finds it")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, update + update));
    files.push_back(
        ffsFile(0x46, EFI_FV_FILETYPE_RAW,
                fitTable(std::vector<std::pair<UINT64, UINT8>>(
                    1, std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_MICROCODE)))));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, 0x48 + 0x18 + 0x800 + 0x18)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex file = firstItem(model, Types::File);
    REQUIRE(model.rowCount(file) == 2);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        REQUIRE(model.type(model.index(i, 0, file)) == Types::IntelMicrocode);
        const size_t pins = pinCount(model, model.index(i, 0, file), PinReasons::NotUnderstood,
                                     NotUnderstoodCauses::UnknownPointer);
        const size_t expected = i == 0 ? 0 : 1;
        CHECK(pins == expected);
    }
}

TEST_CASE("An OEM FIT entry at a whole microcode update is read as one, and one with a bad checksum isn't")
{
    // The good update's file body is at 60h, the broken one's at 478h, and the FIT's at 890h
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    std::string broken = update;
    broken[0x100] ^= 1;
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, update));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, broken));
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)0x70));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x478), (UINT8)0x70));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, 0)));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, 0x890)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(model.name(fitEntry(model, 1)) == UString("Microcode"));
    const std::string info = fitEntryInfo(model, 1);
    CHECK(info.find("\nType: 70h\n") != std::string::npos);
    CHECK(info.find("\nComponent size: 400h (1024)\n"
                    "CPU signature: 000906A3h\nRevision: 00000000h\nDate: 2020-06-15\n")
          != std::string::npos);
    CHECK(model.name(fitEntry(model, 2)) == UString("Platform Manufacturer 70h"));
    CHECK(fitEntryInfo(model, 2).find("Component size") == std::string::npos);
    CHECK(fitEntryInfo(model, 2).find("\nLocal offset: 00000000h\n") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The OEM FIT entry of a _FBM region shows the ranges its table lists, if the region holds them")
{
    std::string fbm(8 + 2 * 16, '\0');
    put(fbm, 0, 2, 8);
    put(fbm, 8, 0xFF000000, 8);
    put(fbm, 16, 0x3C000, 8);
    put(fbm, 24, 0xFF040000, 8);
    put(fbm, 32, 0x40000, 8);
    const UByteArray image = pmdaRegionImage("_FBM", fbm);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(model.name(fitEntry(model, 2)) == UString("PMDA region _FBM"));
    CHECK(fitEntryInfo(model, 2).find("\nLocal offset: 00000018h\nRanges: 2\n"
                                      "  Address: FF000000h, Size: 3C000h\n"
                                      "  Address: FF040000h, Size: 40000h\n")
          != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A count of three pairs in a region of two
    std::string tooMany = fbm;
    put(tooMany, 0, 3, 8);
    TreeModel tooManyModel;
    FfsParser tooManyParser(&tooManyModel);
    REQUIRE(tooManyParser.parse(pmdaRegionImage("_FBM", tooMany)) == U_SUCCESS);
    CHECK(fitEntryInfo(tooManyModel, 2).find("\nRanges: 3, more than the region holds\n") != std::string::npos);
}

TEST_CASE("A FIT entry shows a startup module's size in bytes, which its Size field counts in units of 16")
{
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(
        std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_BIOS_POLICY));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(0x800, 'x')));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, 0x80)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files, topAddress(0x10000, 0x878)))) == U_SUCCESS);
    CHECK(fitEntryInfo(model, 1).find("\nSize: 80h (128)\n") != std::string::npos);
    CHECK(fitEntryInfo(model, 1).find("\nComponent size: 800h (2048)\n") != std::string::npos);
    CHECK(fitEntryInfo(model, 2).find("\nSize: 80h (128)\n") != std::string::npos);
    CHECK(fitEntryInfo(model, 2).find("Component size") == std::string::npos);
}

TEST_CASE("A FIT inside of an executable is a table between paddings with the rest of the executable")
{
    // The tables start at 100h of the volume, and lie in the executable of the file at 48h
    const size_t volumeSize = 0x10000;
    const size_t executableOffset = 0x48 + 0x18 + 4;
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(volumeSize, 0x48), (UINT8)INTEL_FIT_TYPE_MICROCODE));
    entries.push_back(std::make_pair(0xFFFFFFFFULL, (UINT8)INTEL_FIT_TYPE_EMPTY));
    const std::string fit = fitTable(entries);
    const struct {
        bool te;
        size_t behind; // Bytes behind the table
        char fill;     // Their value
        UINT8 subtype; // Of the padding they are
    } cases[] = {
        { false, 0x40, 'x', Subtypes::DataPadding },
        { true, 0x40, 'x', Subtypes::DataPadding },
        { false, 0x40, '\0', Subtypes::ZeroPadding },
        { true, 0, 'x', 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string section = cases[i].te ? teSection(0, 0x28, 0) : pe32Section(0, 0, 0);
        std::string executable = section.substr(4);
        executable.resize(0x200 - executableOffset, 'x');
        executable += fit + std::string(cases[i].behind, cases[i].fill);
        std::vector<std::string> files;
        const int sectionType = cases[i].te ? EFI_SECTION_TE : EFI_SECTION_PE32;
        files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_PEIM, ffsSection(sectionType, executable)));
        // The second time around the pointer leads elsewhere, and the executable stays whole
        for (int j = 0; j < 2; j++) {
            CAPTURE(j);
            const int fitOffset = j == 0 ? 0x200 : 0x210;
            const UByteArray image = toBytes(topVolume(files, topAddress(volumeSize, fitOffset), volumeSize));
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            CHECK(ParserInvariants(&model).verify(image).empty());
            const UModelIndex fitItem = firstItem(model, Types::IntelFit);
            REQUIRE(fitItem.isValid() == (j == 0));
            if (j == 1) {
                const UModelIndex whole = model.findByBase(0x200);
                CHECK(model.type(whole) == Types::Section);
                CHECK(model.rowCount(whole) == 0);
                continue;
            }
            const UModelIndex parent = model.parent(fitItem);
            CHECK(model.type(parent) == Types::Section);
            const int sectionChildren = cases[i].behind > 0 ? 3 : 2;
            REQUIRE(model.rowCount(parent) == sectionChildren);
            const UModelIndex first = model.index(0, 0, parent);
            CHECK(model.type(first) == Types::Padding);
            CHECK(model.subtype(first) == Subtypes::DataPadding);
            CHECK(model.offset(first) == 4);
            CHECK(model.fullSize(first) == 0x200 - executableOffset);
            CHECK(fitItem.row() == 1);
            CHECK(model.base(fitItem) == 0x200);
            CHECK(model.fullSize(fitItem) == fit.size());
            CHECK(str(model.info(fitItem)).find("FIT address: FFFF0200h") != std::string::npos);
            CHECK(countMessages(parser, "FIT found at address FFFF0200h", fitItem) == 1);
            REQUIRE(model.rowCount(fitItem) == 2);
            CHECK(str(model.name(model.index(0, 0, fitItem))) == "Microcode");
            if (cases[i].behind > 0) {
                const UModelIndex last = model.index(2, 0, parent);
                CHECK(model.type(last) == Types::Padding);
                CHECK(model.subtype(last) == cases[i].subtype);
                CHECK(model.fullSize(last) == cases[i].behind);
            }
            CHECK_FALSE(hasMessage(parser, "not found in the image"));
        }
    }
}

TEST_CASE("A FIT behind the files of a volume is an item of the volume")
{
    const std::vector<std::pair<UINT64, UINT8>> entries(1, std::make_pair((UINT64)0, (UINT8)INTEL_FIT_TYPE_EMPTY));
    const std::string table = fitTable(entries);
    std::string volume =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "Test")), 0x1000);
    volume.replace(0x800, table.size(), table);
    const UByteArray image = toBytes(volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::IntelFit);
    REQUIRE(item.isValid());
    CHECK(model.base(item) == 0x800);
    CHECK(model.type(item.parent()) == Types::Volume);
    CHECK_FALSE(unknownVolumeData(parser));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A damaged FIT the pointer leads to is an error on the item it is in")
{
    const size_t header = 0;
    const size_t secondEntry = 2 * sizeof(INTEL_FIT_ENTRY);
    const size_t sizeField = 8;
    const size_t typeField = offsetof(INTEL_FIT_ENTRY, Version) + sizeof(UINT16);
    const struct {
        size_t offset;
        UINT32 value;
        size_t size;
        UINT32 message;
    } cases[] = {
        { header + sizeField, 0xFFFFFF, 3, FitMessages::TableTooBig },
        { header + sizeField, 0, 3, FitMessages::HeaderSizeZero },
        { header + typeField, INTEL_FIT_TYPE_MICROCODE, 1, FitMessages::HeaderTypeInvalid },
        { secondEntry + typeField, INTEL_FIT_TYPE_HEADER, 1, FitMessages::SecondHeader },
    };
    const std::vector<std::pair<UINT64, UINT8>> entries(2, std::make_pair((UINT64)0, (UINT8)INTEL_FIT_TYPE_EMPTY));
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string table = fitTable(entries);
        put(table, cases[i].offset, cases[i].value, cases[i].size);
        const std::vector<std::string> files(1, ffsFile(0x46, EFI_FV_FILETYPE_RAW, table));
        const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, 0x60)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK_FALSE(firstItem(model, Types::IntelFit).isValid());
        const int position = messagePosition(parser, cases[i].message);
        REQUIRE(position >= 0);
        const Message message = parser.getMessages()[position];
        CHECK(message.level == MessageLevels::Error);
        CHECK((message.index == firstItem(model, Types::File)));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A startup ACM without a key manifest is told on the ACM that was read")
{
    // The ACM is at 60h, and the second entry leads to other data behind it
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
    const std::string other(0x100, 'z');
    const size_t otherOffset = 0x48 + ((0x18 + acm.size() + 7) & ~(size_t)7) + 0x18;
    const size_t fitOffset = otherOffset + other.size() + 0x18;
    const UINT8 type = INTEL_FIT_TYPE_STARTUP_AC_MODULE;
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), type));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, otherOffset), type));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, acm));
    files.push_back(ffsFile(0x48, EFI_FV_FILETYPE_RAW, other));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files, topAddress(0x10000, fitOffset)))) == U_SUCCESS);
    CHECK(hasMessage(parser, "Unable to parse ACM"));
    const int position = messagePosition(parser, BootGuardMessages::AcmWithoutKeyManifest);
    REQUIRE(position >= 0);
    CHECK((parser.getMessages()[position].index == fitTarget(model, 1)));
}

TEST_SUITE_END();

}
