/* amd_helpers.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Builders of AMD flash images for the tests.
 */

#ifndef AMD_HELPERS_H
#define AMD_HELPERS_H

#include <string>

#include "../../common/basetypes.h"
#include "../../common/ubytearray.h"

// A 256 KB AMD image whose BIOS directory names one BIOS image that the PSP decompresses to the destination:
// the zlib data of a volume with a file of the fixed attribute, behind a header of 100h bytes. The data is a
// file of its own, or the body of an AMD zlib GUIDed section in a volume of the image. Like a real BIOS image,
// the volume is larger than its compressed form. The BIOS directory's header holds the additional info given.
std::string amdImageWithCompressedBios(const UINT64 destination, const bool inVolume,
                                       const UINT32 biosDirectoryInfo = 0);

// The header of a PSP file and its signed data, with a signature of 100h bytes. The size can be left out of the
// header, as some files do
std::string pspFileWithHeader(const std::string & signedData, const bool withMark, const bool withSize);

// A 256 KB AMD image whose PSP directory names the file at 24000h as the first stage of AMD's boot loader
std::string amdImageWithPspFile(const std::string & file, const UINT32 entrySize);

// A 40 MB AMD image with its structure at 20000h, its PSP directory at 21000h and a BIOS directory at 22000h
// whose entries are flash offsets, with an APCB of 1000h bytes at the offset given
std::string amdImageWithApcbAt(const UINT32 apcbOffset);

#endif // AMD_HELPERS_H
