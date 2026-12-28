/* amd_apcb.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 AMD's PSP customization blocks (APCB), which hold the settings of a board.
 */

#ifndef AMD_APCB_H
#define AMD_APCB_H

#include "../../basetypes.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct AMD_APCB_HEADER_ {
    CHAR8 Signature[4];   // APCB
    LE_UINT16 HeaderSize; // 20h, or 80h with an extension that is the same in all known blocks
    LE_UINT16 Version;    // 20h or 30h
    LE_UINT32 Size;       // Of the whole block
    LE_UINT32 UniqueInstance;
    UINT8 Checksum; // Makes the sum of all bytes zero. Some tools leave it 0
    UINT8 Reserved[15];
} AMD_APCB_HEADER;

typedef struct AMD_APCB_GROUP_HEADER_ {
    CHAR8 Signature[4]; // Such as MEMG
    LE_UINT16 GroupId;
    LE_UINT16 HeaderSize; // 10h
    LE_UINT16 Version;    // 1
    LE_UINT16 Reserved;
    LE_UINT32 Size; // Of the whole group
} AMD_APCB_GROUP_HEADER;

typedef struct AMD_APCB_ENTRY_HEADER_ {
    LE_UINT16 GroupId;
    LE_UINT16 TypeId;
    LE_UINT16 Size; // Of the whole entry
    LE_UINT16 InstanceId;
    UINT8 ContextType;
    UINT8 ContextFormat;
    UINT8 UnitSize; // Of a token with its value, or 0 when the data is no list of them
    UINT8 PriorityMask;
    UINT8 KeySize; // Of the number at KeyPosition in a unit, by which the units are sorted
    UINT8 KeyPosition;
    LE_UINT16 BoardMask;
} AMD_APCB_ENTRY_HEADER;

// The entries of this group are lists of tokens, each a number and its value
#define AMD_APCB_GROUP_TOKENS 0x3000

typedef struct AMD_APCB_TOKEN_ {
    LE_UINT32 TokenId;
    LE_UINT32 Value;
} AMD_APCB_TOKEN;

// The type of an entry with tokens is the size of their values in bytes, or 0 when they are only true or false
#define AMD_APCB_TOKENS_BOOLEAN 0
#define AMD_APCB_TOKENS_1_BYTE  1
#define AMD_APCB_TOKENS_2_BYTES 2
#define AMD_APCB_TOKENS_4_BYTES 4

#define AMD_APCB_PRIORITY_HARD_FORCE    0x01
#define AMD_APCB_PRIORITY_HIGH          0x02
#define AMD_APCB_PRIORITY_MEDIUM        0x04
#define AMD_APCB_PRIORITY_EVENT_LOGGING 0x08
#define AMD_APCB_PRIORITY_LOW           0x10
#define AMD_APCB_PRIORITY_NORMAL        0x20

// Restore previous packing rules
#pragma pack(pop)

// Adds the block at the start of a file of a BIOS directory, with its groups and their entries
USTATUS parseAmdApcb(ParserContext & context, const UByteArray & file, const UModelIndex & fileIndex);

#endif // AMD_APCB_H
