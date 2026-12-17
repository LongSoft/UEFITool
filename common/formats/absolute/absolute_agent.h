/* absolute_agent.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The Windows agent of Absolute Software's anti-theft service, which firmware keeps packed.
 */

#ifndef ABSOLUTE_AGENT_H
#define ABSOLUTE_AGENT_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace AbsoluteMessages {
enum AbsoluteMessage {
    UnpackFailed = MessageFormats::Absolute + 1,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define ABSOLUTE_AGENT_VALUE        0x402     // Behind the size in every agent known; what it says isn't known
#define ABSOLUTE_AGENT_MAX_UNPACKED 0x1000000 // Far above what every agent known unpacks to

// An LZMA stream follows, with the header that EDK2's LZMA sections have too
typedef struct ABSOLUTE_AGENT_HEADER_ {
    LE_UINT32 Size; // Of the whole agent, with this header
    LE_UINT32 Unknown;
} ABSOLUTE_AGENT_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the agent at the offset, or 0 if there is none
UINT32 absoluteAgentSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAbsoluteAgent(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent);

#endif // ABSOLUTE_AGENT_H
