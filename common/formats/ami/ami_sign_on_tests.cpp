/* ami_sign_on_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the sign-on of AMI firmware.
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
#include "ami_sign_on.h"

namespace {

TEST_SUITE_BEGIN("ami_sign_on");

const char* const FIRST_MESSAGE = "Version %x.%02x.%04x. Copyright (C) 2012 American Megatrends, Inc.";
const char* const SECOND_MESSAGE = "BIOS Date: 11/02/2017 17:27:31 Ver: 0ACJA";

// The header, then the messages with a zero behind each
std::string signOn(const std::string & signature, const UINT8 version)
{
    std::string bytes = signature + std::string(1, (char)version) + std::string(2, '\0');
    return bytes + FIRST_MESSAGE + std::string(1, '\0') + SECOND_MESSAGE + std::string(1, '\0');
}

// A volume with a section of the GUID that holds the data
UByteArray sectionImage(const UByteArray & guid, const std::string & data)
{
    const std::string subtype(guid.constData(), sizeof(EFI_GUID));
    const std::string section = ffsSection(EFI_SECTION_FREEFORM_SUBTYPE_GUID, subtype + data);
    return toBytes(ffsVolume({ ffsFile(0x56, EFI_FV_FILETYPE_FREEFORM, section) }, 0x1000));
}

TEST_CASE("AMI's sign-on shows its version and both messages")
{
    const std::string bytes = signOn(AMI_SIGN_ON_SIGNATURE, AMI_SIGN_ON_VERSION);
    const UByteArray guids[] = { AMI_SIGN_ON_SECTION_GUID, AMI_SIGN_ON_SECTION_GUID2 };
    for (const UByteArray & guid : guids) {
        const UByteArray image = sectionImage(guid, bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::AmiSignOn);
        REQUIRE(index.isValid());
        CHECK(str(model.name(index)) == "AMI sign-on");
        CHECK(str(model.text(index)).empty());
        const std::string info = str(model.info(index));
        CHECK(info.find(std::string("\nVersion: 2\nFirst message: ")
                        + FIRST_MESSAGE
                        + "\nSecond message: "
                        + SECOND_MESSAGE)
              != std::string::npos);
        CHECK((model.header(index) == toBytes(bytes.substr(0, sizeof(AMI_SIGN_ON_HEADER)))));
        CHECK((model.body(index) == toBytes(bytes.substr(sizeof(AMI_SIGN_ON_HEADER)))));
        CHECK(model.rowCount(model.parent(index)) == 1);
    }
}

TEST_CASE("An empty message is shown as empty")
{
    const std::string header = std::string(AMI_SIGN_ON_SIGNATURE) + std::string(1, '\x02') + std::string(2, '\0');
    const UByteArray image = sectionImage(AMI_SIGN_ON_SECTION_GUID, header + std::string(2, '\0'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::AmiSignOn);
    REQUIRE(index.isValid());
    CHECK(str(model.info(index)).find("\nFirst message: empty\nSecond message: empty") != std::string::npos);
}

TEST_CASE("What follows the sign-on in its section is padding that moves with it")
{
    const std::string rest = std::string(3, '\0') + "$LGO$" + std::string(4, '\x01');
    const UByteArray image = sectionImage(AMI_SIGN_ON_SECTION_GUID, signOn(AMI_SIGN_ON_SIGNATURE, 2) + rest);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::AmiSignOn);
    REQUIRE(index.isValid());
    const UModelIndex section = model.parent(index);
    REQUIRE(model.rowCount(section) == 2);
    const UModelIndex padding = model.index(1, 0, section);
    CHECK(model.type(padding) == Types::Padding);
    CHECK(model.subtype(padding) == Subtypes::DataPadding);
    CHECK((model.body(padding) == toBytes(rest)));
}

static std::string logo(const UINT8 version, const UINT32 formats, const UINT16 width, const UINT16 height)
{
    std::string bytes(sizeof(AMI_SIGN_ON_LOGO), '\0');
    bytes.replace(0, AMI_SIGN_ON_SIGNATURE_SIZE, AMI_SIGN_ON_LOGO_SIGNATURE);
    bytes[offsetof(AMI_SIGN_ON_LOGO, Version)] = (char)version;
    put(bytes, offsetof(AMI_SIGN_ON_LOGO, Formats), formats, 4);
    put(bytes, offsetof(AMI_SIGN_ON_LOGO, Height), height, 2);
    put(bytes, offsetof(AMI_SIGN_ON_LOGO, Width), width, 2);
    return bytes;
}

TEST_CASE("What a sign-on says about the logo of the vendor is its tail")
{
    const std::string bytes = signOn(AMI_SIGN_ON_SIGNATURE, AMI_SIGN_ON_VERSION);
    const std::string zeros(3, '\0');
    const struct {
        std::string tail;
        const char* info;
    } cases[] = {
        { logo(1, 0x03, 800, 600), "\nLogo formats: 00000003h (BMP, JPEG)\nLargest logo: 800x600" },
        { zeros + logo(1, 0x3C, 1024, 768),
          "\nLogo formats: 0000003Ch (GIF, PCX, PNG, unknown 20h)\nLargest logo: 1024x768" },
        { logo(1, 0x01, 0, 0), "\nLogo formats: 00000001h (BMP)\nLargest logo: not set" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string rests[] = { std::string(), "more" };
        for (int r = 0; r < 2; r++) {
            CAPTURE(r);
            const UByteArray image = sectionImage(AMI_SIGN_ON_SECTION_GUID, bytes + cases[i].tail + rests[r]);
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            CHECK(ParserInvariants(&model).verify(image).empty());
            const UModelIndex index = firstItem(model, Types::AmiSignOn);
            REQUIRE(index.isValid());
            CHECK((model.tail(index) == toBytes(cases[i].tail)));
            CHECK(str(model.info(index)).find(SECOND_MESSAGE + std::string(cases[i].info)) != std::string::npos);
            CHECK(model.rowCount(model.parent(index)) == 1 + r);
        }
    }
}

TEST_CASE("Data behind a sign-on that only look like those about the logo are padding")
{
    const std::string bytes = signOn(AMI_SIGN_ON_SIGNATURE, AMI_SIGN_ON_VERSION);
    const std::string right = logo(1, 1, 800, 600);
    const std::string rests[] = { logo(2, 1, 800, 600), right.substr(0, right.size() - 1), "x" + right };
    for (size_t i = 0; i < sizeof(rests) / sizeof(rests[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(sectionImage(AMI_SIGN_ON_SECTION_GUID, bytes + rests[i])) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::AmiSignOn);
        REQUIRE(index.isValid());
        CHECK(model.tailSize(index) == 0);
        CHECK(str(model.info(index)).find("ogo") == std::string::npos);
        CHECK(model.rowCount(model.parent(index)) == 2);
    }
}

TEST_CASE("Only a whole sign-on of the known version in a section of its GUID is shown as one")
{
    const std::string bytes = signOn(AMI_SIGN_ON_SIGNATURE, AMI_SIGN_ON_VERSION);
    const struct {
        UByteArray guid;
        std::string data;
        int signOns;
    } cases[] = {
        { AMI_SIGN_ON_SECTION_GUID, bytes, 1 },
        { UByteArray(sizeof(EFI_GUID), '\x33'), bytes, 0 },
        { AMI_SIGN_ON_SECTION_GUID, signOn("$NGS$", AMI_SIGN_ON_VERSION), 0 },
        { AMI_SIGN_ON_SECTION_GUID, signOn(AMI_SIGN_ON_SIGNATURE, 1), 0 },
        { AMI_SIGN_ON_SECTION_GUID, bytes.substr(0, bytes.size() - 1), 0 },
        { AMI_SIGN_ON_SECTION_GUID, bytes.substr(0, sizeof(AMI_SIGN_ON_HEADER) + 4), 0 },
        { AMI_SIGN_ON_SECTION_GUID, bytes.substr(0, sizeof(AMI_SIGN_ON_HEADER) - 1), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = sectionImage(cases[i].guid, cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::AmiSignOn) == cases[i].signOns);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
