/* intel_platform_boot_policy.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Platform Boot Policies of Intel's platforms without a chipset.
 */

#ifndef INTEL_PLATFORM_BOOT_POLICY_H
#define INTEL_PLATFORM_BOOT_POLICY_H

#include <vector>

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "intel_boot_guard.h"

class ByteReader;
class ItemInfo;
struct ParserContext;
struct RawAreaSearch;

namespace PlatformBootPolicyMessages {
enum PlatformBootPolicyMessage {
    KeyHashDiffers = MessageFormats::PlatformBootPolicy + 1,
    TooBig = MessageFormats::PlatformBootPolicy + 2,
    ElementTooBig = MessageFormats::PlatformBootPolicy + 3,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// Its layout isn't published. The elements follow it, each a header and its data
typedef struct INTEL_PLATFORM_BOOT_POLICY_HEADER_ {
    LE_UINT32 TotalSize;
    UINT8 Reserved[16];
} INTEL_PLATFORM_BOOT_POLICY_HEADER;

typedef struct INTEL_PLATFORM_BOOT_POLICY_ELEMENT_ {
    LE_UINT32 Signature;
    LE_UINT32 Size; // Of the data behind this header
} INTEL_PLATFORM_BOOT_POLICY_ELEMENT;
#define INTEL_PLATFORM_BOOT_POLICY_MAX_ELEMENTS 64 // Real ones have one or two
#define INTEL_PLATFORM_BOOT_POLICY_MAX_SIZE 0x1000 // Of one found without the FIT. Real ones have up to ECh bytes

#define INTEL_PLATFORM_BOOT_POLICY_BTGC_SIGNATURE 0x43475442 // "BTGC"

// The hash is the one of the key that the key manifest is signed with, which the fuses of a chipset hold
// otherwise: SHA-384 of its modulus and its exponent
typedef struct INTEL_PLATFORM_BOOT_POLICY_BTGC_ {
    UINT8 Unknown[12];
    UINT8 KeyHash[48];
} INTEL_PLATFORM_BOOT_POLICY_BTGC;

// Restore previous packing rules
#pragma pack(pop)

struct IntelPlatformBootPolicyElement {
    UINT32 signature;
    std::vector<char> data;
};

struct IntelPlatformBootPolicy {
    UINT32 size;
    std::vector<IntelPlatformBootPolicyElement> elements;
    UINT32 damagedElement; // The offset of the first element that runs past the policy, or 0
};

// Reads the policy at the offset, or returns false if there is none
bool readIntelPlatformBootPolicy(const ByteReader & reader, const UINT64 offset, IntelPlatformBootPolicy & policy);

// The size of the policy at the offset, or 0 if there is none
UINT32 intelPlatformBootPolicySize(RawAreaSearch & search, const UINT32 offset);

// Adds the item of the policy
USTATUS parseIntelPlatformBootPolicy(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                     const UModelIndex & parent);

// Adds the policy in the item's data to the Security tab. Returns the lines of the FIT entry that leads to it and
// the key hash in it, or an error without a message if there is none
USTATUS showIntelPlatformBootPolicy(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                    const UModelIndex & item, ItemInfo & info, UByteArray & keyHash);

// Compares the hash with the key of the key manifest, if both are known
void verifyPlatformBootPolicyKeyHash(ParserContext & context, const UByteArray & keyHash,
                                     const BootGuardChain & chain, const UModelIndex & item, ItemInfo & info);

#endif // INTEL_PLATFORM_BOOT_POLICY_H
