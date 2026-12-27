/* lenovo_tpm_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The firmware for the TPM chip in the flash of ThinkPads.
 */

#ifndef LENOVO_TPM_FIRMWARE_H
#define LENOVO_TPM_FIRMWARE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define LENOVO_TPM_FIRMWARE_SIGNATURE   0x444D5054UL // TPMD
#define LENOVO_TPM_FIRMWARE_REVISION    1
#define LENOVO_TPM_FIRMWARE_HEADER_SIZE 0x1000 // The rest of the page behind the fields is blank
#define LENOVO_TPM_VENDOR_LETTERS       3

typedef struct LENOVO_TPM_FIRMWARE_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Revision;                       // 1, seems to be the revision of this header
    LE_UINT32 DataSize;                       // Without the header
    char Vendor[LENOVO_TPM_VENDOR_LETTERS + 1]; // With a zero behind the letters
    LE_UINT16 VersionMinor;
    LE_UINT16 VersionMajor;
    LE_UINT32 VersionBuild; // Two more numbers, and how many bits the last one has depends on the vendor
} LENOVO_TPM_FIRMWARE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// How large the block at this offset is, or 0 when there is none
UINT32 lenovoTpmFirmwareSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseLenovoTpmFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent);

#endif // LENOVO_TPM_FIRMWARE_H
