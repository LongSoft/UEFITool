/* ami_boot_guard_settings.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The settings from which the build of AMI firmware makes the manifests of Intel Boot Guard.
 */

#ifndef AMI_BOOT_GUARD_SETTINGS_H
#define AMI_BOOT_GUARD_SETTINGS_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

#define AMI_BOOT_GUARD_SETTINGS_VALUE 0x4754425F // _BTG

#define AMI_BOOT_GUARD_SETTINGS_PRIMARY "_BTGPARV"
#define AMI_BOOT_GUARD_SETTINGS_BACKUP  "_BTGDUAL" // Those of the second boot block, for after a top swap
#define AMI_BOOT_GUARD_SIGNATURE_SIZE   8

// Make sure we use right packing rules
#pragma pack(push, 1)

// The part that is the same in the versions 1, 3 and 4. Those of 16 and above have other places for the fields
typedef struct AMI_BOOT_GUARD_SETTINGS_ {
    CHAR8 Signature[AMI_BOOT_GUARD_SIGNATURE_SIZE];
    UINT8 Version;
    UINT8 Unknown9[6];
    UINT8 PolicyVersion;
    LE_UINT32 Unknown10;
    UINT8 PbetValue;
    LE_UINT32 IbbFlags;
    LE_UINT32 MchBar;
    LE_UINT32 VtdBar;
    UINT8 Unknown21[16];
    LE_UINT32 BootBlockAddress;
    LE_UINT32 BootBlockSize;
    LE_UINT32 IbbAddress; // Of the first segment in the boot policy, or 0
    UINT8 Unknown3D[60];
    LE_UINT32 AcpiBase;
    LE_UINT32 PowerManagementBase;
    UINT8 Unknown81[127];
    LE_UINT32 FurtherAddress;
    LE_UINT32 FurtherSize;
} AMI_BOOT_GUARD_SETTINGS;

// The settings end with the path of the script that signs the manifests, or with a word that says there is none
#define AMI_BOOT_GUARD_SCRIPT_SIZE 300

// Behind the last settings
typedef struct AMI_BOOT_GUARD_END_ {
    CHAR8 Signature[AMI_BOOT_GUARD_SIGNATURE_SIZE];
    UINT8 Zeros[3];
} AMI_BOOT_GUARD_END;

// Restore previous packing rules
#pragma pack(pop)

// The size of the settings at the offset with the end mark behind them, or 0 if there are none of a known version
UINT32 amiBootGuardSettingsSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseAmiBootGuardSettings(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent);

#endif // AMI_BOOT_GUARD_SETTINGS_H
