/* uefi_package_offsets.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Offsets of strings and forms in drivers, for tools that look for them.
 */

#ifndef UEFI_PACKAGE_OFFSETS_H
#define UEFI_PACKAGE_OFFSETS_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// A record in a raw section of a driver, which tells tools where the driver has its strings or forms. At the
// offset in the file of the driver is the size of all its packages as a UINT32, and behind it the packages
typedef struct PACKAGE_OFFSET_RECORD_ {
    EFI_GUID Kind;
    LE_UINT64 Offset;
} PACKAGE_OFFSET_RECORD;

// Restore previous packing rules
#pragma pack(pop)

extern const UByteArray STRING_PACKAGES_GUID; // 8913C5E0-33F6-4D86-9BF1-43EF89FC0666
extern const UByteArray FORM_PACKAGES_GUID;   // D0BC7CB4-6A47-495F-AA11-710746DA06A2

// Adds the offsets to the info of the section. Returns false if the section doesn't hold such records only
bool addPackageOffsets(ParserContext & context, const UModelIndex & index);

#endif // UEFI_PACKAGE_OFFSETS_H
