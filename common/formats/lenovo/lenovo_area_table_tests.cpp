/* lenovo_area_table_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Lenovo's area table.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "lenovo_area_table.h"

TEST_SUITE_BEGIN("lenovo_area_table");

// An entry of Lenovo's table of areas
static std::string lenovoArea(const char* name, const UINT16 pages, const UINT32 offset, const UINT32 dataOffset)
{
    std::string entry = std::string(name) + std::string(12, '\0');
    put(entry, 4, 0x1D, 2);
    put(entry, 6, pages, 2);
    put(entry, 8, offset, 4);
    put(entry, 12, dataOffset, 4);
    return entry;
}

TEST_CASE("Lenovo's table of areas is a table with an item for every area and its data")
{
    const std::string ibb = lenovoArea("_IBB", 0x400, 0x3C00000, 0x1000);
    const std::string dxe = lenovoArea("_DXE", 0xDD0, 0x2CD0000, 0x2000);
    const std::string end(16, '\xFF');
    const struct {
        std::string entries;
        int areas; // 0 when there is no table
    } cases[] = {
        { ibb + dxe + end, 2 },
        { ibb + dxe + lenovoArea("_CMP", 0, 0, 0x3000) + end, 3 },
        { ibb + end, 0 },
        { dxe + ibb + end, 0 },
        { ibb + dxe + std::string(16, '\0'), 0 },                    // No end
        { ibb + lenovoArea("_DXE", 1, 0x2CD0000, 0x1100) + end, 0 }, // Both areas have the same data
        { ibb + lenovoArea("_DXE", 1, 0x2CD0000, 0x9000) + end, 0 }, // The data isn't there
        { ibb + lenovoArea("_DXE", 1, 0x2CD0010, 0x2000) + end, 0 }, // Not at a page
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string table = cases[i].entries + std::string(0x8000 - cases[i].entries.size(), '\xFF');
        for (int j = 1; j <= 3; j++)
            table.replace(j * 0x1000, 0x200, std::string(0x200, (char)('0' + j)));
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + table);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const int items = cases[i].areas != 0 ? 1 : 0;
        REQUIRE(countItems(model, Types::DirectoryTable) == items);
        if (cases[i].areas == 0)
            continue;
        const UModelIndex index = firstItem(model, Types::DirectoryTable);
        CHECK(model.subtype(index) == Subtypes::LenovoAreaTable);
        CHECK(model.name(index) == UString("Lenovo area table"));
        CHECK(model.fullSize(index) == (UINT32)cases[i].areas * 0x1000 + 0x200);
        CHECK(str(model.info(index)).find(str(usprintf("Entry count: %u", cases[i].areas))) != std::string::npos);
        // The entries, then blank data and the data of an area in turn
        REQUIRE(model.rowCount(index) == 3 * cases[i].areas);
        const UModelIndex first = model.index(0, 0, index);
        CHECK(model.type(first) == Types::DirectoryTableEntry);
        CHECK(model.name(first) == UString("_IBB"));
        CHECK(str(model.info(first))
                  .find("Area offset: 3C00000h\nArea size: 400000h (4194304)\n"
                        "Data offset: 1000h\nUnknown: 1Dh")
              != std::string::npos);
        const UModelIndex data = model.index(cases[i].areas + 3, 0, index);
        CHECK(model.type(data) == Types::VendorData);
        CHECK(model.subtype(data) == Subtypes::LenovoVendorData);
        CHECK(model.name(data) == UString("_DXE data"));
        CHECK(model.base(data) == 0x3000);
        CHECK(model.body(data) == toBytes(std::string(0x200, '2')));
    }
}

TEST_SUITE_END();
