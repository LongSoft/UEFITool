/* uefi_volume_template.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The headers of an NVRAM volume and its store, from which firmware makes an empty one.
 */

#ifndef UEFI_VOLUME_TEMPLATE_H
#define UEFI_VOLUME_TEMPLATE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// The size of both headers at the offset, or 0 if there are none or anything follows them
UINT32 uefiVolumeTemplateSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseUefiVolumeTemplate(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent);

#endif // UEFI_VOLUME_TEMPLATE_H
