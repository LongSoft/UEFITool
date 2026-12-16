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

#include "../../basetypes.h"
#include "../../messagenumbers.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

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
