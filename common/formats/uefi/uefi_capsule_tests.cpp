/* uefi_capsule_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of capsules.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../ami/ami_capsule_header.h"
#include "uefi_capsule.h"
#include "uefi_file.h"

namespace {

TEST_SUITE_BEGIN("uefi_capsule");

// A volume with one application in it, the image of the capsules here
static std::string capsuleImage()
{
    return ffsVolume(
        std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_APPLICATION, pe32Section(0, 0, 0))));
}

// A header of the UEFI layout in front of the image
static std::string uefiCapsule(const std::string & guid, const UINT32 flags, const std::string & image)
{
    std::string header(sizeof(EFI_CAPSULE_HEADER), '\0');
    header.replace(offsetof(EFI_CAPSULE_HEADER, CapsuleGuid), sizeof(EFI_GUID), guid);
    put(header, offsetof(EFI_CAPSULE_HEADER, HeaderSize), sizeof(EFI_CAPSULE_HEADER), 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, Flags), flags, 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), sizeof(EFI_CAPSULE_HEADER) + image.size(), 4);
    return header + image;
}

// A function, as the GUID is a global of another file, which may be set up after the statics here
static std::string uefiCapsuleGuid()
{
    return std::string(EFI_CAPSULE_GUID.constData(), sizeof(EFI_GUID));
}

// A GUID no list holds, such as the one a platform's firmware has in its ESRT
static const std::string platformGuid("\x01\x23\x45\x67\x89\xAB\xCD\xEF\x01\x23\x45\x67\x89\xAB\xCD\xEF", 16);

TEST_CASE("A UEFI capsule shows its header, and the image below it")
{
    const std::string image = capsuleImage();
    const UByteArray capsule =
        toBytes(uefiCapsule(uefiCapsuleGuid(), EFI_CAPSULE_HEADER_FLAG_PERSIST_ACROSS_RESET, image));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(capsule) == U_SUCCESS);
    const UModelIndex root = firstItem(model, Types::Capsule);
    REQUIRE(root.isValid());
    CHECK(model.subtype(root) == Subtypes::UefiCapsule);
    CHECK(model.name(root) == UString("UEFI capsule"));
    CHECK(str(model.info(root))
              .find("Capsule GUID: 3B6686BD-0D76-4030-B70E-B5519E2FC5A0\n"
                    + str(usprintf("Image size: %Xh (%u)\n", (UINT32)image.size(), (UINT32)image.size()))
                    + "Flags: 00010000h")
          != std::string::npos);
    CHECK(model.headerSize(root) == sizeof(EFI_CAPSULE_HEADER));
    CHECK(firstItem(model, Types::Volume, root).isValid());
    CHECK(ParserInvariants(&model).verify(capsule).empty());
}

TEST_CASE("A header of the UEFI layout makes a capsule of any GUID, unless a reserved flag is set or sizes differ")
{
    const std::string image = capsuleImage();
    const std::string platform = uefiCapsule(platformGuid, 0, image);
    const std::string reservedFlag = uefiCapsule(platformGuid, EFI_CAPSULE_HEADER_FLAG_RESERVED, image);
    const std::string longerFile = platform + std::string(0x10, '\xFF');
    struct Case {
        std::string data;
        bool capsule;
    };
    const Case cases[] = { { platform, true }, { reservedFlag, false }, { longerFile, false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray data = toBytes(cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(data) == U_SUCCESS);
        CHECK(firstItem(model, Types::Capsule).isValid() == cases[i].capsule);
        // Without a capsule, the volume is still found in the data
        CHECK(firstItem(model, Types::Volume).isValid());
        CHECK(ParserInvariants(&model).verify(data).empty());
    }
}

TEST_CASE("A UEFI capsule whose sizes don't fit its data is an error, and the data is parsed without it")
{
    const std::string capsule = uefiCapsule(uefiCapsuleGuid(), 0, capsuleImage());
    std::string longHeader = capsule;
    put(longHeader, offsetof(EFI_CAPSULE_HEADER, HeaderSize), capsule.size() + 1, 4);
    std::string longImage = capsule;
    put(longImage, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), capsule.size() + 0x10, 4);
    struct Case {
        std::string data;
        const char* message;
    };
    const Case cases[] = { { longHeader, "UEFI capsule header size of" },
                           { longImage, "UEFI capsule image size of" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray data = toBytes(cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(data) == U_SUCCESS);
        CHECK(hasMessage(parser, cases[i].message));
        CHECK_FALSE(firstItem(model, Types::Capsule).isValid());
        CHECK(ParserInvariants(&model).verify(data).empty());
    }
}

// Toshiba's header in front of the image, with the flags last
static std::string toshibaCapsule(const std::string & image)
{
    std::string header(sizeof(TOSHIBA_CAPSULE_HEADER), '\0');
    header.replace(offsetof(TOSHIBA_CAPSULE_HEADER, CapsuleGuid), sizeof(EFI_GUID),
                   std::string(TOSHIBA_CAPSULE_GUID.constData(), sizeof(EFI_GUID)));
    put(header, offsetof(TOSHIBA_CAPSULE_HEADER, HeaderSize), sizeof(TOSHIBA_CAPSULE_HEADER), 4);
    put(header, offsetof(TOSHIBA_CAPSULE_HEADER, FullSize), sizeof(TOSHIBA_CAPSULE_HEADER) + image.size(), 4);
    put(header, offsetof(TOSHIBA_CAPSULE_HEADER, Flags), EFI_CAPSULE_HEADER_FLAG_PERSIST_ACROSS_RESET, 4);
    return header + image;
}

// An unsigned Aptio capsule, whose header is the UEFI one and the offset of the image
static std::string unsignedAptioCapsule(const std::string & image)
{
    std::string header(sizeof(APTIO_CAPSULE_HEADER), '\0');
    header.replace(offsetof(EFI_CAPSULE_HEADER, CapsuleGuid), sizeof(EFI_GUID),
                   std::string(APTIO_UNSIGNED_CAPSULE_GUID.constData(), sizeof(EFI_GUID)));
    put(header, offsetof(EFI_CAPSULE_HEADER, HeaderSize), sizeof(APTIO_CAPSULE_HEADER), 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), sizeof(APTIO_CAPSULE_HEADER) + image.size(), 4);
    put(header, offsetof(APTIO_CAPSULE_HEADER, RomImageOffset), sizeof(APTIO_CAPSULE_HEADER), 2);
    return header + image;
}

TEST_CASE("The flags of a capsule are named, those its GUID defines only when that is known")
{
    const std::string image = capsuleImage();
    std::string aptio = unsignedAptioCapsule(image);
    put(aptio, offsetof(EFI_CAPSULE_HEADER, Flags), 0x10005, 4);
    std::string otherAptio = aptio;
    put(otherAptio, offsetof(EFI_CAPSULE_HEADER, Flags), 0x1003A, 4);
    const struct {
        std::string data;
        const char* line;
    } cases[] = {
        { uefiCapsule(uefiCapsuleGuid(), 0, image), "Flags: 00000000h (none)" },
        { uefiCapsule(uefiCapsuleGuid(), 0x50000, image),
          "Flags: 00050000h (persist across reset, initiate reset)" },
        { uefiCapsule(uefiCapsuleGuid(), 0x70000, image),
          "Flags: 00070000h\n  persist across reset\n  populate system table\n  initiate reset" },
        { uefiCapsule(uefiCapsuleGuid(), 0x10005, image), "Flags: 00010005h (persist across reset, unknown 5h)" },
        { aptio, "Flags: 00010005h\n  persist across reset\n  PSS padding\n  root signs modulus only" },
        { otherAptio,
          "Flags: 0001003Ah\n  persist across reset\n  header signed\n  not signed"
          "\n  hashed ROM layout\n  unknown 10h" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].line);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(cases[i].data)) == U_SUCCESS);
        const UModelIndex root = firstItem(model, Types::Capsule);
        REQUIRE(root.isValid());
        CHECK(str(model.info(root)).find(cases[i].line) != std::string::npos);
    }
}

TEST_CASE("Toshiba's and unsigned Aptio capsules show their headers like a UEFI one, and the image below")
{
    const std::string image = capsuleImage();
    struct Case {
        std::string data;
        UINT8 subtype;
        const char* name;
        const char* info;
    };
    const Case cases[] = {
        { toshibaCapsule(image), Subtypes::ToshibaCapsule, "Toshiba capsule",
          "Capsule GUID: 3BE07062-1D51-45D2-832B-F093257ED461\nImage size: 200h (512)\nFlags: 00010000h" },
        { unsignedAptioCapsule(image), Subtypes::AptioUnsignedCapsule, "AMI Aptio capsule",
          "Capsule GUID: 14EEBB90-890A-43DB-AED1-5D3C4588A418\nImage size: 200h (512)\nFlags: 00000000h" },
    };
    REQUIRE(image.size() == 0x200);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray data = toBytes(cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(data) == U_SUCCESS);
        const UModelIndex capsule = firstItem(model, Types::Capsule);
        REQUIRE(capsule.isValid());
        CHECK(model.subtype(capsule) == cases[i].subtype);
        CHECK(model.name(capsule) == UString(cases[i].name));
        CHECK(str(model.info(capsule)).find(cases[i].info) != std::string::npos);
        CHECK(firstItem(model, Types::Volume, capsule).isValid());
        // Only a signed capsule is told that a change breaks its signature
        CHECK_FALSE(hasMessage(parser, "Aptio capsule signature may become invalid"));
        CHECK(ParserInvariants(&model).verify(data).empty());
    }
}

TEST_CASE("Toshiba and Aptio capsules whose sizes don't fit are errors, and the data is parsed without them")
{
    const std::string toshiba = toshibaCapsule(capsuleImage());
    std::string shortToshibaHeader = toshiba;
    put(shortToshibaHeader, offsetof(TOSHIBA_CAPSULE_HEADER, HeaderSize), 0x10, 4);
    std::string longToshiba = toshiba;
    put(longToshiba, offsetof(TOSHIBA_CAPSULE_HEADER, FullSize), toshiba.size() + 0x10, 4);
    const std::string aptio = unsignedAptioCapsule(capsuleImage());
    const std::string shortAptio = aptio.substr(0, sizeof(APTIO_CAPSULE_HEADER));
    std::string imageInHeader = aptio;
    put(imageInHeader, offsetof(APTIO_CAPSULE_HEADER, RomImageOffset), 0x10, 2);
    std::string longAptio = aptio;
    put(longAptio, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), aptio.size() + 0x10, 4);
    struct Case {
        std::string data;
        const char* message;
    };
    const Case cases[] = { { shortToshibaHeader, "Toshiba capsule header size of 10h (16) bytes is invalid" },
                           { longToshiba, "Toshiba capsule full size of 22Ch (556) bytes is invalid" },
                           { shortAptio, "AMI capsule image file is smaller than minimum size" },
                           { imageInHeader, "AMI capsule image offset of 10h (16) bytes is invalid" },
                           { longAptio, "AMI capsule image size of 230h (560) bytes is invalid" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray data = toBytes(cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        // The shortest data is no image of another kind either, so only the message is certain
        (void)parser.parse(data);
        CHECK(hasMessage(parser, cases[i].message));
        CHECK_FALSE(firstItem(model, Types::Capsule).isValid());
        CHECK(ParserInvariants(&model).verify(data).empty());
    }
}

TEST_SUITE_END();

}
