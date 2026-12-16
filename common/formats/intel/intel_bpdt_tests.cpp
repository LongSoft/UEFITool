/* intel_bpdt_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of boot partition descriptor tables (BPDT).
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/me_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffs.h"
#include "../../ffsparser.h"
#include "../../messagenumbers.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_bpdt.h"
#include "intel_cse_extension.h"
#include "intel_me_manifest.h"

namespace {

TEST_SUITE_BEGIN("intel_bpdt");

TEST_CASE("The instance ID of a PCOD or DCOD partition of a BPDT is its Text, others repeat their name there")
{
    const struct {
        UINT32 type;
        const char* code;
        const char* name;
        const char* text;
    } cases[] = {
        { BPDT_ENTRY_TYPE_PCOD, "PCOD", "PCOD", "Instance 8102h" },
        { BPDT_ENTRY_TYPE_DCOD, "DCOD", "DCOD", "Instance 8102h" },
        { BPDT_ENTRY_TYPE_NFTP, "NFTP", "Main", "Main" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string code = codePartition(cases[i].code, 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000);
        put(code,
            0x40 + sizeof(CPD_MANIFEST_HEADER) + 0x10 + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, InstanceId),
            0x8102, 4);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000) + bpdtPartition(code);
        file.replace(0x30, 4, "EPP1");
        put(file, 0x3C, 0x2000, 4);
        put(file, 0x1018, cases[i].type, 4);
        TreeModel model;
        REQUIRE(regionItems(file, model).size() == 3);
        const UModelIndex epp = model.index(2, 0, model.index(0, 0));
        REQUIRE(model.rowCount(epp) == 3);
        const UModelIndex partition = model.index(2, 0, epp);
        CHECK(str(model.name(partition)) == cases[i].name);
        CHECK(str(model.text(partition)) == cases[i].text);
        CHECK((str(model.info(partition)).find("\nInstance ID: 8102h") != std::string::npos) == (i < 2));
    }
}

TEST_CASE("A table in a raw area whose partition ends past the data is no BPDT there, also when its end wraps")
{
    // The one partition of the table runs past the 2000h bytes of data, at 1000h and at FFFFF000h, where its end
    // fits only when the offset and the size are added in 32 bits
    const UINT32 offsets[] = { 0x1000, 0xFFFFF000 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string data = splitBootPartition(std::string(0x1000, 'x'), 0);
        put(data, 0x1C, offsets[i], 4);
        put(data, 0x20, 0x2000, 4);
        TreeModel model;
        FfsParser parser(&model);
        // Data with nothing in it is not found to be an image
        (void)parser.parse(toBytes(data));
        CHECK(countItems(model, Types::BpdtStore) == 0);
        CHECK(messagePosition(parser, BpdtMessages::StoreSizeInvalid) >= 0);
    }
}

TEST_SUITE_END();

}
