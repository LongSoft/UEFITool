/* amd_psp_file.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The files that the directories of AMD flash images list.
 */

#ifndef AMD_PSP_FILE_H
#define AMD_PSP_FILE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "amd_image.h"
#include "amd_psp_directory.h"

struct ParserContext;

USTATUS decompressBios(const UByteArray & fileImage, UByteArray & decompressed);
void pspAddListedFiles(ParserContext & context, const UByteArray & amdImage, const UModelIndex & index);
USTATUS pspAddFile(ParserContext & context, const UByteArray & amdImage, const PSP_FILE_ITEM & file,
                   const UModelIndex & index, UModelIndex & fileIndex);
void pspParseFile(ParserContext & context, const UByteArray & amdImage, const PSP_FILE_ITEM & file,
                  const UModelIndex & fileIndex);
void pspAddFileParts(ParserContext & context, const UByteArray & data, const PSP_FILE_ITEM & file,
                     const UModelIndex & fileIndex);
bool pspNextUnlistedFile(const UByteArray & data, const UINT32 dataOffset, const UINT32 start,
                         PSP_FILE_ITEM & file);
void pspAddDeferredFiles(ParserContext & context, const UByteArray & amdImage, const UModelIndex & index);

#endif // AMD_PSP_FILE_H
