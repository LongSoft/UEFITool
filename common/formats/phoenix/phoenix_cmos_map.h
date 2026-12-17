/* phoenix_cmos_map.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The map of settings in the CMOS memory, in a file of Phoenix firmware.
 */

#ifndef PHOENIX_CMOS_MAP_H
#define PHOENIX_CMOS_MAP_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

extern const UByteArray PHOENIX_CMOS_MAP_FILE_GUID; // C8F23B39-C95C-4318-9233-53FB3AC44592

// Make sure we use right packing rules
#pragma pack(push, 1)

// The offsets count from the start of the header. The GUIDs, the banks and the variables have their number in
// front of them, as a UINT16, and one byte that is zero between them
typedef struct PHOENIX_CMOS_MAP_HEADER_ {
    LE_UINT32 Size; // Of the map. Some maps leave the last byte of the last name out
    LE_UINT16 UnknownOffset;
    LE_UINT16 GuidsOffset;
    LE_UINT16 BanksOffset;
    LE_UINT16 VariablesOffset;
} PHOENIX_CMOS_MAP_HEADER;

typedef struct PHOENIX_CMOS_BANK_ {
    LE_UINT16 IndexPort;
    LE_UINT16 DataPort;
    UINT8 FirstRegister;
    UINT8 LastRegister;
    UINT8 Unknown[3];
} PHOENIX_CMOS_BANK;
#define PHOENIX_CMOS_MAX_BANKS 2 // A PC has no more

typedef struct PHOENIX_CMOS_VARIABLE_ {
    UINT8 GuidIndex;
    UINT8 Unknown1;
    UINT8 Unknown2;
    LE_UINT16 BitSize;
    LE_UINT16 BitOffset;
    // The name follows, in UCS-2 with a zero at its end
} PHOENIX_CMOS_VARIABLE;

// Restore previous packing rules
#pragma pack(pop)

// Parses the body of the file or of its raw section. Adds nothing to the tree and fails if it is no whole map
USTATUS parsePhoenixCmosMap(ParserContext & context, const UModelIndex & index);

#endif // PHOENIX_CMOS_MAP_H
