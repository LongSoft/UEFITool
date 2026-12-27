/* amd_psp_file.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The files that the directories of AMD flash images list.
 */

#ifndef AMD_PSP_FILE_H
#define AMD_PSP_FILE_H

#include "../../basetypes.h"
#include "../../protectedranges.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "amd_image.h"
#include "amd_psp_directory.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// A PSP file can have a header of 100h bytes with this signature
#define AMD_PSP_FILE_HEADER_SIGNATURE 0x31535024 // "$PS1"
#define AMD_PSP_FILE_HEADER_SIZE      0x100

// The types of the signature behind the signed data of a PSP file, and their sizes
#define AMD_PSP_SIGNATURE_TYPE_RSA2048 0
#define AMD_PSP_SIGNATURE_TYPE_RSA4096 2
#define AMD_PSP_SIGNATURE_SIZE_RSA2048 0x100
#define AMD_PSP_SIGNATURE_SIZE_RSA4096 0x200

// The known fields of the header of a PSP file. The signed size counts from the end of the header
// Some older files have another number in the field, and aren't encrypted
#define AMD_PSP_FILE_ENCRYPTED 1

typedef struct AMD_PSP_FILE_HEADER_ {
    UINT8 Unknown[16];
    LE_UINT32 Signature;
    LE_UINT32 SignedSize;
    LE_UINT32 Encrypted;
    UINT8 Unknown2[20];
    LE_UINT32 Signed;
    LE_UINT32 SignatureType;
    UINT8 KeyId[16];
    LE_UINT32 Compressed;
    LE_UINT32 Unknown3;
    LE_UINT32 UncompressedSize;
    LE_UINT32 CompressedSize;
    UINT8 Unknown4[20];
    LE_UINT32 SizeInFlash;
} AMD_PSP_FILE_HEADER;

// The header of a compressed BIOS binary, a zlib stream follows it. The rest of it is zeros
typedef struct AMD_COMPRESSED_BIOS_HEADER_ {
    UINT8 Reserved[20];
    LE_UINT32 CompressedSize;
    UINT8 Reserved2[232];
} AMD_COMPRESSED_BIOS_HEADER;

// The signed data of some PSP files is a table of their parts, ended by a zero offset or the end of the data. Each
// part is a signed file of its own, and the offsets count from the start of the first file
#define AMD_PSP_FILE_MAX_PARTS 64 // Real tables have up to 24

typedef struct AMD_PSP_FILE_PART_ {
    LE_UINT32 Number;
    LE_UINT32 Offset;
} AMD_PSP_FILE_PART;

// Restore previous packing rules
#pragma pack(pop)

// The size of a compressed BIOS binary in the flash, by its header. Its directory entry states the unpacked size
UINT32 compressedBiosSize(const ByteReader & reader, const UINT32 offset, const UINT32 unpackedSize);
USTATUS decompressBios(const UByteArray & fileImage, UByteArray & decompressed);
void pspAddListedFiles(ParserContext & context, const UByteArray & amdImage, const UModelIndex & index);
// Where the files are that a probe has listed
ByteRanges pspListedRanges(const UByteArray & amdImage, const std::vector<PSP_FILE_SPEC> & files);
USTATUS pspAddFile(ParserContext & context, const UByteArray & amdImage, const PSP_FILE_ITEM & file,
                   const UModelIndex & index, UModelIndex & fileIndex);
void pspParseFile(ParserContext & context, const UByteArray & amdImage, const PSP_FILE_ITEM & file,
                  const UModelIndex & fileIndex);
void pspAddFileParts(ParserContext & context, const UByteArray & data, const PSP_FILE_ITEM & file,
                     const UModelIndex & fileIndex);
bool pspNextUnlistedFile(const UByteArray & data, const UINT32 dataOffset, const UINT32 start,
                         bool & searchBinaries, PSP_FILE_ITEM & file);
// Whether one of the files that wait for the volumes to be parsed has just the place and size of the item
bool pspListsItem(ParserContext & context, const UModelIndex & index);
void pspAddDeferredFiles(ParserContext & context, const UByteArray & amdImage, const UModelIndex & index);
// Marks an item where decompressed data begins when it holds a BIOS image the PSP decompresses, before
// anything in the data is parsed
void addPspDecompression(ParserContext & context, const UModelIndex & index);

#endif // AMD_PSP_FILE_H
