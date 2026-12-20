/* nuvoton_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the parser of Nuvoton's firmware of embedded controllers.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../third-party/zlib/zlib.h"
#include "nuvoton_firmware.h"

namespace {

TEST_SUITE_BEGIN("nuvoton_firmware");

// The checksum of Nuvoton firmware: a CRC32 without its last inversion and with the bits in reverse order
static UINT32 nuvotonChecksum(const std::string & data)
{
    const UINT32 crc = ~(UINT32)crc32(0, reinterpret_cast<const UINT8*>(data.data()), (uInt)data.size());
    UINT32 reversed = 0;
    for (int i = 0; i < 32; i++)
        reversed |= ((crc >> i) & 1) << (31 - i);
    return reversed;
}

TEST_CASE("Nuvoton controller firmware has one of two headers, and its checksums are checked when it has them")
{
    struct Case {
        UINT16 type; // 0 for the header without checksums
        bool checksums;
        int damage; // Where a bit is changed, or -1
        bool item;
        const char* info;
    };
    const Case cases[] = {
        { 0xAB1E, true, -1, true,
          "Load address: 10070000h\nEntry point: 100701F5h\nFirmware size: 2000h (8192)\nHeader checksum: valid\n"
          "Firmware checksum: valid" },
        { 0xAB1E, true, 0x1000, true, "Header checksum: valid\nFirmware checksum: invalid" },
        { 0xAB1E, true, 0x09, false, "" }, // The checksum of the header is needed to tell it apart
        { 0x54E1, false, -1, true, "Firmware size: 2000h (8192)\nVersion: azalea_v3.4.113376-ec:55046b,os" },
        { 0, false, -1, true, "Load address: 10070000h\nEntry point: 100701F5h\nFirmware size: 2000h (8192)" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const int headerSize = cases[i].type != 0 ? 0x40 : 0xC0;
        std::string header(headerSize, '\0');
        std::string code(0x2000, '\x5A');
        put(header, 0, 0x2A3B4D5E, 4);
        if (cases[i].type != 0) {
            put(header, 4, cases[i].type, 2);
            put(header, 9, 0x10070000, 4);
            put(header, 13, 0x100701F5, 4);
            put(header, 21, code.size() - 0x41, 4); // The last byte the checksum covers
            put(header, 25, code.size(), 4);
        }
        else {
            put(header, 4, 0x0B09, 4);
            put(header, 8, 0x10070000, 4);
            put(header, 12, 0x100701F5, 4);
            put(header, 16, code.size(), 4);
        }
        if (cases[i].type == 0x54E1) {
            put(code, 0x140, 0xCE778899, 4);
            code.replace(0x144, 32, std::string("azalea_v3.4.113376-ec:55046b,os\0", 32));
            put(code, 0x16C, 0xCEAABBDD, 4);
        }
        if (cases[i].checksums) {
            put(header, 0x38, nuvotonChecksum(header.substr(0, 0x38)), 4);
            put(header, 0x3C, nuvotonChecksum(code.substr(0, code.size() - 0x40)), 4);
        }
        std::string firmware = header + code;
        if (cases[i].damage >= 0)
            firmware[cases[i].damage] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, firmware, Types::EmbeddedControllerFirmware);
        REQUIRE(item.isValid() == cases[i].item);
        CHECK(hasMessage(parser, "Nuvoton controller firmware checksum is invalid") == (i == 1));
        if (!cases[i].item)
            continue;
        CHECK(model.subtype(item) == Subtypes::NuvotonControllerFirmware);
        CHECK(str(model.name(item)) == "Nuvoton controller firmware");
        const char* expectedText = cases[i].type == 0x54E1 ? "azalea_v3.4.113376-ec:55046b,os" : "";
        CHECK(str(model.text(item)) == expectedText);
        CHECK(model.headerSize(item) == header.size());
        CHECK(model.bodySize(item) == code.size());
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
    }
}

TEST_SUITE_END();

}
