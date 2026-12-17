/* uefi_image_descriptor.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The descriptor of a firmware image, which updates are matched against.
 */

#ifndef UEFI_IMAGE_DESCRIPTOR_H
#define UEFI_IMAGE_DESCRIPTOR_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define UEFI_IMAGE_DESCRIPTOR_SIGNATURE 0x44494653 // SFID

// The fields are those the firmware management protocol of UEFI reports about an image. The names are offsets from
// the start of the structure, of strings of 16-bit characters that end with a zero
typedef struct UEFI_IMAGE_DESCRIPTOR_ {
    LE_UINT32 Signature;
    LE_UINT32 HeaderLength;   // Without the strings
    LE_UINT32 Length;         // With them
    LE_UINT32 PackageVersion; // FFFFFFFFh if there is none
    LE_UINT32 PackageVersionName;
    UINT8 ImageIndex; // From 1 on
    UINT8 Reserved1[3];
    EFI_GUID ImageTypeId;
    LE_UINT64 ImageId;
    LE_UINT32 ImageIdName;
    LE_UINT32 Version;
    LE_UINT32 VersionName;
    UINT8 Reserved2[4];
    LE_UINT64 Size;
    LE_UINT64 AttributesSupported; // Which bits of the settings mean something
    LE_UINT64 AttributesSetting;
    LE_UINT64 Compatibilities;
    LE_UINT32 LowestSupportedVersion; // Older images are refused
    LE_UINT32 LastAttemptVersion;     // These two are filled in at run time
    LE_UINT32 LastAttemptStatus;
    UINT8 Reserved3[4];
    LE_UINT64 HardwareInstance; // Tells several devices of one type apart
} UEFI_IMAGE_DESCRIPTOR;

// Restore previous packing rules
#pragma pack(pop)

// The size of the descriptor at the offset, or 0 if there is none
UINT32 uefiImageDescriptorSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseUefiImageDescriptor(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                 const UModelIndex & parent);

#endif // UEFI_IMAGE_DESCRIPTOR_H
