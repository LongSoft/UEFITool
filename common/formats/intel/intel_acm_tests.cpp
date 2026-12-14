/* intel_acm_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Intel's authenticated code modules.
 */

#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../intel_fit.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_acm.h"

TEST_SUITE_BEGIN("intel_acm");

// A volume ending at 4 GB: a raw file with the bytes given at 60h, and a FIT listing a startup ACM there
static UByteArray startupAcmImage(const std::string & acm)
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, acm));
    const size_t fitOffset = 0x48 + ((0x18 + acm.size() + 7) & ~(size_t)7) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("An ACM in a raw area is an item, whether or not a FIT lists it")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const struct {
        UINT16 moduleSubtype;
        UINT8 subtype;
        const char* name;
    } cases[] = { { INTEL_ACM_SUBTYPE_TXT, Subtypes::TxtAcm, "TXT ACM" },
                  { INTEL_ACM_SUBTYPE_STARTUP, Subtypes::StartupAcm, "Startup ACM" },
                  { INTEL_ACM_SUBTYPE_BOOT_GUARD, Subtypes::BootGuardAcm, "Boot Guard ACM" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
        put(acm, 2, cases[i].moduleSubtype, 2);
        const UByteArray image = componentImage(acm);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::IntelAcm) == 1);
        const UModelIndex item = firstItem(model, Types::IntelAcm);
        CHECK(model.subtype(item) == cases[i].subtype);
        CHECK(str(model.name(item)) == cases[i].name);
        CHECK(model.base(item) == 0x68);
        CHECK(model.headerSize(item) == 4 * ACM_V3_HEADER_DWORDS);
        CHECK(model.fullSize(item) == acm.size());
        CHECK(str(model.info(item)).find("\nHeader version: 00030000h\n") != std::string::npos);
        // Keys, signatures and lists are for the Security tab, which tells only of a module the FIT lists
        CHECK(str(model.info(item)).find("public key") == std::string::npos);
        CHECK_FALSE(model.fixed(item));
        CHECK_FALSE(model.fixed(item.parent()));
        CHECK(parser.getSecurityInfo().isEmpty());
        CHECK(parser.getPublicKeys().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An ACM behind the files of a volume is an item of the volume")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
    std::string volume =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "Test")), 0x1000);
    volume.replace(0x800, acm.size(), acm);
    const UByteArray image = toBytes(volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::IntelAcm) == 1);
    const UModelIndex item = firstItem(model, Types::IntelAcm);
    CHECK(model.base(item) == 0x800);
    CHECK(model.type(item.parent()) == Types::Volume);
    CHECK_FALSE(unknownVolumeData(parser));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Bytes that only start like an ACM make no item")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const struct {
        size_t offset;
        UINT32 value;
    } fields[] = {
        { 0x00, 0x00020002 },                    // An unknown subtype
        { 0x08, 0x20000 },                       // An unknown header version
        { 0x10, 0x8087 },                        // Another vendor
        { 0x04, 0x20 },                          // A header too small for its key
        { 0x78, 0 },                             // No key
        { 0x7C, 0x41 },                          // Scratch space past the end of the module
        { INTEL_ACM_MODULE_SIZE_OFFSET, 0x200 }, // A module past the end of the area
        { INTEL_ACM_MODULE_SIZE_OFFSET, 0x40000000 + ACM_V3_HEADER_DWORDS + 0x40 }, // Right in 32 bits only
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        CAPTURE(i);
        std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
        put(acm, fields[i].offset, fields[i].value, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(acm)) == U_SUCCESS);
        CHECK(countItems(model, Types::IntelAcm) == 0);
        CHECK_FALSE(hasMessage(parser, "ACM"));
    }
}

TEST_CASE("A FIT entry shows a startup ACM's size in bytes")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const UByteArray image = startupAcmImage(acmV3(moduleDwords, 4 * moduleDwords));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::string info = fitEntryInfo(model, 1);
    CHECK(info.find("\nEntry point: ") != std::string::npos);
    CHECK(info.find(str(usprintf("\nComponent size: %Xh (%u)\n", 4 * moduleDwords, 4 * moduleDwords)))
          != std::string::npos);
}

