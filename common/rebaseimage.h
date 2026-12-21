/* rebaseimage.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef REBASEIMAGE_H
#define REBASEIMAGE_H

#include "basetypes.h"
#include "ubytearray.h"

// Links a PE32 or TE image that runs in place for an address that lies a distance further up, modulo 4 GB: its
// image base and every address its relocations name. Such an image has each byte at its address, so its sections
// have to lie in the file as they do in memory. Returns false and changes nothing when the image can't be
// understood in full, as one address left out is enough to crash
bool rebaseImage(UByteArray & image, const UINT32 distance);

#endif // REBASEIMAGE_H
