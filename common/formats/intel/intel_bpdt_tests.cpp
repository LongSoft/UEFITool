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
#include "../../treemodel.h"
#include "intel_bpdt.h"
#include "intel_cse_extension.h"
#include "intel_me_manifest.h"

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

TEST_SUITE_END();
