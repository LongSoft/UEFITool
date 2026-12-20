/* tiano_tight.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Packing EFI 1.1 and Tiano data tighter than EDK2 does.
 */

#ifndef TIANO_TIGHT_H
#define TIANO_TIGHT_H

#include "../basetypes.h"
#include "../ubytearray.h"

// Packs data into a stream that is a few percent shorter than the one of tianoCompress, at the price of more time.
// Changed data needs it, as the stream it takes the place of leaves no room. See tiano.md
UByteArray tianoCompressTight(const UByteArray & data, const UINT8 algorithm);

#endif // TIANO_TIGHT_H
