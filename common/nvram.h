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

extern UString efiTimeToUString(const EFI_TIME & time);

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
