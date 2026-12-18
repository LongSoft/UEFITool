/* uefi_capsule.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Capsules of UEFI, Toshiba and AMI's Aptio, which carry a firmware image.
 */

#ifndef UEFI_CAPSULE_H
#define UEFI_CAPSULE_H

#include <vector>

#include "../../basetypes.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

#pragma pack(push, 1)

// Capsule header
typedef struct EFI_CAPSULE_HEADER_ {
    EFI_GUID CapsuleGuid;
    LE_UINT32 HeaderSize;
    LE_UINT32 Flags;
    LE_UINT32 CapsuleImageSize;
} EFI_CAPSULE_HEADER;

// Capsule flags
#define EFI_CAPSULE_HEADER_FLAG_SETUP                 0x00000001
#define EFI_CAPSULE_HEADER_FLAG_PERSIST_ACROSS_RESET  0x00010000
#define EFI_CAPSULE_HEADER_FLAG_POPULATE_SYSTEM_TABLE 0x00020000
#define EFI_CAPSULE_HEADER_FLAG_INITIATE_RESET        0x00040000
// The upper 16 bits are the UEFI specification's, and it defines none above these three
#define EFI_CAPSULE_HEADER_FLAG_RESERVED 0xFFF80000

// Standard FMP capsule GUID
extern const UByteArray EFI_FMP_CAPSULE_GUID; // 6DCBD5ED-E82D-4C44-BDA1-7194199AD92A

// Standard EFI capsule GUID
extern const UByteArray EFI_CAPSULE_GUID; // 3B6686BD-0D76-4030-B70E-B5519E2FC5A0

// Intel capsule GUID
extern const UByteArray INTEL_CAPSULE_GUID; // 539182B9-ABB5-4391-B69A-E3A943F72FCC

// Lenovo capsule GUID
extern const UByteArray LENOVO_CAPSULE_GUID; // E20BAFD3-9914-4F4F-9537-3129E090EB3C

// Another Lenovo capsule GUID
extern const UByteArray LENOVO2_CAPSULE_GUID; // 25B5FE76-8243-4A5C-A9BD-7EE3246198B5

// Toshiba EFI Capsule header
typedef struct TOSHIBA_CAPSULE_HEADER_ {
    EFI_GUID CapsuleGuid;
    LE_UINT32 HeaderSize;
    LE_UINT32 FullSize;
    LE_UINT32 Flags;
} TOSHIBA_CAPSULE_HEADER;

// Toshiba capsule GUID
extern const UByteArray TOSHIBA_CAPSULE_GUID; // 3BE07062-1D51-45D2-832B-F093257ED461

#pragma pack(pop)

struct ParserContext;

// The names of the flags that capsules of every GUID share. The GUID says what the lower 16 bits mean
std::vector<ItemInfo::BitName> uefiCapsuleFlagNames();

namespace CapsuleMessages {
enum CapsuleMessage {
    UefiHeaderSizeInvalid = MessageFormats::Capsule + 1,
    UefiImageSizeInvalid = MessageFormats::Capsule + 2,
    ToshibaHeaderSizeInvalid = MessageFormats::Capsule + 3,
    ToshibaFullSizeInvalid = MessageFormats::Capsule + 4,
    AmiTooSmall = MessageFormats::Capsule + 5,
    AmiImageOffsetInvalid = MessageFormats::Capsule + 6,
    AmiImageSizeInvalid = MessageFormats::Capsule + 7,
    AptioSigned = MessageFormats::Capsule + 8,
    AptioSigningKeyLeaked = MessageFormats::Capsule + 9,
    AptioRootKeyLeaked = MessageFormats::Capsule + 10,
    FmpKindUnsupported = MessageFormats::Capsule + 11,
    FmpPayloadInvalid = MessageFormats::Capsule + 12,
    FmpSignatureInvalid = MessageFormats::Capsule + 13,
    AptioSignatureInvalid = MessageFormats::Capsule + 14,
    AptioRootSignatureInvalid = MessageFormats::Capsule + 15,
    AptioSignatureNotVerified = MessageFormats::Capsule + 16,
};
}

// Adds the capsule the data starts with and parses the image in it. U_ITEM_NOT_FOUND when it starts with none
USTATUS parseCapsule(ParserContext & context, const UByteArray & capsule, const UINT32 localOffset,
                     const UModelIndex & parent, UModelIndex & index);

#endif // UEFI_CAPSULE_H
