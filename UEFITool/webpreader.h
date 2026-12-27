/* webpreader.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The reader of WebP pictures.
 */

#ifndef WEBPREADER_H
#define WEBPREADER_H

#include "../common/basetypes.h"
#include "../common/ubytearray.h"
#include "picturepixels.h"

// Reads a WebP picture, lossy or lossless, which needs a plugin in Qt.
// Gives U_NOT_IMPLEMENTED for an animation, U_OUT_OF_MEMORY for a picture that is too large, and U_INVALID_IMAGE
// for a damaged one
USTATUS readWebpPixels(const UByteArray & data, PicturePixels & pixels);

#endif // WEBPREADER_H