TEST_CASE("A startup ACM whose sizes contradict each other is an error")
{
    // The size of the module counts dwords, and the first one here is right only when its size in bytes is cut to
    // 32 bits. The others leave no room for the key
    const struct {
        size_t offset;
        UINT32 value;
    } fields[] = { { INTEL_ACM_MODULE_SIZE_OFFSET, 0x40000000 + ACM_V3_HEADER_DWORDS + 0x40 },
                   { 0x04, 0x20 },
                   { 0x78, 0x61 } };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        CAPTURE(i);
        std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * (ACM_V3_HEADER_DWORDS + 0x40));
        put(acm, fields[i].offset, fields[i].value, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        CHECK(messageLevel(parser, "Unable to parse ACM") == MessageLevels::Error);
        CHECK(fitEntryInfo(model, 1).find("\nSize: 1h (1)\n") != std::string::npos);
        CHECK(fitEntryInfo(model, 1).find("Entry point") == std::string::npos);
        CHECK(fitEntryInfo(model, 1).find("Component size") == std::string::npos);
        CHECK(parser.getPublicKeys().empty());
    }
}

TEST_CASE("A FIT startup ACM that runs past the file it starts in is read from the volume")
{
    // The raw file holds only the ACM's header, while the module is 100h bytes longer
    const UByteArray image = startupAcmImage(acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * ACM_V3_HEADER_DWORDS));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "Unable to parse ACM"));
    CHECK(fitEntryInfo(model, 1).find("\nEntry point: ") != std::string::npos);
    CHECK(model.type(fitTarget(model, 1)) != Types::Volume);
}

TEST_CASE("A startup ACM of an unknown version and subtype is shown with a warning about each")
{
    std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * (ACM_V3_HEADER_DWORDS + 0x40));
    put(acm, 0x02, 7, 2);
    put(acm, 0x08, 0x90000, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
    CHECK(messageLevel(parser, "Intel ACM with unknown header version 00090000h found") == MessageLevels::Warning);
    CHECK(messageLevel(parser, "Intel ACM with unknown subtype 0007h found") == MessageLevels::Warning);
    CHECK(str(parser.getSecurityInfo()).find("Unknown ACM (0007h) found at base 60h\n") != std::string::npos);
}

TEST_CASE("Only the header of version 0.0 states the exponent of its key")
{
    // Behind a key of 100h bytes, in front of the signature
    const UINT32 headerDwords = (0x80 + 2 * 0x100 + 4) / 4;
    std::string acm(4 * headerDwords, '\0');
    put(acm, 0, INTEL_ACM_MODULE_TYPE, 2);
    put(acm, 2, INTEL_ACM_SUBTYPE_STARTUP, 2);
    put(acm, 4, headerDwords, 4);
    put(acm, 0x10, INTEL_ACM_VENDOR, 4);
    put(acm, INTEL_ACM_MODULE_SIZE_OFFSET, headerDwords, 4);
    put(acm, 0x78, 0x40, 4);
    acm.replace(0x80, 0x100, std::string(0x100, '\x11'));
    put(acm, 0x180, INTEL_ACM_OLD_RSA_EXPONENT, 4);
    acm.replace(0x184, 0x100, std::string(0x100, '\x22'));
    const struct {
        UINT32 version;
        const char* exponent;
        const char* signatureStart;
    } cases[] = { { INTEL_ACM_HEADER_VERSION_0_0, "11h", "2222222222" },
                  { INTEL_ACM_HEADER_VERSION_3_0, "10001h", "1100000022" } };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        put(acm, 0x08, cases[i].version, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        const std::string info = str(parser.getSecurityInfo());
        CHECK(info.find(std::string("ACM RSA public key exponent: ") + cases[i].exponent + "\n")
              != std::string::npos);
        CHECK(info.find(std::string("ACM RSA signature:\n") + cases[i].signatureStart) != std::string::npos);
    }
}

// The security info of a volume whose FIT lists one startup ACM of header version 4.0, with a header of the given
// size in dwords: 3A0h holds the XMSS key and signature, whose index is 95
static std::string acmV4SecurityInfo(const UINT32 headerSize, FfsParser & parser)
{
    std::string acm(4 * headerSize, '\0');
    put(acm, 0, 2, 2);
    put(acm, 2, 1, 2);
    put(acm, 4, headerSize, 4);
    put(acm, 8, 0x40000, 4);
    put(acm, 0x10, 0x8086, 4);
    put(acm, 0x18, headerSize, 4);
    put(acm, 0x78, 0x60, 4);
    acm.replace(0x80, 0x300, std::string(0x300, '\x11'));
    if (acm.size() >= 0x3C4) {
        acm.replace(0x380, 0x20, std::string(0x20, '\x22'));
        acm.replace(0x3A0, 0x20, std::string(0x20, '\x33'));
        put(acm, 0x3C0, 95, 4);
    }
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, acm));
    const size_t fitOffset = 0x48 + ((files[0].size() + 7) & ~(size_t)7) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    REQUIRE(parser.parse(toBytes(topVolume(files, topAddress(0x10000, fitOffset)))) == U_SUCCESS);
    return str(parser.getSecurityInfo());
}

