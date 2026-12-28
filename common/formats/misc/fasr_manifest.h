/* fasr_manifest.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 FASR manifests, which say what a PC's firmware has to measure when it starts.
 */

#ifndef FASR_MANIFEST_H
#define FASR_MANIFEST_H

#include <vector>

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

class ItemInfo;
struct ParserContext;
struct RawAreaSearch;

namespace FasrMessages {
enum FasrMessage {
    ManifestTooBig = MessageFormats::Fasr + 1,
    EventTooBig = MessageFormats::Fasr + 2,
    EventHashesUnknown = MessageFormats::Fasr + 3,
    PcrValueTooBig = MessageFormats::Fasr + 5,
    PcrHashesUnknown = MessageFormats::Fasr + 6,
    PcrValueDiffers = MessageFormats::Fasr + 7,
    MeasuredVolumeMissing = MessageFormats::Fasr + 8,
    SignatureInvalid = MessageFormats::Fasr + 9,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define FASR_MANIFEST_SIGNATURE 0x5F5452435253465FULL // "_FSRCRT_"

// The offsets count from the start of the manifest. At SignatureOffset is the size of the signature as a UINT32,
// and then the signature
typedef struct FASR_MANIFEST_HEADER_ {
    LE_UINT64 Signature;
    LE_UINT32 Version;
    EFI_TIME BuildTime;
    LE_UINT32 SignatureOffset;
    LE_UINT32 PcrCount;
    LE_UINT32 PcrOffset;
    LE_UINT32 EventCount;
    LE_UINT32 EventOffset;
} FASR_MANIFEST_HEADER;

// The value a PCR has behind all events. Only one hash, of SHA-256, is known to be used, here and in the events
typedef struct FASR_PCR_VALUE_ {
    LE_UINT32 PcrIndex;
    LE_UINT32 HashCount;
    LE_UINT16 HashAlgorithm;
    UINT8 Hash[32];
} FASR_PCR_VALUE;
#define FASR_MAX_PCR_VALUES 24 // As many PCRs as a TPM has

// Behind it are the hash, the size of the event's data as a UINT32, and the data
typedef struct FASR_EVENT_HEADER_ {
    LE_UINT32 PcrIndex;
    LE_UINT32 EventType; // One of TCG_EV_*
    LE_UINT32 HashCount;
    LE_UINT16 HashAlgorithm;
} FASR_EVENT_HEADER;
#define FASR_MAX_EVENTS 1024 // Real manifests have about ten

#define TCG_EV_NO_ACTION                  0x00000003
#define TCG_EV_SEPARATOR                  0x00000004
#define TCG_EV_S_CRTM_CONTENTS            0x00000007
#define TCG_EV_S_CRTM_VERSION             0x00000008
#define TCG_EV_EFI_PLATFORM_FIRMWARE_BLOB 0x80000008

// Restore previous packing rules
#pragma pack(pop)

struct FasrEvent {
    UINT32 pcr;
    UINT32 type;
    UByteArray hash;
    UByteArray data;
};

struct FasrPcrValue {
    UINT32 pcr;
    UByteArray value;
};

// Why a list of a manifest ends before all of its records are read
enum FasrListEnd {
    FASR_LIST_COMPLETE,
    FASR_LIST_TOO_BIG,
    FASR_LIST_HASHES_UNKNOWN,
};

struct FasrManifest {
    FASR_MANIFEST_HEADER header;
    std::vector<FasrEvent> events;
    FasrListEnd eventsEnd;
    std::vector<FasrPcrValue> pcrValues;
    FasrListEnd pcrValuesEnd;
    UINT32 signatureSize;
    UINT32 size;
};

// Reads the manifest at the offset, or returns false if there is none or it doesn't fit in the data
bool readFasrManifest(const UByteArray & data, const UINT32 offset, FasrManifest & manifest);

// The size of the manifest at the offset, or 0 if there is none or it doesn't fit in the data
UINT32 fasrManifestSize(RawAreaSearch & search, const UINT32 offset);

// Adds the item of the manifest, compares its PCR values with those that its events give, and adds both to the
// Security tab
USTATUS parseFasrManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent);

// Finds the volumes that the events of each manifest measure, once the image is parsed
void verifyFasrManifests(ParserContext & context);

// Returns the lines of the FIT entry that leads to the manifests, the first of which is the item or in its data,
// or an error without a message if there are none
USTATUS showFasrManifests(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & item, ItemInfo & info);

#endif // FASR_MANIFEST_H
