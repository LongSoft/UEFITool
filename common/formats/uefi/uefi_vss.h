/* uefi_vss.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Stores of UEFI variables (VSS and VSS2).
 */

#ifndef UEFI_VSS_H
#define UEFI_VSS_H

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace VssMessages {
enum VssMessage {
    SizeInvalid = MessageFormats::Vss + 1,
    Unreadable = MessageFormats::Vss + 2,
    EntryCutShort = MessageFormats::Vss + 5,
    DataChecksumInvalid = MessageFormats::Vss + 6,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define NVRAM_VSS_STORE_SIGNATURE       0x53535624 // $VSS
#define NVRAM_APPLE_SVS_STORE_SIGNATURE 0x53565324 // $SVS
#define NVRAM_APPLE_NSS_STORE_SIGNATURE 0x53534E24 // $NSS

// Variable store header flags
#define NVRAM_VSS_VARIABLE_STORE_FORMATTED 0x5a
#define NVRAM_VSS_VARIABLE_STORE_HEALTHY   0xfe

// Variable store header
typedef struct VSS_VARIABLE_STORE_HEADER_ {
    LE_UINT32 Signature; // Signature
    LE_UINT32 Size;      // Size of variable store, including store header, or FFFFFFFFh when it was never written
    UINT8 Format;        // Store format state
    UINT8 State;         // Store health state
    LE_UINT16 Reserved;  // Used in Apple $SVS varstores
    LE_UINT32 Reserved1; // Reserved
} VSS_VARIABLE_STORE_HEADER;

// Variable start marker, the bytes AA 55 in the image
#define NVRAM_VSS_VARIABLE_START_ID 0x55AA

// Normal variable header
typedef struct VSS_VARIABLE_HEADER_ {
    LE_UINT16 StartId; // Variable start marker AA55
    UINT8 State;       // Variable state
    UINT8 Reserved;
    LE_UINT32 Attributes; // Variable attributes
    LE_UINT32 NameSize;   // Size of variable name, stored as null-terminated UCS2 string
    LE_UINT32 DataSize;   // Size of variable data without header and name
    EFI_GUID VendorGuid;  // Variable vendor GUID
} VSS_VARIABLE_HEADER;

// Intel variable header
typedef struct VSS_INTEL_VARIABLE_HEADER_ {
    LE_UINT16 StartId; // Variable start marker AA55
    UINT8 State;       // Variable state
    UINT8 Reserved;
    LE_UINT32 Attributes; // Variable attributes
    LE_UINT32 TotalSize;  // Size of variable including header
    EFI_GUID VendorGuid;  // Variable vendor GUID
} VSS_INTEL_VARIABLE_HEADER;

// Apple variation of normal variable header, with one new field
typedef struct VSS_APPLE_VARIABLE_HEADER_ {
    LE_UINT16 StartId; // Variable start marker AA55
    UINT8 State;       // Variable state
    UINT8 Reserved;
    LE_UINT32 Attributes; // Variable attributes
    LE_UINT32 NameSize;   // Size of variable name, stored as null-terminated UCS2 string
    LE_UINT32 DataSize;   // Size of variable data without header and name
    EFI_GUID VendorGuid;  // Variable vendor GUID
    LE_UINT32 DataCrc32;  // CRC32 of the data
} VSS_APPLE_VARIABLE_HEADER;

// Authenticated variable header, used for SecureBoot vars
typedef struct VSS_AUTH_VARIABLE_HEADER_ {
    LE_UINT16 StartId; // Variable start marker AA55
    UINT8 State;       // Variable state
    UINT8 Reserved;
    LE_UINT32 Attributes;       // Variable attributes
    LE_UINT64 MonotonicCounter; // Monotonic counter against replay attack
    EFI_TIME Timestamp;         // Time stamp against replay attack
    LE_UINT32 PubKeyIndex;      // Index in PubKey database
    LE_UINT32 NameSize;         // Size of variable name, stored as null-terminated UCS2 string
    LE_UINT32 DataSize;         // Size of variable data without header and name
    EFI_GUID VendorGuid;        // Variable vendor GUID
} VSS_AUTH_VARIABLE_HEADER;

// VSS variable states
#define NVRAM_VSS_VARIABLE_IN_DELETED_TRANSITION 0xfe // Variable is in obsolete transition
#define NVRAM_VSS_VARIABLE_DELETED               0xfd // Variable is obsolete
#define NVRAM_VSS_VARIABLE_HEADER_VALID          0x7f // Variable has valid header
#define NVRAM_VSS_VARIABLE_ADDED                 0x3f // Variable has been completely added
#define NVRAM_VSS_INTEL_VARIABLE_VALID           0xfc // Intel special variable valid
#define NVRAM_VSS_INTEL_VARIABLE_INVALID         0xf8 // Intel special variable invalid

// VSS variable attributes
#define NVRAM_VSS_VARIABLE_NON_VOLATILE                          0x00000001
#define NVRAM_VSS_VARIABLE_BOOTSERVICE_ACCESS                    0x00000002
#define NVRAM_VSS_VARIABLE_RUNTIME_ACCESS                        0x00000004
#define NVRAM_VSS_VARIABLE_HARDWARE_ERROR_RECORD                 0x00000008
#define NVRAM_VSS_VARIABLE_AUTHENTICATED_WRITE_ACCESS            0x00000010
#define NVRAM_VSS_VARIABLE_TIME_BASED_AUTHENTICATED_WRITE_ACCESS 0x00000020
#define NVRAM_VSS_VARIABLE_APPEND_WRITE                          0x00000040
#define NVRAM_VSS_VARIABLE_APPLE_DATA_CHECKSUM                   0x80000000

// The GUIDs in place of a signature that mark a VSS2 store, and their first four bytes
extern const UByteArray NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID; // AAF32C78-947B-439A-A180-2E144EC37792
extern const UByteArray NVRAM_VSS2_STORE_GUID;                 // DDCF3617-3275-4164-98B6-FE85707FFE7D
extern const UByteArray NVRAM_FDC_STORE_GUID;                  // DDCF3616-3275-4164-98B6-FE85707FFE7D
#define NVRAM_VSS2_AUTH_STORE_VALUE 0xAAF32C78UL
#define NVRAM_VSS2_STORE_VALUE      0xDDCF3617UL
#define NVRAM_FDC_STORE_VALUE       0xDDCF3616UL

// Variable store header
typedef struct VSS2_VARIABLE_STORE_HEADER_ {
    EFI_GUID Signature; // VSS2 Store Guid
    LE_UINT32 Size;     // Size of variable store, including store header
    UINT8 Format;       // Store format state
    UINT8 State;        // Store health state
    LE_UINT16 Reserved;
    LE_UINT32 Reserved1;
} VSS2_VARIABLE_STORE_HEADER;

// Reads the header of a formatted VSS2 store
bool readVss2StoreHeader(const ByteReader & reader, const UINT64 offset, VSS2_VARIABLE_STORE_HEADER & header);

// VSS and VSS2 stores with default settings can end in this block behind the last variable. The upper half of the
// header's Reserved1 is its size then, and Reserved tells apart the sets of defaults for one SKU. VSS2 entries
// have no alignment in such stores, elsewhere they are 4-byte aligned
#define NVRAM_VSS_TRAILER_SIGNATURE 0x53564524 // $EVS

typedef struct VSS_STORE_TRAILER_ {
    LE_UINT32 Signature;
    LE_UINT16 Size;
    LE_UINT64 SkuId; // Of the board the settings are for
} VSS_STORE_TRAILER;

// Restore previous packing rules
#pragma pack(pop)

extern ItemInfo vssAttributesInfo(const UINT32 attributes, const UINT32 digits = 8);

// The size of the store at the offset, or 0 if there is none. In an NVRAM volume a damaged store has a message,
// and everywhere else it is none
UINT32 vssStoreSizeInVolume(RawAreaSearch & search, const UINT32 offset);
UINT32 vssStoreSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseVssStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent);

#endif // UEFI_VSS_H
