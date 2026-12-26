/* zstandard_pack.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The packing of data into Zstandard frames.
 */

#ifndef ZSTANDARD_PACK_H
#define ZSTANDARD_PACK_H

#include "../basetypes.h"
#include "../ubytearray.h"

// The data as one frame with its size, made with the settings that pack best. Empty for no data, and without
// enough memory. See zstandard.md
UByteArray zstdCompress(const UByteArray & data, const bool hasChecksum);

#endif // ZSTANDARD_PACK_H
