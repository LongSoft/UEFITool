/* hp_flash_log_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of HP's flash log.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "hp_flash_log.h"

namespace {

TEST_SUITE_BEGIN("hp_flash_log");

// A record of HP's flash log: a start byte, the size of the whole record, a type, data and an end byte
static std::string hpFlashLogRecord(const UINT16 type, const std::string & data = std::string())
{
    std::string record("\xAA\0\0\0", 4);
    record += data + "\xEE";
    put(record, 1, record.size(), 1);
    put(record, 2, type, 2);
    return record;
}

TEST_CASE("HP's flash log is one item that lists the updates it tells the end of")
{
    const std::string header("$FLSHLOG\x01\0\0\x0F\xFF\xFF\xFF\xFF", 16);
    // The first update has no end, the last one names no file. Times are BCD
    const std::string records = hpFlashLogRecord(0x1000, std::string("\x20\x24\x06\x04\x21\x51\x50", 7))
        + hpFlashLogRecord(0x1084, std::string("08A3C.BIN\0", 10))
        + hpFlashLogRecord(0x1085, std::string("F.17 -> F.18\0", 13))
        + hpFlashLogRecord(0x1011)
        + hpFlashLogRecord(0x1084, std::string("08A3D.BIN\0", 10))
        + hpFlashLogRecord(0x1085, std::string("F.18 -> F.22\0", 13))
        + hpFlashLogRecord(0x1001, std::string("\x20\x24\x12\x07\x13\x03\x15", 7))
        + hpFlashLogRecord(0x1180, std::string("08924F06 -> 08924F30\0", 21))
        + hpFlashLogRecord(0x1001, std::string("\x20\x24\x13\x07\x13\x03\x15", 7))
        + hpFlashLogRecord(0x1001, std::string("\x20\x25\x01\x31\x00\x00\x59", 7));
    const std::string cut = records.substr(0, records.size() - 1);
    // Room for all records but the last one, and for half of it
    std::string shortHeader = header;
    put(shortHeader, 10, header.size() + records.size() - 6, 2);
    std::string fullHeader = header;
    put(fullHeader, 10, header.size() + records.size(), 2);
    std::string noRoom = header;
    put(noRoom, 10, header.size(), 2);
    const struct {
        std::string log;
        size_t size; // Of the item, or 0 if there is none
        const char* info;
    } cases[] = {
        { header + records, header.size() + records.size(),
          "Version: 1\nRoom for the log: F00h (3840)\nRecords: 10\nUpdates: 3\n"
          "Update: 2024-12-07 13:03:15, 08A3D.BIN, F.18 -> F.22\n"
          "Update: invalid date, 08924F06 -> 08924F30\nUpdate: 2025-01-31 00:00:59\n" },
        { header + cut, header.size() + records.size() - 12, "Records: 9\nUpdates: 2\n" },
        { header + hpFlashLogRecord(0x1011), header.size() + 5, "Records: 1\nUpdates: 0\n" },
        { header, 0, "" },
        { shortHeader + records, header.size() + records.size() - 12, "Records: 9\nUpdates: 2\n" },
        { fullHeader + records, header.size() + records.size(), "Records: 10\nUpdates: 3\n" },
        { noRoom + records, 0, "" },
        { std::string("$FLSHLOGH93u\x06\x80\x7B\x08", 16) + records, 0, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x20, '\x11')
                                         + cases[i].log
                                         + std::string(0x40, '\xFF'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::HpFlashLog);
        REQUIRE(item.isValid() == (cases[i].size != 0));
        if (!item.isValid())
            continue;
        CHECK(model.name(item) == UString("HP flash log"));
        CHECK(model.text(item).isEmpty());
        CHECK(model.fullSize(item) == cases[i].size);
        CHECK(model.headerSize(item) == header.size());
        CHECK(model.rowCount(item) == 0);
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
    }
}

TEST_SUITE_END();

}
