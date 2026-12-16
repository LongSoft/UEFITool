/* uefi_build_path.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The build path in the debug entries of PE and TE images.
 */

#ifndef UEFI_BUILD_PATH_H
#define UEFI_BUILD_PATH_H

#include <string>

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../peimage.h"
#include "../../treemodel.h"

struct ParserContext;

#define MAX_BUILD_PATH_SIZE 512 // Real ones have up to 266 characters

// The path of the debug file that was built together with the image, or an empty string. The section headers of a
// PE image are at the offset
std::string buildPathOfPe(const ByteReader & reader, const UINT64 sectionHeaders, const UINT16 sectionCount,
                          const EFI_IMAGE_DATA_DIRECTORY & debugDirectory);
std::string buildPathOfTe(const ByteReader & reader, const EFI_IMAGE_TE_HEADER & header);

// The file name in the path without its extension, or an empty string if it's a GUID, a hash or a number
std::string moduleNameOfBuildPath(const std::string & path);

// Shows the build path of a module in its info, and keeps the module's name in it for nameBuiltModules
void addBuildPath(ParserContext & context, const UModelIndex & index, const std::string & path);
// Names the files and images of the build paths kept that have no name of their own, once all files are parsed
void nameBuiltModules(ParserContext & context);

#endif // UEFI_BUILD_PATH_H
