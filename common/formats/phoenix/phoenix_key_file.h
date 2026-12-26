/* phoenix_key_file.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The file with the keys that Phoenix's firmware verifies updates with.
 */

#ifndef PHOENIX_KEY_FILE_H
#define PHOENIX_KEY_FILE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

extern const UByteArray PHOENIX_KEY_FILE_GUID; // 934D938A-AFEB-4445-A108-4B100C375E73

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct PHOENIX_KEY_HEADER_ {
    LE_UINT32 KeyBits;
    LE_UINT32 ModulusSize;
    LE_UINT32 SignatureSize; // Or another size that is always the same as the one before it
    LE_UINT32 Unknown1;      // Always 2
    LE_UINT32 Unknown2;      // Always 5
    // UINT8 Modulus[ModulusSize]; which starts with its lowest byte
} PHOENIX_KEY_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// Parses the body of the file. Adds nothing to the tree and fails if something in it is no key
USTATUS parsePhoenixKeyFile(ParserContext & context, const UModelIndex & index);

#endif // PHOENIX_KEY_FILE_H
