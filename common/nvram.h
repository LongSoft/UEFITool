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

// The volumes of NVRAM stores
extern const UByteArray NVRAM_MAIN_STORE_VOLUME_GUID;       // FFF12B8D-7696-4C8B-A985-2747075B4F50
extern const UByteArray NVRAM_ADDITIONAL_STORE_VOLUME_GUID; // 00504624-8A59-4EEB-BD0F-6B36E96128E0
// EDK's EFI_SYSTEM_NV_DATA_HOB_GUID, which some firmware writes as the file system GUID of its NVRAM volume
extern const UByteArray NVRAM_SYSTEM_NV_DATA_VOLUME_GUID; // D6E5092D-C7B2-4872-AF66-FDC0E6F95E78

// Zero GUID
extern const UByteArray ZERO_GUID;

// Restore previous packing rules
#pragma pack(pop)

#endif // NVRAM_H
