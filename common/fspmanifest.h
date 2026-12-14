/* fspmanifest.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The boot manifest of Intel's FSP, which holds the hashes of its three components and the key signature that proves
 them. The ranges of a Boot Policy can leave the FSP out, and then only this manifest covers it.
 */

#ifndef FSPMANIFEST_H
#define FSPMANIFEST_H

#include <vector>

#include "basetypes.h"
#include "bytereader.h"
#include "intel_fit.h"
#include "ustring.h"

// The components by the numbers the manifest gives them. It has a hash of a fourth one, which isn't known
#define INTEL_FSP_COMPONENT_T 0x00
#define INTEL_FSP_COMPONENT_M 0x01
#define INTEL_FSP_COMPONENT_S 0x02

// Real images hold up to two manifests, one in each copy of the boot block, and a crafted one could hold thousands
#define MAX_FSP_MANIFESTS 4

// Real manifests name three components with five hashes each. Data can hold the signature of one at every few
// bytes, so reading what follows it has to stay cheap
#define MAX_FSP_COMPONENTS 8
#define MAX_FSP_DIGESTS    8

struct FspDigest {
    UINT16 algorithm;
    std::vector<UINT8> hash;
};

struct FspComponent {
    UINT8 number;
    std::vector<FspDigest> digests;
    std::vector<INTEL_FSP_RANGE> ranges;
};

// Reads the manifest at the given offset, and returns false if its lists don't end at the key signature
bool readFspManifest(const ByteReader & reader, const UINT64 offset, INTEL_FSP_MANIFEST_HEADER & header,
                     std::vector<FspComponent> & components);

// The fields the item and the Security tab both show
UString fspManifestInfo(const INTEL_FSP_MANIFEST_HEADER & header);

#endif // FSPMANIFEST_H
