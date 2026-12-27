/* renewedhashes.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef RENEWEDHASHES_H
#define RENEWEDHASHES_H

#include <vector>

#include "basetypes.h"
#include "protectedranges.h"
#include "records.h"
#include "treemodel.h"
#include "ubytearray.h"

// How deep hashes over other hashes can go. Real images have none, and each level takes a build another round
const size_t MAX_HASH_LEVELS = 4;

// Of the BIOS or its boot block. Real images have two, and in one with more of them than this no hash is changed
const size_t MAX_BIOS_COPIES = 16;

// A right hash that no signature covers, directly or through another hash, but for one that breaks with the change
// in any case. Whoever changes what it covers can calculate it anew, as the firmware's vendor would have
struct RenewableHash {
    UModelIndex holder;
    UINT32 offset; // In the bytes of the holder, with its header
    UINT16 algorithm;
    UINT8 form;
    UINT8 mechanism;
    // What it goes over, in this order. An entry that stands for several identical volumes has one for each
    std::vector<ByteRanges> covered;
    UINT32 cbfsStart; // For the headers of the files in a CBFS, the place of the first one
    // Whether AMI's tool ended the range behind the last file of a volume, where it goes with the files. Its
    // address and size follow the hash then
    bool endsBehindFiles;
    UINT32 volumeStart;          // Where that volume begins
    HASHED_REGION_RECORD region; // Of the form ErasedGaps
};

// All of an image, each behind those whose bytes it covers. One that something else covers isn't among them, such
// as a signature that can't be verified, or a hash that nobody knows how to calculate anew
std::vector<RenewableHash> renewableHashes(const TreeModel* model);

// What a hash goes over in an image that a change made of the old one. The files in a CBFS can be at other places,
// and the last file of a volume can end behind AMI's range, which grows then but never shrinks
std::vector<ByteRanges> coveredIn(const RenewableHash & hash, const UByteArray & image);

// The hash over the bytes of an image. Empty if a range lies outside of it, or if the volumes an entry stands for
// aren't identical there, so that no hash is right for all of them
UByteArray hashOver(const RenewableHash & hash, const UByteArray & image);

#endif // RENEWEDHASHES_H
