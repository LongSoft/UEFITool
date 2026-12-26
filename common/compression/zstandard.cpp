/* zstandard.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The unpacking of Zstandard frames.
 */

#include "zstandard.h"

#include <algorithm>

#include "../utility.h"

#define ZSTD_STATIC_LINKING_ONLY // For what the headers of a stream tell
#include "../third-party/zstd/zstd.h"

bool zstdDecompress(const UByteArray & stream, const UINT32 maxSize, UByteArray & unpacked)
{
    unpacked.clear();
    if (stream.isEmpty() || maxSize == 0 || maxSize > INT32_MAX)
        return false;
    UByteArray bytes((int)maxSize, '\0');
    const size_t size =
        ZSTD_decompress(bytes.data(), (size_t)bytes.size(), stream.constData(), (size_t)stream.size());
    if (ZSTD_isError(size))
        return false;
    unpacked = bytes.left((int)size);
    return true;
}

UINT64 zstdSizeLimit(const UByteArray & stream)
{
    const unsigned long long bound = ZSTD_decompressBound(stream.constData(), (size_t)stream.size());
    if (bound == ZSTD_CONTENTSIZE_ERROR)
        return 0;
    return std::min((UINT64)bound, maxDecompressedSize((UINT64)stream.size()));
}

bool zstdHasChecksum(const UByteArray & stream)
{
    ZSTD_FrameHeader header;
    return ZSTD_getFrameHeader(&header, stream.constData(), (size_t)stream.size()) == 0
        && header.checksumFlag != 0;
}
