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
#include "intel_cpd.h"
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

TEST_CASE("A port ID list has a count and as many port IDs, which are items, and no warning")
{
    const size_t extension = 0x40 + sizeof(CPD_MANIFEST_HEADER) + 0x10;
    const struct {
        UINT32 value;
        const char* name;
        const char* info;
    } ports[] = {
        { 0x8000F240, "Port F240h", "Value: 8000F240h\nPort ID: F240h (CSME)\nUnknown flag: Yes" },
        { 0x0000F270, "Port F270h", "Value: 0000F270h\nPort ID: F270h\nUnknown flag: No" },
        // The bits between the port ID and the flag are in neither, only in the value
        { 0x7FFF0009, "Port 0009h", "Value: 7FFF0009h\nPort ID: 0009h\nUnknown flag: No" },
    };
    const size_t count = sizeof(ports) / sizeof(ports[0]);
    std::string partition = codePartition("OSKM", 2, CPD_EXT_TYPE_PORT_ID_LIST, 0x1000, 0x1000);
    put(partition, extension + offsetof(CPD_EXT_PORT_ID_LIST, EntryCount), count, 4);
    for (size_t i = 0; i < count; i++)
        put(partition, extension + sizeof(CPD_EXT_PORT_ID_LIST) + i * 4, ports[i].value, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
    const UModelIndex manifest = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
    REQUIRE(model.rowCount(manifest) == 2);
    const UModelIndex list = model.index(1, 0, manifest);
    CHECK(str(model.name(list)) == "Port ID List");
    CHECK(str(model.info(list)).find("\nEntries: 3") != std::string::npos);
    REQUIRE(model.rowCount(list) >= (int)count);
    for (int i = 0; i < (int)count; i++) {
        CAPTURE(i);
        const UModelIndex port = model.index(i, 0, list);
        CHECK(str(model.name(port)) == ports[i].name);
        CHECK(str(model.info(port)).find(ports[i].info) != std::string::npos);
    }
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        CHECK(messages[i].number != CpdMessages::ExtensionTypeUnknown);
}

TEST_CASE("The hash of an IFWI Partition Manifest is shown up to 48 bytes, and a longer one is a warning")
{
    const size_t extension = 0x40 + sizeof(CPD_MANIFEST_HEADER) + 0x10;
    const size_t hash = extension + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, CompletePartitionHash);
    // The hash is stored with its last byte first
    std::string bytes;
    for (int i = 0; i < 48; i++)
        bytes += (char)(0xA0 + i);
    const UByteArray shown = toBytes(std::string(bytes.rbegin(), bytes.rend())).toHex();
    const std::string line = "\nPartition hash: " + std::string(shown.constData(), shown.size());
    for (UINT32 size = 48; size <= 49; size++) {
        CAPTURE(size);
        std::string partition = codePartition("PCHC", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000);
        partition.replace(hash, bytes.size(), bytes);
        // The size is in the upper 24 bits of the field in front of the hash
        put(partition, hash - 4, size << 8, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
        const UModelIndex manifest = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
        REQUIRE(model.rowCount(manifest) == 2);
        const UModelIndex item = model.index(1, 0, manifest);
        const char* messages = size > 48 ? "CPD-021 warning\n" : "";
        CHECK(messagesAbout(parser, item) == messages);
        CHECK((str(model.info(item)) + "\n").find(line + "\n") != std::string::npos);
    }
}

TEST_CASE("Only so many entries of an extension are items, and the rest is padding")
{
    const size_t manifestStart = 0x40;
    const size_t extension = manifestStart + sizeof(CPD_MANIFEST_HEADER) + 0x10;
    const UINT32 extra = 6;
    const size_t size = sizeof(CPD_EXT_PROCESS_ATTRIBUTES) + (MAX_CPD_EXTENSION_ENTRIES + extra) * sizeof(UINT16);
    const size_t end = extension + size;
    std::string partition = codePartition("FTPR", 2, CPD_EXT_TYPE_PROCESS_ATTRIBUTES, 0, 0x4000);
    partition.replace(extension + 8, size - 8, std::string(size - 8, '\x01'));
    put(partition, extension + offsetof(CPD_EXT_PROCESS_ATTRIBUTES, ExtensionLength), size, 4);
    put(partition, manifestStart + offsetof(CPD_MANIFEST_HEADER, Size), (end - manifestStart) / 4, 4);
    put(partition, sizeof(CPD_REV2_HEADER) + offsetof(CPD_ENTRY, Length), end - manifestStart, 4);
    putCpdChecksum(partition);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
    const UModelIndex attributes = itemNamed(model, UString("Process Attributes"));
    REQUIRE(attributes.isValid());
    REQUIRE(model.rowCount(attributes) == MAX_CPD_EXTENSION_ENTRIES + 1);
    CHECK(str(model.name(model.index(MAX_CPD_EXTENSION_ENTRIES - 1, 0, attributes))) == "Group 101h");
    const UModelIndex rest = model.index(MAX_CPD_EXTENSION_ENTRIES, 0, attributes);
    CHECK(model.type(rest) == Types::Padding);
    CHECK(model.fullSize(rest) == extra * sizeof(UINT16));
}

TEST_CASE("An extension that is shorter than its header ends the list, and the rest is padding")
{
    const size_t manifestStart = 0x40;
    const size_t extension = manifestStart + sizeof(CPD_MANIFEST_HEADER) + 0x10;
    const UINT32 lengths[] = { 4, 7, 8 };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string partition = codePartition("FTPR", 2, CPD_EXT_TYPE_PROCESS_ATTRIBUTES, 0, 0x4000);
        const size_t size = 0x100;
        // With a length of 4 each dword is the type of an extension and the length of the one before it
        for (size_t at = 0; at < size; at += 8) {
            put(partition, extension + at, 4, 4);
            put(partition, extension + at + 4, lengths[i], 4);
        }
        put(partition, manifestStart + offsetof(CPD_MANIFEST_HEADER, Size), (extension + size - manifestStart) / 4,
            4);
        put(partition, sizeof(CPD_REV2_HEADER) + offsetof(CPD_ENTRY, Length), extension + size - manifestStart, 4);
        putCpdChecksum(partition);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
        const UModelIndex manifest = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
        REQUIRE(manifest.isValid());
        // The first extension is one that codePartition made
        if (lengths[i] == sizeof(CPD_EXTENTION_HEADER)) {
            CHECK(model.rowCount(manifest) == (int)(1 + size / sizeof(CPD_EXTENTION_HEADER)));
            continue;
        }
        REQUIRE(model.rowCount(manifest) == 2);
        const UModelIndex rest = model.index(1, 0, manifest);
        CHECK(model.type(rest) == Types::Padding);
        CHECK(model.fullSize(rest) == size);
    }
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

TEST_CASE("No more extensions become items than an image may have")
{
    std::string extensions;
    for (int i = 0; i < 60; i++)
        extensions += std::string("\x7F\0\0\0\x08\0\0\0", 8);
    const UByteArray data = toBytes(extensions);
    TreeModel model;
    ParserContext context(&model);
    context.reset(data);
    context.maxItems = 20;
    const UModelIndex area = model.addItem(0, Types::Padding, Subtypes::DataPadding, UString("area"), UString(),
                                           UString(), UByteArray(), data, UByteArray());
    REQUIRE(parseCpdExtensionsArea(context, area, 0) == U_SUCCESS);
    CHECK(model.itemCount() <= 22);
    CHECK(ParserInvariants(&model).verify(data).empty());
}

TEST_SUITE_END();

}
