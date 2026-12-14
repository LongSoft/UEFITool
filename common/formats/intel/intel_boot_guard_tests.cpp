/* intel_boot_guard_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of what the parts of Intel's Boot Guard have in common.
 */

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../intel_fit.h"
#include "../../keydatabase.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_boot_guard.h"

TEST_SUITE_BEGIN("intel_boot_guard");

// A startup ACM with a key of these bytes
static std::string acmWithKey(const char key)
{
    std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * (ACM_V3_HEADER_DWORDS + 0x40));
    acm.replace(0x80, 0x180, std::string(0x180, key));
    return acm;
}

// A volume whose FIT lists both ACMs
static UByteArray twoAcmsImage(const std::string & first, const std::string & second)
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, first + second));
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    entries.push_back(
        std::make_pair((UINT64)topAddress(0x10000, 0x60 + first.size()), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    const size_t fitOffset = 0x48 + ((files[0].size() + 7) & ~(size_t)7) + 0x18;
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("The first public key of each part of Boot Guard is kept for the export")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(twoAcmsImage(acmWithKey('\x11'), acmWithKey('\x33'))) == U_SUCCESS);
    const std::vector<std::pair<UString, UByteArray>> keys = parser.getPublicKeys();
    REQUIRE(keys.size() == 1);
    CHECK(str(keys[0].first) == "ACM");
    CHECK((keys[0].second == rsaPublicKeyPem(std::string(0x180, '\x11'), 0x10001)));

    // The keys of one image aren't those of the next
    REQUIRE(parser.parse(toBytes(topVolume(std::vector<std::string>()))) == U_SUCCESS);
    CHECK(parser.getPublicKeys().empty());
}

TEST_CASE("A leaked key is a warning, and a line in the info of the item and in the Security tab")
{
    const char path[] = "intel_boot_guard_tests.pem";
    std::vector<std::pair<UString, UByteArray>> leaked;
    leaked.push_back(
        std::make_pair(UString("Test key, not secret"), rsaPublicKeyPem(std::string(0x180, '\x11'), 0x10001)));
    REQUIRE(keyDatabaseExportToFile(path, leaked) == U_SUCCESS);
    initKeyDatabase(path);
    std::remove(path);

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(twoAcmsImage(acmWithKey('\x11'), acmWithKey('\x33'))) == U_SUCCESS);
    CHECK(messageLevel(parser,
                       "Opened image uses a leaked Boot Guard ACM key (Test key, not secret), rendering its "
                       "Boot Guard useless")
          == MessageLevels::Warning);
    CHECK(str(parser.getSecurityInfo()).find("ACM public key is leaked: Test key") != std::string::npos);
    const UModelIndex acm = firstItem(model, Types::IntelAcm);
    REQUIRE(acm.isValid());
    CHECK(str(model.info(acm)).find("\nACM public key is leaked: Test key") != std::string::npos);
    initKeyDatabase(path); // Which is gone, so that the other tests have no leaked keys
}

TEST_SUITE_END();
