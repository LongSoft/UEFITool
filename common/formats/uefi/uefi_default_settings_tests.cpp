/* uefi_default_settings_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of default settings for several boards.
 */

#include <algorithm>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_default_settings.h"
#include "uefi_file.h"
#include "uefi_section.h"
#include "uefi_vss.h"

namespace {

TEST_SUITE_BEGIN("uefi_default_settings");

// The IDs are the default's and the board's
static std::string settingsHeader(const std::vector<std::pair<UINT16, UINT16>> & ids)
{
    std::string header(2 + 4 * ids.size(), '\0');
    put(header, 0, header.size(), 2);
    for (size_t i = 0; i < ids.size(); i++) {
        put(header, 2 + 4 * i, ids[i].first, 2);
        put(header, 4 + 4 * i, ids[i].second, 2);
    }
    return header;
}

static std::string settingsChange(const UINT16 offset, const UINT8 value)
{
    std::string change(3, '\0');
    put(change, 0, offset, 2);
    put(change, 2, value, 1);
    return change;
}

// The variable store with all settings. Its variable "Ab" is aligned in the file, so 2 bytes are in front of it,
// and its data are the 5 bytes from 44h on
static std::string allSettings()
{
    std::string store = nsdbSettings();
    store.insert(sizeof(VSS2_VARIABLE_STORE_HEADER), 2, '\0');
    put(store, sizeof(EFI_GUID), store.size(), 4);
    return store;
}

static std::string aligned(const std::string & data)
{
    return padTo(data, (data.size() + 3) / 4 * 4, '\0');
}

static UByteArray settingsImage(const std::vector<std::string> & sections,
                                const UByteArray & guid = SHORT_DEFAULT_SETTINGS_FILE_GUID,
                                const size_t volumeSize = 0x1000)
{
    std::string body;
    for (size_t i = 0; i < sections.size(); i++)
        body = aligned(body) + ffsSection(EFI_SECTION_RAW, sections[i]);
    const std::string guidBytes(guid.constData(), (size_t)guid.size());
    return toBytes(ffsVolume({ ffsFileWithGuid(guidBytes, EFI_FV_FILETYPE_FREEFORM, body) }, volumeSize));
}

// The info of a set of settings, without the sizes in front
static std::string idsAndChanges(const TreeModel & model, const UModelIndex & settings)
{
    const std::string info = str(model.info(settings));
    return info.substr(info.find("\nBoard ID: ") + 1);
}

TEST_CASE("Default settings show the boards they are for, all variables and the changes to them")
{
    const UByteArray guids[] = { DEFAULT_SETTINGS_FILE_GUID, SHORT_DEFAULT_SETTINGS_FILE_GUID };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = settingsImage(
            {
                settingsHeader({ { 0, 0 } }) + allSettings(),
                settingsHeader({ { 1, 0x73 }, { 0, 0x74 }, { 1, 0x1234 } })
                    + settingsChange(0x2, 0x11)
                    + settingsChange(0x45, 0x7F),
                settingsHeader({ { 1, 0 } }),
            },
            guids[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(parser.getMessages().empty());
        REQUIRE(countItems(model, Types::DefaultSettings) == 3);
        const UModelIndex file = firstItem(model, Types::File);
        const UModelIndex all = model.index(0, 0, model.index(0, 0, file));
        CHECK(model.type(all) == Types::DefaultSettings);
        CHECK(str(model.name(all)) == "Board 0h, default 0h");
        CHECK(str(model.text(all)) == "");
        CHECK(idsAndChanges(model, all) == "Board ID: 0h, default 0h");
        CHECK(model.headerSize(all) == 6);
        REQUIRE(model.rowCount(all) == 1);
        const UModelIndex store = model.index(0, 0, all);
        CHECK(model.type(store) == Types::Vss2Store);
        REQUIRE(model.rowCount(store) == 1);
        CHECK(str(model.text(model.index(0, 0, store))) == "Ab");

        const UModelIndex changed = model.index(0, 0, model.index(1, 0, file));
        CHECK(str(model.name(changed)) == "Board 73h, default 1h and 2 more");
        CHECK(idsAndChanges(model, changed)
              == "Board ID: 73h, default 1h\nBoard ID: 74h, default 0h\nBoard ID: 1234h, default 1h"
                 "\nChanges: 2\n2h: 11h\n45h: 7Fh (Ab, offset 1h)");
        CHECK(model.headerSize(changed) == 14);
        CHECK(model.rowCount(changed) == 0);
        const UModelIndex same = model.index(0, 0, model.index(2, 0, file));
        CHECK(idsAndChanges(model, same) == "Board ID: 0h, default 1h\nChanges: 0");
    }
}

TEST_CASE("Default settings with many changes show the first ones")
{
    std::string changes = settingsHeader({ { 1, 0x73 } });
    for (size_t i = 0; i < 10002; i++)
        changes += settingsChange(0x2, 0x11);
    TreeModel model;
    FfsParser parser(&model);
    const UByteArray image = settingsImage({ settingsHeader({ { 0, 0 } }) + allSettings(), changes },
                                           SHORT_DEFAULT_SETTINGS_FILE_GUID, 0x10000);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex file = firstItem(model, Types::File);
    const std::string info = idsAndChanges(model, model.index(0, 0, model.index(1, 0, file)));
    CHECK(info.compare(0, 50, "Board ID: 73h, default 1h\nChanges: 10002\n2h: 11h\n2") == 0);
    CHECK(std::count(info.begin(), info.end(), '\n') == 10002);
    CHECK(info.substr(info.size() - 19) == "\n2h: 11h\nand 2 more");
}

TEST_CASE("Default settings for many boards show the first ones")
{
    const std::vector<std::pair<UINT16, UINT16>> ids(10002, std::make_pair((UINT16)1, (UINT16)0x73));
    TreeModel model;
    FfsParser parser(&model);
    const UByteArray image = settingsImage({ settingsHeader(ids) + settingsChange(0x2, 0x11) },
                                           SHORT_DEFAULT_SETTINGS_FILE_GUID, 0x10000);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::string info = idsAndChanges(model, firstItem(model, Types::DefaultSettings));
    const std::string end = "\nBoard ID: 73h, default 1h\nand 2 more\nChanges: 1\n2h: 11h";
    CHECK(std::count(info.begin(), info.end(), '\n') == 10002);
    CHECK(info.substr(info.size() - std::min(info.size(), end.size())) == end);
}

TEST_CASE("The changes can follow in a section inside of the one with all settings")
{
    // The inner section is aligned to 4 bytes
    std::string store = allSettings() + "x";
    put(store, sizeof(EFI_GUID), store.size(), 4);
    const std::string all = settingsHeader({ { 0, 0 } }) + store;
    const std::string changes = settingsHeader({ { 1, 0 } }) + settingsChange(0x45, 0x7F);
    const UByteArray image = settingsImage({ aligned(all) + ffsSection(EFI_SECTION_RAW, changes) });
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(parser.getMessages().empty());
    REQUIRE(countItems(model, Types::DefaultSettings) == 2);
    const UModelIndex section = model.index(0, 0, firstItem(model, Types::File));
    REQUIRE(model.rowCount(section) == 2);
    CHECK(model.alignmentBytes(model.index(0, 0, section)).size() == 3);
    const UModelIndex inner = model.index(1, 0, section);
    CHECK(model.type(inner) == Types::Section);
    REQUIRE(model.rowCount(inner) == 1);
    CHECK(idsAndChanges(model, model.index(0, 0, inner))
          == "Board ID: 0h, default 1h\nChanges: 1\n45h: 7Fh (Ab, offset 1h)");
}

TEST_CASE("Data behind all default settings that is no section is padding")
{
    std::string unaligned = allSettings() + "x";
    put(unaligned, sizeof(EFI_GUID), unaligned.size(), 4);
    const std::string data[] = {
        allSettings() + "\x02\x01\x03xyz",
        allSettings() + std::string(1, '\0'),
        unaligned + "y",
    };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UByteArray image = settingsImage({ settingsHeader({ { 0, 0 } }) + data[i] });
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex section = model.index(0, 0, firstItem(model, Types::File));
        REQUIRE(model.rowCount(section) == 2);
        CHECK(model.type(model.index(0, 0, section)) == Types::DefaultSettings);
        CHECK(model.type(model.index(1, 0, section)) == Types::Padding);
    }
}

TEST_CASE("A change names the variable only when it is in its data")
{
    const std::string changes = settingsChange(0x1E, 0)
        + settingsChange(0x43, 1)
        + settingsChange(0x44, 2)
        + settingsChange(0x48, 3)
        + settingsChange(0x49, 4)
        + settingsChange(0xFFFF, 5);
    std::string all = allSettings();
    std::string names = "\n44h: 02h (Ab, offset 0h)\n48h: 03h (Ab, offset 4h)";
    SUBCASE("A valid variable") { }
    SUBCASE("A deleted variable has no name")
    {
        put(all, 0x20, 0x3C, 1);
        names = "\n44h: 02h\n48h: 03h";
    }
    const UByteArray image = settingsImage({
        settingsHeader({ { 0, 0 } }) + all,
        settingsHeader({ { 1, 0 } }) + changes,
    });
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex changed = model.index(0, 0, model.index(1, 0, firstItem(model, Types::File)));
    CHECK(idsAndChanges(model, changed)
          == "Board ID: 0h, default 1h\nChanges: 6\n1Eh: 00h\n43h: 01h" + names + "\n49h: 04h\nFFFFh: 05h");
}

TEST_CASE("Changes without a variable store in front show only their offsets")
{
    const UByteArray image = settingsImage({ settingsHeader({ { 1, 2 } }) + settingsChange(0x45, 0x7F) });
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex settings = firstItem(model, Types::DefaultSettings);
    REQUIRE(settings.isValid());
    CHECK(idsAndChanges(model, settings) == "Board ID: 2h, default 1h\nChanges: 1\n45h: 7Fh");
}

TEST_CASE("A section that can't be default settings stays as it is")
{
    std::string data =
        settingsHeader({ { 0, 0 }, { 0, 1 } }) + settingsChange(0x45, 0x7F) + settingsChange(0x46, 0);
    UByteArray guid = SHORT_DEFAULT_SETTINGS_FILE_GUID;
    SUBCASE("Without an ID")
    {
        put(data, 0, 2, 2);
    }
    SUBCASE("With half an ID")
    {
        data = settingsHeader({ { 0, 0 } }) + std::string(9, '\0');
        put(data, 0, 8, 2);
    }
    SUBCASE("With more IDs than the section has room for")
    {
        put(data, 0, 0x1A, 2);
    }
    SUBCASE("With a change cut short")
    {
        data.resize(data.size() - 1);
    }
    SUBCASE("Too short for a header")
    {
        data.resize(1);
    }
    // A store that is none could still be changes, if its size were a multiple of theirs
    const std::string store = settingsHeader({ { 0, 0 } }) + padTo(allSettings(), 0x61, 'x');
    const size_t sizeOffset = sizeof(UINT16) + sizeof(DEFAULT_SETTINGS_ID) + sizeof(EFI_GUID);
    SUBCASE("With a store smaller than its header")
    {
        data = store;
        put(data, sizeOffset, 5, 4);
    }
    SUBCASE("With a store larger than the section")
    {
        data = store;
        put(data, sizeOffset, 0x62, 4);
    }
    SUBCASE("With a store of an unknown kind")
    {
        data = store;
        data[sizeof(UINT16) + sizeof(DEFAULT_SETTINGS_ID)] ^= 1;
    }
    SUBCASE("In another file")
    {
        guid = UByteArray(16, 'G');
    }
    const UByteArray image = settingsImage({ data }, guid);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::DefaultSettings) == 0);
}

TEST_CASE("Default settings stay with their file outside a volume, which the brute-force search finds")
{
    const UByteArray & guid = SHORT_DEFAULT_SETTINGS_FILE_GUID;
    const std::string section = ffsSection(EFI_SECTION_RAW, settingsHeader({ { 0, 0 } }) + allSettings());
    const std::string file =
        ffsFileWithGuid(std::string(guid.constData(), (size_t)guid.size()), EFI_FV_FILETYPE_FREEFORM, section);
    // The data of a padding file is a raw area, in which the normal parse finds the store but no files
    const std::string data = std::string(8, '\x3C') + file + std::string(8, '\x3C');
    const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
    TreeModel normalModel;
    TreeModel model;
    FfsParser normal(&normalModel);
    FfsParser parser(&model);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(normalModel, Types::Vss2Store) == 1);
    REQUIRE(countItems(normalModel, Types::DefaultSettings) == 0);
    // The store of the normal parse is marked for removal, and the file with another one follows it
    CHECK(countItems(model, Types::Vss2Store) == 2);
    CHECK(countItems(model, Types::DefaultSettings) == 1);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
