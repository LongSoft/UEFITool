/* insyde_sbb_digest.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Insyde's digest of the firmware in front of the boot block and its backup.
 */

#ifndef INSYDE_SBB_DIGEST_H
#define INSYDE_SBB_DIGEST_H

#include "../../basetypes.h"
#include "../../crypto/sha2.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

extern const UByteArray INSYDE_SBB_DIGEST_FILE_GUID; // B2DA2CA8-7259-4F79-64A4-F712625ED2C9

// Make sure we use right packing rules
#pragma pack(push, 1)

// The data of the raw section in the file, which is named "SbbDigest"
typedef struct INSYDE_SBB_DIGEST_ {
    UINT8 Sha256[SHA256_HASH_SIZE];
} INSYDE_SBB_DIGEST;

// Restore previous packing rules
#pragma pack(pop)

// Shows the digest in the info of the raw section that holds it
USTATUS parseInsydeSbbDigest(ParserContext & context, const UModelIndex & section);
// Verifies the digests, when the tree is whole and the addresses are known
void verifyInsydeSbbDigests(ParserContext & context);

#endif // INSYDE_SBB_DIGEST_H
