/* webpreader.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The reader of WebP pictures.
 */

#include "webpreader.h"

#include "../common/third-party/libwebp/src/webp/decode.h"

USTATUS readWebpPixels(const UByteArray & data, PicturePixels & pixels)
{
    const uint8_t* const bytes = reinterpret_cast<const uint8_t*>(data.constData());
    const size_t size = (size_t)data.size();
    WebPBitstreamFeatures features;
    pixels = PicturePixels();
    if (WebPGetFeatures(bytes, size, &features) != VP8_STATUS_OK)
        return U_INVALID_IMAGE;
    if (features.has_animation)
        return U_NOT_IMPLEMENTED;
    if ((UINT64)features.width * features.height > PICTURE_MAX_PIXELS)
        return U_OUT_OF_MEMORY;

    const int bytesPerRow = features.width * PICTURE_BYTES_PER_PIXEL;
    std::vector<UINT8> colors((size_t)bytesPerRow * features.height);
    if (!WebPDecodeRGBAInto(bytes, size, colors.data(), colors.size(), bytesPerRow))
        return U_INVALID_IMAGE;
    pixels.width = (UINT32)features.width;
    pixels.height = (UINT32)features.height;
    pixels.colors.swap(colors);
    return U_SUCCESS;
}