TEST_CASE("A version 4.0 ACM header holds an XMSS public key and signature")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = acmV4SecurityInfo(0x3A0, parser);
    CHECK(info.find("ACM XMSS public key root:\n" + std::string(64, '2') + "\n") != std::string::npos);
    CHECK(info.find("ACM XMSS public key seed:\n" + std::string(64, '3') + "\n") != std::string::npos);
    CHECK(info.find("ACM XMSS signature index: 95\n") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "unknown header version"));
}

TEST_CASE("A version 4.0 ACM header too small for the XMSS fields says so")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = acmV4SecurityInfo(0xE0, parser);
    CHECK(info.find("ACM XMSS") == std::string::npos);
    CHECK(hasMessage(parser, "Intel ACM header of version 00040000h is too small for its XMSS key and signature"));
}

// A startup ACM of version 3.0 with an information table of version 5: a chipset list at 80h of the code, a
// processor list at A0h and a TPM list at D0h
static std::string acmWithLists()
{
    const UINT32 code = 4 * ACM_V3_HEADER_DWORDS;
    std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, code + 0x100);
    acm.replace(code, 16, INTEL_ACM_INFO_UUID.constData(), 16);
    acm[code + 0x11] = INTEL_ACM_INFO_VERSION_TPM;
    put(acm, code + 0x14, code + 0x80, 4);
    put(acm, code + 0x24, 0x00030112, 4); // Version 12h, revision 1.3.0
    put(acm, code + 0x28, code + 0xA0, 4);
    put(acm, code + 0x2C, code + 0xD0, 4);
    put(acm, code + 0x80, 1, 4);
    put(acm, code + 0x88, 0x8086, 2);
    put(acm, code + 0x8A, 0xB00C, 2);
    put(acm, code + 0xA0, 1, 4);
    put(acm, code + 0xA4, 0x906A0, 4);
    put(acm, code + 0xA8, 0xFFF3FF0, 4);
    put(acm, code + 0xD0, 2, 4);
    put(acm, code + 0xD4, 2, 2);
    put(acm, code + 0xD6, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(acm, code + 0xD8, TCG_HASH_ALGORITHM_ID_SHA384, 2);
    return acm;
}

TEST_CASE("The information table of an ACM lists what the module runs on")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(startupAcmImage(acmWithLists())) == U_SUCCESS);
    const std::string info = str(parser.getSecurityInfo());
    CHECK(info.find("\nACM information table:\nChipset ACM type: 00h\nVersion: 05h\n") != std::string::npos);
    CHECK(info.find("\nACM version: 12h\nACM revision: 1.3.0\n"
                    "Chipset IDs: 1\n"
                    "Flags: 00000000h, Vendor ID: 8086h, Device ID: B00Ch, Revision ID: 0000h\n"
                    "Processor IDs: 1\n"
                    "FMS: 000906A0h, FMS mask: 0FFF3FF0h, Platform ID: 0000000000000000h, "
                    "Platform mask: 0000000000000000h\n"
                    "TPM capabilities: 00000002h\n"
                    "TPM algorithms: SHA256 SHA384\n")
          != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "ACM information table"));
}

TEST_CASE("A list of an ACM that runs past the module is an error and leaves the other lists")
{
    // The bytes behind the module belong to the file, so the number of entries has to fit into the module itself.
    // The last count is a negative number in 32 bits
    const UINT32 counts[] = { 8, 0x10000000, 0xFFFFFFFF };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string acm = acmWithLists() + std::string(0x100, '\0');
        put(acm, 4 * ACM_V3_HEADER_DWORDS + 0x80, counts[i], 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        const std::string info = str(parser.getSecurityInfo());
        CHECK(info.find("Chipset IDs") == std::string::npos);
        CHECK(info.find("Processor IDs: 1\n") != std::string::npos);
        CHECK(info.find("TPM algorithms: SHA256 SHA384\n") != std::string::npos);
        CHECK(messageLevel(parser, "Unable to parse the lists of the ACM information table")
              == MessageLevels::Error);
    }
}

TEST_CASE("The information table has the lists of its version only")
{
    const struct {
        char version;
        bool processors;
        bool algorithms;
    } cases[] = { { 3, false, false }, { 4, true, false }, { 5, true, true } };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string acm = acmWithLists();
        acm[4 * ACM_V3_HEADER_DWORDS + 0x11] = cases[i].version;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        const std::string info = str(parser.getSecurityInfo());
        CHECK((info.find("Processor IDs") != std::string::npos) == cases[i].processors);
        CHECK((info.find("TPM algorithms") != std::string::npos) == cases[i].algorithms);
    }
}

TEST_SUITE_END();
