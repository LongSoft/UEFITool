/* insyde_software_list.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Insyde's list of the software parts in the firmware, with a uSWID list in it.
 */

#ifndef INSYDE_SOFTWARE_LIST_H
#define INSYDE_SOFTWARE_LIST_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define INSYDE_SOFTWARE_LIST_SIGNATURE  0x5F4F3248UL // H2O_
#define INSYDE_SOFTWARE_LIST_SIGNATURE2 0x4D4F4253UL // SBOM
#define INSYDE_SOFTWARE_LIST_VERSION    1

// Behind it stand the vendor, the product and the version, each a size byte and a text with a zero at its end
typedef struct INSYDE_SOFTWARE_LIST_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Signature2;
    LE_UINT16 HeaderSize; // With the texts and the uSWID header
    LE_UINT16 Version;
    EFI_GUID Guid;
} INSYDE_SOFTWARE_LIST_HEADER;

// uSWID is an open format for lists of software. Its data are CBOR records
#define USWID_SIGNATURE        "\x53\x42\x4F\x4D\xD6\xBA\x2E\xAC\xA3\xE6\x7A\x52\xAA\xEE\x3B\xAF"
#define USWID_SIGNATURE_SIZE   16
#define USWID_VERSION          3
#define USWID_FLAG_COMPRESSED  0x01
#define USWID_COMPRESSION_LZMA 2

typedef struct USWID_HEADER_ {
    char Signature[USWID_SIGNATURE_SIZE];
    UINT8 Version;
    LE_UINT16 HeaderSize;
    LE_UINT32 DataSize;
    UINT8 Flags;
    UINT8 Compression;
} USWID_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The size of the list at the offset, or 0 if there is none
UINT32 insydeSoftwareListSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseInsydeSoftwareList(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent);

#endif // INSYDE_SOFTWARE_LIST_H
