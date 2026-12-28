/* microchip_manifest_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the directory and the manifest for an embedded controller.
 */

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"

namespace {

TEST_SUITE_BEGIN("microchip_manifest");

// The controller next to the BIOS verifies parts of the flash: a directory leads to its firmware and to a manifest
// with lists of flash ranges. The numbers of the directory are big-endian
static std::string controllerDirectory()
{
    const UINT32 numbers[] = { 1,       16,      0x53, 0x440, 0x40000, 0x40, 0x400,
                               0x40440, 0x40000, 0x40, 0x400, 0x80880, 0x1B6 };
    std::string directory = "NFHM";
    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++) {
        for (int shift = 24; shift >= 0; shift -= 8)
            directory += (char)(numbers[i] >> shift);
    }
    return directory + std::string(8, '\0');
}

// The signature of the ranges below, made with the published test key of manifestKeyModulus. Big-endian
static const char controllerRangeSignature[] =
    "6199821372566516BFD12D646DE8834A0ED1E1EE83ECCE7BC114BF1B9DD39E22B95A2D00340A961FF6BF0D3BDA9D90CD"
    "87EB82C4BAECF9939D8F038D76DFD8F3B49332BEDF1A5BBD298A56AF0FDD988312F000C40E254EC18FC7CF7081C03C2A"
    "7879A0538F4D91DF7F93FB095AE8F8BC25CB4472D0E1F61ABAC6EB1434DF3F1CA9B9D94FB80A0203AACE8124B319B4E3"
    "27EF48A16136369B449AFACC78F14F42C3D304A639C563A780A2E36318152F26B5899C04A42B00D4B67C18CE6D3139A9"
    "C2983880985C339C60AFD768E297341964C30E9257AAB18A37B4E6B95B6EBAAEFE3052D20E0C510BF6AEBB151AE8CBC4"
    "19CA98A699F18A4AFADDDD279A084C06";

// The end of a list counts from the first byte behind the marker of the first one
static std::string controllerRangeList(const size_t start, const std::vector<std::pair<UINT32, UINT32>> & ranges,
                                       const UINT32 signature, const std::string & key)
{
    std::string list(0x14 + 8 * ranges.size(), '\0');
    put(list, 0x00, 0xF701, 2);
    put(list, 0x02, start + list.size() + key.size() - 0x22, 2);
    const int signatureMethod = key.empty() ? 0 : 2;
    put(list, 0x04, signatureMethod, 1);
    put(list, 0x07, ranges.size(), 1);
    put(list, 0x0C, signature, 4);
    put(list, 0x10, signature + 0xFF, 4);
    for (size_t i = 0; i < ranges.size(); i++) {
        put(list, 0x14 + 4 * i, ranges[i].first, 4);
        put(list, 0x14 + 4 * (ranges.size() + i), ranges[i].second, 4);
    }
    return list + key;
}

static std::string controllerManifest(const UINT32 flashEnd = 0x3FFFF)
{
    const std::string key =
        bytesOfHex("3082010A0282010100") + bytesOfHex(manifestKeyModulus) + bytesOfHex("0203010001");
    std::string manifest = "OPFN" + std::string(0x1C, '\x01');
    manifest += controllerRangeList(0x20, { { 0x23000, 0x23FFF }, { flashEnd - 0xF, flashEnd } }, 0x25000, key);
    manifest += controllerRangeList(manifest.size(), { { 0x24000, 0x24FFF } }, 0x25000, std::string());
    put(manifest, 0x18, manifest.size(), 4);
    return manifest;
}

// The upper half of a flash of 256 KB, which ends with a volume top file and 16 zeros
static std::string controllerFlash(const std::string & manifest)
{
    std::string image(0x10000, '\x22');
    image.replace(0, 0x1000, ffsVolume(std::vector<std::string>(), 0x1000));
    image.replace(0x1000, 0x40, controllerDirectory());
    image.replace(0x2000, manifest.size(), manifest);
    image.replace(0x3000, 0x1000, std::string(0x1000, '\x11'));
    image.replace(0x5000, 0x100, bytesOfHex(controllerRangeSignature));
    return image + topVolume(std::vector<std::string>());
}

