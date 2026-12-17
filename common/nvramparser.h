/* nvramparser.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.

This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php.

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef NVRAMPARSER_H
#define NVRAMPARSER_H

#include "basetypes.h"
#include "formats/ami/ami_nvar.h"
#include "parsercontext.h"
#include "ubytearray.h"

// NVRAM is kept in flash, which erases to FFh whatever erase polarity the header of its volume states
#define NVRAM_ERASED_BYTE 0xFF

// The volumes of NVRAM stores
extern const UByteArray NVRAM_MAIN_STORE_VOLUME_GUID;       // FFF12B8D-7696-4C8B-A985-2747075B4F50
extern const UByteArray NVRAM_ADDITIONAL_STORE_VOLUME_GUID; // 00504624-8A59-4EEB-BD0F-6B36E96128E0
// EDK's EFI_SYSTEM_NV_DATA_HOB_GUID, which some firmware writes as the file system GUID of its NVRAM volume
extern const UByteArray NVRAM_SYSTEM_NV_DATA_VOLUME_GUID; // D6E5092D-C7B2-4872-AF66-FDC0E6F95E78

// Parses the body of an item as the stores of an NVRAM volume, or of a store that holds others
USTATUS parseNvramStores(ParserContext & context, const UModelIndex & index);
// Parses the body of an item as an NVAR store, or only partSize bytes of it from partOffset on
USTATUS parseNvarStore(ParserContext & context, const UModelIndex & index, const UINT32 partOffset = 0,
                       const UINT32 partSize = NVAR_WHOLE_BODY);
#endif // NVRAMPARSER_H
