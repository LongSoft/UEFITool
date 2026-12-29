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

// Links an image from elsewhere so that its first byte can lie at an address. The header of a TE image states the
// address of its first byte, or the one the image would have with the bytes taken off its start. Which one this
// one states is told by the addresses in it, and which one it has to state by the images it will lie next to
bool linkImageAt(UByteArray & image, const UINT32 address, const bool statesPlace);

// Whether an image can run there without being linked anew: it states the base it has to have there, and its
// sections lie in the file as they do in memory. The addresses in it aren't looked at, as nothing lists them where
// the relocations are gone
bool isLinkedAt(const UByteArray & image, const UINT32 address, const bool statesPlace);

// The base a PE32 or TE image states in its header, whatever else is known of it. False for other data
bool imageBaseOf(const UByteArray & image, UINT64 & base);

// What the address of a PE32 image has to be a multiple of, for firmware to run it in place. TE images have no
// such field, so it is 0 for them, as it is for other data
UINT32 imageAlignment(const UByteArray & image);

// Whether a TE image for a 64-bit processor begins at a multiple of 10h, and wouldn't any more that much further
// up. Its header doesn't say whether the code counts on that, as instructions for 16 aligned bytes do
bool losesTeAlignment(const UByteArray & image, const UINT32 distance);

#endif // REBASEIMAGE_H
