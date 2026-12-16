/* ami_capsule_header.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The copy of the Aptio capsule header that AMI's firmware keeps in its own image.
 */

#ifndef AMI_CAPSULE_HEADER_H
#define AMI_CAPSULE_HEADER_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// The subtype of the section with the copy, in the file 414D94AD-998D-47D2-BFCD-4E882241DE32. A firmware image
// without a capsule around it keeps its certificate and the map of the areas it signs there
extern const UByteArray AMI_CAPSULE_HEADER_SECTION_GUID; // 5A88641B-BBB9-4AA6-80F7-498AE407C31F

// Parses the body of the section. Adds nothing to the tree and fails if it doesn't start with the header of a
// signed Aptio capsule whose map of areas, if it has one, lies in the body
USTATUS parseAmiCapsuleHeader(ParserContext & context, const UModelIndex & index);

#endif // AMI_CAPSULE_HEADER_H
