/* zstandard.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The unpacking of Zstandard frames.
 */

#ifndef ZSTANDARD_H
#define ZSTANDARD_H

#include "../basetypes.h"
#include "../ubytearray.h"

// Unpacks with the one call that coreboot makes. Returns false if the stream is damaged, has anything behind its
// last frame, needs a dictionary, or unpacks to more than the given size. See zstandard.md.
bool zstdDecompress(const UByteArray & stream, const UINT32 maxSize, UByteArray & unpacked);

// The most that a stream can unpack to by its headers, never more than is unpacked at all. 0 if it is damaged
UINT64 zstdSizeLimit(const UByteArray & stream);

// Whether the checksum of the data stands at the end of the first frame
bool zstdHasChecksum(const UByteArray & stream);

#endif // ZSTANDARD_H
