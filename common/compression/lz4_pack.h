/* lz4_pack.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The packing of data into LZ4 frames.
 */

#ifndef LZ4_PACK_H
#define LZ4_PACK_H

#include "../basetypes.h"
#include "../ubytearray.h"

// The data as one frame of independent blocks. Empty for no data, and without enough memory for the search.
// See lz4.md
UByteArray lz4Compress(const UByteArray & data);

#endif // LZ4_PACK_H
