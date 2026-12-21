/* uefi_image_descriptor_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the descriptors of firmware images.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_file.h"
#include "uefi_image_descriptor.h"
#include "uefi_section.h"

namespace {

TEST_SUITE_BEGIN("uefi_image_descriptor");

static std::string wide(const std::string & text)
{
    std::string result;
    for (size_t i = 0; i < text.size(); i++)
        result += text.substr(i, 1) + std::string(1, '\0');
    return result + std::string(2, '\0');
}

// The names follow the header in this order
static std::string descriptorOf(const std::string & imageName, const std::string & versionName,
                                const std::string & packageName)
{
    const std::string names[] = { wide(imageName), wide(versionName), wide(packageName) };
    std::string descriptor(sizeof(UEFI_IMAGE_DESCRIPTOR), '\0');
    const size_t headerSize = descriptor.size();
    descriptor.replace(0, 4, "SFID");
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, HeaderLength), headerSize, 4);
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, ImageIdName), headerSize, 4);
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, VersionName), headerSize + names[0].size(), 4);
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, PackageVersionName),
        headerSize + names[0].size() + names[1].size(), 4);
    descriptor += names[0] + names[1] + names[2];
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, Length), descriptor.size(), 4);

    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, PackageVersion), 0xFFFFFFFF, 4);
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, ImageIndex), 1, 1);
    descriptor.replace(offsetof(UEFI_IMAGE_DESCRIPTOR, ImageTypeId), 16, std::string(16, '\x22'));
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, ImageId), 0x1234, 8);
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, Version), 20, 4);
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, LowestSupportedVersion), 10, 4);
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, Size), 0x1000000, 8);
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, AttributesSupported), 0x0F, 8);
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, AttributesSetting), 0x41, 8);
    return descriptor;
}

static UByteArray imageOf(const std::string & section)
{
    return toBytes(
        ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, section)) }, 0x1000));
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

TEST_CASE("The descriptor of a firmware image shows what an update is matched against")
{
    const std::string descriptor = descriptorOf("BoardFd", "20", "Unknown");
    const UByteArray image = imageOf(descriptor);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::ImageDescriptor);
    REQUIRE(item.isValid());
    CHECK(str(model.name(item)) == "Firmware image descriptor");
    CHECK(str(itemTypeToUString(model.type(item))) == "Firmware image descriptor");
    CHECK(str(model.text(item)) == "BoardFd");
    CHECK(model.headerSize(item) == descriptor.size());
    CHECK(model.bodySize(item) == 0);
    CHECK_FALSE(model.fixed(item));
    CHECK(holds(str(model.info(item)),
                "\nImage type ID: 22222222-2222-2222-2222-222222222222\nImage index: 1\nImage ID: 1234h\n"
                "Image ID name: BoardFd\nVersion: 14h (20)\nVersion name: 20\n"
                "Lowest supported version: Ah (10)\nPackage version: FFFFFFFFh\n"
                "Package version name: Unknown\nImage size: 1000000h\nSupported attributes: 0Fh\n"
                "  updatable\n  reset required\n  authentication required\n  in use\n"));
    CHECK(holds(str(model.info(item)), "\nAttribute settings: 41h (updatable, unknown 40h)"));
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Data behind the descriptor is an item of its own")
{
    const std::string descriptor = descriptorOf("BoardFd", "20", "Unknown");
    const UByteArray image = imageOf("abcd" + descriptor + std::string(0x40, 'x'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::ImageDescriptor);
    REQUIRE(item.isValid());
    CHECK(model.offset(item) == sizeof(EFI_COMMON_SECTION_HEADER) + 4);
    CHECK(model.headerSize(item) == descriptor.size());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Fields that are rarely used have a line only if they are set")
{
    std::string descriptor = descriptorOf("BoardFd", "20", "Unknown");
    for (int isSet = 0; isSet < 2; isSet++) {
        CAPTURE(isSet);
        put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, Compatibilities), isSet * 5, 8);
        put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, HardwareInstance), isSet * 6, 8);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageOf(descriptor)) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::ImageDescriptor)));
        CHECK(holds(info, "\nCompatibilities: ") == (isSet == 1));
        CHECK(holds(info, "\nCompatibilities: 5h\nHardware instance: 6h") == (isSet == 1));
        CHECK(holds(info, "\nHardware instance: ") == (isSet == 1));
    }
}

TEST_CASE("Names outside of the descriptor are left out")
{
    const size_t offsets[] = { 0, sizeof(UEFI_IMAGE_DESCRIPTOR) - 2, 0x1000, 0xFFFFFFFE };
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        CAPTURE(i);
        std::string descriptor = descriptorOf("BoardFd", "20", "Unknown");
        put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, ImageIdName), offsets[i], 4);
        put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, VersionName), offsets[i], 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageOf(descriptor)) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::ImageDescriptor);
        REQUIRE(item.isValid());
        CHECK(str(model.text(item)).empty());
        CHECK_FALSE(holds(str(model.info(item)), "Image ID name"));
        CHECK_FALSE(holds(str(model.info(item)), "\nVersion name"));
        CHECK(holds(str(model.info(item)), "\nPackage version name: Unknown"));
    }
}

TEST_CASE("A name ends with the descriptor if it has no zero at its end")
{
    std::string descriptor = descriptorOf("BoardFd", "20", "Unknown");
    const size_t cut = descriptor.size() - 3; // In the middle of the last character
    put(descriptor, offsetof(UEFI_IMAGE_DESCRIPTOR, Length), cut, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(descriptor)) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::ImageDescriptor);
    REQUIRE(item.isValid());
    CHECK(model.headerSize(item) == cut);
    CHECK(holds(str(model.info(item)), "\nPackage version name: Unknow\n"));
}

TEST_CASE("Data with the signature of a descriptor but other sizes isn't one")
{
    const std::string descriptor = descriptorOf("BoardFd", "20", "Unknown");
    const struct {
        size_t field;
        size_t value;
    } cases[] = {
        { offsetof(UEFI_IMAGE_DESCRIPTOR, HeaderLength), sizeof(UEFI_IMAGE_DESCRIPTOR) - 4 },
        { offsetof(UEFI_IMAGE_DESCRIPTOR, HeaderLength), sizeof(UEFI_IMAGE_DESCRIPTOR) + 4 },
        { offsetof(UEFI_IMAGE_DESCRIPTOR, Length), sizeof(UEFI_IMAGE_DESCRIPTOR) - 1 },
        { offsetof(UEFI_IMAGE_DESCRIPTOR, Length), descriptor.size() + 1 },
        { offsetof(UEFI_IMAGE_DESCRIPTOR, Length), 0xFFFFFFFF },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string changed = descriptor;
        put(changed, cases[i].field, cases[i].value, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageOf(changed)) == U_SUCCESS);
        CHECK_FALSE(firstItem(model, Types::ImageDescriptor).isValid());
        CHECK(parser.getMessages().empty());
    }
}

TEST_CASE("An image descriptor stays with its file outside a volume, which the brute-force search finds")
{
    const std::string file =
        ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, descriptorOf("ID", "1.0", "2.0")));
    // The data of a padding file is a raw area, in which the normal parse finds no files
    const std::string data = std::string(8, '\x3C') + file + std::string(8, '\x3C');
    const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
    TreeModel normalModel;
    TreeModel model;
    FfsParser normal(&normalModel);
    FfsParser parser(&model);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(normalModel, Types::ImageDescriptor) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::ImageDescriptor) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
