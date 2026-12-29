/* addresses.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Where the items of an image are: its place in the address space, found from the last volume top file in a second
 pass, what follows from it for the reset vector, the FIT and the bases of executables, and the records of the
 items that must stay where they are. The last pass adds the offsets, bases and addresses to the info of each item.
 */

#ifndef ADDRESSES_H
#define ADDRESSES_H

#include "basetypes.h"
#include "parsercontext.h"
#include "treemodel.h"

// Whether something tells the addresses of the image, so that the second pass can map it
bool hasKnownAddresses(const ParserContext & context);
// Maps the image into the address space by the boot block of coreboot, its last volume top file, the end of a cut
// flash, its IBB loaders or the FIT pointer at its end, then parses the reset vector data and the FIT, verifies
// the protected ranges and checks the bases of executables
USTATUS performSecondPass(ParserContext & context, const UModelIndex & index);
// Adds the references the parsers kept until the tree is whole, as they can lead to an item found later
void addDeferredReferences(ParserContext & context);

// Pins the microcode in the image that no reference leads to, once all references are known
void pinUnknownMicrocode(ParserContext & context, const UModelIndex & index);
// Records which volumes with files are copies of each other, and says so in their info
void findVolumeCopies(ParserContext & context, const UModelIndex & index);
// Pins the items the firmware finds by their address and adds the recovery paths, from the item given on
void addPlacementRecords(ParserContext & context, const UModelIndex & index);
// Adds the sizes, offset, base and addresses to the info of the item given and every item below it
USTATUS addInfoRecursive(ParserContext & context, const UModelIndex & index, bool enableCpuAddresses = false,
                         bool cpuAddressesAllowed = true);

#endif // ADDRESSES_H
