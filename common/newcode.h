/* newcode.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef NEWCODE_H
#define NEWCODE_H

#include <vector>

#include "basetypes.h"
#include "ubytearray.h"

// A section in a new item
struct NewSection {
    UINT32 offset; // In the item
    UINT32 size;
};

// A PE32 or TE image in the sections of a new item
struct NewImage {
    UINT32 offset; // In the item
    UINT32 size;
    std::vector<NewSection> around; // The sections that hold it, the outermost first
};

// Finds the images in the sections of a file or in a section, also in sections that hold others without packing
// them. Those in packed data and in volumes are left out: firmware relocates the former, and the latter have
// places of their own
std::vector<NewImage> imagesInFile(const UByteArray & file, const UINT8 ffsVersion, const UINT8 volumeRevision);
std::vector<NewImage> imagesInSection(const UByteArray & section, const UINT8 ffsVersion);

// Puts another image of the same size in the place of one, and corrects the CRC32 of the sections that hold it
void putImage(UByteArray & item, const NewImage & image, const UByteArray & bytes, const UINT8 ffsVersion);

// Whether firmware runs the code of a file of this type where it lies, if the volume is linked for its place
bool canRunInPlace(const UINT8 fileType);

#endif // NEWCODE_H
