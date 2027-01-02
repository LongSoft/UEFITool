/* ami_bios_guard_package_tests.cpp

 Copyright (c) 2027, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of AMI BIOS Guard update packages.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/ami_packages.h"
#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_pe.h"
#include "../uefi/uefi_section.h"
#include "ami_nvar.h"
#include "ami_bios_guard_package.h"

namespace {

TEST_SUITE_BEGIN("ami_bios_guard_package");

static std::string volumeWithFile()
{
    const std::string section = ffsSection(EFI_SECTION_RAW, std::string(0x40, 'x'));
    return ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, section) }, 0x2000);
}

// A store of variables in one block, and a boot block whose volume is split into two
static std::vector<TestPart> twoParts()
{
    const std::string volume = volumeWithFile();
    std::vector<TestPart> parts;
    parts.push_back({ "NVRAM", 1, 0, { std::string(0x1000, '\xFF') } });
    parts.push_back({ "FV_BB", 1, 0x7FE000, { volume.substr(0, 0x1000), volume.substr(0x1000) } });
    return parts;
}

// The items with their types, names and sizes, to compare two trees
static std::string shapeOf(const TreeModel & model, const UModelIndex & parent = UModelIndex(),
                           const int level = 0)
{
    std::string shape;
    for (int i = 0; i < model.rowCount(parent); i++) {
        const UModelIndex item = model.index(i, 0, parent);
        shape += std::string((size_t)level, ' ') + std::to_string(model.type(item)) + " " + str(model.name(item));
        shape += " " + std::to_string(model.fullSize(item)) + "\n" + shapeOf(model, item, level + 1);
    }
    return shape;
}

// The package with a text of its list replaced, and the size and checksum that fit the new one
static std::string withListText(const std::string & package, const std::string & text, const std::string & newText)
{
    const size_t headerSize = amiPackageHeader(twoParts()).size();
    std::string header = package.substr(0, headerSize);
    header.replace(header.find(text), text.size(), newText);
    put(header, 0, header.size(), 4);
    sumAmiPackageHeader(header, header.size());
    return header + package.substr(headerSize);
}

static UModelIndex partAt(const TreeModel & model, const int row)
{
    return model.index(row, 0, firstItem(model, Types::AmiBiosGuardPackage));
}

TEST_CASE("The parts of an AMI BIOS Guard package have their volumes below them")
{
    const UByteArray file = toBytes(amiPackage(twoParts()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(file).empty());
    CHECK(parser.getMessages().empty());
    REQUIRE(countItems(model, Types::AmiBiosGuardPackage) == 1);
    REQUIRE(countItems(model, Types::AmiBiosGuardPackagePart) == 2);
    const UModelIndex package = model.index(0, 0);
    CHECK(model.type(package) == Types::AmiBiosGuardPackage);
    CHECK(model.fullSize(package) == (UINT32)file.size());
    CHECK((byteString(model.header(package)) == amiPackageHeader(twoParts())));
    CHECK(str(model.info(package)).find("\nParts: 2\nBlocks: 3") != std::string::npos);

    const UModelIndex part = partAt(model, 1);
    CHECK(str(model.name(part)) == "Package part");
    CHECK(str(model.text(part)) == "FV_BB");
    CHECK((byteString(model.uncompressedData(part)) == volumeWithFile()));
    CHECK(countItems(model, Types::Volume, part) == 1);
    CHECK(countItems(model, Types::File, part) == 1);
    CHECK(countItems(model, Types::Volume) == 1);
    const std::string info = str(model.info(part));
    CHECK(info.find("\nName: FV_BB\nOption: /OPT1\nFlags: 1h\n") != std::string::npos);
    CHECK(info.find("\nBlocks: 2\nWritten to: 007FE000h-007FFFFFh\n") != std::string::npos);
    CHECK(info.find("\nPlatform: AlderLake\nBIOS SVN: 3h\nEC SVN: FFFFFFFFh") != std::string::npos);
    CHECK(info.find("Index") == std::string::npos);
    PACKAGE_PART_RECORD record = { };
    REQUIRE(model.record(part, record));
    CHECK(record.address == 0x7FE000);
    CHECK(record.flags == PackagePartFlags::HasAddress);
}

TEST_CASE("A part of an AMI BIOS Guard package whose blocks don't follow each other has no address")
{
    const std::vector<TestPart> parts = twoParts();
    std::string bytes = amiPackageHeader(parts) + amiPackageBlock(0, parts[0].blocks[0]);
    bytes += amiPackageBlock(0x7FE000, parts[1].blocks[0]) + amiPackageBlock(0x700000, parts[1].blocks[1]);
    const UByteArray file = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(file).empty());
    REQUIRE(countItems(model, Types::AmiBiosGuardPackagePart) == 2);
    PACKAGE_PART_RECORD record = { };
    REQUIRE(model.record(partAt(model, 1), record));
    CHECK(record.flags == 0);
    CHECK(str(model.info(partAt(model, 1))).find("\nWritten to: not known\n") != std::string::npos);
    CHECK(countItems(model, Types::Volume) == 1);
}

TEST_CASE("The index in the title of an AMI BIOS Guard package goes to its parts")
{
    const std::vector<TestPart> parts = twoParts();
    const std::string plain = amiPackage(parts);
    const std::string blocks = plain.substr(amiPackageHeader(parts).size());
    const UByteArray file = toBytes(amiPackageHeader(parts, "II001a0003") + blocks);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(file).empty());
    REQUIRE(countItems(model, Types::AmiBiosGuardPackagePart) == 2);
    CHECK(str(model.info(partAt(model, 0))).find("\nIndex: 1Ah\n") != std::string::npos);
    CHECK(str(model.info(partAt(model, 1))).find("\nIndex: 3h\n") != std::string::npos);
}

TEST_CASE("A backup in an AMI BIOS Guard package is a part with contents of its own")
{
    std::vector<TestPart> parts = twoParts();
    parts.push_back({ "FV_BB_BACKUP", 9, 0x400000, { volumeWithFile() } });
    const UByteArray file = toBytes(amiPackage(parts));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(file).empty());
    REQUIRE(countItems(model, Types::AmiBiosGuardPackagePart) == 3);
    const UModelIndex backup = partAt(model, 2);
    CHECK(countItems(model, Types::Volume, backup) == 1);
    CHECK(str(model.info(backup)).find("\nFlags: 9h (backup)\n") != std::string::npos);
    PACKAGE_PART_RECORD record = { };
    REQUIRE(model.record(backup, record));
    CHECK(record.flags == (PackagePartFlags::HasAddress | PackagePartFlags::IsBackup));
}

TEST_CASE("All parts of an AMI BIOS Guard package are unpacked, however many it has")
{
    std::vector<TestPart> parts;
    for (UINT32 i = 0; i < 40; i++)
        parts.push_back({ "FV_" + std::to_string(i), 1, i * 0x2000, { volumeWithFile() } });
    const UByteArray file = toBytes(amiPackage(parts));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(countItems(model, Types::AmiBiosGuardPackagePart) == 40);
    CHECK(countItems(model, Types::Volume) == 40);
}

// The records of a kind that the items of the tree have
static size_t countRecords(const TreeModel & model, const UINT16 kind, const UModelIndex & parent = UModelIndex())
{
    size_t count = 0;
    for (int i = 0; i < model.rowCount(parent); i++) {
        const UModelIndex item = model.index(i, 0, parent);
        count += model.records(item, kind).size() + countRecords(model, kind, item);
    }
    return count;
}

static size_t countInfos(const TreeModel & model, const std::string & text,
                         const UModelIndex & parent = UModelIndex())
{
    size_t count = 0;
    for (int i = 0; i < model.rowCount(parent); i++) {
        const UModelIndex item = model.index(i, 0, parent);
        count += countInfos(model, text, item);
        if (str(model.info(item)).find(text) != std::string::npos)
            count++;
    }
    return count;
}

TEST_CASE("No address is shown in an update package")
{
    const std::string secCore = ffsFile(0x21, EFI_FV_FILETYPE_SECURITY_CORE, teSection(0, 0, 0));
    const std::string volume = topVolume({ secCore });
    TreeModel image;
    FfsParser imageParser(&image);
    REQUIRE(imageParser.parse(toBytes(volume)) == U_SUCCESS);
    CHECK(countRecords(image, RecordKinds::AddressMapping) == 1);
    CHECK(countInfos(image, "ddress: FFFF") != 0);

    const UByteArray file = toBytes(amiPackage({ { "FV_BB", 1, 0xFF0000, { volume } } }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(file).empty());
    CHECK(countItems(model, Types::Volume) == 1);
    CHECK(countRecords(model, RecordKinds::AddressMapping) == 0);
    CHECK(countInfos(model, "ddress: FFFF") == 0);
    // The made-up volume top file holds no sections, which is all there is to tell
    CHECK(parser.getMessages().size() == 1);
    CHECK(messageCount(parser, "Non-UEFI data found in sections area") == 1);
}

// A volume with a variable "Lang", whose data are "en", and a driver
static std::string volumeWithVariableAndDriver()
{
    const std::string variable = std::string("NVAR\x12\x00\xFF\xFF\xFF\x82\x00", 11) + std::string("Lang\0en", 7);
    const std::string store = variable + std::string(0x40, '\xFF');
    std::string driver = teSection(0, 0, 0);
    driver[sizeof(EFI_COMMON_SECTION_HEADER) + offsetof(EFI_IMAGE_TE_HEADER, Subsystem)] =
        EFI_IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER;
    return ffsVolume({ ffsFileWithGuid(byteString(NVRAM_NVAR_STORE_FILE_GUID), EFI_FV_FILETYPE_RAW, store),
                       ffsFile(0x22, EFI_FV_FILETYPE_DRIVER, driver) },
                     0x2000);
}

TEST_CASE("Nothing is said about the image as a whole in an update package")
{
    const char* const warning = "also holds a variable store, so it stays writable";
    const std::string volumes = volumeWithVariableAndDriver() + volumeWithVariableAndDriver();
    TreeModel image;
    FfsParser imageParser(&image);
    REQUIRE(imageParser.parse(toBytes(volumes)) == U_SUCCESS);
    CHECK(messageCount(imageParser, warning) == 2);
    CHECK(countRecords(image, RecordKinds::VolumeCopy) == 2);
    CHECK(pinsOf(image, firstItem(image, Types::Volume)).size() == 1);

    // Behind the blocks the volumes are bytes of the file too, but not at their place in the flash
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(amiPackage(twoParts(), volumes))) == U_SUCCESS);
    CHECK(countItems(model, Types::NvarEntry) == 2);
    CHECK(messageCount(parser, warning) == 0);
    CHECK(countRecords(model, RecordKinds::VolumeCopy) == 0);
    const UModelIndex package = model.index(0, 0);
    const UModelIndex volume = model.index(model.rowCount(package) - 1, 0, package);
    REQUIRE(model.type(volume) == Types::Volume);
    CHECK(pinsOf(model, volume).empty());
}

TEST_CASE("A file that only begins like an AMI BIOS Guard package is read as an image")
{
    const std::string good = amiPackage(twoParts());
    std::vector<std::string> files;
    files.push_back(good.substr(0, good.size() - 1)); // The download stopped in the last block
    std::string other = good;
    other.replace(other.find(" 2 ;FV_BB"), 2, " 0");
    files.push_back(other);
    other.replace(other.find(" 0 ;FV_BB"), 2, " 3");
    files.push_back(other);
    other.replace(other.find(" 3 ;FV_BB"), 2, " x");
    files.push_back(other);
    other = good;
    other.replace(0, 4, "\xFF\xFF\xFF\xFF");
    files.push_back(other);
    other = good;
    other.replace(other.find("CONFIGURATIONS"), 6, "TABLES");
    files.push_back(other);
    files.push_back(withListText(good, " 2 ;FV_BB", " 4294967298 ;FV_BB")); // Two, when it is cut to 32 bits
    files.push_back(withListText(good, "FV_BB", std::string("FV\x01", 3)));
    files.push_back(withListText(good, "FV_BB", std::string(0x10000, 'F')));
    files.push_back(withListText(good, "CONFIGURATIONS\r", "CONFIGURATIONSII0001\r")); // For one part of two
    files.push_back(withListText(good, "CONFIGURATIONS\r", "CONFIGURATIONSII0001000x\r"));
    files.push_back(withListText(good, "1 /OPT1 2 ;FV_BB\r\n", "1 /OPT1 2 ;FV_BB"));
    other = good;
    put(other, 0, 0x10, 4); // The header ends in front of the list
    files.push_back(other);
    files.push_back(amiPackage(std::vector<TestPart>(), good));
    files.push_back(amiPackage(std::vector<TestPart>(257, twoParts()[0])));
    files.push_back(amiPackage({ { "NVRAM", 1, 0, { std::string() } } }, good));
    for (size_t i = 0; i < files.size(); i++) {
        CAPTURE(i);
        const UByteArray file = toBytes(files[i]);
        TreeModel model;
        FfsParser parser(&model);
        const USTATUS result = parser.parse(file);
        CHECK(ParserInvariants(&model).verify(file).empty());
        CHECK(countItems(model, Types::AmiBiosGuardPackage) == 0);
        CHECK(messageCount(parser, "has the mark of an AMI BIOS Guard package") == 1);
        CHECK(messageLevel(parser, "has the mark of an AMI BIOS Guard package") == MessageLevels::Warning);

        std::string unmarked = files[i];
        unmarked.replace(8, 8, "_AMIPFAX");
        TreeModel unmarkedModel;
        FfsParser unmarkedParser(&unmarkedModel);
        CHECK(result == unmarkedParser.parse(toBytes(unmarked)));
        CHECK(shapeOf(model) == shapeOf(unmarkedModel));
        CHECK(parser.getMessages().size() == unmarkedParser.getMessages().size() + 1);
    }
}

TEST_CASE("The warning about an AMI BIOS Guard package that doesn't fit names the part")
{
    const std::string good = amiPackage(twoParts());
    std::string tooLarge = good;
    tooLarge.replace(0, 4, "\xFF\xFF\xFF\xFF");
    // The list is whole, but the header goes on behind the end of the file
    std::string listOnly = amiPackageHeader(twoParts());
    put(listOnly, 0, listOnly.size() + 1, 4);
    const struct {
        std::string file;
        const char* what;
    } cases[] = {
        { good.substr(0, good.size() - 1), "but its part 2 (FV_BB) doesn't fit, so it is read as an image" },
        { tooLarge, "but its header doesn't fit, so it is read as an image" },
        { listOnly, "but its header doesn't fit, so it is read as an image" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(cases[i].file));
        CHECK(messageCount(parser, cases[i].what) == 1);
    }
}

TEST_CASE("A part of an AMI BIOS Guard package can end at 4 GB, but not behind it")
{
    const struct {
        UINT32 address;
        const char* place;
    } cases[] = {
        { 0xFFFFF000, "\nWritten to: FFFFF000h-FFFFFFFFh\n" },
        { 0xFFFFF800, "\nWritten to: not known\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<TestPart> parts = { { "FV_BB", 1, cases[i].address, { std::string(0x1000, 'd') } } };
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(amiPackage(parts))) == U_SUCCESS);
        CHECK(str(model.info(partAt(model, 0))).find(cases[i].place) != std::string::npos);
    }
}

TEST_CASE("What follows the blocks of an AMI BIOS Guard package is searched too")
{
    const UByteArray file = toBytes(amiPackage(twoParts(), std::string(0x100, '\xFF') + volumeWithFile()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(file).empty());
    const UModelIndex package = firstItem(model, Types::AmiBiosGuardPackage);
    REQUIRE(model.rowCount(package) == 4);
    CHECK(model.type(model.index(2, 0, package)) == Types::Padding);
    CHECK(model.fullSize(model.index(2, 0, package)) == 0x100);
    CHECK(model.type(model.index(3, 0, package)) == Types::Volume);
}

// What a package says about its checksum and signatures, and the numbers of its messages
struct PackageChecks {
    std::string package;
    std::string part; // The second one
    std::string messages;
    std::string security;
};

static PackageChecks checksOf(const std::string & bytes)
{
    const UByteArray file = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(file).empty());
    REQUIRE(countItems(model, Types::AmiBiosGuardPackage) == 1);
    PackageChecks checks;
    checks.package = str(model.info(model.index(0, 0)));
    checks.part = str(model.info(partAt(model, 1)));
    for (const Message & message : parser.getMessages())
        checks.messages += str(messageNumberToUString(message.number)) + " ";
    checks.security = str(parser.getSecurityInfo());
    return checks;
}

static bool has(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

static const size_t SIGNATURE_SIZE = 0x100;

TEST_CASE("The checksum and all signatures of an AMI BIOS Guard package are verified")
{
    const std::string bytes = signedAmiPackage(twoParts(), std::string(0x20, '\xFF'));
    const PackageChecks checks = checksOf(bytes);
    CHECK(checks.messages == "");
    CHECK(has(checks.package, "h, valid\nValue at 10h: 63h\n"));
    CHECK(has(checks.package, "\nSignature scheme: RSA-2048 with SHA256\nSignature: valid"));
    CHECK(has(checks.part, "\nSignature scheme: RSA-2048 with SHA256\nBlock signatures: valid"));

    const UByteArray file = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    const UModelIndex package = model.index(0, 0);
    CHECK((byteString(model.tail(package)) == bytes.substr(bytes.size() - SIGNATURE_SIZE)));
    const size_t covered = bytes.size() - SIGNATURE_SIZE;
    CHECK(ownProtections(model, package)
          == str(usprintf("SHA-256 signature valid 0h+%Xh own %Xh+100h\n", (UINT32)covered, (UINT32)covered)));
    // Two blocks of 30h bytes of header, 20h of script, 1000h of data and 20Ch of certificate
    const std::string ofBlocks = ownProtections(model, partAt(model, 1));
    CHECK(ofBlocks
          == "SHA-256 signature valid 0h+1050h own 1050h+20Ch\n"
             "SHA-256 signature valid 125Ch+1050h own 22ACh+20Ch\n");
    CHECK(isSignatureMechanism(IntegrityMechanisms::AmiPackageSignature));
    CHECK(model.coverageKind(package) == CoverageKinds::Signature);
    const UModelIndex volume = firstItem(model, Types::Volume);
    CHECK(model.coverage(volume) == ItemCoverage::Full);
    CHECK(model.coverageResult(volume) == IntegrityResults::Valid);
    const std::string security = str(parser.getSecurityInfo());
    CHECK(has(security, "AMI BIOS Guard package found"));
    const size_t key = security.find("RSA public key:");
    REQUIRE(key != std::string::npos);
    CHECK(security.find("RSA public key:", key + 1) == std::string::npos);
}

TEST_CASE("A changed byte in an AMI BIOS Guard package makes the signatures over it invalid")
{
    // The last byte of data, in the free space of the volume, which complains too
    std::string bytes = signedAmiPackage(twoParts());
    const size_t certificateSize = 0x20C;
    bytes[bytes.size() - SIGNATURE_SIZE - certificateSize - 1] ^= 1;
    const PackageChecks checks = checksOf(bytes);
    CHECK(checks.messages == "PFAT-003 VOL-014 PFAT-004 ");
    CHECK(has(checks.part, "\nInvalid block signatures: 1 of 2"));
    CHECK_FALSE(has(checks.part, "Block signatures: valid"));
    CHECK(has(checks.package, "\nSignature: invalid"));
}

TEST_CASE("A changed letter in the list of an AMI BIOS Guard package makes its checksum invalid")
{
    std::string bytes = signedAmiPackage(twoParts());
    bytes.replace(bytes.find("/OPT0"), 5, "/OPU0");
    const PackageChecks checks = checksOf(bytes);
    CHECK(checks.messages == "PFAT-002 PFAT-004 ");
    CHECK(has(checks.package, "h, invalid, should be "));
    CHECK(has(checks.part, "\nBlock signatures: valid"));
}

TEST_CASE("An AMI BIOS Guard package with data behind its signature is not called invalid")
{
    const PackageChecks checks = checksOf(signedAmiPackage(twoParts()) + std::string(SIGNATURE_SIZE, 'x') + "y");
    CHECK(checks.messages == "");
    CHECK(has(checks.package, "\nSignature: not verified"));
    CHECK(has(checks.package, "the file doesn't end with a signature of its key"));
}

TEST_CASE("An AMI BIOS Guard package that ends with blank bytes has no signature")
{
    std::string bytes = signedAmiPackage(twoParts());
    bytes.replace(bytes.size() - SIGNATURE_SIZE, SIGNATURE_SIZE, SIGNATURE_SIZE, '\xFF');
    const PackageChecks checks = checksOf(bytes);
    CHECK(checks.messages == "");
    CHECK(has(checks.package, "\nSignature: none"));
}

TEST_CASE("The signatures of an AMI BIOS Guard package are verified up to a limit, and the rest is counted")
{
    const std::string block = amiPackageBlock(0x7FF000, "d", true);
    const struct {
        size_t blocks;
        const char* text;
    } cases[] = {
        { 1024, "\nBlock signatures: valid" },
        { 1025, "\nBlock signatures not verified: 1 of 1024\n  the file has too many blocks" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<TestPart> parts = {
            { "FV_A", 1, 0, { "d" } }, { "FV_B", 1, 0, std::vector<std::string>(cases[i].blocks - 1, "d") }
        };
        std::string bytes = amiPackageHeader(parts);
        for (size_t j = 0; j < cases[i].blocks; j++)
            bytes += block;
        const PackageChecks checks = checksOf(bytes);
        CHECK(checks.messages == "");
        CAPTURE(checks.part);
        CHECK(has(checks.part, cases[i].text));
        CHECK(has(checks.part, "Block signatures: valid") == (i == 0));
    }
}

TEST_CASE("A part of an AMI BIOS Guard package wholly behind the limit has no signature scheme and no records")
{
    const std::string block = amiPackageBlock(0x7FF000, "d", true);
    const std::vector<TestPart> parts = { { "FV_A", 1, 0, std::vector<std::string>(1024, "d") },
                                          { "FV_B", 1, 0, { "d" } } };
    std::string bytes = amiPackageHeader(parts);
    for (size_t i = 0; i < 1025; i++)
        bytes += block;
    const PackageChecks checks = checksOf(bytes);
    CHECK(has(checks.part, "\nBlock signatures not verified: 1 of 1\n  the file has too many blocks"));
    CHECK_FALSE(has(checks.part, "Signature scheme"));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
    CHECK(ownProtections(model, partAt(model, 1)) == "");
}

TEST_CASE("An unsigned block in an AMI BIOS Guard package is counted")
{
    const std::vector<TestPart> parts = twoParts();
    std::string bytes = amiPackageHeader(parts) + amiPackageBlock(0, parts[0].blocks[0], true);
    bytes += amiPackageBlock(0x7FE000, parts[1].blocks[0], true) + amiPackageBlock(0x7FF000, parts[1].blocks[1]);
    const PackageChecks checks = checksOf(bytes);
    CHECK(has(checks.part, "\nUnsigned blocks: 1 of 2"));
    CHECK_FALSE(has(checks.part, "Block signatures: valid"));

    // The end of the file can't be a signature without a key, or if it is shorter than one
    const char* const notVerified =
        "\nSignature: not verified\n  the file doesn't end with a signature of its key";
    CHECK(has(checksOf(bytes + "xy").package, notVerified));
    CHECK(has(checksOf(amiPackage(parts, "xy")).package, notVerified));

    const PackageChecks unsignedOnes = checksOf(amiPackage(parts));
    CHECK(has(unsignedOnes.part, "\nBlock signatures: none"));
    CHECK_FALSE(has(unsignedOnes.part, "Unsigned blocks"));
    CHECK(unsignedOnes.security == "");
    CHECK(has(unsignedOnes.package, "\nSignature: none"));
}

TEST_CASE("The brute-force search leaves the parts of an AMI BIOS Guard package as they are")
{
    const UByteArray file = toBytes(amiPackage(twoParts(), std::string(0x100, '\xFF') + volumeWithFile()));
    TreeModel model;
    TreeModel searched;
    FfsParser parser(&model);
    FfsParser searcher(&searched);
    REQUIRE(parser.parse(file) == U_SUCCESS);
    searcher.setBruteForce(true);
    REQUIRE(searcher.parse(file) == U_SUCCESS);
    CHECK(ParserInvariants(&searched).verify(file).empty());
    CHECK(shapeOf(model) == shapeOf(searched));
}

TEST_SUITE_END();

}
