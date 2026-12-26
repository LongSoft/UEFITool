/* fitentries.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef FITENTRIES_H
#define FITENTRIES_H

#include <vector>

#include "basetypes.h"
#include "ubytearray.h"

// Makes a copy of a microcode entry fit another update. It states a size or a checksum only where it did so for
// the update it is from
void describeMicrocode(UByteArray & entry, const UByteArray & update);

// Takes unused entries off the end of a FIT until it has no more than a number of entries. Returns how many
size_t dropUnusedEntries(std::vector<UByteArray> & entries, const size_t count);

// The first entry of a FIT, which counts all of them with itself, for a number of others behind it
UByteArray fitHeaderFor(const UByteArray & header, const size_t count);

#endif // FITENTRIES_H
