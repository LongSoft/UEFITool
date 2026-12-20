/* intel_cpd_hashes.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The hashes a CSE partition holds: those of its metadata and of the partition itself in its manifest, and those of
 its modules in their metadata.
 */

#ifndef INTEL_CPD_HASHES_H
#define INTEL_CPD_HASHES_H

#include <vector>

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;

// The manifest, metadata or module of a directory, with its place in the partition
struct CpdItem {
    UString name;
    UModelIndex index;
    UINT32 offset = 0;
    UINT32 size = 0;
    UByteArray attributes;     // The module attributes extension of the metadata of a module
    UINT8 imageHashResult = 0; // What unpacking the module found, one of IntegrityResults, or 0
};

// The items of a directory, and where the bytes of its partition are in the image. Those of a split partition are
// at two places, the second one from firstPartSize on
struct CpdItems {
    UINT32 base = 0;
    UINT32 firstPartSize = UINT32_MAX;
    UINT32 restBase = 0;
    std::vector<CpdItem> items;
};

// Verifies all hashes of a partition, once its items are in the tree
void verifyCpdHashes(ParserContext & context, const UByteArray & partition, const CpdItems & directory);
// Verifies the hashes of the BIOS parts in boot policies, once all partitions are in the tree
void verifyCseBootPolicies(ParserContext & context);
// Verifies the default files in the CSE file system, whose hash is in a manifest, once both are in the tree
void verifyCseDefaultFiles(ParserContext & context);

#endif // INTEL_CPD_HASHES_H
