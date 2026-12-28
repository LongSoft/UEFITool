/* ami_nvar.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 AMI's stores of UEFI variables (NVAR).
 */

#ifndef AMI_NVAR_H
#define AMI_NVAR_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"

struct ParserContext;

namespace NvarMessages {
enum NvarMessage {
    GuidStoreTooBig = MessageFormats::Nvar + 1,
    FileUnreadable = MessageFormats::Nvar + 2,
    EntryUnreadable = MessageFormats::Nvar + 3,
    EntryChecksumInvalid = MessageFormats::Nvar + 4,
};
}

// Files that are such stores, the last ones with the default settings
extern const UByteArray NVRAM_NVAR_STORE_FILE_GUID;                 // CEF5B9A3-476D-497F-9FDC-E98143E0422C
extern const UByteArray NVRAM_NVAR_EXTERNAL_DEFAULTS_FILE_GUID;     // 9221315B-30BB-46B5-813E-1B1BF4712BD3
extern const UByteArray NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID; // 77D3DC50-D42B-4916-AC80-8F469035D150
extern const UByteArray NVRAM_NVAR_BB_DEFAULTS_FILE_GUID;           // AF516361-B4C5-436E-A7E3-A149A31B1461

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct NVAR_ENTRY_HEADER_ {
    LE_UINT32 Signature; // NVAR
    LE_UINT16 Size;      // Size of the entry including header
    union {
        LittleEndianBits<UINT32, 0, 24>
            Next; // Offset to the next entry in a list, or empty if the latest in the list
        LittleEndianBits<UINT32, 24, 8> Attributes; // Attributes
    };
} NVAR_ENTRY_HEADER;

// NVAR signature. It is written last, after the rest of the header and the data
#define NVRAM_NVAR_ENTRY_SIGNATURE 0x5241564E

// Of an entry whose writing was cut short, and of free space
#define NVRAM_NVAR_ERASED_SIGNATURE 0xFFFFFFFF
#define NVRAM_NVAR_ERASED_SIZE      0xFFFF

// Attributes
#define NVRAM_NVAR_ENTRY_RUNTIME         0x01
#define NVRAM_NVAR_ENTRY_ASCII_NAME      0x02
#define NVRAM_NVAR_ENTRY_GUID            0x04
#define NVRAM_NVAR_ENTRY_DATA_ONLY       0x08
#define NVRAM_NVAR_ENTRY_EXT_HEADER      0x10
#define NVRAM_NVAR_ENTRY_HW_ERROR_RECORD 0x20
#define NVRAM_NVAR_ENTRY_AUTH_WRITE      0x40
#define NVRAM_NVAR_ENTRY_VALID           0x80
#define NVRAM_NVAR_ENTRY_ERASED          0xFF // All bits of an erased entry are set

// Extended attributes
#define NVRAM_NVAR_ENTRY_EXT_CHECKSUM   0x01
#define NVRAM_NVAR_ENTRY_EXT_AUTH_WRITE 0x10
#define NVRAM_NVAR_ENTRY_EXT_TIME_BASED 0x20

#define NVRAM_NVAR_NO_NEXT_ENTRY 0xFFFFFF // Of an entry that no other one follows
#define NVRAM_NVAR_MAX_GUIDS     256      // In the GUID store, because their index is one byte

// The extended header stands at the end of an entry, and its size is in the last two bytes
#define NVRAM_NVAR_EXT_HASH_SIZE 32 // SHA-256

typedef struct NVAR_EXTENDED_HEADER_ {
    UINT8 Attributes;
    LE_UINT64 Timestamp;                  // With NVRAM_NVAR_ENTRY_EXT_TIME_BASED
    UINT8 Hash[NVRAM_NVAR_EXT_HASH_SIZE]; // The same, in entries that aren't data only
    // UINT8 Checksum; with NVRAM_NVAR_ENTRY_EXT_CHECKSUM
    // UINT16 Size; of the whole extended header
} NVAR_EXTENDED_HEADER;

// Restore previous packing rules
#pragma pack(pop)

#define NVAR_WHOLE_BODY 0xFFFFFFFF

// Parses the body of an item as a store, or only the part of it that starts at the offset. A probe is for data
// that may be something else: it has no messages when it isn't a store, and a blank one is none
USTATUS parseAmiNvar(ParserContext & context, const UModelIndex & index, const bool probe = false,
                     const UINT32 partOffset = 0, const UINT32 partSize = NVAR_WHOLE_BODY);

// Says in the info of two stores that are copies of each other which one the firmware uses
void tellCurrentNvarStore(ParserContext & context);

#endif // AMI_NVAR_H
