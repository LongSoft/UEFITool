/* insyde_dmi_store_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Insyde's DMI store.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "insyde_dmi_store.h"

namespace {

TEST_SUITE_BEGIN("insyde_dmi_store");

// A record of Insyde's DMI store: a field of an SMBIOS structure, its state and its value
static std::string dmiRecord(const UINT8 type, const UINT8 field, const bool valid, const std::string & value)
{
    std::string record(5, '\0');
    record[0] = (char)type;
    record[1] = (char)field;
    record[2] = valid ? '\xFF' : '\0';
    record += value;
    put(record, 3, record.size(), 2);
    return record;
}

TEST_CASE("Insyde's DMI store is a table of the SMBIOS fields that were changed")
{
    const std::string records = dmiRecord(1, 7, false, "OLD")
        + dmiRecord(1, 7, true, "NEWER")
        + dmiRecord(0x0B, 5, true, "text ")
        + dmiRecord(1, 8, true, std::string("\x33\x22\x11\0\x55\x44\x77\x66\x88\x99\xAA\xBB\xCC\xDD\xEE\xFF", 16))
        + dmiRecord(0x7E, 9, true, "x\x01");
    std::string badState = records;
    badState[2] = '\x7F';
    std::string badSize = records;
    badSize[3] = '\x04';
    std::string notBlank = records;
    notBlank.resize(0x800, '\xFF');
    notBlank += 'x';
    const struct {
        std::string records;
        int tables;
        int children;
    } cases[] = { { records, 1, 6 }, { "", 1, 0 }, { badState, 0, 0 }, { badSize, 0, 0 }, { notBlank, 0, 0 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string store = "$DMI" + cases[i].records;
        store.resize(0x1000, '\xFF');
        const UByteArray image = imageWithControllerFirmware(std::string(0x20, '\x11') + store);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messageCount(parser, "") == 0);
        REQUIRE(countItems(model, Types::InsydeDmiStore) == cases[i].tables);
        if (cases[i].tables == 0)
            continue;
        const UModelIndex index = firstItem(model, Types::InsydeDmiStore);
        CHECK(str(model.name(index)) == "Insyde DMI store");
        CHECK(model.base(index) == 0x20);
        CHECK(model.headerSize(index) == 4);
        CHECK(model.fullSize(index) == 0x1000);
        const std::string counts = i == 0 ? "Records: 5\nReplaced records: 1" : "Records: 0\n";
        CHECK(str(model.info(index)).find(counts) != std::string::npos);
        REQUIRE(model.rowCount(index) == cases[i].children);
        if (cases[i].children == 0)
            continue;
        // The value is text, a UUID or else bytes
        const struct {
            const char* name;
            const char* value;
        } expected[] = { { "System serial number", "OLD" },
                         { "System serial number", "NEWER" },
                         { "OEM string", "text " },
                         { "System UUID", "00112233-4455-6677-8899-AABBCCDDEEFF" },
                         { "DMI record", "7801" } };
        for (int row = 0; row < 5; row++) {
            const UModelIndex record = model.index(row, 0, index);
            CHECK(str(model.name(record)) == expected[row].name);
            CHECK((str(model.info(record)) + "\n").find(std::string("\nValue: ") + expected[row].value + "\n")
                  != std::string::npos);
        }
        const UModelIndex old = model.index(0, 0, index);
        CHECK(str(model.info(old)).find("SMBIOS structure type: 1\nField offset: 7h\nState: 00h (replaced)")
              != std::string::npos);
        CHECK(model.headerSize(old) == 5);
        CHECK(model.body(old) == toBytes("OLD"));
        CHECK(str(model.info(model.index(1, 0, index))).find("State: FFh (valid)") != std::string::npos);
        CHECK(model.type(model.index(5, 0, index)) == Types::Padding);
    }
}

TEST_CASE("A DMI store stays with its file outside a volume, which the brute-force search finds")
{
    std::string store = "$DMI" + dmiRecord(1, 7, true, "NEW");
    store.resize(INSYDE_DMI_STORE_SIZE, '\xFF');
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, store));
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
    REQUIRE(countItems(normalModel, Types::InsydeDmiStore) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::InsydeDmiStore) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
