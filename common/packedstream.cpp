/* packedstream.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Where an item keeps the packed bytes of its data, and how they are packed.
 */

#include "packedstream.h"

#include "bytereader.h"
#include "compression/lz4.h"
#include "compression/packing.h"
#include "formats/amd/amd_psp_file.h"
#include "formats/uefi/uefi_section.h"
#include "types.h"
#include "utility.h"

bool isCompressedBios(const TreeModel* model, const UModelIndex & index)
{
    return model->type(index) == Types::PspFile && !model->hasEmptyUncompressedData(index);
}

PackedStream packedStreamOf(const TreeModel* model, const UModelIndex & index)
{
    PackedStream stream = { compressionOfSection(model, index), 0, false, 0 };
    const UINT8 type = model->type(index);
    if (type == Types::CbfsFile || type == Types::CbfsPayloadSegment) {
        stream.algorithm = cbfsCompressionOf(model, index);
        stream.isSizeStated = true;
        stream.mostLiteralBits = CBFS_MAX_LITERAL_BITS;
    }
    if (isCompressedBios(model, index)) {
        stream.algorithm = COMPRESSION_ALGORITHM_ZLIB;
        stream.offset = (UINT32)sizeof(AMD_COMPRESSED_BIOS_HEADER);
        stream.isSizeStated = true;
    }
    return stream;
}

UString cbfsStreamFault(const CbfsStream & stream)
{
    if (stream.algorithm == COMPRESSION_ALGORITHM_LZMA && lzmaLiteralBits(stream.bytes) > CBFS_MAX_LITERAL_BITS)
        return usprintf("The new LZMA stream has lc + lp of %u, and coreboot has memory for %u at most",
                        lzmaLiteralBits(stream.bytes), CBFS_MAX_LITERAL_BITS);
    LZ4_FRAME_HEADER frame;
    if (stream.algorithm == COMPRESSION_ALGORITHM_LZ4
        && ByteReader(stream.bytes).read(0, frame)
        && frame.Signature == LZ4_FRAME_SIGNATURE
        && frame.Flags == LZ4_FRAME_FLAGS)
        return UString("The blocks of the new LZ4 stream can refer to each other, which coreboot doesn't support");
    return UString();
}
