/* volumeversion.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef VOLUMEVERSION_H
#define VOLUMEVERSION_H

#include <set>

#include "treemodel.h"
#include "ubytearray.h"
#include "ustring.h"

// Why a volume of version 2 of the file system can't become one of version 3
struct VersionProblem {
    UModelIndex item; // What is in the way: a core, a file, or the volume itself
    UString text;     // Empty if nothing is
};

// Version 3 only adds longer headers for sections and files of 16 MB and more, so a volume can become one of it.
// Firmware has to know it, though, and that can only be seen from the cores in the image. Those that are to change
// aren't asked, as only the image with their new code can tell
VersionProblem problemOfVersion3(const TreeModel & model, const UModelIndex & volume,
                                 const std::set<const void*> & changingCores = std::set<const void*>());

// The part of it that is about the cores. It holds for a volume that is one of version 3 already, too
VersionProblem problemOfCores(const TreeModel & model, const UModelIndex & volume,
                              const std::set<const void*> & changingCores = std::set<const void*>());

// The same volume with the GUID of version 3 in its header. Its checksum is left to the fields
UByteArray withVersion3(const UByteArray & volume);

#endif // VOLUMEVERSION_H
