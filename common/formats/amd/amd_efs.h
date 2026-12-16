/* amd_efs.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The embedded firmware structure of AMD flash images, which leads to their directories.
 */

#ifndef AMD_EFS_H
#define AMD_EFS_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "amd_image.h"
#include "amd_psp_directory.h"

struct ParserContext;

// AMD embedded firmware structure, to add to the tree once the files of its directories are added
typedef struct AMD_EFS_ITEM_ {
    UINT32 offset;
    UINT32 endOffset;
    UINT64 maxPspOffset;
    UString strippedBy; // The directory table inside the structure that ends it, if there is one
    UString pointers;   // Its firmware and directory pointers as info text, a line each
} AMD_EFS_ITEM;

// The offsets in the flash where an embedded firmware structure may be
extern const UINT32 amdEfsOffsets[8];

bool amdEfsMayPointToDirectory(const UByteArray & image, const UINT32 start, const UINT32 span,
                               const UINT32 efsOffset, const bool validChecksum = false);
USTATUS pspParseEFSDirectories(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                               const UModelIndex & parent, UModelIndex & index, AMD_EFS_ITEM & efs,
                               const bool probe = false);
void pspAddEFSTable(ParserContext & context, const UByteArray & amdImage, const AMD_EFS_ITEM & efs,
                    const UModelIndex & index);
USTATUS pspParseEFStructure(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                            const UModelIndex & parent, UModelIndex & index);
bool amdRomAt(ParserContext & context, const UByteArray & image, const UINT32 efsOffset);

#endif // AMD_EFS_H