TEST_CASE("The directory of a controller's firmware and its manifest are items with their entries and lists")
{
    const UByteArray image = toBytes(controllerFlash(controllerManifest()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());

    const UModelIndex directory = firstItem(model, Types::ControllerDirectory);
    REQUIRE(directory.isValid());
    CHECK(str(model.name(directory)) == "NFHM directory");
    CHECK(str(model.text(directory)) == "");
    CHECK(model.base(directory) == 0x1000);
    CHECK(model.headerSize(directory) == 0x10);
    CHECK(model.fullSize(directory) == 0x40);
    CHECK(str(model.info(directory)).find("Entries: 3\nFirmware version: 10.53\n") != std::string::npos);
    REQUIRE(model.rowCount(directory) == 3);
    const UModelIndex entry = model.index(2, 0, directory);
    CHECK(model.type(entry) == Types::ControllerDirectoryEntry);
    CHECK(str(itemSubtypeToUString(model.type(directory), model.subtype(directory))) == "Microchip");
    CHECK(str(itemSubtypeToUString(model.type(entry), model.subtype(entry))) == "Microchip");
    CHECK(str(model.name(entry)) == "Manifest");
    CHECK(str(model.name(model.index(0, 0, directory))) == "Main firmware");
    CHECK(str(model.name(model.index(1, 0, directory))) == "Backup firmware");
    CHECK(model.headerSize(entry) == 0x10);
    CHECK(str(model.info(entry))
              .find("Data offset: 80880h\nData size: 1B6h (438)\nPFR header offset: 0h\nPFR header size: 0h (0)\n")
          != std::string::npos);

    const UModelIndex firmware = model.index(0, 0, directory);
    CHECK(str(model.info(firmware))
              .find("Data offset: 440h\nData size: 40000h (262144)\n"
                    "PFR header offset: 40h\nPFR header size: 400h (1024)\n")
          != std::string::npos);

    const UModelIndex manifest = firstItem(model, Types::ControllerManifest);
    REQUIRE(manifest.isValid());
    CHECK(str(model.name(manifest)) == "OPFN manifest");
    CHECK(model.base(manifest) == 0x2000);
    CHECK(model.headerSize(manifest) == 0x20);
    CHECK(model.fullSize(manifest) == controllerManifest().size());
    CHECK(str(model.info(manifest)).find("Revision: 101h\nRange lists: 2\n") != std::string::npos);
    REQUIRE(model.rowCount(manifest) == 2);
    const UModelIndex first = model.index(0, 0, manifest);
    CHECK(model.type(first) == Types::ControllerRangeList);
    CHECK(str(itemSubtypeToUString(model.type(manifest), model.subtype(manifest))) == "Microchip");
    CHECK(str(itemSubtypeToUString(model.type(first), model.subtype(first))) == "Microchip");
    CHECK(str(model.name(first)) == "Flash ranges");
    CHECK(model.headerSize(first) == 0x24);
    CHECK(model.bodySize(first) == 0x10E);
    CHECK(str(model.info(first))
              .find("Ranges: 2\nRange 1: 00023000h-00023FFFh\nRange 2: 0003FFF0h-0003FFFFh\n"
                    "Signature method: 02h (RSA, SHA-256, PKCS#1)\n"
                    "Signature location: 00025000h-000250FFh\nKey: RSA, 2048 bits\nSignature: valid\n")
          != std::string::npos);
    const UModelIndex second = model.index(1, 0, manifest);
    CHECK(model.bodySize(second) == 0);
    CHECK(str(model.info(second))
              .find("Ranges: 1\nRange 1: 00024000h-00024FFFh\nSignature method: 00h (none)\n"
                    "Signature location: 00025000h-000250FFh\n"
                    "Key: none\nSignature: not verified, the list has no key\n")
          != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "OPFN"));
    const std::string security = str(parser.getSecurityInfo());
    CHECK(security.find("OPFN manifest found at base 2000h\n") != std::string::npos);
    CHECK(security.find("Signature: valid\n") != std::string::npos);
    const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, first);
    REQUIRE(integrity.size() == 2);
    CHECK(integrity[0].offset == 0x3000);
    CHECK(integrity[0].size == 0x1000);
    CHECK(integrity[0].mechanism == IntegrityMechanisms::ControllerRanges);
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK(integrity[1].group == integrity[0].group);
}

TEST_CASE("The signature of a controller's flash ranges is invalid or tells why it can't be verified")
{
    std::string changed = controllerFlash(controllerManifest());
    changed[0x3800] ^= 1;
    std::string signature = controllerFlash(controllerManifest());
    signature[0x5010] ^= 1;
    std::string key = controllerManifest();
    key[0x20 + 0x24] = '\x31';
    std::string empty = controllerManifest();
    put(empty, 0x20 + 0x14, 0x24000, 4);
    std::string outside = controllerManifest();
    put(outside, 0x20 + 0x14, 0x1F000, 4);
    std::string place = controllerManifest();
    put(place, 0x20 + 0x0C, 0x1F000, 4);
    put(place, 0x20 + 0x10, 0x1F0FF, 4);
    std::string unmapped = controllerFlash(controllerManifest());
    unmapped.resize(0x10000);
    const struct {
        std::string image;
        const char* result;
    } cases[] = {
        { changed, "Signature: invalid\n" },
        { signature, "Signature: invalid\n" },
        { controllerFlash(key), "Signature: not verified, the key can't be read\n" },
        { controllerFlash(empty), "Signature: not verified, a range is empty\n" },
        { controllerFlash(outside), "Signature: not verified, the image doesn't hold a range\n" },
        { controllerFlash(place), "Signature: not verified, the image doesn't hold it\n" },
        { controllerFlash(controllerManifest(0x3FFEF)), "Signature: not verified, the flash size isn't known\n" },
        { unmapped, "Signature: not verified, the flash start isn't known\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(cases[i].image);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex list = firstItem(model, Types::ControllerRangeList);
        REQUIRE(list.isValid());
        CHECK(str(model.info(list)).find(cases[i].result) != std::string::npos);
        CHECK(hasMessage(parser, "The signature of the flash ranges in the OPFN manifest is invalid") == (i < 2));
        const UINT8 result = commonResult(model, IntegrityMechanisms::ControllerRanges);
        CHECK((result == IntegrityResults::Invalid) == (i < 2));
    }
}

TEST_CASE("A signature method of a controller's flash ranges that isn't known is named so")
{
    const struct {
        UINT8 method;
        const char* text;
    } cases[] = {
        { 0x01, "Signature method: 01h (unknown, SHA-256, PKCS#1)\n" },
        { 0x12, "Signature method: 12h (RSA, unknown hash, PKCS#1)\n" },
        { 0x82, "Signature method: 82h (RSA, SHA-256, unknown padding)\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string manifest = controllerManifest();
        manifest[0x20 + 4] = (char)cases[i].method;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(controllerFlash(manifest))) == U_SUCCESS);
        const UModelIndex list = firstItem(model, Types::ControllerRangeList);
        REQUIRE(list.isValid());
        CHECK(str(model.info(list)).find(cases[i].text) != std::string::npos);
    }
}

