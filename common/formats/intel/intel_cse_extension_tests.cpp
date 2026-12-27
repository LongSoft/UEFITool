/* intel_cse_extension_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the extensions of CSE manifests.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_cse_extension.h"
#include "intel_me_manifest.h"

namespace {

TEST_SUITE_BEGIN("intel_cse_extension");

TEST_CASE("The instance ID of a LOCL or WCOD partition is its Text, from either extension of its manifest")
{
    const size_t extension = 0x40 + sizeof(CPD_MANIFEST_HEADER) + 0x10;
    std::string locl = codePartition("LOCL", 1, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    put(locl, extension + offsetof(CPD_EXT_PARTITION_INFO, InstanceId), 0x1B, 4);
    std::string wcod = codePartition("WCOD", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000);
    put(wcod, extension + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, InstanceId), 0x2723, 4);
    // Other partitions have an ID too, which tells nothing
    std::string pchc = codePartition("PCHC", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000);
    put(pchc, extension + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, InstanceId), 1, 4);
    TreeModel model;
    const std::vector<std::string> items = regionItems(meUpdateFileWith(locl + wcod + pchc), model);
    REQUIRE(items.size() == 6);
    const struct {
        const char* name;
        const char* text;
        const char* line;
    } cases[] = {
        { "LOCL", "Instance 1Bh", "\nInstance ID: 1Bh" },
        { "WCOD", "Instance 2723h", "\nInstance ID: 2723h" },
        { "PCHC", "", "" },
    };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex partition = model.index(3 + i, 0, model.index(0, 0));
        CHECK(str(model.name(partition)) == cases[i].name);
        CHECK(str(model.text(partition)) == cases[i].text);
        CHECK(str(model.info(partition)).find(cases[i].line) != std::string::npos);
        CHECK((str(model.info(partition)).find("Instance ID: ") == std::string::npos) == (i == 2));
    }
}

TEST_CASE("Extension 2Bh has a count and as many numbers, which are items")
{
    const size_t extension = 0x40 + sizeof(CPD_MANIFEST_HEADER) + 0x10;
    const UINT32 numbers[] = { 0x12345678, 9, 0 };
    const size_t count = sizeof(numbers) / sizeof(numbers[0]);
    std::string partition = codePartition("FTPR", 2, CPD_EXT_TYPE_DWORD_LIST, 0x1000, 0x1000);
    put(partition, extension + offsetof(CPD_EXT_DWORD_LIST, EntryCount), count, 4);
    for (size_t i = 0; i < count; i++)
        put(partition, extension + sizeof(CPD_EXT_DWORD_LIST) + i * 4, numbers[i], 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
    const UModelIndex manifest = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
    REQUIRE(model.rowCount(manifest) == 2);
    const UModelIndex list = model.index(1, 0, manifest);
    CHECK(str(model.info(list)).find("\nEntries: 3") != std::string::npos);
    REQUIRE(model.rowCount(list) >= (int)count);
    const UModelIndex first = model.index(0, 0, list);
    CHECK(str(model.name(first)) == "Entry 0");
    CHECK(str(model.info(first)).find("Value: 12345678h") != std::string::npos);
    CHECK(str(model.info(model.index(1, 0, list))).find("Value: 00000009h") != std::string::npos);
}

TEST_CASE("An extension of an unknown type is an item named by its type, with a warning")
{
    // The second extension of the manifest of codePartition has the type given
    const UINT32 unknownType = 0x7F;
    const std::string partition = codePartition("FTPR", 2, unknownType, 0x1000, 0x1000);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
    const UModelIndex manifest = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
    REQUIRE(model.rowCount(manifest) == 2);
    CHECK(str(model.name(model.index(0, 0, manifest))) == "Feature Permissions");
    const UModelIndex unknown = model.index(1, 0, manifest);
    CHECK(model.type(unknown) == Types::CpdExtension);
    CHECK(str(model.name(unknown)) == "Unknown 0000007Fh");
    CHECK(str(model.info(unknown)).find("Type: 7Fh") != std::string::npos);
    bool warned = false;
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++) {
        if (messages[i].number == CpdMessages::ExtensionTypeUnknown && messages[i].index == unknown)
            warned = true;
    }
    CHECK(warned);
}

TEST_SUITE_END();

}
