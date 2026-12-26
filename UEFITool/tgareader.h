/* tgareader.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The reader of TGA pictures.
 */

#ifndef TGAREADER_H
#define TGAREADER_H

#include "../common/basetypes.h"
#include "../common/ubytearray.h"
#include "picturepixels.h"

// Reads a TGA picture with 16, 24 or 32 bits for each pixel, as Qt can't if it is packed.
// Gives U_NOT_IMPLEMENTED for another kind, U_OUT_OF_MEMORY for one that is too large, and U_INVALID_IMAGE for a
// damaged one
USTATUS readTgaPixels(const UByteArray & data, PicturePixels & pixels);

#endif // TGAREADER_H
