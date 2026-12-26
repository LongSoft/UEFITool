/* zstandard_pack.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The packing of data into Zstandard frames.
 */

#include "zstandard_pack.h"

#include <vector>

#include "../third-party/zstd/zstd.h"

UByteArray zstdCompress(const UByteArray & data, const bool hasChecksum)
{
    ZSTD_CCtx* const context = ZSTD_createCCtx();
    if (data.isEmpty() || context == NULL) {
        ZSTD_freeCCtx(context);
        return UByteArray();
    }
    std::vector<char> codes(ZSTD_compressBound((size_t)data.size()));
    (void)ZSTD_CCtx_setParameter(context, ZSTD_c_compressionLevel, ZSTD_maxCLevel());
    (void)ZSTD_CCtx_setParameter(context, ZSTD_c_checksumFlag, (int)hasChecksum);
    const size_t size = ZSTD_compress2(context, codes.data(), codes.size(), data.constData(), (size_t)data.size());
    ZSTD_freeCCtx(context);
    if (ZSTD_isError(size))
        return UByteArray();
    return UByteArray(codes.data(), (int)size);
}
