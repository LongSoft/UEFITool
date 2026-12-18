/* lenovo_obb_digest.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The files of Lenovo with the digest of the main volume.
 */

#ifndef LENOVO_OBB_DIGEST_H
#define LENOVO_OBB_DIGEST_H

#include "../../basetypes.h"
#include "../../crypto/sha2.h"
#include "../../littleendian.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

extern const UByteArray LENOVO_OBB_DIGEST_FILE_GUID;       // F57757FC-2603-404F-AAE2-34C6232388E8
extern const UByteArray LENOVO_OBB_DIGEST_RANGE_FILE_GUID; // 9073C955-F663-4CFE-9C04-136E0CAF2836

// Make sure we use right packing rules
#pragma pack(push, 1)

// The data of the raw section in the file, which is named "ObbDigest". The bytes are FFh if it isn't filled in
typedef struct LENOVO_OBB_DIGEST_ {
    UINT8 Sha256[SHA256_HASH_SIZE]; // Of the main volume
} LENOVO_OBB_DIGEST;

// The data in workstations, which also says where the volume is
typedef struct LENOVO_OBB_DIGEST_RANGE_ {
    LENOVO_OBB_DIGEST Digest;
    LE_UINT32 Address;
    LE_UINT32 Size;
    UINT8 Reserved[40]; // FFh
} LENOVO_OBB_DIGEST_RANGE;

// Restore previous packing rules
#pragma pack(pop)

bool isLenovoObbDigestFile(const UByteArray & fileGuid);
// Shows the digest in the info of the raw section that holds it
USTATUS parseLenovoObbDigest(ParserContext & context, const UModelIndex & section);
// Looks for the volumes the digests fit, when the tree is whole
void verifyLenovoObbDigests(ParserContext & context);

#endif // LENOVO_OBB_DIGEST_H
