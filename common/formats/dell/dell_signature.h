/* dell_signature.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The signature in front of Dell's tables.
 */

#ifndef DELL_SIGNATURE_H
#define DELL_SIGNATURE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// An ECDSA P-256 signature with a SHA-256 hash stands in front of a table and covers whole pages
#define DELL_SIGNATURE_SIZE  0x40
#define DELL_PUBLIC_KEY_SIZE 0x40
#define DELL_PAGE_SIZE       0x1000

// The public key of these signatures, which no image holds
extern const UINT8 dellPublicKey[DELL_PUBLIC_KEY_SIZE];

// Whether the signature that the data starts with is the one of the rest of it, made with the private half of the
// key
bool isDellSignatureValid(const UByteArray & data, const UINT8* key);

// Verifies the signature that an item starts with, and shows the result in its info and the Security tab
void verifyDellSignature(ParserContext & context, const UModelIndex & item);

#endif // DELL_SIGNATURE_H
