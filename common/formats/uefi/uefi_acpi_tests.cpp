/* uefi_acpi_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of ACPI tables.
 */

#include <cstddef>
#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "uefi_acpi.h"
#include "uefi_file.h"

namespace {

TEST_SUITE_BEGIN("uefi_acpi");

TEST_CASE("A raw file that repeats its length after the signature holds no ACPI table")
{
    const std::string revision("\x01\x00\x00\x00", 4);
    const std::string table = acpiTable("SSDT", 0x140, 2, "OEMID TABLE_ID", revision, "INTL", revision);
    // Tables built from C leave the IDs, revisions and checksum to the installer
    std::string unfilled("WSMT");
    unfilled.resize(0x140, '\0');
    put(unfilled, 4, 0x140, 4);
    put(unfilled, 8, 1, 1);
    std::string store("NSDB");
    store.resize(0x140, '\0');
    put(store, 4, 0x140, 4);
    put(store, 8, 0x140, 4);

    TreeModel model;
    FfsParser parser(&model);
    parser.parse(toBytes(
        ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_RAW, table), ffsFile(0x22, EFI_FV_FILETYPE_RAW, unfilled),
                    ffsFile(0x33, EFI_FV_FILETYPE_RAW, store) })));
    CHECK(countItems(model, Types::AcpiTable) == 2);
}

TEST_CASE("A checksum of zero that is wrong is one that nobody set, and any other wrong one is invalid")
{
    const std::string revision("\x01\x00\x00\x00", 4);
    const std::string table = acpiTable("SSDT", 0x40, 2, "OEMID TABLE_ID", revision, "INTL", revision);
    const size_t checksum = offsetof(EFI_ACPI_DESCRIPTION_HEADER, Checksum);
    const UINT8 right = (UINT8)table[checksum];
    REQUIRE(right > 1);
    // The last byte takes what the checksum loses, so that the sum of the other bytes needs a zero
    std::string zero = table;
    zero[zero.size() - 1] = (char)right;
    const struct {
        std::string table;
        UINT8 checksum;
        std::string result;
    } cases[] = {
        { table, right, "valid" },
        { table, 1, str(usprintf("invalid, should be %02Xh", right)) },
        { table, 0, str(usprintf("not set, should be %02Xh", right)) },
        { zero, 0, "valid" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = cases[i].table;
        bytes[checksum] = (char)cases[i].checksum;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_RAW, bytes) }))) == U_SUCCESS);
        const std::string line =
            "\nChecksum: " + str(usprintf("%02Xh, ", cases[i].checksum)) + cases[i].result + "\n";
        CHECK(str(model.info(firstItem(model, Types::AcpiTable))).find(line) != std::string::npos);
    }
}

TEST_SUITE_END();

}
