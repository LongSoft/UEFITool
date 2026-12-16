/* ami_firmware_id_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the firmware ID of AMI firmware.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "ami_firmware_id.h"

namespace {

TEST_SUITE_BEGIN("ami_firmware_id");

static std::string header(const UINT8 version, const UINT16 size)
{
    std::string bytes(sizeof(AMI_FIRMWARE_ID_HEADER), '\0');
    bytes.replace(0, 4, "$FID");
    put(bytes, offsetof(AMI_FIRMWARE_ID_HEADER, Version), version, 1);
    put(bytes, offsetof(AMI_FIRMWARE_ID_HEADER, Size), size, 2);
    bytes.replace(offsetof(AMI_FIRMWARE_ID_HEADER, Tag), 8, "BOARD012");
    bytes.replace(offsetof(AMI_FIRMWARE_ID_HEADER, Guid), 16, std::string(16, '\x22'));
    bytes.replace(offsetof(AMI_FIRMWARE_ID_HEADER, CoreMajorVersion), 2, "05");
    bytes.replace(offsetof(AMI_FIRMWARE_ID_HEADER, CoreMinorVersion), 2, "14");
    bytes.replace(offsetof(AMI_FIRMWARE_ID_HEADER, ProjectMajorVersion), 3, "103");
    bytes.replace(offsetof(AMI_FIRMWARE_ID_HEADER, ProjectMinorVersion), 2, "07");
    return bytes;
}

static std::string buildTime(const UINT16 year = 2016)
{
    std::string bytes(sizeof(AMI_FIRMWARE_ID_TIME), '\0');
    put(bytes, offsetof(AMI_FIRMWARE_ID_TIME, Year), year, 2);
    put(bytes, offsetof(AMI_FIRMWARE_ID_TIME, Month), 5, 1);
    put(bytes, offsetof(AMI_FIRMWARE_ID_TIME, Day), 18, 1);
    put(bytes, offsetof(AMI_FIRMWARE_ID_TIME, Hour), 21, 1);
    put(bytes, offsetof(AMI_FIRMWARE_ID_TIME, Minute), 9, 1);
    put(bytes, offsetof(AMI_FIRMWARE_ID_TIME, Second), 46, 1);
    return bytes;
}

static std::string acpiIds()
{
    return std::string(2, '\xFF') + "OEMID " + std::string("TABLE\0\0\0", 8);
}

static std::string license(const char fill, const std::string & key = std::string())
{
    const size_t dataSize = sizeof(AMI_FIRMWARE_ID_LICENSE) - sizeof(UINT32);
    const std::string size = std::string(1, (char)dataSize) + std::string(3, '\0');
    return size + std::string(dataSize - key.size(), fill) + key;
}

static std::string currentId()
{
    return header(4, 120) + buildTime() + acpiIds() + license('\xFF');
}

static UByteArray imageOf(const std::string & data)
{
    return toBytes(
        ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data)) }, 0x1000));
}

// The info of the only firmware ID of an image with the data, or nothing
static std::string infoOf(const std::string & data)
{
    const UByteArray image = imageOf(data);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::AmiFirmwareId);
    if (!index.isValid())
        return std::string();
    CHECK(countItems(model, Types::AmiFirmwareId) == 1);
    const std::string info = str(model.info(index));
    return info.substr(info.find("\nVersion: ") + 1);
}

static const std::string COMMON_INFO = "BIOS tag: BOARD012\nGUID: 22222222-2222-2222-2222-222222222222"
                                       "\nCore version: 05.14\nProject version: 103.07";
static const std::string TIME_INFO = "\nBuild time: 18.05.2016 21:09:46";

TEST_CASE("A firmware ID shows the versions, the build time and the IDs of the ACPI tables")
{
    const std::string acpiInfo = "\nACPI OEM ID: OEMID\nACPI OEM table ID: TABLE";
    const std::string emptyLicense = "\nWindows product key: not set";
    const struct {
        std::string data;
        std::string info;
    } cases[] = {
        { header(2, 51) + buildTime(), "Version: 2\n" + COMMON_INFO + TIME_INFO },
        { header(3, 67) + buildTime() + acpiIds(), "Version: 3\n" + COMMON_INFO + TIME_INFO + acpiInfo },
        { header(3, 70) + "03PJM50620120329LEO" + buildTime(),
          "Version: 3\n" + COMMON_INFO + "\nVendor version: 03PJM50620120329LEO" + TIME_INFO },
        { currentId(), "Version: 4\n" + COMMON_INFO + TIME_INFO + acpiInfo + emptyLicense },
        { header(4, 136) + buildTime() + acpiIds() + license('\xFF') + std::string(16, '\0'),
          "Version: 4\n" + COMMON_INFO + TIME_INFO + acpiInfo + emptyLicense },
        { header(5, 121) + buildTime() + acpiIds() + license('\xFF') + std::string(1, '\0'),
          "Version: 5\n" + COMMON_INFO + TIME_INFO + acpiInfo + emptyLicense },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        CHECK(infoOf(cases[i].data) == cases[i].info);
    }
}

TEST_CASE("A firmware ID is named by its tag, and what is around it stays data")
{
    const std::string id = currentId();
    const UByteArray image = imageOf("VENDORVERSION012" + id + std::string(8, '\0'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::AmiFirmwareId);
    REQUIRE(index.isValid());
    CHECK(str(model.name(index)) == "AMI firmware ID");
    CHECK(str(model.text(index)) == "BOARD012");
    CHECK((model.header(index) == toBytes(id)));
    CHECK(model.offset(index) == sizeof(EFI_COMMON_SECTION_HEADER) + 16);
    CHECK_FALSE(model.fixed(index));
    CHECK(model.rowCount(model.parent(index)) == 3);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A firmware ID shows the Windows product key in it")
{
    const std::string key = "AAAAA-BBBBB-CCCCC-DDDDD-EEEEE";
    const std::string info = infoOf(header(4, 120) + buildTime() + acpiIds() + license('\0', key));
    CHECK(info.find("\nWindows product key: " + key) != std::string::npos);
}

TEST_CASE("Only the known kinds of firmware IDs are taken for one")
{
    const std::string tail = buildTime() + acpiIds() + license('\xFF') + std::string(32, '\0');
    const struct {
        UINT8 version;
        UINT16 size;
        bool known;
    } cases[] = {
        { 4, 120, true }, { 4, 121, false }, { 5, 120, false }, { 1, 51, false },
        { 2, 67, false }, { 4, 0, false },   { 6, 121, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        CHECK(infoOf(header(cases[i].version, cases[i].size) + tail).empty() == !cases[i].known);
    }
    // One that is cut
    const std::string id = currentId();
    CHECK(infoOf(id.substr(0, id.size() - 1)).empty());
    CHECK(infoOf(id.substr(0, sizeof(AMI_FIRMWARE_ID_HEADER) - 1)).empty());
}

TEST_CASE("A build time that is no date is left out")
{
    const size_t timeAt = sizeof(AMI_FIRMWARE_ID_HEADER);
    const struct {
        UINT8 month;
        UINT8 day;
        bool isShown;
    } cases[] = {
        { 1, 1, true }, { 12, 31, true }, { 0, 1, false }, { 13, 1, false }, { 1, 0, false }, { 1, 32, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string id = currentId();
        put(id, timeAt + offsetof(AMI_FIRMWARE_ID_TIME, Month), cases[i].month, 1);
        put(id, timeAt + offsetof(AMI_FIRMWARE_ID_TIME, Day), cases[i].day, 1);
        const bool isShown = infoOf(id).find("Build time") != std::string::npos;
        CHECK(isShown == cases[i].isShown);
    }
}

TEST_SUITE_END();

}
