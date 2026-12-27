/* cypress_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of the firmware of Cypress's USB-C controllers.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../formats.h"
#include "cypress_firmware.h"

namespace {

TEST_SUITE_BEGIN("cypress_firmware");

// Cypress USB-C controller firmware: the silicon ID, then rows of flash data, each with its number, its size and a
// checksum, and between line breaks
static std::string cypressFirmware(const size_t rows, const bool colon)
{
    std::string firmware = bytesOfHex("300011C00000");
    for (size_t i = 0; i < rows; i++) {
        std::string row(5, '\0');
        row[1] = (char)(i >> 8);
        row[2] = (char)(0x76 + i);
        row[4] = '\x80';
        row += std::string(0x80, (char)(i * 3));
        firmware += "\r\n:" + row + (char)(0x100 - (UINT8)sumOfBytes(row, 0, row.size()));
    }
    const char* ending = colon ? "\r\n:" : "\r\n";
    return firmware + ending;
}

TEST_CASE("Cypress USB-C controller firmware ends behind its last valid row")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const size_t rows = i == 3 ? 1 : 5;
        const std::string firmware = cypressFirmware(rows, i == 1);
        std::string changed = firmware;
        if (i == 2)
            changed[6 + 2 * 0x89 + 0x20] ^= 1; // In the third row
        const UByteArray image = imageWithControllerFirmware(std::string(0x40, '\x11') + changed);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const int items = i == 3 ? 0 : 1;
        REQUIRE(countItems(model, Types::UsbcControllerFirmware) == items);
        CHECK(ParserInvariants(&model).verify(image).empty());
        if (i == 3)
            continue;
        const UModelIndex item = firstItem(model, Types::UsbcControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::CypressControllerFirmware);
        CHECK(model.name(item) == UString("Cypress USB-C controller firmware"));
        CHECK(model.base(item) == 0x40);
        const size_t bodySize = i == 2 ? 6 + 2 * 0x89 + 2 : firmware.size();
        CHECK(model.bodySize(item) == bodySize);
        const char* firmwareInfo;
        if (i == 2)
            firmwareInfo = "Silicon ID: 300011C0h\nNumber of rows: 2\nFirst row: 76h\nLast row: 77h\n"
                           "Data size: 100h (256)";
        else
            firmwareInfo = "Silicon ID: 300011C0h\nNumber of rows: 5\nFirst row: 76h\nLast row: 7Ah\n"
                           "Data size: 280h (640)";
        CHECK(str(model.info(item)).find(firmwareInfo) != std::string::npos);
    }
}

TEST_CASE("Cypress firmware without the line break behind its last row is none, and its rows aren't read again")
{
    const std::string firmware = cypressFirmware(5, false);
    const UByteArray whole = toBytes(firmware);
    const UByteArray cut = toBytes(firmware.substr(0, firmware.size() - 1));
    TreeModel model;
    ParserContext context(&model);
    RawAreaSearch wholeSearch(context, whole);
    CHECK(cypressFirmwareSize(wholeSearch, 0) == (UINT32)whole.size());
    CHECK_FALSE(wholeSearch.isCovered(CoveringFormats::Cypress, 0));
    RawAreaSearch cutSearch(context, cut);
    CHECK(cypressFirmwareSize(cutSearch, 0) == 0);
    CHECK(cutSearch.isCovered(CoveringFormats::Cypress, (UINT32)cut.size() - 1));
}

TEST_SUITE_END();

}
