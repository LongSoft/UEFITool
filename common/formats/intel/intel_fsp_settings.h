/* intel_fsp_settings.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The settings of the components of Intel's firmware support package (FSP).
 */

#ifndef INTEL_FSP_SETTINGS_H
#define INTEL_FSP_SETTINGS_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The signature is the code of the platform, then UPD_ and the letter of the component: ADLUPD_M
#define INTEL_FSP_SETTINGS_VALUE        0x5F445055 // UPD_
#define INTEL_FSP_SETTINGS_VALUE_OFFSET 3
#define INTEL_FSP_SETTINGS_TEMPORARY    'T' // FSP-T, sets up temporary memory
#define INTEL_FSP_SETTINGS_MEMORY       'M' // FSP-M, sets up the memory
#define INTEL_FSP_SETTINGS_SILICON      'S' // FSP-S, sets up the rest of the silicon

typedef struct INTEL_FSP_SETTINGS_HEADER_ {
    CHAR8 Signature[8];
    UINT8 Revision;
    UINT8 Reserved[23];
} INTEL_FSP_SETTINGS_HEADER;

// From this header revision on, the settings of every component begin with an architecture part. Before it only
// those of FSP-M do
#define INTEL_FSP_SETTINGS_ALL_PARTS_REVISION 2

// The architecture part of FSP-M settings up to revision 2, with addresses of 32 bits
typedef struct INTEL_FSPM_ARCHITECTURE_ {
    UINT8 Revision;
    UINT8 Reserved[3];
    LE_UINT32 NvsBuffer;
    LE_UINT32 StackBase;
    LE_UINT32 StackSize;
    LE_UINT32 BootLoaderTolumSize;
    LE_UINT32 BootMode;
    LE_UINT32 EventHandler; // From revision 2 on
    UINT8 Reserved1[4];
} INTEL_FSPM_ARCHITECTURE;

// The first revision of the FSP-M part with addresses of 64 bits and a length
#define INTEL_FSPM_ARCHITECTURE2_REVISION 3

typedef struct INTEL_FSPM_ARCHITECTURE2_ {
    UINT8 Revision;
    UINT8 Reserved[3];
    LE_UINT32 Length;
    LE_UINT64 NvsBuffer;
    LE_UINT64 StackBase;
    LE_UINT64 StackSize;
    LE_UINT32 BootLoaderTolumSize;
    LE_UINT32 BootMode;
    LE_UINT64 EventHandler;
    UINT8 Reserved1[16];
} INTEL_FSPM_ARCHITECTURE2;

// The architecture part of FSP-T and FSP-S settings. Its fields behind the length differ by revision
typedef struct INTEL_FSP_ARCHITECTURE_ {
    UINT8 Revision;
    UINT8 Reserved[3];
    LE_UINT32 Length;
    UINT8 Fields[24];
} INTEL_FSP_ARCHITECTURE;

// Restore previous packing rules
#pragma pack(pop)

// The size of the settings at the offset, or 0 if there are none. They fill the data they begin
UINT32 intelFspSettingsSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseIntelFspSettings(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent);

#endif // INTEL_FSP_SETTINGS_H
