/* nvram.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.

This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php.

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef NVRAM_H
#define NVRAM_H

#include "basetypes.h"
#include "ffs.h"
#include "iteminfo.h"
#include "ubytearray.h"
#include "ustring.h"

// NVRAM is kept in flash, which erases to FFh whatever erase polarity the header of its volume states
#define NVRAM_ERASED_BYTE 0xFF

// Make sure we use right packing rules
#pragma pack(push, 1)

//
// NVAR store and entry
//
extern const UByteArray NVRAM_NVAR_STORE_FILE_GUID;                 // CEF5B9A3-476D-497F-9FDC-E98143E0422C
extern const UByteArray NVRAM_NVAR_EXTERNAL_DEFAULTS_FILE_GUID;     // 9221315B-30BB-46B5-813E-1B1BF4712BD3
extern const UByteArray NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID; // 77D3DC50-D42B-4916-AC80-8F469035D150
extern const UByteArray NVRAM_NVAR_BB_DEFAULTS_FILE_GUID;           // AF516361-B4C5-436E-A7E3-A149A31B1461
extern const UByteArray FFS_PHOENIX_RAW_SECTION_EVSA_GUID;          // DAB78572-E8D1-4C3F-9A1E-F27E9CAF686D

// The attributes with their names
extern ItemInfo nvarAttributesInfo(const UINT8 attributes);
extern ItemInfo nvarExtendedAttributesInfo(const UINT8 attributes);
extern UString efiTimeToUString(const EFI_TIME & time);

typedef struct NVAR_ENTRY_HEADER_ {
    UINT32 Signature;      // NVAR
    UINT16 Size;           // Size of the entry including header
    UINT32 Next : 24;      // Offset to the next entry in a list, or empty if the latest in the list
    UINT32 Attributes : 8; // Attributes
} NVAR_ENTRY_HEADER;

// NVAR signature
#define NVRAM_NVAR_ENTRY_SIGNATURE 0x5241564E

// Attributes
#define NVRAM_NVAR_ENTRY_RUNTIME         0x01
#define NVRAM_NVAR_ENTRY_ASCII_NAME      0x02
#define NVRAM_NVAR_ENTRY_GUID            0x04
#define NVRAM_NVAR_ENTRY_DATA_ONLY       0x08
#define NVRAM_NVAR_ENTRY_EXT_HEADER      0x10
#define NVRAM_NVAR_ENTRY_HW_ERROR_RECORD 0x20
#define NVRAM_NVAR_ENTRY_AUTH_WRITE      0x40
#define NVRAM_NVAR_ENTRY_VALID           0x80
#define NVRAM_NVAR_ENTRY_ERASED          0xFF // All bits of an erased entry are set

// Extended attributes
#define NVRAM_NVAR_ENTRY_EXT_CHECKSUM     0x01
#define NVRAM_NVAR_ENTRY_EXT_AUTH_WRITE   0x10
#define NVRAM_NVAR_ENTRY_EXT_TIME_BASED   0x20

//
// TianoCore VSS store and variables
//
extern const UByteArray NVRAM_MAIN_STORE_VOLUME_GUID;       // FFF12B8D-7696-4C8B-A985-2747075B4F50
extern const UByteArray NVRAM_ADDITIONAL_STORE_VOLUME_GUID; // 00504624-8A59-4EEB-BD0F-6B36E96128E0
// EDK's EFI_SYSTEM_NV_DATA_HOB_GUID, which some firmware writes as the file system GUID of its NVRAM volume
extern const UByteArray NVRAM_SYSTEM_NV_DATA_VOLUME_GUID; // D6E5092D-C7B2-4872-AF66-FDC0E6F95E78

#define NVRAM_VSS_STORE_SIGNATURE       0x53535624 // $VSS
#define NVRAM_APPLE_SVS_STORE_SIGNATURE 0x53565324 // $SVS
#define NVRAM_APPLE_NSS_STORE_SIGNATURE 0x53534E24 // $NSS

// Variable store header flags
#define NVRAM_VSS_VARIABLE_STORE_FORMATTED 0x5a
#define NVRAM_VSS_VARIABLE_STORE_HEALTHY   0xfe

// Variable store status
#define NVRAM_VSS_VARIABLE_STORE_STATUS_RAW     0
#define NVRAM_VSS_VARIABLE_STORE_STATUS_VALID   1
#define NVRAM_VSS_VARIABLE_STORE_STATUS_INVALID 2
#define NVRAM_VSS_VARIABLE_STORE_STATUS_UNKNOWN 3

// Variable store header
typedef struct VSS_VARIABLE_STORE_HEADER_ {
    UINT32 Signature; // Signature
    UINT32 Size;      // Size of variable store, including store header
    UINT8 Format;     // Store format state
    UINT8 State;      // Store health state
    UINT16 Reserved;  // Used in Apple $SVS varstores
    UINT32 Reserved1; // Reserved
} VSS_VARIABLE_STORE_HEADER;

// Variable start marker, the bytes AA 55 in the image
#define NVRAM_VSS_VARIABLE_START_ID 0x55AA

// Normal variable header
typedef struct VSS_VARIABLE_HEADER_ {
    UINT16 StartId; // Variable start marker AA55
    UINT8 State;    // Variable state
    UINT8 Reserved;
    UINT32 Attributes;   // Variable attributes
    UINT32 NameSize;     // Size of variable name, stored as null-terminated UCS2 string
    UINT32 DataSize;     // Size of variable data without header and name
    EFI_GUID VendorGuid; // Variable vendor GUID
} VSS_VARIABLE_HEADER;

// Intel variable header
typedef struct VSS_INTEL_VARIABLE_HEADER_ {
    UINT16 StartId; // Variable start marker AA55
    UINT8 State;    // Variable state
    UINT8 Reserved;
    UINT32 Attributes;   // Variable attributes
    UINT32 TotalSize;    // Size of variable including header
    EFI_GUID VendorGuid; // Variable vendor GUID
} VSS_INTEL_VARIABLE_HEADER;

// Apple variation of normal variable header, with one new field
typedef struct VSS_APPLE_VARIABLE_HEADER_ {
    UINT16 StartId; // Variable start marker AA55
    UINT8 State;    // Variable state
    UINT8 Reserved;
    UINT32 Attributes;   // Variable attributes
    UINT32 NameSize;     // Size of variable name, stored as null-terminated UCS2 string
    UINT32 DataSize;     // Size of variable data without header and name
    EFI_GUID VendorGuid; // Variable vendor GUID
    UINT32 DataCrc32;    // CRC32 of the data
} VSS_APPLE_VARIABLE_HEADER;

// Authenticated variable header, used for SecureBoot vars
typedef struct VSS_AUTH_VARIABLE_HEADER_ {
    UINT16 StartId; // Variable start marker AA55
    UINT8 State;    // Variable state
    UINT8 Reserved;
    UINT32 Attributes;       // Variable attributes
    UINT64 MonotonicCounter; // Monotonic counter against replay attack
    EFI_TIME Timestamp;      // Time stamp against replay attack
    UINT32 PubKeyIndex;      // Index in PubKey database
    UINT32 NameSize;         // Size of variable name, stored as null-terminated UCS2 string
    UINT32 DataSize;         // Size of variable data without header and name
    EFI_GUID VendorGuid;     // Variable vendor GUID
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

extern ItemInfo vssAttributesInfo(const UINT32 attributes);

//
// VSS2 variables
//
extern const UByteArray NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID; // AAF32C78-947B-439A-A180-2E144EC37792
extern const UByteArray NVRAM_VSS2_STORE_GUID;                 // DDCF3617-3275-4164-98B6-FE85707FFE7D
extern const UByteArray NVRAM_FDC_STORE_GUID;                  // DDCF3616-3275-4164-98B6-FE85707FFE7D
// The first four bytes of the GUIDs that stores outside NVRAM volumes have
#define NVRAM_VSS2_AUTH_STORE_VALUE 0xAAF32C78UL
#define NVRAM_FDC_STORE_VALUE       0xDDCF3616UL

// Variable store header
typedef struct VSS2_VARIABLE_STORE_HEADER_ {
    EFI_GUID Signature; // VSS2 Store Guid
    UINT32 Size;        // Size of variable store, including store header
    UINT8 Format;       // Store format state
    UINT8 State;        // Store health state
    UINT16 Reserved;
    UINT32 Reserved1;
} VSS2_VARIABLE_STORE_HEADER;

// VSS and VSS2 stores with default settings can end in this block behind the last variable. The upper half of the
// header's Reserved1 is its size then, and Reserved tells apart the sets of defaults for one SKU. VSS2 entries
// have no alignment in such stores, elsewhere they are 4-byte aligned
#define NVRAM_VSS_TRAILER_SIGNATURE 0x53564524 // $EVS

typedef struct VSS_STORE_TRAILER_ {
    UINT32 Signature;
    UINT16 Size;
    UINT64 SkuId; // Of the board the settings are for
} VSS_STORE_TRAILER;

//
// Insyde Factory Data Copy store
//
#define INSYDE_FDC_STORE_SIGNATURE 0x4344465F

typedef struct INSYDE_FDC_STORE_HEADER_ {
    UINT32 Signature; //_FDC signature
    UINT32 Size;      // Size of the whole region
    EFI_FIRMWARE_VOLUME_HEADER VolumeHeader;
    EFI_FV_BLOCK_MAP_ENTRY FvBlockMap[2];
} INSYDE_FDC_STORE_HEADER;

//
// FTW block
//
// The bits of State: 0 makes the block valid, or marks it as invalid before it is replaced. The rest is reserved
#define EFI_FAULT_TOLERANT_WORKING_BLOCK_VALID   0x1
#define EFI_FAULT_TOLERANT_WORKING_BLOCK_INVALID 0x2
extern const UByteArray EDKII_WORKING_BLOCK_SIGNATURE_GUID; // 9E58292B-7C68-497D-0ACE-6500FD9F1B95
extern const UByteArray VSS2_WORKING_BLOCK_SIGNATURE_GUID;  // 9E58292B-7C68-497D-A0CE-6500FD9F1B95

typedef struct EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32_ {
    EFI_GUID Signature;
    UINT32 Crc; // Crc32 of the header with all bits of Crc and the two bits of State set
    UINT8 State;
    UINT8 Reserved[3];
    UINT32 WriteQueueSize; // Size of the FTW block without the header
    //UINT8   WriteQueue[WriteQueueSize];
} EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32;

typedef struct EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64_ {
    EFI_GUID Signature;
    UINT32 Crc; // Crc32 of the header with all bits of Crc and the two bits of State set
    UINT8 State;
    UINT8 Reserved[3];
    UINT64 WriteQueueSize; // Size of the FTW block without the header
    //UINT8   WriteQueue[WriteQueueSize];
} EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64;

// Zero GUID
extern const UByteArray ZERO_GUID;

// Restore previous packing rules
#pragma pack(pop)

#endif // NVRAM_H
