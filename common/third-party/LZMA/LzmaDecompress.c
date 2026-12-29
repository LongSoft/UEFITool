/* LZMA Decompress Implementation

Copyright (c) 2009 - 2010, Intel Corporation. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "LzmaDecompress.h"
#include "SDK/C/7zTypes.h"
#include "SDK/C/7zVersion.h"

#include <stdlib.h>

UINT64
EFIAPI
LShiftU64 (
    UINT64 Operand,
    UINT32 Count
    )
{
    return Operand << Count;
}

static void *U_NULLABLE AllocForLzma(ISzAllocPtr p, size_t size) { (void)p; return malloc(size); }
static void FreeForLzma(ISzAllocPtr p, void *U_NULLABLE address) { (void)p; free(address); }
static ISzAlloc SzAllocForLzma = { &AllocForLzma, &FreeForLzma };

/*
Get the size of the uncompressed buffer by parsing EncodeData header.

@param EncodedData  Pointer to the compressed data.

@return The size of the uncompressed buffer.
*/
UINT64
GetDecodedSizeOfBuf (
    UINT8 *U_COUNTED_BY(LZMA_HEADER_SIZE) U_NONNULL EncodedData
    )
{
    UINT64 DecodedSize;
    INT32  Index;

    // Parse header
    DecodedSize = 0;
    for (Index = LZMA_PROPS_SIZE + 7; Index >= LZMA_PROPS_SIZE; Index--)
        DecodedSize = LShiftU64(DecodedSize, 8) + EncodedData[Index];

    return DecodedSize;
}

//
// LZMA functions and data as defined local LzmaDecompressLibInternal.h
//

/*
Tells the size of the data in a LZMA stream, which its first LZMA_HEADER_SIZE bytes hold. The stream itself isn't
checked.

@param  Source          The buffer with the stream.
@param  SourceSize      The size of the buffer in bytes.
@param  DestinationSize Gets the size of the unpacked data in bytes.

@retval  U_SUCCESS           The size was returned.
@retval  U_BUFFER_TOO_SMALL  The buffer has no more than the header.
@retval  U_INVALID_PARAMETER The size doesn't fit in 32 bits.

*/
USTATUS
EFIAPI
LzmaGetInfo (
    CONST VOID  *U_SIZED_BY(SourceSize) U_NONNULL Source,
    UINT32       SourceSize,
    UINT32       *U_NONNULL DestinationSize
    )
{
    UINT64 DecodedSize;
    if (SourceSize <= LZMA_HEADER_SIZE) {
        return U_BUFFER_TOO_SMALL;
    }

    DecodedSize = GetDecodedSizeOfBuf((UINT8*)Source);

    if (DecodedSize <= UINT32_MAX) {
        *DestinationSize = (UINT32)DecodedSize;
        return U_SUCCESS;
    }
    else {
        return U_INVALID_PARAMETER;
    }
}

/*
Decompresses a Lzma compressed source buffer.

Extracts decompressed data to its original form.
If the compressed source data specified by Source is successfully decompressed
into Destination, then RETURN_SUCCESS is returned.  If the compressed source data
specified by Source is not a valid compressed data format,
then RETURN_INVALID_PARAMETER is returned.

@param  Source      The source buffer containing the compressed data.
@param  SourceSize  The size of source buffer.
@param  Destination The destination buffer to store the decompressed data
@param  DecodedSize The size, bytes, of the decompressed data. Smaller than the one
in the header if the stream has an end mark in front of it
@param  StreamSize  The size, bytes, of the source that was decompressed, with its header

@retval  EFI_SUCCESS Decompression completed successfully, and
the uncompressed buffer is returned Destination.
@retval  EFI_INVALID_PARAMETER
The source buffer specified by Source is corrupted
(not a valid compressed format).
*/
USTATUS
EFIAPI
LzmaDecompress (
    CONST VOID  *U_SIZED_BY(SourceSize) U_NONNULL Source,
    UINT32      SourceSize,
    VOID        *U_NONNULL Destination,
    UINT32      *U_NONNULL DecodedSize,
    UINT32      *U_NONNULL StreamSize
    )
{
    SRes              LzmaResult;
    ELzmaStatus       Status;
    SizeT             DecodedBufSize;
    SizeT             EncodedDataSize;

    // A shorter source would make the size of the encoded data below wrap around
    if (SourceSize <= LZMA_HEADER_SIZE) {
        return U_BUFFER_TOO_SMALL;
    }

    DecodedBufSize = (SizeT)GetDecodedSizeOfBuf((UINT8*)Source);
    EncodedDataSize = (SizeT)(SourceSize - LZMA_HEADER_SIZE);

    LzmaResult = LzmaDecode(
        (Byte*)Destination,
        &DecodedBufSize,
        (Byte*)((UINT8*)Source + LZMA_HEADER_SIZE),
        &EncodedDataSize,
        (CONST Byte*) Source,
        LZMA_PROPS_SIZE,
        LZMA_FINISH_END,
        &Status,
        &SzAllocForLzma
        );

    if (LzmaResult == SZ_OK) {
        *DecodedSize = (UINT32)DecodedBufSize;
        *StreamSize = (UINT32)EncodedDataSize + LZMA_HEADER_SIZE;
        return U_SUCCESS;
    }
    else {
        return U_INVALID_PARAMETER;
    }
}
