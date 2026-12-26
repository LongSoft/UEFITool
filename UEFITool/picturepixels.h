/* picturepixels.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The pixels of a picture, as its reader gives them to the window.
 */

#ifndef PICTUREPIXELS_H
#define PICTUREPIXELS_H

#include <vector>

#include "../common/basetypes.h"

// More than twice the pixels of a 4K screen. A few bytes can claim any size
#define PICTURE_MAX_PIXELS 0x1400000

#define PICTURE_BYTES_PER_PIXEL 4
#define PICTURE_OPAQUE          0xFF

// The pixels of a picture, row by row from the top, with a byte each for red, green, blue and the opacity
struct PicturePixels {
    PicturePixels() : width(0), height(0) { }

    void add(const UINT8 red, const UINT8 green, const UINT8 blue, const UINT8 opacity)
    {
        colors.push_back(red);
        colors.push_back(green);
        colors.push_back(blue);
        colors.push_back(opacity);
    }

    UINT32 width;
    UINT32 height;
    std::vector<UINT8> colors;
};

#endif // PICTUREPIXELS_H
