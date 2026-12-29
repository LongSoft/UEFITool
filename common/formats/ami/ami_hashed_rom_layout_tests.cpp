/* ami_hashed_rom_layout_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the table with the hashes of the areas of an image.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_capsule.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "ami_capsule_header.h"
#include "ami_hash_file.h"
#include "ami_hashed_rom_layout.h"
#include "ami_rom_layout.h"

namespace {

TEST_SUITE_BEGIN("ami_hashed_rom_layout");

static const size_t IMAGE_SIZE = 0x3000;
static const size_t COPY_SIZE = 0x800;
static const size_t LAYOUT_OFFSET = 0x458; // Right after a certificate with both key blocks
static const size_t ENTRY_COUNT = 4;
static const size_t HASHES = sizeof(AMI_HASHED_ROM_LAYOUT_HEADER) + ENTRY_COUNT * sizeof(AMI_ROM_AREA);

// Made with the published EDK2 test key of manifestKeyModulus over the table with SHA-256 hashes below, with the
// padding of PKCS#1 v1.5
static const char* SIGNATURE =
    "82D2E65E0465FB72D757DBA4CD562D77DC646449F23FE838B957E2FEA550090437A249AAFB3B8B9C7CB0BD8A33A50C01"
    "C64CFD8C0DFDFE34FB7C5D9F0263CC5F853DF8184A05F6A5758D95AAB46D7537FAB9BFA5885F55BF198950CFD77C49FD"
    "52706481D7341FA561655F4C2E3912875DA193BE74DD815C329C60D2539C4DBE8EB2C136634971D4177EDE126A9AEB5A"
    "8219F21BEBAEF940421E559C50507EC31252D882F2CDF79CB8412B9D6B86D47BDCBC20E101C3B59311669482B1C70C10"
    "CD84585F6A97BCF2328D43359D86805F01838200D7596B1BC07B15410D49C435D1B59E1C6FB5D31E2A2925EBE3ED85B0"
    "25303E1A057640D9558F94E9D831ABE5";

static std::string hashBytes(const bool sha384, const std::string & data)
{
    const UINT16 algorithm = sha384 ? TCG_HASH_ALGORITHM_ID_SHA384 : TCG_HASH_ALGORITHM_ID_SHA256;
    return byteString(hashOf(algorithm, toBytes(data)));
}

static std::string imageWith(const std::string & copy)
{
    const std::string subtype(AMI_HASHED_HEADER_SECTION_GUID.constData(), sizeof(EFI_GUID));
    const std::string section = ffsSection(EFI_SECTION_FREEFORM_SUBTYPE_GUID, subtype + copy);
    return ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, section) }, IMAGE_SIZE);
}

// Where the copy starts in the image, and where the file around it ends
static size_t copyStart()
{
    return imageWith(std::string(COPY_SIZE, 'c')).find(std::string(COPY_SIZE, 'c'));
}

static size_t fileEnd()
{
    return copyStart() + COPY_SIZE;
}

// Three areas: what is in front of the copy, the copy itself, and the free space. Only the copy isn't signed, as a
// table can't hold the hash of itself. An empty area follows
static std::string layoutTable(const bool sha384)
{
    const std::string image = imageWith(std::string(COPY_SIZE, 'c'));
    const size_t hashSize = sha384 ? SHA384_HASH_SIZE : SHA256_HASH_SIZE;
    const UINT32 algorithm = sha384 ? AMI_HASHED_ROM_LAYOUT_SHA384 : AMI_HASHED_ROM_LAYOUT_SHA256;
    const UINT32 unsignedArea = 0x28;
    const size_t offsets[] = { 0, copyStart(), fileEnd(), IMAGE_SIZE };
    std::string table(HASHES + ENTRY_COUNT * hashSize, '\0');
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, Signature), AMI_HASHED_ROM_LAYOUT_SIGNATURE, 4);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, Version), AMI_HASHED_ROM_LAYOUT_VERSION, 4);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, HeaderSize), sizeof(AMI_HASHED_ROM_LAYOUT_HEADER), 4);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, TotalSize), table.size(), 4);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, Year), 2001, 2);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, Month), 2, 1);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, Day), 3, 1);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, Hour), 4, 1);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, Minute), 5, 1);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, Second), 6, 1);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, EntrySize), sizeof(AMI_ROM_AREA), 4);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, EntryCount), ENTRY_COUNT, 4);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, HashAlgorithm), algorithm, 4);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, HashSize), hashSize, 4);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, HashOffset), HASHES, 4);
    for (size_t i = 0; i + 1 < ENTRY_COUNT; i++) {
        const size_t entry = sizeof(AMI_HASHED_ROM_LAYOUT_HEADER) + i * sizeof(AMI_ROM_AREA);
        const size_t size = offsets[i + 1] - offsets[i];
        put(table, entry + offsetof(AMI_ROM_AREA, Address), 0x100000000ULL - IMAGE_SIZE + offsets[i], 8);
        put(table, entry + offsetof(AMI_ROM_AREA, Offset), offsets[i], 4);
        put(table, entry + offsetof(AMI_ROM_AREA, Size), size, 4);
        const UINT32 attributes = i == 1 ? unsignedArea : AMI_ROM_AREA_SIGNED;
        put(table, entry + offsetof(AMI_ROM_AREA, Attributes), attributes, 4);
        table.replace(HASHES + i * hashSize, hashSize, hashBytes(sha384, image.substr(offsets[i], size)));
    }
    return table;
}

// A copy of the capsule header with the table, and the certificate with the signature given, or none
static std::string headerCopy(const std::string & table, const std::string & signature)
{
    std::string copy(COPY_SIZE, '\0');
    copy.replace(0, sizeof(EFI_GUID), APTIO_SIGNED_CAPSULE_GUID.constData(), sizeof(EFI_GUID));
    put(copy, offsetof(EFI_CAPSULE_HEADER, HeaderSize), COPY_SIZE, 4);
    put(copy, offsetof(EFI_CAPSULE_HEADER, Flags), APTIO_CAPSULE_FLAG_ALWAYS | APTIO_CAPSULE_FLAG_HMFT, 4);
    put(copy, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), COPY_SIZE + IMAGE_SIZE, 4);
    put(copy, offsetof(APTIO_CAPSULE_HEADER, RomImageOffset), COPY_SIZE, 2);
    put(copy, offsetof(APTIO_CAPSULE_HEADER, RomLayoutOffset), LAYOUT_OFFSET, 2);
    copy.replace(LAYOUT_OFFSET, table.size(), table);
    if (signature.empty())
        return copy;
    const size_t certificate = sizeof(APTIO_CAPSULE_HEADER);
    put(copy, certificate, LAYOUT_OFFSET - certificate, 4);
    put(copy, certificate + offsetof(WIN_CERTIFICATE, Revision), 0x200, 2);
    put(copy, certificate + offsetof(WIN_CERTIFICATE, CertificateType), 0xEF1, 2);
    copy.replace(certificate + sizeof(WIN_CERTIFICATE), sizeof(EFI_GUID),
                 EFI_CERT_TYPE_RSA2048_SHA256_GUID.constData(), sizeof(EFI_GUID));
    const size_t block = certificate + sizeof(WIN_CERTIFICATE_UEFI_GUID);
    const std::string data = std::string(EFI_HASH_ALGORITHM_SHA256_GUID.constData(), sizeof(EFI_GUID))
        + bytesOfHex(manifestKeyModulus)
        + signature;
    copy.replace(block, data.size(), data);
    return copy;
}

static std::string signedImage()
{
    return imageWith(headerCopy(layoutTable(false), bytesOfHex(SIGNATURE)));
}

static std::string resultOf(const TreeModel & model, const UModelIndex & area)
{
    const std::string label = "\nHash: ";
    const std::string info = str(model.info(area)) + "\n";
    const size_t start = info.find(label);
    if (start == std::string::npos)
        return std::string();
    const size_t end = info.find('\n', start + label.size());
    return info.substr(start + label.size(), end - start - label.size());
}

TEST_CASE("The hashed ROM layout of an AMI image is signed, and its hashes cover the areas of the image")
{
    const std::string image = signedImage();
    const UByteArray bytes = toBytes(image);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(bytes) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(bytes).empty());
    CHECK(parser.getMessages().empty());
    const UModelIndex header = firstItem(model, Types::AptioCapsuleHeader);
    REQUIRE(header.isValid());
    CHECK(str(model.info(header)).find("hashed ROM layout)") != std::string::npos);
    CHECK(str(model.info(header)).find("\nSignature: valid") != std::string::npos);

    // The signature covers the table alone
    const UINT32 table = (UINT32)(copyStart() + LAYOUT_OFFSET);
    const std::vector<INTEGRITY_RECORD> signature = integrityOf(model, header);
    REQUIRE(signature.size() == 1);
    CHECK(signature[0].mechanism == IntegrityMechanisms::AptioSignature);
    CHECK(signature[0].offset == table);
    CHECK(signature[0].size == layoutTable(false).size());

    REQUIRE(model.rowCount(header) == 2);
    const UModelIndex layout = model.index(0, 0, header);
    CHECK(model.type(layout) == Types::AmiHashedRomLayout);
    CHECK(model.type(model.index(1, 0, header)) == Types::Padding);
    CHECK(model.base(layout) == table);
    CHECK(model.tailSize(layout) == ENTRY_COUNT * SHA256_HASH_SIZE);
    CHECK(str(model.info(layout))
              .find("Version: 2\nBuild time: 2001-02-03 04:05:06\nEntry count: 4\nHash algorithm: SHA256")
          != std::string::npos);

    REQUIRE(model.rowCount(layout) == (int)ENTRY_COUNT);
    CHECK(str(model.name(model.index(0, 0, layout))) == "Hashed area");
    CHECK(str(itemSubtypeToUString(Types::AmiHashedRomLayoutEntry, model.subtype(model.index(0, 0, layout))))
          == "Volume");
    CHECK(str(model.name(model.index(3, 0, layout))) == "Empty area");
    CHECK(str(model.text(model.index(0, 0, layout))) == "Offset 0h");
    CHECK(str(model.text(model.index(2, 0, layout))) == str(usprintf("Offset %Xh", (UINT32)fileEnd())));
    CHECK(model.text(model.index(3, 0, layout)).isEmpty());
    CHECK(resultOf(model, model.index(0, 0, layout)) == "valid");
    CHECK(resultOf(model, model.index(1, 0, layout)) == "not verified, the area may change after the build");
    CHECK(resultOf(model, model.index(2, 0, layout)) == "valid");
    CHECK(resultOf(model, model.index(3, 0, layout)) == "not set");

    const std::vector<INTEGRITY_RECORD> hashes = integrityOf(model, layout);
    REQUIRE(hashes.size() == 2);
    CHECK(hashes[0].mechanism == IntegrityMechanisms::AmiHashedRomLayout);
    CHECK(hashes[0].offset == 0);
    CHECK(hashes[0].size == copyStart());
    CHECK(hashes[1].offset == fileEnd());
    CHECK(hashes[1].size == IMAGE_SIZE - fileEnd());
    CHECK(hashes[1].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
    CHECK(hashes[1].result == IntegrityResults::Valid);
    CHECK(hashes[0].group != hashes[1].group);
    const std::string security = str(parser.getSecurityInfo());
    CHECK(security.find(str(usprintf("AMI hashed ROM layout found at base %Xh\nArea offset: 0h\n", table)))
          != std::string::npos);
    // Nothing is to say about an empty area
    CHECK(security.find("Hash: not set") == std::string::npos);
}

TEST_CASE("The areas of a hashed ROM layout count from the start of its image, wherever that is")
{
    const std::string other = ffsVolume({ ffsFile(0x32, EFI_FV_FILETYPE_RAW, "other") }, 0x1000);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(other + signedImage())) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> hashes = integrityOf(model, firstItem(model, Types::AmiHashedRomLayout));
    REQUIRE(hashes.size() == 2);
    CHECK(hashes[0].offset == other.size());
    CHECK(hashes[1].offset == other.size() + fileEnd());
    CHECK(hashes[1].result == IntegrityResults::Valid);
}

TEST_CASE("The signature of a hashed ROM layout is verified without the image as well")
{
    std::string copy = headerCopy(layoutTable(false), bytesOfHex(SIGNATURE));
    put(copy, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), 0x1000000, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(imageWith(copy))) == U_SUCCESS);
    const UModelIndex header = firstItem(model, Types::AptioCapsuleHeader);
    CHECK(str(model.info(header)).find("\nSignature: valid") != std::string::npos);
    const UModelIndex layout = firstItem(model, Types::AmiHashedRomLayout);
    REQUIRE(layout.isValid());
    CHECK(resultOf(model, model.index(0, 0, layout)) == "not verified, the image doesn't hold the area");
}

TEST_CASE("Other data in an area of a hashed ROM layout is reported only for a signed area")
{
    const struct {
        size_t offset;
        int area;
        const char* result;
        size_t messages;
        const char* signature;
    } cases[] = {
        { IMAGE_SIZE - 1, 2, "invalid", 1, "\nSignature: valid" },
        { copyStart() + COPY_SIZE - 1, 1, "not verified, the area may change after the build", 0,
          "\nSignature: valid" },
        // The hash of the third area itself
        { copyStart() + LAYOUT_OFFSET + HASHES + 2 * SHA256_HASH_SIZE, 2, "invalid", 1, "\nSignature: invalid" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string image = signedImage();
        image[cases[i].offset] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        const UModelIndex header = firstItem(model, Types::AptioCapsuleHeader);
        REQUIRE(header.isValid());
        CHECK(str(model.info(header)).find(cases[i].signature) != std::string::npos);
        const UModelIndex area = model.index(cases[i].area, 0, model.index(0, 0, header));
        CHECK(resultOf(model, area) == cases[i].result);
        size_t found = 0;
        const std::vector<Message> messages = parser.getMessages();
        for (size_t j = 0; j < messages.size(); j++) {
            if (messages[j].number != AmiMessages::UncheckedAreaChanged)
                continue;
            found++;
            CHECK(messages[j].level == MessageLevels::Info);
            CHECK(messages[j].index == area);
            CHECK(str(messages[j].text).find("h doesn't match its hash in the AMI hashed ROM layout")
                  != std::string::npos);
        }
        CHECK(found == cases[i].messages);
    }
}

TEST_CASE("Other data in an area that the firmware doesn't check is no warning")
{
    const UINT32 early = AMI_ROM_AREA_EARLY_PEI | AMI_ROM_AREA_VITAL;
    const struct {
        UINT32 attributes;
        UINT32 message;
        UINT8 level;
    } cases[] = {
        { AMI_ROM_AREA_MEASURED, AmiMessages::HashedAreaChanged, MessageLevels::Warning },
        { AMI_ROM_AREA_PEI_COPIED, AmiMessages::HashedAreaChanged, MessageLevels::Warning },
        { AMI_ROM_AREA_EARLY_PEI, AmiMessages::HashedAreaChanged, MessageLevels::Warning },
        { AMI_ROM_AREA_PEI_MEMORY | AMI_ROM_AREA_VITAL, AmiMessages::HashedAreaChanged, MessageLevels::Warning },
        { early | AMI_ROM_AREA_MEASURED, AmiMessages::HashedAreaChanged, MessageLevels::Warning },
        { early, AmiMessages::UncheckedAreaChanged, MessageLevels::Info },
        { early | AMI_ROM_AREA_DXE_IPL, AmiMessages::UncheckedAreaChanged, MessageLevels::Info },
        { AMI_ROM_AREA_BOOT_UPDATE | AMI_ROM_AREA_RUN_UPDATE, AmiMessages::UncheckedAreaChanged,
          MessageLevels::Info },
        { 0, AmiMessages::UncheckedAreaChanged, MessageLevels::Info },
    };
    const int changed = 2;
    const size_t entry = sizeof(AMI_HASHED_ROM_LAYOUT_HEADER) + changed * sizeof(AMI_ROM_AREA);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string table = layoutTable(false);
        const UINT32 attributes = cases[i].attributes | AMI_ROM_AREA_SIGNED;
        put(table, entry + offsetof(AMI_ROM_AREA, Attributes), attributes, 4);
        std::string image = imageWith(headerCopy(table, std::string()));
        image[IMAGE_SIZE - 1] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        const UModelIndex area = model.index(changed, 0, firstItem(model, Types::AmiHashedRomLayout));
        CHECK(resultOf(model, area) == "invalid");
        // Only the messages of this format count, as the changed byte lies in the free space of a volume
        const std::vector<Message> messages = parser.getMessages();
        size_t found = 0;
        for (size_t j = 0; j < messages.size(); j++) {
            if (messages[j].number / MESSAGES_PER_FORMAT != MessageFormats::Ami / MESSAGES_PER_FORMAT)
                continue;
            found++;
            CHECK(messages[j].number == cases[i].message);
            CHECK(messages[j].level == cases[i].level);
            CHECK(messages[j].index == area);
        }
        CHECK(found == 1);
    }
}

TEST_CASE("The hashes of a hashed ROM layout are SHA-384 ones as well, and a copy without a signature says so")
{
    const UByteArray bytes = toBytes(imageWith(headerCopy(layoutTable(true), std::string())));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(bytes) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(bytes).empty());
    CHECK(str(model.info(firstItem(model, Types::AptioCapsuleHeader))).find("\nCertificate: not set")
          != std::string::npos);
    const UModelIndex layout = firstItem(model, Types::AmiHashedRomLayout);
    REQUIRE(layout.isValid());
    CHECK(str(model.info(layout)).find("\nHash algorithm: SHA384") != std::string::npos);
    const std::vector<INTEGRITY_RECORD> hashes = integrityOf(model, layout);
    REQUIRE(hashes.size() == 2);
    CHECK(hashes[0].algorithm == TCG_HASH_ALGORITHM_ID_SHA384);
    CHECK(hashes[0].result == IntegrityResults::Valid);
    CHECK(str(parser.getSecurityInfo()).find("\nSHA384 hash:\n") != std::string::npos);
}

TEST_CASE(
    "A hashed ROM layout of an image that isn't certain reports no other data, and areas outside are left out")
{
    // Another volume lies in front of the image, so that the bytes at its start aren't those of the image
    const std::string other = ffsVolume({ ffsFile(0x32, EFI_FV_FILETYPE_RAW, "other") }, 0x1000);
    std::string table = layoutTable(false);
    const size_t third = sizeof(AMI_HASHED_ROM_LAYOUT_HEADER) + 2 * sizeof(AMI_ROM_AREA);
    put(table, third + offsetof(AMI_ROM_AREA, Size), IMAGE_SIZE, 4);
    std::string copy = headerCopy(table, std::string());
    put(copy, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), COPY_SIZE + IMAGE_SIZE - 0x10, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(other + imageWith(copy))) == U_SUCCESS);
    const UModelIndex layout = firstItem(model, Types::AmiHashedRomLayout);
    REQUIRE(layout.isValid());
    CHECK(resultOf(model, model.index(0, 0, layout)) == "not verified, the image it belongs to isn't certain");
    CHECK(resultOf(model, model.index(2, 0, layout)) == "not verified, the image doesn't hold the area");
    CHECK(integrityOf(model, layout).empty());
    CHECK(parser.getMessages().empty());
}

// The signed image in front of a volume with an older hash file, whose hash fits nothing
static std::string imageWithOlderHash(const std::string & image, const size_t start, const size_t size)
{
    const size_t total = image.size() + 0x10000;
    const std::string entries =
        hashEntry(std::string(SHA256_HASH_SIZE, 'h'), topAddress(total, start), (UINT32)size)
        + hashEntry(std::string(SHA256_HASH_SIZE, '\0'), 0, 0);
    const std::string hashFile = ffsFileWithGuid(std::string(AMI_HASH_FILE_GUID.constData(), sizeof(EFI_GUID)),
                                                 EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, entries));
    return image + topVolume(std::vector<std::string>(1, hashFile));
}

static UModelIndex hashSection(const TreeModel & model)
{
    const UModelIndex volume = model.index(1, 0, model.index(0, 0));
    return model.index(0, 0, model.index(0, 0, volume));
}

TEST_CASE("An older hash that only the signed layout in its range makes wrong is no error")
{
    const std::string image = signedImage();
    std::string changed = image;
    changed[IMAGE_SIZE - 1] ^= 1;
    std::string otherGuid = image;
    otherGuid[image.find(std::string(sizeof(EFI_GUID), '1'))] ^= 1;
    std::string otherSignature = image;
    otherSignature[image.find(bytesOfHex(SIGNATURE))] ^= 1;
    const std::string mismatch = "AMI v2 protected range";
    const struct {
        const char* name;
        std::string image;
        size_t start;
        size_t size;
        bool isError;
    } cases[] = {
        { "the whole image", image, 0, IMAGE_SIZE, false },
        { "a range from the start", image, 0, IMAGE_SIZE - 0x10, false },
        { "a range from the middle of an area", image, 0x10, IMAGE_SIZE - 0x10, false },
        { "a byte behind the layout changed", changed, 0, IMAGE_SIZE, true },
        { "a byte in front of the layout changed", otherGuid, 0, IMAGE_SIZE, true },
        { "a wrong signature of the layout", otherSignature, 0, IMAGE_SIZE, true },
        { "a range without the layout", image, fileEnd(), IMAGE_SIZE - fileEnd(), true },
        { "a range that ends in the copy", image, 0, fileEnd() - 1, true },
        { "a range that starts in the copy", image, copyStart() + 1, IMAGE_SIZE - copyStart() - 1, true },
        { "a range with bytes behind the image", image, 0, IMAGE_SIZE + 0x10, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const UByteArray bytes = toBytes(imageWithOlderHash(cases[i].image, cases[i].start, cases[i].size));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(bytes).empty());
        CHECK(hasMessage(parser, mismatch) == cases[i].isError);
        const std::vector<INTEGRITY_RECORD> olderHash =
            integrityOf(model, hashSection(model), IntegrityMechanisms::AmiV2);
        REQUIRE(olderHash.size() == 1);
        CHECK(olderHash[0].offset == cases[i].start);
        CHECK((olderHash[0].result == IntegrityResults::Invalid) == cases[i].isError);
        CHECK((olderHash[0].result == IntegrityResults::NotVerified) != cases[i].isError);
    }

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(imageWithOlderHash(image, 0, IMAGE_SIZE))) == U_SUCCESS);
    // A layout whose hashes weren't verified tells nothing about the rest of the range
    TreeModel unverified;
    REQUIRE(FfsParser(&unverified).parse(toBytes(imageWithOlderHash(otherSignature, 0, IMAGE_SIZE))) == U_SUCCESS);
    ParserContext context(&unverified);
    context.verifyLater(ItemLists::AmiHashedRomLayouts, firstItem(unverified, Types::AmiHashedRomLayout));
    CHECK(onlyHashedRomLayoutDiffers(context, 0, IMAGE_SIZE) == IntegrityResults::Invalid);
    context.openedImage = toBytes(otherSignature);
    context.hashingBudget = 0;
    verifyAmiHashedRomLayouts(context);
    CHECK_FALSE(context.imageState.romLayoutsNotHashed.empty());
    CHECK(onlyHashedRomLayoutDiffers(context, 0, IMAGE_SIZE) == IntegrityResults::NotVerified);
    CHECK(onlyHashedRomLayoutDiffers(context, 0, 0x10) == IntegrityResults::Invalid);

    CHECK(str(model.info(hashSection(model)))
              .find("\nRange address: FFFED000h\n"
                    "Range hash: not verified\n  only the hashed ROM layout in it differs")
          != std::string::npos);
}

TEST_CASE(
    "Only a layout in the range of an older hash that is too much to hash keeps the hash from being verified")
{
    std::string image = signedImage();
    image[image.find(bytesOfHex(SIGNATURE))] ^= 1;
    const UByteArray images = toBytes(image + image);
    TreeModel model;
    REQUIRE(FfsParser(&model).parse(images) == U_SUCCESS);
    ParserContext context(&model);
    context.openedImage = images;
    const UModelIndex root = model.index(0, 0);
    for (int i = 0; i < model.rowCount(root); i++) {
        const UModelIndex layout = firstItem(model, Types::AmiHashedRomLayout, model.index(i, 0, root));
        if (layout.isValid())
            context.verifyLater(ItemLists::AmiHashedRomLayouts, layout);
    }
    REQUIRE(context.itemsToVerify[ItemLists::AmiHashedRomLayouts].size() == 2);
    context.hashingBudget = IMAGE_SIZE; // For the areas of the first one
    verifyAmiHashedRomLayouts(context);
    CHECK(context.hashingBudget < IMAGE_SIZE);
    CHECK(onlyHashedRomLayoutDiffers(context, 0, IMAGE_SIZE) == IntegrityResults::Invalid);
    CHECK(onlyHashedRomLayoutDiffers(context, IMAGE_SIZE, IMAGE_SIZE) == IntegrityResults::NotVerified);
}

TEST_CASE("A table of another layout behind an AMI capsule header isn't parsed, and the signature not verified")
{
    const struct {
        size_t field;
        UINT32 value;
    } cases[] = {
        { offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, Signature), 0 },
        { offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, Version), 3 },
        { offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, HeaderSize), 0x38 },
        { offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, TotalSize), 0x100 },
        { offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, EntrySize), 0x10 },
        { offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, EntryCount), 0x10000000 },
        { offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, HashAlgorithm), 2 },
        { offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, HashSize), SHA384_HASH_SIZE },
        { offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, HashOffset), 0x34 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string table = layoutTable(false);
        put(table, cases[i].field, cases[i].value, 4);
        const UByteArray bytes = toBytes(imageWith(headerCopy(table, bytesOfHex(SIGNATURE))));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(bytes).empty());
        CHECK(countItems(model, Types::AmiHashedRomLayout) == 0);
        // The reason goes on a line of its own
        const std::string info = str(model.info(firstItem(model, Types::AptioCapsuleHeader)));
        CHECK(info.find("\nSignature: not verified\n  its header holds a table that isn't known")
              != std::string::npos);
    }

    // Hashes of another size than those of the algorithm
    std::string otherSize = layoutTable(true);
    put(otherSize, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, HashAlgorithm), AMI_HASHED_ROM_LAYOUT_SHA256, 4);
    CHECK(amiHashedRomLayoutSize(toBytes(otherSize)) == 0);

    // A table cut off by the end of the copy
    const std::string table = layoutTable(false);
    CHECK(amiHashedRomLayoutSize(toBytes(table)) == table.size());
    CHECK(amiHashedRomLayoutSize(toBytes(table.substr(0, table.size() - 1))) == 0);

    // No known image has both flags, so what the signature covers then is unknown
    std::string both = headerCopy(table, bytesOfHex(SIGNATURE));
    put(both, offsetof(EFI_CAPSULE_HEADER, Flags), 0x10022, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(imageWith(both))) == U_SUCCESS);
    CHECK(str(model.info(firstItem(model, Types::AptioCapsuleHeader)))
              .find("\nSignature: not verified, its flags aren't known together")
          != std::string::npos);
}

TEST_CASE("No more areas of a hashed ROM layout become items than an image may have")
{
    const UINT32 count = 15;
    const UINT32 hashes = sizeof(AMI_HASHED_ROM_LAYOUT_HEADER) + count * sizeof(AMI_ROM_AREA);
    std::string table = layoutTable(false).substr(0, sizeof(AMI_HASHED_ROM_LAYOUT_HEADER));
    table.resize(hashes + count * SHA256_HASH_SIZE, '\0');
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, TotalSize), table.size(), 4);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, EntryCount), count, 4);
    put(table, offsetof(AMI_HASHED_ROM_LAYOUT_HEADER, HashOffset), hashes, 4);
    const std::string image = imageWith(headerCopy(table, bytesOfHex(SIGNATURE)));
    CHECK(itemsWithLimit(image, 5) <= 10);
    CHECK(itemsWithLimit(image, 1000) > 18);
}

TEST_SUITE_END();

}
