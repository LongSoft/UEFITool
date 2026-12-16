/* uefi_pe.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 PE32 and TE images, the executables of drivers and applications.
 */

#ifndef UEFI_PE_H
#define UEFI_PE_H

#include "../../basetypes.h"
#include "../../messagenumbers.h"
#include "../../treemodel.h"

struct ParserContext;

// Some vendors scramble a PE image to hide it: they erase its DOS signature, then invert each byte and swap its
// nibbles, except for these values, which stay as they are
static const UINT8 PE_SCRAMBLE_KEPT_BYTES[] = { 0x33, 0x55, 0xAA, 0xCC };

namespace PeMessages {
enum PeMessage {
    SmallerThanDosHeader = MessageFormats::Pe + 1,
    LegacyOptionRom = MessageFormats::Pe + 2,
    DosSignatureInvalid = MessageFormats::Pe + 3,
    DosHeaderInvalid = MessageFormats::Pe + 4,
    PeSignatureInvalid = MessageFormats::Pe + 5,
    PeHeaderInvalid = MessageFormats::Pe + 6,
    OptionalHeaderInvalid = MessageFormats::Pe + 7,
    OptionalHeaderSignatureInvalid = MessageFormats::Pe + 8,
    SmallerThanTeHeader = MessageFormats::Pe + 9,
    TeSignatureInvalid = MessageFormats::Pe + 10,
    TrustedKeyLeaked = MessageFormats::Pe + 11,
};
}

// Shows the headers of the PE32 image an item holds. A probe only says whether it is one, without messages
USTATUS parsePeImageSectionBody(ParserContext & context, const UModelIndex & index, const bool probe = false);
// The same for a TE image
USTATUS parseTeImageSectionBody(ParserContext & context, const UModelIndex & index, const bool probe = false);

#endif // UEFI_PE_H
