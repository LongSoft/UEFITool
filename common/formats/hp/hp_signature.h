/* hp_signature.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's signatures, which its signed blocks in the flash share.
 */

#ifndef HP_SIGNATURE_H
#define HP_SIGNATURE_H

#include <string>

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

// File with the RSA-2048 public key of HP's signatures, big-endian
extern const UByteArray HP_PUBLIC_KEY_FILE_GUID; // D1500A61-B121-4468-819C-FA54D7513E51

struct ParserContext;

// The signatures are RSA-2048 ones, and real images hold the file with the key once or twice
#define HP_SIGNATURE_SIZE     0x100
#define HP_SIGNATURE_EXPONENT 0x10001
#define MAX_HP_KEY_FILES      16

// Whether the letters of a marker start there
bool hasHpMarker(const char* bytes, const char* marker);

// The hash that a signature holds, or nothing if no key of the image opens it. The line for the Security tab says
// where the key is
UByteArray openHpSignature(const ParserContext & context, const std::string & signature, UString & keyLine);

// Records the range a signature covers, and marks it
void addHpSignedRange(ParserContext & context, const UModelIndex & root, const UModelIndex & item,
                      const UINT32 offset, const UINT32 size, const bool valid);

#endif // HP_SIGNATURE_H
