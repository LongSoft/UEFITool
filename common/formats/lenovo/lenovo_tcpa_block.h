/* lenovo_tcpa_block.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The TCPA blocks of ThinkPads, with hashes of the BIOS, the boot block and the microcode updates.
 */

#ifndef LENOVO_TCPA_BLOCK_H
#define LENOVO_TCPA_BLOCK_H

#include "../../basetypes.h"
#include "../../crypto/sha1.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

namespace TcpaMessages {
enum TcpaMessage {
    VersionHashInvalid = MessageFormats::Tcpa + 1,
    SignatureInvalid = MessageFormats::Tcpa + 2,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define LENOVO_TCPA_BLOCK_SIGNATURE 0x41504354UL          // TCPA
#define LENOVO_TCPA_BLOCK_VENDOR    0x52554345534D4249ULL // IBMSECUR

// Records follow the header, up to an empty one, and behind that one a signature in some kinds of blocks
typedef struct LENOVO_TCPA_BLOCK_HEADER_ {
    LE_UINT32 Signature;
    char Kind[4]; // BIOS, BBLK or CPUH
    char Version[5];
    char Date[8]; // MM/DD/YY
    LE_UINT64 Vendor;
} LENOVO_TCPA_BLOCK_HEADER;

typedef struct LENOVO_TCPA_RECORD_HEADER_ {
    UINT8 Index;
    UINT8 Type; // One of LENOVO_TCPA_RECORD_*
    UINT8 Size; // Of the whole record
} LENOVO_TCPA_RECORD_HEADER;

#define LENOVO_TCPA_MAX_RECORDS 512 // Up to the empty one. Real blocks have about a hundred

#define LENOVO_TCPA_RECORD_EMPTY            0x00 // A hash record of zeros
#define LENOVO_TCPA_RECORD_BOOT_BLOCK       0x42
#define LENOVO_TCPA_RECORD_MICROCODE        0x43
#define LENOVO_TCPA_RECORD_MAIN_FILE        0xFB
#define LENOVO_TCPA_RECORD_BOOT_BLOCK_FILE  0xFC
#define LENOVO_TCPA_RECORD_MAIN_RANGE       0xFD
#define LENOVO_TCPA_RECORD_BOOT_BLOCK_RANGE 0xFE
#define LENOVO_TCPA_RECORD_OTHER            0xFF // A signature, or a hash of something else by the index

#define LENOVO_TCPA_INDEX_VERSION   0xFD // The hash is the one of the version in the header of the block
#define LENOVO_TCPA_INDEX_SIGNATURE 0xFF

typedef struct LENOVO_TCPA_HASH_RECORD_ {
    LENOVO_TCPA_RECORD_HEADER Header;
    UINT8 Sha1[SHA1_HASH_SIZE];
    // Of the hashed range. They are zeros where the record is for no range
    LE_UINT32 Offset; // From the start of the main volume, or of the image
    LE_UINT32 Size;
    LE_UINT32 Unknown[2];
} LENOVO_TCPA_HASH_RECORD;

#define LENOVO_TCPA_KEY_SIZE 128 // An RSA key of 1024 bits

typedef struct LENOVO_TCPA_SIGNATURE_RECORD_ {
    LENOVO_TCPA_RECORD_HEADER Header;
    UINT8 Signature[LENOVO_TCPA_KEY_SIZE]; // Of the SHA-1 of all in front of the record, big-endian
} LENOVO_TCPA_SIGNATURE_RECORD;

// The key of the signatures. It lies behind a block, or in a file of its own
typedef struct LENOVO_TCPA_KEY_RECORD_ {
    UINT8 Mark[3];                       // 12h, 4h, 0
    UINT8 Modulus[LENOVO_TCPA_KEY_SIZE]; // Big-endian
    UINT8 ExponentSize;                  // 1
    UINT8 Exponent;                      // 3
} LENOVO_TCPA_KEY_RECORD;
#define LENOVO_TCPA_KEY_EXPONENT 3

typedef struct LENOVO_TCPA_MICROCODE_RECORD_ {
    LENOVO_TCPA_RECORD_HEADER Header;
    UINT8 Sha1[SHA1_HASH_SIZE]; // Of a whole microcode update
    LE_UINT16 DateYear;         // BCD, as in the header of the microcode
    UINT8 DateDay;
    UINT8 DateMonth;
    LE_UINT32 ProcessorSignature;
    LENOVO_TCPA_SIGNATURE_RECORD Signature;
    UINT8 Reserved; // Zero
} LENOVO_TCPA_MICROCODE_RECORD;

// Restore previous packing rules
#pragma pack(pop)

// The size of the block at the offset, or 0 if there is none
UINT32 lenovoTcpaBlockSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseLenovoTcpaBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent);

// Looks for the ranges and the microcode updates that the hashes are of
void verifyLenovoTcpaBlocks(ParserContext & context);

#endif // LENOVO_TCPA_BLOCK_H
