/* integritychecks_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the checks of protected ranges share.
 */

#include "../../common/integritychecks.h"

#include <set>
#include <string>
#include <vector>

#include "../../common/records.h"
#include "../../common/types.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("integritychecks");

static UModelIndex addItem(TreeModel & model, const UModelIndex & parent)
{
    return model.addItem(0, Types::Padding, 0, UString("item"), UString(), UString(), UByteArray(),
                         UByteArray(0x100, '\x00'), UByteArray(), Fixed, parent);
}

static void addRange(TreeModel & model, const UModelIndex & item, const UINT32 group, const UINT32 offset,
                     const UINT32 size, const UINT8 mechanism, const UINT8 result)
{
    INTEGRITY_RECORD record = { };
    record.offset = offset;
    record.size = size;
    record.group = group;
    record.algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
    record.mechanism = mechanism;
    record.result = result;
    REQUIRE(model.addRecord(item, record));
}

TEST_CASE("The ranges of a hash make one check, and the checks come in the order of their items")
{
    TreeModel model;
    const UModelIndex image = addItem(model, UModelIndex());
    const UModelIndex table = addItem(model, image);
    const UModelIndex signature = addItem(model, image);
    addRange(model, signature, 9, 0, 0, IntegrityMechanisms::AcmSignature, IntegrityResults::NotVerified);
    addRange(model, table, 2, 0x40, 0x10, IntegrityMechanisms::DellRanges, IntegrityResults::Valid);
    addRange(model, table, 3, 0x80, 0x20, IntegrityMechanisms::DellRanges, IntegrityResults::Invalid);
    addRange(model, table, 2, 0x60, 0x08, IntegrityMechanisms::DellRanges, IntegrityResults::Valid);

    const std::vector<IntegrityCheck> checks = integrityChecks(&model);
    REQUIRE(checks.size() == 3);
    CHECK(checks[0].item == table);
    CHECK(checks[0].mechanism == IntegrityMechanisms::DellRanges);
    CHECK(checks[0].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
    CHECK(checks[0].result == IntegrityResults::Valid);
    CHECK(checks[0].rangeCount == 2);
    CHECK(checks[0].offset == 0x40);
    CHECK(checks[0].size == 0x18);
    CHECK(checks[1].result == IntegrityResults::Invalid);
    CHECK(checks[1].rangeCount == 1);
    CHECK(checks[1].offset == 0x80);
    // A signature over bytes that aren't in the image as they are
    CHECK(checks[2].item == signature);
    CHECK(checks[2].rangeCount == 0);
    CHECK(checks[2].size == 0);
}

TEST_CASE("Every mechanism of a check has a name of its own")
{
    std::set<std::string> names;
    for (UINT32 mechanism = 1; mechanism <= IntegrityMechanisms::HpHashTableSignature; mechanism++) {
        const std::string name = str(integrityMechanismToUString((UINT8)mechanism));
        CAPTURE(name);
        CHECK(name.find("Unknown") == std::string::npos);
        CHECK(names.insert(name).second);
    }
    CHECK(str(integrityMechanismToUString(0)) == "Unknown 00h");
    CHECK(str(integrityResultToUString(IntegrityResults::Valid)) == "valid");
    CHECK(str(integrityResultToUString(IntegrityResults::Invalid)) == "invalid");
    CHECK(str(integrityResultToUString(IntegrityResults::NotVerified)) == "not verified");
}

TEST_SUITE_END();
}
