/* intel_boot_policy.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Boot policies of Intel's Boot Guard.
 */

#ifndef INTEL_BOOT_POLICY_H
#define INTEL_BOOT_POLICY_H

#include <vector>

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"
#include "intel_boot_guard.h"
#include "intel_key_signature.h"

class ByteReader;
class ItemInfo;
struct ParserContext;
struct RawAreaSearch;

namespace BootPolicyMessages {
enum BootPolicyMessage {
    WithoutIbbSegments = MessageFormats::BootPolicy + 1,
    WithoutIbbHashes = MessageFormats::BootPolicy + 2,
    Unreadable = MessageFormats::BootPolicy + 4,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INTEL_BOOT_POLICY_SIGNATURE 0x5F5F504243415F5FULL // "__ACBP__"
#define INTEL_BOOT_POLICY_VALUE     0x43415F5F            // Its first bytes, "__AC"

// The elements a policy consists of
#define INTEL_BOOT_POLICY_IBBS_SIGNATURE 0x5F5F534242495F5FULL // "__IBBS__"
#define INTEL_BOOT_POLICY_TXTS_SIGNATURE 0x5F5F535458545F5FULL // "__TXTS__"
#define INTEL_BOOT_POLICY_PCDS_SIGNATURE 0x5F5F534443505F5FULL // "__PCDS__"
#define INTEL_BOOT_POLICY_PFRS_SIGNATURE 0x5F5F535246505F5FULL // "__PFRS__"
#define INTEL_BOOT_POLICY_PMDA_SIGNATURE 0x5F5F41444D505F5FULL // "__PMDA__"
#define INTEL_BOOT_POLICY_PMSG_SIGNATURE 0x5F5F47534D505F5FULL // "__PMSG__"
// Damaged data could lead on and on
#define INTEL_BOOT_POLICY_MAX_ELEMENTS 8

typedef struct INTEL_BOOT_POLICY_V1_HEADER_ {
    LE_UINT64 Signature;
    UINT8 Version;
    UINT8 Reserved0;
    UINT8 BpmRevision;
    UINT8 BpSvn;
    UINT8 AcmSvn;
    UINT8 Reserved1;
    LE_UINT16 NemDataSize;
} INTEL_BOOT_POLICY_V1_HEADER;

typedef struct INTEL_BOOT_POLICY_V2_HEADER_ {
    INTEL_BOOT_GUARD_MANIFEST_HEADER Header;
    UINT8 BpmRevision;
    UINT8 BpSvn;
    UINT8 AcmSvn;
    UINT8 Reserved;
    LE_UINT16 NemDataSize;
} INTEL_BOOT_POLICY_V2_HEADER;

// Version 1 says nowhere how large an element is, only what is in it tells
typedef struct INTEL_BOOT_POLICY_V1_ELEMENT_HEADER_ {
    LE_UINT64 Signature;
    UINT8 Version;
} INTEL_BOOT_POLICY_V1_ELEMENT_HEADER;

// The size of a PMSG element can be 0. It is this header only
typedef struct INTEL_BOOT_POLICY_V2_ELEMENT_HEADER_ {
    LE_UINT64 Signature;
    UINT8 Version;
    UINT8 HeaderSpecific;
    LE_UINT16 TotalSize;
} INTEL_BOOT_POLICY_V2_ELEMENT_HEADER;

// A hash follows it. In version 1 it has room for 32 bytes, however many of them the size states
typedef struct INTEL_BOOT_POLICY_HASH_HEADER_ {
    LE_UINT16 HashAlgorithm;
    LE_UINT16 HashSize;
} INTEL_BOOT_POLICY_HASH_HEADER;
#define INTEL_BOOT_POLICY_V1_HASH_SIZE 32

// What both versions of an IBBS element have in common. The processor protects the two ranges against DMA
typedef struct INTEL_BOOT_POLICY_IBB_SETTINGS_ {
    LE_UINT32 Flags;
    LE_UINT64 MchBar;
    LE_UINT64 VtdBar;
    LE_UINT32 DmaProtectionBase0;
    LE_UINT32 DmaProtectionLimit0;
    LE_UINT64 DmaProtectionBase1;
    LE_UINT64 DmaProtectionLimit1;
} INTEL_BOOT_POLICY_IBB_SETTINGS;

// An IBBS element of version 1, and its segments follow
typedef struct INTEL_BOOT_POLICY_V1_IBBS_ {
    INTEL_BOOT_POLICY_V1_ELEMENT_HEADER Header;
    UINT8 Reserved[3];
    INTEL_BOOT_POLICY_IBB_SETTINGS Settings;
    INTEL_BOOT_POLICY_HASH_HEADER PostIbbHash;
    UINT8 PostIbbHashData[INTEL_BOOT_POLICY_V1_HASH_SIZE];
    LE_UINT32 EntryPoint;
    INTEL_BOOT_POLICY_HASH_HEADER IbbHash;
    UINT8 IbbHashData[INTEL_BOOT_POLICY_V1_HASH_SIZE];
    UINT8 SegmentCount;
} INTEL_BOOT_POLICY_V1_IBBS;

// The start of one of version 2. Behind it are the hash of the part behind the IBB, the two structures below with
// the IBB's hashes and the hash of the OBB between them, and the segments
typedef struct INTEL_BOOT_POLICY_V2_IBBS_ {
    INTEL_BOOT_POLICY_V2_ELEMENT_HEADER Header;
    UINT8 Reserved0;
    UINT8 SetNumber;
    UINT8 Reserved1;
    UINT8 PbetValue;
    INTEL_BOOT_POLICY_IBB_SETTINGS Settings;
} INTEL_BOOT_POLICY_V2_IBBS;

typedef struct INTEL_BOOT_POLICY_V2_IBB_HASHES_ {
    LE_UINT32 EntryPoint;
    LE_UINT16 HashesSize;
    LE_UINT16 HashCount;
} INTEL_BOOT_POLICY_V2_IBB_HASHES;

typedef struct INTEL_BOOT_POLICY_V2_IBB_SEGMENTS_ {
    UINT8 Reserved[3];
    UINT8 SegmentCount;
} INTEL_BOOT_POLICY_V2_IBB_SEGMENTS;

// A TXT element of version 2. The hashes follow, then the count of the segments and these as in an IBBS element
typedef struct INTEL_BOOT_POLICY_V2_TXTS_ {
    INTEL_BOOT_POLICY_V2_ELEMENT_HEADER Header;
    UINT8 Reserved0;
    UINT8 SetNumber;
    UINT8 MinSinitSvn;
    UINT8 Reserved1;
    LE_UINT32 Flags;
    LE_UINT16 PowerDownInterval; // In units of 5 seconds
    UINT8 PttCmosOffsets[2];
    LE_UINT16 AcpiBaseOffset;
    LE_UINT16 Reserved2;
    LE_UINT32 PowerManagementBase;
    LE_UINT16 HashesSize; // With this field and the next one
    LE_UINT16 HashCount;
} INTEL_BOOT_POLICY_V2_TXTS;
#define INTEL_BOOT_POLICY_TXTS_INTERVAL_UNIT   5
#define INTEL_BOOT_POLICY_TXTS_PROFILE_MASK    0x0000001F
#define INTEL_BOOT_POLICY_TXTS_CLEARING_SHIFT  5 // Who clears the memory, 2 bits
#define INTEL_BOOT_POLICY_TXTS_BACKUP_SHIFT    7 // What happens when the start fails, 2 bits
#define INTEL_BOOT_POLICY_TXTS_FIELD_MASK      0x00000003
#define INTEL_BOOT_POLICY_TXTS_PCRS_UNEXTENDED 0x00000200
#define INTEL_BOOT_POLICY_TXTS_AUX_DELETED     0x80000000
#define INTEL_BOOT_POLICY_TXTS_KNOWN_FLAGS     0x800003FF

typedef struct INTEL_BOOT_POLICY_IBB_SEGMENT_ {
    LE_UINT16 Reserved;
    LE_UINT16 Flags;
    LE_UINT32 Address;
    LE_UINT32 Size;
} INTEL_BOOT_POLICY_IBB_SEGMENT;
#define INTEL_BOOT_POLICY_IBB_SEGMENT_HASHED 0 // Other segments aren't part of the IBB's hash

// The ranges that Microsoft asks manufacturers to list. It follows the header of the element in version 1, and the
// header and 2 reserved bytes in version 2
typedef struct INTEL_BOOT_POLICY_PMDA_ {
    LE_UINT16 TotalSize;
    LE_UINT32 Version;
    LE_UINT32 EntryCount;
} INTEL_BOOT_POLICY_PMDA;
#define INTEL_BOOT_POLICY_PMDA_V1 1 // The hash is a bare SHA-256 one, only in policies of version 1
#define INTEL_BOOT_POLICY_PMDA_V2 2 // The hash has a header
#define INTEL_BOOT_POLICY_PMDA_V3 3 // The entries have tags, only in policies of version 2

typedef struct INTEL_BOOT_POLICY_PMDA_ENTRY_ {
    LE_UINT32 Address;
    LE_UINT32 Size;
} INTEL_BOOT_POLICY_PMDA_ENTRY;

typedef struct INTEL_BOOT_POLICY_PMDA_ENTRY_V3_ {
    UINT8 Tag[4];
    LE_UINT32 Address;
    LE_UINT32 Size;
    LE_UINT16 EntrySize;
    LE_UINT16 Version;
} INTEL_BOOT_POLICY_PMDA_ENTRY_V3;

// Platform configuration data is made of parts with this header, behind the header of the element and 4 bytes
typedef struct INTEL_BOOT_POLICY_PCD_PART_HEADER_ {
    LE_UINT64 Signature;
    UINT8 Version;
    UINT8 Reserved;
    LE_UINT16 DataSize; // Without this header
} INTEL_BOOT_POLICY_PCD_PART_HEADER;
#define INTEL_BOOT_POLICY_BSIS_SIGNATURE  0x5F5F534953425F5FULL // "__BSIS__"
#define INTEL_BOOT_POLICY_BSIS_VERSION    0x20
#define INTEL_BOOT_POLICY_BSIS_FIXED_SIZE 0x135 // Of the settings for the FSP, which are in every BSIS part

// What can follow the settings in a BSIS part, with the hashes of the range behind it, one for each algorithm
typedef struct INTEL_BOOT_POLICY_BSIS_RANGE_ {
    LE_UINT32 Reserved;
    LE_UINT32 Address;
    LE_UINT32 Size;
} INTEL_BOOT_POLICY_BSIS_RANGE;
#define INTEL_BOOT_POLICY_BSIS_MAX_HASHES 4 // SHA-384, SHA-1, SHA-256 and SM3

// An address or a size that isn't set
#define INTEL_BOOT_POLICY_NOT_SET 0xFFFFFFFF

// Restore previous packing rules
#pragma pack(pop)

struct IntelBootPolicyElement {
    UINT64 signature;
    UINT8 version;
    UINT8 headerSpecific; // Version 2 only, like the size stated
    UINT16 totalSize;
    UINT32 offset; // In the policy
    UINT32 size;
};

struct IntelBootPolicy {
    INTEL_BOOT_GUARD_MANIFEST_HEADER header; // Of version 1 only the signature and the version
    UINT8 revision;
    UINT8 bpSvn;
    UINT8 acmSvn;
    UINT16 nemDataSize;
    UINT32 headerSize;
    std::vector<IntelBootPolicyElement> elements; // The last one holds the key signature
    UINT32 signedSize;                            // Everything in front of the key signature or its element
    IntelKeySignature keySignature;
    UINT32 size;
};

// Reads the policy at the offset, or returns false if there is none. What is in the elements is left out
bool readIntelBootPolicy(const ByteReader & reader, const UINT64 offset, IntelBootPolicy & policy);

// The size of the policy at the offset, or 0 if there is none
UINT32 intelBootPolicySize(RawAreaSearch & search, const UINT32 offset);
// Adds the policy and its elements. They show the main fields only, the Security tab tells the rest of the
// policies the FIT leads to
USTATUS parseIntelBootPolicy(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

// A range of the PMDA element with its tag, which names the entry of the FIT that leads to the same range
struct IntelPmdaRange {
    UINT32 address;
    UINT32 size;
    UString tag;
};

// Adds the policy in the item's data to the Security tab, its key to the keys, and the ranges of a checked one to
// those that are verified later. Returns the lines of the FIT entry that leads to it, or an error without a
// message if there is none
USTATUS showIntelBootPolicy(ParserContext & context, const UByteArray & data, const BootGuardManifest & place,
                            BootGuardChain & chain, std::vector<IntelPmdaRange> & pmdaRanges, ItemInfo & info);

// Verifies the signature and the IBB hashes of the policy that the FIT of a second boot block leads to, and keeps
// its key. A top swap exchanges this block with the topmost one, and the policy has the addresses for after it.
// The policy's item says what came out. Returns false if there is no policy, or if it was verified before
bool verifySecondBootPolicy(ParserContext & context, const UModelIndex & item, const UINT32 offset,
                            const UINT32 blockSize, BootGuardChain & chain);

#endif // INTEL_BOOT_POLICY_H
