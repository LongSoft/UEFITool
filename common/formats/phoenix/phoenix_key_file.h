/* phoenix_key_file.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The file with the key that Phoenix's firmware verifies updates with.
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
    LE_UINT32 BlockSize; // Of the cipher
    LE_UINT32 KeyType;
    LE_UINT32 KeyFlags;
    // UINT8 Modulus[ModulusSize]; which starts with its lowest byte
} PHOENIX_KEY_HEADER;
#define PHOENIX_KEY_TYPE_SYMMETRIC  1
#define PHOENIX_KEY_TYPE_PUBLIC     2
#define PHOENIX_KEY_TYPE_PRIVATE    3
#define PHOENIX_KEY_FLAG_EXPORTABLE 0x01
#define PHOENIX_KEY_FLAG_ENCRYPTION 0x02
#define PHOENIX_KEY_FLAG_SIGNATURE  0x04
#define PHOENIX_KEY_FLAG_HASHING    0x08

// Restore previous packing rules
#pragma pack(pop)

// Parses the body of the file. Adds nothing to the tree and fails if it isn't one key behind its header
USTATUS parsePhoenixKeyFile(ParserContext & context, const UModelIndex & index);

#endif // PHOENIX_KEY_FILE_H
