/* intel_bios_guard.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The signed scripts of Intel's BIOS Guard.
 */

#ifndef INTEL_BIOS_GUARD_H
#define INTEL_BIOS_GUARD_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// The messages about BIOS Guard scripts
namespace BiosGuardMessages {
enum BiosGuardMessage {
    SignatureInvalid = MessageFormats::BiosGuard + 1,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// A script follows the header, then data the script writes, and then the certificate of a signed one
typedef struct BIOS_GUARD_HEADER_ {
    LE_UINT16 VersionMajor;
    LE_UINT16 VersionMinor;
    CHAR8 Platform[16]; // Filled up with zeros
    LE_UINT32 Attributes;
    LE_UINT16 ScriptVersionMajor;
    LE_UINT16 ScriptVersionMinor;
    LE_UINT32 ScriptSize;
    LE_UINT32 DataSize;
    LE_UINT32 BiosSvn;
    LE_UINT32 EcSvn;
    LE_UINT32 VendorInfo;
} BIOS_GUARD_HEADER;
#define BIOS_GUARD_VERSION          0x00000002U // 2.0, as the number the header starts with
#define BIOS_GUARD_ATTRIBUTE_SIGNED 0x00000001U
#define BIOS_GUARD_INSTRUCTION_SIZE 8
#define BIOS_GUARD_END_INSTRUCTION  0xFF
#define BIOS_GUARD_MAX_SCRIPT_SIZE  0x10000

// A modulus follows, little-endian, then an exponent of 4 bytes and the signature, big-endian
typedef struct BIOS_GUARD_CERTIFICATE_HEADER_ {
    LE_UINT32 KeyType;
    LE_UINT32 SignatureType;
} BIOS_GUARD_CERTIFICATE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the script at the offset, or 0 if there is none. One with data is a part of an update package, and
// these aren't parsed
UINT32 intelBiosGuardScriptSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseIntelBiosGuardScript(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent);

// Verifies the signatures of the scripts found
void verifyIntelBiosGuardScripts(ParserContext & context);

#endif // INTEL_BIOS_GUARD_H
