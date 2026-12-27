/* ami_dmi_store_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of AMI's DMI store.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../formats.h"
#include "ami_dmi_store.h"

namespace {

TEST_SUITE_BEGIN("ami_dmi_store");

static std::string record(const UINT8 type, const UINT8 offset, const UINT16 handle, const std::string & value)
{
    std::string bytes(sizeof(AMI_DMI_RECORD), '\0');
    put(bytes, offsetof(AMI_DMI_RECORD, StructureType), type, 1);
    put(bytes, offsetof(AMI_DMI_RECORD, FieldOffset), offset, 1);
    put(bytes, offsetof(AMI_DMI_RECORD, Flags), 0x80, 1);
    put(bytes, offsetof(AMI_DMI_RECORD, HeaderSize), sizeof(AMI_DMI_RECORD), 1);
    put(bytes, offsetof(AMI_DMI_RECORD, DataSize), value.size(), 2);
    put(bytes, offsetof(AMI_DMI_RECORD, Handle), handle, 2);
    return bytes + value;
}

// A record of an older layout, with the header size given. The 6- and 7-byte layouts agree up to the size
static std::string olderRecord(const size_t headerSize, const UINT8 type, const UINT8 offset,
                               const std::string & value)
{
    std::string bytes(headerSize, '\0');
    if (headerSize == sizeof(AMI_DMI_RECORD_4)) {
        put(bytes, offsetof(AMI_DMI_RECORD_4, StructureType), type, 1);
        put(bytes, offsetof(AMI_DMI_RECORD_4, FieldOffset), offset, 1);
        put(bytes, offsetof(AMI_DMI_RECORD_4, DataSize), value.size(), 2);
        return bytes + value;
    }
    put(bytes, offsetof(AMI_DMI_RECORD_7, StructureType), type, 1);
    put(bytes, offsetof(AMI_DMI_RECORD_7, Unknown), 0xF3A7, 2);
    put(bytes, offsetof(AMI_DMI_RECORD_7, FieldOffset), offset, 1);
    put(bytes, offsetof(AMI_DMI_RECORD_7, DataSize), value.size(), 2);
    if (headerSize == sizeof(AMI_DMI_RECORD_7))
        put(bytes, offsetof(AMI_DMI_RECORD_7, Flags), AMI_DMI_WRITE_ONCE, 1);
    return bytes + value;
}

// A store of the given size behind its header, with the records and the blank rest. Records larger than the size
// are all there, so that the size cuts the last one
static std::string store(const std::string & records, const UINT32 size)
{
    std::string bytes("BSA_\0\0\0\0", sizeof(AMI_DMI_STORE_HEADER));
    put(bytes, offsetof(AMI_DMI_STORE_HEADER, Size), size, 4);
    bytes += records;
    if (size > records.size())
        bytes += std::string(size - records.size(), '\xFF');
    return bytes;
}

TEST_CASE("AMI's DMI store has an item for each record, named by its SMBIOS field")
{
    std::string serial = record(1, 7, 1, std::string("SERIAL", 7));
    serial[offsetof(AMI_DMI_RECORD, Flags)] = '\x87';
    const std::string records =
        record(1, 8, 1, std::string(16, '\x11')) + serial + record(11, 2, 9, std::string("OEM", 4));
    const std::string data = store(records, 0x200);
    const UByteArray image = imageWithControllerFirmware("data" + data + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::AmiDmiStore);
    REQUIRE(index.isValid());
    CHECK(str(model.name(index)) == "AMI DMI store");
    CHECK(model.fullSize(index) == data.size());
    CHECK(str(model.info(index)).find("\nRecords: 3") != std::string::npos);
    REQUIRE(model.rowCount(index) == 4);
    const struct {
        const char* name;
        const char* info;
        UINT32 dataSize;
    } expected[] = {
        { "System UUID",
          "\nSMBIOS structure type: 1\nField offset: 8h\nFlags: 80h (longer header)\nHandle: 0001h\n"
          "Value: 11111111-1111-1111-1111-111111111111",
          16 },
        { "System serial number",
          "\nSMBIOS structure type: 1\nField offset: 7h\nFlags: 87h\n  write once\n  delete structure"
          "\n  add structure\n  longer header\nHandle: 0001h\nValue: SERIAL",
          7 },
        { "OEM string",
          "\nSMBIOS structure type: 11\nField offset: 2h\nFlags: 80h (longer header)\nHandle: 0009h\nValue: OEM",
          4 },
    };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex child = model.index(i, 0, index);
        CHECK(model.type(child) == Types::AmiDmiEntry);
        CHECK(str(model.name(child)) == expected[i].name);
        CHECK(str(model.info(child)).find(expected[i].info) != std::string::npos);
        CHECK(model.headerSize(child) == sizeof(AMI_DMI_RECORD));
        CHECK(model.body(child).size() == (int)expected[i].dataSize);
    }
    CHECK(model.type(model.index(3, 0, index)) == Types::FreeSpace);
}

TEST_CASE("Older AMI DMI stores have records of 4, 6 or 7 bytes, told apart by which layout reads the store")
{
    const std::string uuid(16, '\x11');
    const std::string serial("SERIAL", 7);
    const struct {
        size_t headerSize;
        const char* subtype;
        const char* fields; // Of a record, behind its type and field offset
    } cases[] = {
        { 4, "4-byte records", "" },
        { 6, "6-byte records", "\nUnknown: F3A7h" },
        { 7, "7-byte records", "\nUnknown: F3A7h\nFlags: 01h (write once)" },
        { 9, "9-byte records", "\nFlags: 80h (longer header)\nHandle: 0001h" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string records = record(1, 8, 1, uuid) + record(1, 7, 1, serial);
        if (cases[i].headerSize != sizeof(AMI_DMI_RECORD))
            records =
                olderRecord(cases[i].headerSize, 1, 8, uuid) + olderRecord(cases[i].headerSize, 1, 7, serial);
        const UByteArray image = imageWithControllerFirmware("data" + store(records, 0x200) + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::AmiDmiStore);
        REQUIRE(index.isValid());
        CHECK(str(itemSubtypeToUString(Types::AmiDmiStore, model.subtype(index))) == cases[i].subtype);
        CHECK(str(model.info(index)).find("\nRecords: 2") != std::string::npos);
        REQUIRE(model.rowCount(index) == 3);
        const UModelIndex entry = model.index(1, 0, index);
        CHECK(str(model.name(entry)) == "System serial number");
        CHECK(model.headerSize(entry) == cases[i].headerSize);
        CHECK(model.body(entry).size() == (int)serial.size());
        const std::string fields =
            std::string("\nSMBIOS structure type: 1\nField offset: 7h") + cases[i].fields + "\nValue: SERIAL";
        CHECK(str(model.info(entry)).find(fields) != std::string::npos);
    }
}

TEST_CASE("A store without records holds free space, and one that doesn't fit together is no store")
{
    std::string badHeader = record(1, 7, 1, "x");
    put(badHeader, offsetof(AMI_DMI_RECORD, HeaderSize), 8, 1);
    std::string notBlank = store(record(1, 7, 1, "x"), 0x40);
    notBlank[notBlank.size() - 1] = 'x';
    const struct {
        std::string data;
        UINT32 stores;
    } cases[] = {
        { store("", 0x40), 1 },
        { store(badHeader, 0x40), 0 },
        { store(record(1, 7, 1, std::string(0x40, 'x')), 0x40), 0 },
        { notBlank, 0 },
        // One record of the 6-byte layout reads in the 7-byte one too, so its layout isn't known
        { store(olderRecord(6, 1, 7, std::string("SERIAL", 7)), 0x40), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware("data" + cases[i].data + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::AmiDmiStore) == cases[i].stores);
        if (cases[i].stores == 0)
            continue;
        const UModelIndex index = firstItem(model, Types::AmiDmiStore);
        CHECK(str(model.info(index)).find("\nRecords: 0") != std::string::npos);
        CHECK(model.subtype(index) == 0);
        REQUIRE(model.rowCount(index) == 1);
        CHECK(model.type(model.index(0, 0, index)) == Types::FreeSpace);
    }
}

TEST_CASE("Headers of AMI's DMI stores in each other's data are read only so often")
{
    const UByteArray data = toBytes(store("", 0x40));
    TreeModel model;
    ParserContext context(&model);
    RawAreaSearch search(context, data);
    CHECK(amiDmiStoreSize(search, 0) == (UINT32)data.size());
    CHECK(search.mayRead((UINT64)(MAX_SEARCHED_DATA_SIZES - 1) * data.size()));
    CHECK(amiDmiStoreSize(search, 0) == 0);
}

TEST_SUITE_END();

}
