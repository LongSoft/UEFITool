/* uefi_default_settings.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Default settings for several boards, in the form with a section for each.
 */

#ifndef UEFI_DEFAULT_SETTINGS_H
#define UEFI_DEFAULT_SETTINGS_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

extern const UByteArray DEFAULT_SETTINGS_FILE_GUID;       // 1AE42876-008F-4161-B2B7-1C0D15C5EF43
extern const UByteArray SHORT_DEFAULT_SETTINGS_FILE_GUID; // 003E7B41-98A2-4BE2-B27A-6C30C7655225

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct DEFAULT_SETTINGS_ID_ {
    LE_UINT16 DefaultId;
    LE_UINT16 BoardId;
} DEFAULT_SETTINGS_ID;

// The settings of the first section are a variable store with all of them. The other sections hold the changes to
// it
typedef struct DEFAULT_SETTINGS_HEADER_ {
    LE_UINT16 HeaderSize; // Size of this header with all its IDs
    DEFAULT_SETTINGS_ID FirstId;
    // DEFAULT_SETTINGS_ID Ids[]; other boards with the same settings
} DEFAULT_SETTINGS_HEADER;

typedef struct DEFAULT_SETTINGS_CHANGE_ {
    LE_UINT16 Offset; // In the variable store
    UINT8 Value;
} DEFAULT_SETTINGS_CHANGE;

// Restore previous packing rules
#pragma pack(pop)

// Parses the body of a section in a file of default settings
USTATUS parseDefaultSettings(ParserContext & context, const UModelIndex & section);

#endif // UEFI_DEFAULT_SETTINGS_H
