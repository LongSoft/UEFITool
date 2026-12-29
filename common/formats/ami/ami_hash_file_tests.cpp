/* ami_hash_file_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of AMI's files with the hashes of protected ranges.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../integritychecks.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "ami_hash_file.h"

namespace {

TEST_SUITE_BEGIN("ami_hash_file");

// An AMI hash file holding the entries in a raw section, compressed or not
static std::string amiHashFile(const std::string & entries, const bool compressed)
{
    const std::string section = ffsSection(EFI_SECTION_RAW, entries);
    const std::string body = compressed ? zlibSection(section) : section;
    return ffsFileWithGuid(std::string(AMI_HASH_FILE_GUID.constData(), 16), EFI_FV_FILETYPE_FREEFORM, body);
}

// Two AMI v2 entries for the 16 body bytes of a data file at 48h: the right hash, then a wrong one
static std::vector<std::string> amiV2HashedFiles(const bool compressed)
{
    const std::string data(16, 'x');
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.data(), (unsigned long)data.size(), hash);
    const std::string good(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE);
    const std::string entries = hashEntry(good, topAddress(0x10000, 0x60), 0x10)
        + hashEntry(std::string(SHA256_HASH_SIZE, '\x5A'), topAddress(0x10000, 0x60), 0x10);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(amiHashFile(entries, compressed));
    return files;
}

// These data at offset 0, then a volume ending at 4 GB with an AMI v1 hash file, whose hash over the given size is
// wrong
static UByteArray amiV1ImageWith(const std::string & front, const UINT32 hashedSize)
{
    std::string hashFile = std::string(SHA256_HASH_SIZE, '\x5A') + std::string(4, '\0');
    put(hashFile, SHA256_HASH_SIZE, hashedSize, 4);
    return toBytes(front + topVolume({ amiHashFile(hashFile, false) }));
}

// The same behind a volume holding a DXE core, with its files ending at 400h
static UByteArray amiV1Image(const UINT32 hashedSize, const UByteArray & coreGuid = EFI_DXE_CORE_GUID,
                             const UINT8 coreType = EFI_FV_FILETYPE_DXE_CORE)
{
    const std::string dxeCore =
        ffsFileWithGuid(std::string(coreGuid.constData(), 16), coreType,
                        ffsSection(EFI_SECTION_RAW, std::string(0x400 - 0x48 - 0x18 - 4, 'd')));
    return amiV1ImageWith(ffsVolume({ dxeCore }, 0x1000), hashedSize);
}

TEST_CASE("An AMI v2 hash file records the bytes each of its hashes covers")
{
    const UByteArray image = toBytes(topVolume(amiV2HashedFiles(false)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex hashFile = model.index(1, 0, firstItem(model, Types::Volume));
    REQUIRE(model.rowCount(hashFile) == 1);
    const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, model.index(0, 0, hashFile));
    REQUIRE(integrity.size() == 2);
    for (size_t i = 0; i < integrity.size(); i++) {
        CHECK(integrity[i].mechanism == IntegrityMechanisms::AmiV2);
        CHECK(integrity[i].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
        CHECK(integrity[i].offset == 0x60);
        CHECK(integrity[i].size == 0x10);
    }
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK(integrity[1].result == IntegrityResults::Invalid);
    CHECK(integrity[0].group != integrity[1].group);
    CHECK(storedHashes(model, model.index(0, 0, hashFile), image)
          == "SHA-256 at 4h over 60h+10h: right\n"
             "SHA-256 at 2Ch over 60h+10h: wrong\n");
    CHECK(hasMessage(parser, "AMI v2 protected range [60h:70h] hash mismatch"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An AMI v3 hash file has one stored hash for all of its ranges together")
{
    const std::string data = std::string(16, 'x') + std::string(16, 'y');
    const std::string covered = data.substr(16) + data.substr(0, 16);
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(covered.data(), (unsigned long)covered.size(), hash);
    std::string hashFile = std::string(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE)
        + std::string(sizeof(AMI_HASH_FILE_V3) - SHA256_HASH_SIZE, '\0');
    put(hashFile, offsetof(AMI_HASH_FILE_V3, SegmentAddresses), topAddress(0x10000, 0x70), 4);
    put(hashFile, offsetof(AMI_HASH_FILE_V3, SegmentSizes), 0x10, 4);
    put(hashFile, offsetof(AMI_HASH_FILE_V3, NestedVolumeAddress), topAddress(0x10000, 0x60), 4);
    put(hashFile, offsetof(AMI_HASH_FILE_V3, NestedVolumeSize), 0x10, 4);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(amiHashFile(hashFile, false));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex file = model.index(1, 0, firstItem(model, Types::Volume));
    CHECK(storedHashes(model, model.index(0, 0, file), image) == "SHA-256 at 4h over 70h+10h 60h+10h: right\n");
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A hash file in decompressed data gets records of the ranges in the image that it covers")
{
    const UByteArray image = toBytes(topVolume(amiV2HashedFiles(true)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(hasMessage(parser, "AMI v2 protected range [60h:70h] hash mismatch"));
    const std::vector<IntegrityCheck> checks = integrityChecks(&model);
    REQUIRE(checks.size() == 2);
    CHECK_FALSE(model.inImage(checks[0].item));
    const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, checks[0].item);
    REQUIRE(integrity.size() == 2);
    for (size_t i = 0; i < integrity.size(); i++) {
        CHECK(integrity[i].offset == 0x60);
        CHECK(integrity[i].size == 0x10);
    }
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK(integrity[1].result == IntegrityResults::Invalid);
    CHECK(storedHashes(model, checks[0].item, image)
          == "SHA-256 at 4h over 60h+10h: right\n"
             "SHA-256 at 2Ch over 60h+10h: wrong\n");
    CHECK_FALSE(hasMessage(parser, "decompressed data"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The AMI hash files of other volumes are read in the v2 layout")
{
    const UByteArray guids[] = { AMI_VOLUME_HASH_FILE_GUID_0, AMI_VOLUME_HASH_FILE_GUID_1 };
    for (size_t g = 0; g < sizeof(guids) / sizeof(guids[0]); g++) {
        const std::string data(16, 'x');
        UINT8 hash[SHA256_HASH_SIZE];
        sha256(data.data(), (unsigned long)data.size(), hash);
        const std::string entries = hashEntry(std::string(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE),
                                              topAddress(0x10000, 0x60), 0x10)
            + hashEntry(std::string(SHA256_HASH_SIZE, '\x5A'), topAddress(0x10000, 0x60), 0x10);
        std::vector<std::string> files;
        files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
        files.push_back(ffsFileWithGuid(std::string(guids[g].constData(), 16), EFI_FV_FILETYPE_FREEFORM,
                                        ffsSection(EFI_SECTION_RAW, entries)));
        const UByteArray image = toBytes(topVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex hashFile = model.index(1, 0, firstItem(model, Types::Volume));
        CHECK(model.text(hashFile) == UString("AMI v2 protected ranges hash file"));
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, model.index(0, 0, hashFile));
        REQUIRE(integrity.size() == 2);
        CHECK(integrity[0].mechanism == IntegrityMechanisms::AmiV2);
        CHECK(integrity[0].result == IntegrityResults::Valid);
        CHECK(integrity[1].result == IntegrityResults::Invalid);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An AMI v1 mismatch says when the volume's files end elsewhere than the hashed size")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(amiV1Image(0x800)) == U_SUCCESS);
    CHECK(hasMessage(parser,
                     "AMI v1 protected range [0h:800h] hash mismatch, opened image may refuse to boot, "
                     "the files of the volume end at 400h"));
    CHECK(commonResult(model, IntegrityMechanisms::AmiV1) == IntegrityResults::Invalid);

    TreeModel sameModel;
    FfsParser sameParser(&sameModel);
    REQUIRE(sameParser.parse(amiV1Image(0x400)) == U_SUCCESS);
    CHECK(
        hasMessage(sameParser, "AMI v1 protected range [0h:400h] hash mismatch, opened image may refuse to boot"));
    CHECK_FALSE(hasMessage(sameParser, "the files of the volume end at"));
}

TEST_CASE("The DXE core that tells where AMI's hashed volume lies has any GUID")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(amiV1Image(0x400, UByteArray(16, 0x11))) == U_SUCCESS);
    CHECK(hasMessage(parser, "AMI v1 protected range [0h:400h] hash mismatch, opened image may refuse to boot"));

    // Without one, the hash is still in the list, as nothing tells which volume it is for
    const UByteArray image = amiV1Image(0x400, UByteArray(16, 0x11), EFI_FV_FILETYPE_FREEFORM);
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(image) == U_SUCCESS);
    CHECK(hasMessage(otherParser, "AMI v1 protected range hash can't be verified"));
    const UModelIndex root = otherModel.index(0, 0);
    const UModelIndex hashFile = otherModel.index(0, 0, otherModel.index(otherModel.rowCount(root) - 1, 0, root));
    CHECK(hasUnplacedHash(otherModel, otherModel.index(0, 0, hashFile), IntegrityMechanisms::AmiV1));
    CHECK(ParserInvariants(&otherModel).verify(image).empty());
}

TEST_CASE("The hash of an AMI v1 hash file has no place without a DXE core, or without a volume around it")
{
    const std::string core = ffsFile(0x11, EFI_FV_FILETYPE_DXE_CORE, "");
    const struct {
        std::string front;
        UINT32 number;
        bool isAboutImage; // Or about the volume
    } cases[] = {
        { ffsVolume({ core }, 0x1000), ProtectedRangeMessages::AmiV1HashInvalid, false },
        { hpBootBlock("$FVBBSIG", core, 0x1000), ProtectedRangeMessages::AmiV1WithoutDxeVolume, true },
        { ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, "") }, 0x1000),
          ProtectedRangeMessages::AmiV1WithoutDxeCore, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = amiV1ImageWith(cases[i].front, 0x400);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex root = model.index(0, 0);
        for (size_t other = 0; other < sizeof(cases) / sizeof(cases[0]); other++) {
            const UModelIndex item = cases[i].isAboutImage ? root : model.index(0, 0, root);
            CHECK(itemsWithMessage(parser, cases[other].number)
                  == std::vector<UModelIndex>((size_t)(other == i), item));
        }
        const UModelIndex hashFile = model.index(0, 0, childrenOf(model, root).back());
        CHECK(hasUnplacedHash(model, model.index(0, 0, hashFile), IntegrityMechanisms::AmiV1)
              == cases[i].isAboutImage);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An AMI hash file of FFh only is not filled in")
{
    std::vector<std::string> files;
    files.push_back(amiHashFile(std::string(80, '\xFF'), false));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex hashFile = model.index(0, 0, firstItem(model, Types::Volume));
    CHECK(model.text(hashFile) == UString("AMI protected ranges hash file, not filled in"));
    CHECK(parser.getSecurityInfo().contains("is not filled in"));
    CHECK_FALSE(parser.getSecurityInfo().contains("Address: FFFFFFFFh"));
    CHECK(countIntegrity(model, model.index(0, 0)) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An 80-byte AMI hash file whose second segment base is 0 and whose end is FFh is v3")
{
    // The hash, three segment bases and sizes, the nested volume's base and size, and 16 bytes of FFh
    const std::string data(16, 'x');
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.data(), (unsigned long)data.size(), hash);
    std::string hashFile = std::string(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE)
        + std::string(32, '\0')
        + std::string(16, '\xFF');
    put(hashFile, 32, topAddress(0x10000, 0x60), 4);
    put(hashFile, 44, 0x10, 4);
    put(hashFile, 56, 0xFFFFFFFF, 4);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(amiHashFile(hashFile, false));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex hashFileIndex = model.index(1, 0, firstItem(model, Types::Volume));
    CHECK(model.text(hashFileIndex) == UString("AMI v3 protected ranges hash file"));
    const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, model.index(0, 0, hashFileIndex));
    REQUIRE(integrity.size() == 1);
    CHECK(integrity[0].mechanism == IntegrityMechanisms::AmiV3);
    CHECK(integrity[0].offset == 0x60);
    CHECK(integrity[0].size == 0x10);
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK_FALSE(hasMessage(parser, "AMI v2"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A volume that could be the backup of a boot block, and one below 4 GB with the boot block, which is a data file
// here, and the hash file. It has a range for the boot block and one for the backup at the given offset
static UByteArray imageWithBackupRange(const size_t backup, const bool bootBlockIsValid, const bool oneFile,
                                       const bool backupIsFirst = false)
{
    const std::string data(0x100, 'x');
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.data(), (unsigned long)data.size(), hash);
    const std::string wrong(SHA256_HASH_SIZE, '\x5A');
    const std::string good(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE);
    const std::string bootBlockHash = bootBlockIsValid ? good : wrong;
    const std::string main = hashEntry(bootBlockHash, topAddress(0x20000, 0x10060), (UINT32)data.size());
    const std::string other = hashEntry(wrong, topAddress(0x20000, backup), (UINT32)data.size());
    const std::string unused(sizeof(AMI_HASH_FILE_RANGE), '\xFF');
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    if (oneFile) {
        const std::string both = backupIsFirst ? other + main : main + other;
        files.push_back(amiHashFile(both, false));
    }
    else {
        files.push_back(amiHashFile(other + unused, false));
        files.push_back(amiHashFile(main + unused, false));
    }
    return toBytes(ffsVolume(std::vector<std::string>(), 0x10000) + topVolume(files));
}

TEST_CASE("The range of the boot block's backup is no error as long as the boot block is valid")
{
    for (int oneFile = 0; oneFile < 2; oneFile++) {
        CAPTURE(oneFile);
        // The boot block's record is in the same file, or in the next one
        const size_t others = oneFile ? 1 : 0;
        // Where the backup isn't, the bytes belong to something else, and there is nothing to protect or to check
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = imageWithBackupRange(0x4000, true, oneFile != 0);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex section = model.index(0, 0, model.index(1, 0, model.index(1, 0, model.index(0, 0))));
        CHECK(str(model.info(section)).find("\nBoot block backup at FFFE4000h: not in the image")
              != std::string::npos);
        CHECK(integrityOf(model, section).size() == others);
        CHECK_FALSE(hasMessage(parser, "hash mismatch"));
        CHECK(ParserInvariants(&model).verify(image).empty());

        // A volume starts at the other range
        TreeModel presentModel;
        FfsParser presentParser(&presentModel);
        const UByteArray present = imageWithBackupRange(0, true, oneFile != 0);
        REQUIRE(presentParser.parse(present) == U_SUCCESS);
        const UModelIndex presentSection =
            presentModel.index(0, 0, presentModel.index(1, 0, presentModel.index(1, 0, presentModel.index(0, 0))));
        CHECK(str(presentModel.info(presentSection)).find("\nBoot block backup at FFFE0000h: hash invalid")
              != std::string::npos);
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(presentModel, presentSection);
        REQUIRE(integrity.size() == others + 1);
        CHECK(integrity.back().result == IntegrityResults::Invalid);
        CHECK_FALSE(hasMessage(presentParser, "hash mismatch"));
    }
}

TEST_CASE("The first range of a hash file is the boot block, and the backup can be below or above it")
{
    const size_t places[] = { 0x4000, 0x1C000 };
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        CAPTURE(places[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWithBackupRange(places[i], true, true)) == U_SUCCESS);
        CHECK_FALSE(hasMessage(parser, "hash mismatch"));
        const UModelIndex section = model.index(0, 0, model.index(1, 0, model.index(1, 0, model.index(0, 0))));
        CHECK(str(model.info(section)).find("\nBoot block backup at ") != std::string::npos);

        // Nothing excuses a wrong hash of the first one
        TreeModel otherModel;
        FfsParser otherParser(&otherModel);
        REQUIRE(otherParser.parse(imageWithBackupRange(places[i], true, true, true)) == U_SUCCESS);
        CHECK(hasMessage(otherParser, "hash mismatch"));
    }
}

TEST_CASE("With a wrong hash of the boot block, its backup's range is an error as well")
{
    const UByteArray image = imageWithBackupRange(0x4000, false, true);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(hasMessage(parser, "AMI v2 protected range [10060h:10160h] hash mismatch"));
    CHECK(hasMessage(parser, "AMI v2 protected range [4000h:4100h] hash mismatch"));
}

TEST_CASE("Two AMI v3 hash files are checked apart")
{
    // A hash file and its backup copy, each with one segment over the data file
    const std::string data(16, 'x');
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.data(), (unsigned long)data.size(), hash);
    std::string hashFile = std::string(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE)
        + std::string(32, '\0')
        + std::string(16, '\xFF');
    put(hashFile, 32, topAddress(0x10000, 0x60), 4);
    put(hashFile, 44, 0x10, 4);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(amiHashFile(hashFile, false));
    files.push_back(amiHashFile(hashFile, false));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    for (int f = 1; f <= 2; f++) {
        const std::vector<INTEGRITY_RECORD> integrity =
            integrityOf(model, model.index(0, 0, model.index(f, 0, volume)));
        REQUIRE(integrity.size() == 1);
        CHECK(integrity[0].result == IntegrityResults::Valid);
    }
    CHECK_FALSE(hasMessage(parser, "AMI v3 protected ranges hash mismatch"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A wrong hash of version 3 is a message about its hash file")
{
    std::string hashFile = std::string(SHA256_HASH_SIZE, '\x5A') + std::string(32, '\0') + std::string(16, '\xFF');
    put(hashFile, 32, topAddress(0x10000, 0x60), 4);
    put(hashFile, 44, 0x10, 4);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    files.push_back(amiHashFile(hashFile, false));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files))) == U_SUCCESS);
    const int position = messagePosition(parser, ProtectedRangeMessages::AmiV3HashInvalid);
    REQUIRE(position >= 0);
    const UModelIndex hashFileItem = model.index(1, 0, firstItem(model, Types::Volume));
    CHECK((parser.getMessages()[(size_t)position].index == model.index(0, 0, hashFileItem)));
}

TEST_CASE(
    "Protected ranges given by address are checked without a volume top file only where an AMD bank maps them")
{
    // The volume with the hash file ends both images at 4 GB, but only the AMD one says so
    const std::string volume = ffsVolume(amiV2HashedFiles(false), 0x10000);
    for (int amd = 0; amd < 2; amd++) {
        CAPTURE(amd);
        std::string bytes(0x40000, '\xFF');
        if (amd)
            placeAmdDirectories(bytes, std::vector<std::string>());
        bytes.replace(0x30000, volume.size(), volume);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(hasMessage(parser, "Protected ranges given by address (2) can't be verified") == (amd == 0));
        const UModelIndex hashFile = model.index(1, 0, firstItem(model, Types::Volume));
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, model.index(0, 0, hashFile));
        REQUIRE(integrity.size() == 2);
        if (amd) {
            CHECK(integrity[0].offset == 0x30060);
            CHECK(integrity[0].result == IntegrityResults::Valid);
            CHECK(integrity[1].result == IntegrityResults::Invalid);
        }
        for (size_t i = 0; amd == 0 && i < 2; i++) {
            CHECK(integrity[i].size == 0);
            CHECK(integrity[i].result == IntegrityResults::NotVerified);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// The first ranges of a version 3 hash file, by their offsets in the image, and what its hash is made of
struct RangesV3 {
    UINT32 offsets[2];
    UINT32 sizes[2]; // 0 for one that isn't used
    std::string hashed;
};

static std::string hashFileV3(const RangesV3 & ranges, const size_t imageSize)
{
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(ranges.hashed.data(), (unsigned long)ranges.hashed.size(), hash);
    std::string file = std::string(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE)
        + std::string(sizeof(AMI_HASH_FILE_V3) - SHA256_HASH_SIZE, '\0');
    for (size_t i = 0; i < 2 && ranges.sizes[i] != 0; i++) {
        put(file, offsetof(AMI_HASH_FILE_V3, SegmentAddresses) + i * sizeof(UINT32),
            topAddress(imageSize, ranges.offsets[i]), 4);
        put(file, offsetof(AMI_HASH_FILE_V3, SegmentSizes) + i * sizeof(UINT32), ranges.sizes[i], 4);
    }
    return amiHashFile(file, false);
}

TEST_CASE("A wrong hash of version 3 isn't verified if one of its ranges ends inside another volume")
{
    // Two volumes of 1000h bytes, and the boot volume behind them
    const std::string volumes = ffsVolume(std::vector<std::string>(), 0x1000)
        + ffsVolume(std::vector<std::string>(1, ffsFile(0x42, EFI_FV_FILETYPE_RAW, "data")), 0x1000);
    const size_t imageSize = volumes.size() + 0x10000;
    const UINT32 start = 0x100;
    const struct {
        UINT32 end;
        bool isRight;
        UINT8 result;
    } cases[] = {
        { 0x1800, false, IntegrityResults::NotVerified }, { 0x1800, true, IntegrityResults::Valid },
        { 0x1001, false, IntegrityResults::NotVerified }, { 0x1FFF, false, IntegrityResults::NotVerified },
        { 0x1000, false, IntegrityResults::Invalid },     { 0x2000, false, IntegrityResults::Invalid },
        { 0x0800, false, IntegrityResults::Invalid },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UINT32 size = cases[i].end - start;
        RangesV3 ranges = { { start, 0 }, { size, 0 }, "wrong" };
        if (cases[i].isRight)
            ranges.hashed = volumes.substr(start, size);
        const std::vector<std::string> files(1, hashFileV3(ranges, imageSize));
        const UByteArray image = toBytes(volumes + topVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex section = firstItem(model, Types::Section);
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, section);
        REQUIRE(integrity.size() == 1);
        CHECK(integrity[0].result == cases[i].result);
        const bool isError = cases[i].result == IntegrityResults::Invalid;
        CHECK(hasMessage(parser, "AMI v3 protected ranges hash mismatch") == isError);
        const bool isNotVerified = cases[i].result == IntegrityResults::NotVerified;
        const std::string line = "Range hash: not verified, a range ends inside another volume";
        CHECK((str(model.info(section)).find(line) != std::string::npos) == isNotVerified);
        // Nobody knows what such a hash covers, so none can be made for changed data
        CHECK(storedHashes(model, section, image).empty() == isNotVerified);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A wrong hash of version 3 in the boot block's backup is no error if the one of the boot block holds")
{
    const std::string data = std::string(16, 'x') + std::string(16, 'y');
    const RangesV3 first = { { 0x60, 0 }, { 0x10, 0 }, data.substr(0, 16) };
    const RangesV3 second = { { 0x70, 0 }, { 0x10, 0 }, data.substr(16) };
    const RangesV3 both = { { 0x60, 0x70 }, { 0x10, 0x10 }, data };
    const RangesV3 longer = { { 0x60, 0 }, { 0x20, 0 }, data };
    const struct {
        const RangesV3* backup;
        bool isBackupRight;
        const RangesV3* bootBlock;
        bool isBootBlockRight;
        size_t errors;
        bool isExplained;
    } cases[] = {
        { &first, false, &both, true, 0, true },   { &both, false, &both, true, 0, true },
        { &first, false, &both, false, 2, false }, { &both, true, &first, false, 1, false },
        { &second, false, &both, true, 1, false }, { &both, false, &first, true, 1, false },
        { &first, true, &both, true, 0, false },   { &longer, false, &first, true, 1, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        RangesV3 backup = *cases[i].backup;
        RangesV3 bootBlock = *cases[i].bootBlock;
        if (!cases[i].isBackupRight)
            backup.hashed = "wrong";
        if (!cases[i].isBootBlockRight)
            bootBlock.hashed = "wrong";
        std::vector<std::string> files;
        files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
        files.push_back(hashFileV3(backup, 0x10000));
        files.push_back(hashFileV3(bootBlock, 0x10000));
        const UByteArray image = toBytes(topVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(messageCount(parser, "AMI v3 protected ranges hash mismatch") == cases[i].errors);
        const UModelIndex section = model.index(0, 0, model.index(1, 0, firstItem(model, Types::Volume)));
        const std::string line = "Range hash: invalid, the one in the boot block is valid";
        CHECK((str(model.info(section)).find(line) != std::string::npos) == cases[i].isExplained);
        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, section);
        REQUIRE(!integrity.empty());
        CHECK((integrity[0].result == IntegrityResults::Valid) == cases[i].isBackupRight);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A valid hash of version 3 says nothing about the other copy of the BIOS in an image")
{
    const std::string data(16, 'x');
    const RangesV3 ranges = { { 0x60, 0 }, { 0x10, 0 }, data };
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(hashFileV3(ranges, 0x10000));
    const std::string bios = topVolume(files);
    std::string changed = bios;
    REQUIRE(changed.substr(0x60, 16) == data);
    changed[0x60] = 'z';
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(changed + bios)) == U_SUCCESS);
    CHECK(messageCount(parser, "AMI v3 protected ranges hash mismatch") == 1);
}

TEST_CASE("The hashed part of a volume ends 200h bytes behind the next multiple of 200h behind its last file")
{
    const UINT32 headerSize = 0x48;
    const UINT32 fileSizes[] = { 0x1B7, 0x1B8, 0x1B9, 0x3B8 };
    const UINT32 ends[] = { 0x400, 0x400, 0x600, 0x600 };
    for (size_t i = 0; i < sizeof(ends) / sizeof(ends[0]); i++) {
        CAPTURE(i);
        const std::string data(fileSizes[i] - sizeof(EFI_FFS_FILE_HEADER), 'x');
        const std::string volume =
            ffsVolume(std::vector<std::string>(1, ffsFile('A', EFI_FV_FILETYPE_RAW, data)), 0x1000);
        REQUIRE(volume.find("xxxx") == headerSize + sizeof(EFI_FFS_FILE_HEADER));
        CHECK(endOfAmiHashedVolume(toBytes(volume), 0) == ends[i]);
        CHECK(endOfAmiHashedVolume(toBytes(std::string(0x800, 'p') + volume), 0x800) == 0x800 + ends[i]);
        CHECK(endOfAmiHashedVolume(toBytes(volume), 8) == 0);
        CHECK(endOfAmiHashedVolume(toBytes(volume.substr(0, 0x800)), 0) == 0);
    }
    // The range can't end behind its volume, and there is none in a volume without free space or without files
    const std::string full(0x1000 - headerSize - sizeof(EFI_FFS_FILE_HEADER), 'x');
    const std::string almostFull = full.substr(0, full.size() - 0x100);
    CHECK(endOfAmiHashedVolume(toBytes(ffsVolume({ ffsFile('A', EFI_FV_FILETYPE_RAW, almostFull) }, 0x1000)), 0)
          == 0x1000);
    CHECK(endOfAmiHashedVolume(toBytes(ffsVolume({ ffsFile('A', EFI_FV_FILETYPE_RAW, full) }, 0x1000)), 0) == 0);
    CHECK(endOfAmiHashedVolume(toBytes(ffsVolume(std::vector<std::string>(), 0x1000)), 0) == 0);
}

TEST_SUITE_END();

}
