/* intel_acm.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Intel's authenticated code modules (ACM).
 */

#ifndef INTEL_ACM_H
#define INTEL_ACM_H

#include <string>
#include <vector>

#include "../../basetypes.h"
#include "../../crypto/xmss.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

class ByteReader;
class ItemInfo;
struct ParserContext;
struct RawAreaSearch;

namespace AcmMessages {
enum AcmMessage {
    HeaderVersionUnknown = MessageFormats::Acm + 1,
    SubtypeUnknown = MessageFormats::Acm + 2,
    InformationTableUnreadable = MessageFormats::Acm + 3,
    TooSmallForXmss = MessageFormats::Acm + 4,
    Unreadable = MessageFormats::Acm + 5,
    SignatureInvalid = MessageFormats::Acm + 6,
    XmssSignatureInvalid = MessageFormats::Acm + 7,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INTEL_ACM_MODULE_TYPE        0x0002
#define INTEL_ACM_SUBTYPE_TXT        0x0000
#define INTEL_ACM_SUBTYPE_STARTUP    0x0001
#define INTEL_ACM_SUBTYPE_BOOT_GUARD 0x0003
#define INTEL_ACM_VENDOR             0x8086
#define INTEL_ACM_HEADER_VERSION_0_0 0x00000000
#define INTEL_ACM_HEADER_VERSION_3_0 0x00030000
#define INTEL_ACM_HEADER_VERSION_4_0 0x00040000
#define INTEL_ACM_HEADER_VERSION_5_4 0x00050004

#define INTEL_ACM_MAX_KEY_SIZE 0x400

// Version 0.0 states the exponent of its key, the ones after it all have this one
#define INTEL_ACM_HARDCODED_RSA_EXPONENT 0x10001
#define INTEL_ACM_OLD_RSA_EXPONENT       0x11
// The offset of the module's size, in dwords, in its header
#define INTEL_ACM_MODULE_SIZE_OFFSET 0x18

// The start of an ACM header, which the signatures cover together with all behind the scratch space. The RSA key
// and the signature follow it, each of KeySize, with the exponent between them in version 0.0, then the XMSS key
// and signature in versions 4.0 and 5.4. All sizes count dwords
typedef struct INTEL_ACM_HEADER_ {
    LE_UINT16 ModuleType;
    LE_UINT16 ModuleSubtype;
    LE_UINT32 HeaderSize;
    LE_UINT32 HeaderVersion;
    LE_UINT16 ChipsetId;
    LE_UINT16 Flags;
    LE_UINT32 ModuleVendor;
    UINT8 DateDay;      // BCD
    UINT8 DateMonth;    // BCD
    LE_UINT16 DateYear; // BCD
    LE_UINT32 ModuleSize;
    LE_UINT16 AcmSvn;
    LE_UINT16 SeSvn;
    LE_UINT32 CodeControlFlags;
    LE_UINT32 ErrorEntryPoint;
    LE_UINT32 GdtMax;
    LE_UINT32 GdtBase;
    LE_UINT32 SegmentSel;
    LE_UINT32 EntryPoint;
    UINT8 Reserved[64];
    LE_UINT32 KeySize;
    LE_UINT32 ScratchSpaceSize;
} INTEL_ACM_HEADER;

// The key and the signature of XMSS-SHA2_16_256, which also follow the RSA signature of some CSE manifests. Each
// field is a little-endian number: the chains of the one-time signature and the path, each as one, so that the
// path starts with its top node
#define INTEL_ACM_XMSS_CHAINS 67 // Hash chains of a one-time signature
#define INTEL_ACM_XMSS_LEVELS 16 // Levels of the tree of one-time keys
typedef struct INTEL_ACM_XMSS_ {
    UINT8 Root[32];
    UINT8 Seed[32];
    LE_UINT32 SignatureIndex;
    UINT8 Randomizer[32];
    UINT8 WotsSignature[INTEL_ACM_XMSS_CHAINS][32];
    UINT8 AuthenticationPath[INTEL_ACM_XMSS_LEVELS][32];
} INTEL_ACM_XMSS;

// The information table can be what the module starts with behind its scratch space. The offsets of its lists
// count from the start of the module
#define INTEL_ACM_INFO_VERSION_PROCESSORS 4 // The first version with a list of processors
#define INTEL_ACM_INFO_VERSION_TPM        5 // The first version with a list of TPM algorithms

extern const UByteArray INTEL_ACM_INFO_UUID; // 7FC03AAA-46A7-18DB-2EAC-698F8D417F5A

typedef struct INTEL_ACM_INFO_TABLE_ {
    UINT8 Uuid[16];
    UINT8 ChipsetAcmType;
    UINT8 Version;
    LE_UINT16 Length;
    LE_UINT32 ChipsetListOffset;
    LE_UINT32 OsSinitDataVersion;
    LE_UINT32 MinMleHeaderVersion;
    LE_UINT32 Capabilities;
    UINT8 AcmVersion;
    UINT8 AcmRevision[3];
    LE_UINT32 ProcessorListOffset;
    LE_UINT32 TpmListOffset;
} INTEL_ACM_INFO_TABLE;

// The lists of chipsets and of processors start with their number of entries, as a UINT32
typedef struct INTEL_ACM_CHIPSET_ {
    LE_UINT32 Flags;
    LE_UINT16 VendorId;
    LE_UINT16 DeviceId;
    LE_UINT16 RevisionId;
    UINT8 Reserved[6];
} INTEL_ACM_CHIPSET;

typedef struct INTEL_ACM_PROCESSOR_ {
    LE_UINT32 Fms;
    LE_UINT32 FmsMask;
    LE_UINT64 PlatformId;
    LE_UINT64 PlatformMask;
} INTEL_ACM_PROCESSOR;

// The TPM algorithms follow it, as a UINT16 each
typedef struct INTEL_ACM_TPM_LIST_ {
    LE_UINT32 Capabilities;
    LE_UINT16 Count;
} INTEL_ACM_TPM_LIST;

// Restore previous packing rules
#pragma pack(pop)

#define MAX_VERIFIED_ACMS 32 // Real images hold up to 8 modules, and the FIT can lead to each once more

struct IntelAcm {
    INTEL_ACM_HEADER header;
    UINT32 headerSize; // With the keys and signatures
    UINT32 codeOffset; // Behind the scratch space
    UINT32 size;
    UINT32 exponent;
    std::string key; // Little-endian, like the signature
    std::string signature;
    bool hasXmss;
    INTEL_ACM_XMSS xmss;
    bool hasInfo;
    INTEL_ACM_INFO_TABLE info;
};

// Reads the module at the offset, or returns false if there is none. Its version and subtype can be unknown ones
bool readIntelAcm(const ByteReader & reader, const UINT64 offset, IntelAcm & acm);

// Verifies an XMSS key and signature as Intel stores them, of the message given
xmss_signature_check verifyIntelXmss(const INTEL_ACM_XMSS & xmss, const UByteArray & message);

// The size of the module at the offset, or 0 if there is none
UINT32 intelAcmSize(RawAreaSearch & search, const UINT32 offset);
// The item shows the main fields only, the Security tab tells the rest of the module the FIT leads to
USTATUS parseIntelAcm(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent);

// Adds the module at the offset of the item's data to the Security tab, and its key to the keys. Returns the lines
// of the FIT entry that leads to it and the size of the module, or an error without a message if there is none
USTATUS showIntelAcm(ParserContext & context, const UByteArray & data, const UINT32 offset,
                     const UModelIndex & item, ItemInfo & info, UINT32 & size);

#endif // INTEL_ACM_H
