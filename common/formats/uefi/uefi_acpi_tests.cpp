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

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffs.h"
#include "../../ffsparser.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_acpi.h"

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

TEST_SUITE_END();

}
