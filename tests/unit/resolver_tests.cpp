/* resolver_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Hand-built trees with an address mapping, and the items physical addresses resolve to.
 */

#include "unit_tests.h"
#include "../../common/records.h"
#include "../../common/resolver.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"

// An item of a size at an offset in its parent, all of its bytes body
static UModelIndex add(TreeModel & model, const UINT32 offset, const UINT32 size, const UModelIndex & parent)
{
    const UINT8 type = parent.isValid() ? (UINT8)Types::Padding : (UINT8)Types::Image;
    return model.addItem(offset, type, 0, UString("item"), UString(), UString(), UByteArray(),
                         UByteArray((size_t)size, '\0'), UByteArray(), Fixed, parent);
}

TEST_CASE("An address resolves through the mapping above it")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, 0x10000, UModelIndex());
    const UModelIndex child = add(model, 0x1000, 0x2000, root);
    const UModelIndex grandchild = add(model, 0x20, 0x100, child);
    ReferenceTarget target;
    CHECK_FALSE(resolvePhysicalAddress(&model, grandchild, 0xFFFF1030, target));

    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = 0xFFFF0000;
    REQUIRE(model.addRecord(root, mappingRecord));
    REQUIRE(resolvePhysicalAddress(&model, grandchild, 0xFFFF1030, target));
    CHECK(target.item == grandchild);
    CHECK(target.offset == 0x10);
    REQUIRE(resolvePhysicalAddress(&model, root, 0xFFFF1000, target));
    CHECK(target.item == child);
    CHECK(target.offset == 0);

    // The root's first bytes lie in no item below it, and the address space ends at 4 GB
    CHECK_FALSE(resolvePhysicalAddress(&model, grandchild, 0xFFFF0000, target));
    CHECK_FALSE(resolvePhysicalAddress(&model, grandchild, 0xFFFEFFFF, target));
    CHECK_FALSE(resolvePhysicalAddress(&model, grandchild, 0x100000000ULL, target));

    // Decompressed data has no physical address, so nothing in it resolves one
    const UModelIndex boundary = add(model, 0x200, 0x100, child);
    model.setCompressed(boundary, true);
    model.setUncompressedData(boundary, UByteArray((size_t)0x100, '\0'));
    const UModelIndex decompressed = add(model, 0, 0x10, boundary);
    model.setCompressed(decompressed, true);
    CHECK_FALSE(resolvePhysicalAddress(&model, decompressed, 0xFFFF1030, target));
}

TEST_CASE("A reference resolves by its encoding")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, 0x10000, UModelIndex());
    const UModelIndex child = add(model, 0x1000, 0x2000, root);
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = 0xFFFF0000;
    REQUIRE(model.addRecord(root, mappingRecord));

    REFERENCE_RECORD referenceRecord = { };
    referenceRecord.value = 0xFFFF1004;
    referenceRecord.width = 4;
    referenceRecord.encoding = ReferenceEncodings::PhysicalAddress;
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, child, referenceRecord, target));
    CHECK(target.item == child);
    CHECK(target.offset == 4);

    referenceRecord.encoding = 0;
    CHECK_FALSE(resolveReference(&model, child, referenceRecord, target));
}
