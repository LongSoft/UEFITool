/* intel_me_manifest_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the manifests of Intel's ME, TXE and CSE firmware.
 */

#include <cstddef>
#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/me_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffs.h"
#include "../../ffsparser.h"
#include "../../me.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_cse_extension.h"
#include "intel_me_manifest.h"

TEST_SUITE_BEGIN("intel_me_manifest");

TEST_CASE("A manifest's header is its item's header, and its info lists the header's fields")
{
    // The manifest of codePartition is at 40h, with its extensions behind a header of 80h bytes
    std::string partition = codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    const size_t manifest = 0x40;
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderVersion), 0x10000, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, Date), 0x20230113, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionMajor), 16, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionMinor), 1, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionBugfix), 30, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionBuild), 2307, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, SecurityVersion), 5, 4);

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
    const UModelIndex item = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
    REQUIRE(item.isValid());
    CHECK(str(model.name(item)) == "FTPR.man");
    CHECK(model.header(item).size() == sizeof(CPD_MANIFEST_HEADER));
    CHECK(countItems(model, Types::CpdExtension, item) == 2);
    const std::string info = str(model.info(item));
    CHECK(info.find("\nHeader type: 4\nHeader length: 80h (128)\nHeader version: 10000h\n") != std::string::npos);
    CHECK(info.find("\nDate: 20230113h\n") != std::string::npos);
    CHECK(info.find("\nVersion: 16.1.30.2307\nSecurity version number: 5\n") != std::string::npos);
    CHECK(info.find("leaked") == std::string::npos);
}

TEST_SUITE_END();