TEST_CASE("Data that only starts like a controller's directory or manifest stays padding")
{
    const std::string directory = controllerDirectory();
    const std::string manifest = controllerManifest();
    std::vector<std::string> cases(8, directory);
    cases[0][7] = '\x02';                               // Another version
    cases[1].replace(0x10, 4, std::string(4, '\0'));    // An entry that leads to the directory
    cases[2].replace(0x14, 4, std::string(4, '\0'));    // An entry without data
    cases[3] = cases[3].substr(0, 0x3F);                // No end
    cases[4] = manifest.substr(0, manifest.size() - 1); // No end
    cases[5] = manifest;
    put(cases[5], 0x18, manifest.size() + 1, 4); // A byte behind the last list
    cases[6] = manifest;
    cases[6][0x20 + 7] = '\x7F'; // More ranges than fit into the list
    cases[7] = manifest;
    cases[7][0x20] = '\x02'; // Another marker
    for (size_t i = 0; i < cases.size(); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerDirectory) == 0);
        CHECK(countItems(model, Types::ControllerManifest) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// A page with the version of the BIOS, 20h bytes and zeros up to its end
static std::string biosVersionPage(const std::string & version, const std::string & time)
{
    std::string page = "SGVI" + version;
    page.resize(0x19);
    page += time;
    page.resize(0x1000);
    return page;
}

TEST_CASE("The page with the BIOS version for a controller is an item")
{
    std::string image = controllerFlash(controllerManifest());
    image.replace(0x6000, 0x1000, biosVersionPage("A01XYZ.123.250131.07", "142536"));
    const UByteArray data = toBytes(image);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(data) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(data).empty());

    const UModelIndex page = firstItem(model, Types::ControllerBiosVersion);
    REQUIRE(page.isValid());
    CHECK(str(itemTypeToUString(model.type(page))) == "Controller BIOS version");
    CHECK(str(itemSubtypeToUString(model.type(page), model.subtype(page))) == "Microchip");
    CHECK(str(model.name(page)) == "SGVI BIOS version");
    CHECK(str(model.text(page)) == "A01XYZ.123.250131.07");
    CHECK(model.base(page) == 0x6000);
    CHECK(model.headerSize(page) == 0x20);
    CHECK(model.fullSize(page) == 0x1000);
    CHECK(str(model.info(page))
              .find("BIOS version: A01XYZ.123.250131.07\nRollback version: 7\nBuild time: 14:25:36\n")
          != std::string::npos);
}

TEST_CASE("A BIOS version without a number at its end has no rollback version")
{
    std::string image = controllerFlash(controllerManifest());
    image.replace(0x6000, 0x1000, biosVersionPage("A01XYZ", "142536"));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex page = firstItem(model, Types::ControllerBiosVersion);
    REQUIRE(page.isValid());
    CHECK(str(model.info(page)).find("BIOS version: A01XYZ\nBuild time: 14:25:36\n") != std::string::npos);
}

TEST_CASE("Data that only starts like a BIOS version for a controller stays padding")
{
    const std::string pages[] = {
        biosVersionPage("", "142536"),
        biosVersionPage("A01XYZ.123\x01", "142536"),
        biosVersionPage("A01XYZ.123.250131.07X", "142536"), // No zero at its end
        biosVersionPage("A01XYZ.123.250131.07", "14253"),
        biosVersionPage("A01XYZ.123.250131.07", "1425367"),
    };
    for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
        CAPTURE(i);
        std::string image = controllerFlash(controllerManifest());
        image.replace(0x6000, 0x1000, pages[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerBiosVersion) == 0);
    }
}

TEST_SUITE_END();

}
