/* hp_volume_signature.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The signature of a volume with the version block of HP at its end.
 */

#ifndef HP_VOLUME_SIGNATURE_H
#define HP_VOLUME_SIGNATURE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// The signature stands in front of the version block, which ends the volume. It covers all of the volume, with its
// own bytes and the checksum of the block as FFh. That is only certain for a volume that begins at this boundary,
// as others can have a signature of something else
#define HP_SIGNED_VOLUME_BOUNDARY 0x10000

// The size of the signature at the offset, or 0 if there is none
UINT32 hpVolumeSignatureSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseHpVolumeSignature(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent);

// Verifies the signatures found, once the volume with the key is known
void verifyHpVolumeSignatures(ParserContext & context, const UModelIndex & root);

#endif // HP_VOLUME_SIGNATURE_H
