/* hp_signature.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's signatures, which its signed blocks in the flash share.
 */

#ifndef HP_SIGNATURE_H
#define HP_SIGNATURE_H

#include <string>
#include <vector>

#include "../../basetypes.h"
#include "../../protectedranges.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

// File with the RSA-2048 public key of HP's signatures, big-endian
extern const UByteArray HP_PUBLIC_KEY_FILE_GUID; // D1500A61-B121-4468-819C-FA54D7513E51

struct ParserContext;

// The signatures are RSA-2048 ones, and real images hold the file with the key once or twice
#define HP_SIGNATURE_SIZE     0x100
#define HP_SIGNATURE_EXPONENT 0x10001
#define MAX_HP_KEY_FILES      16

// Older firmware has the key in the volume with the boot block, at one of two distances from the end of it. Real
// images have six volumes at most
#define HP_BOOT_KEY_DISTANCE  0xA00
#define HP_BOOT_KEY_DISTANCE2 0x208
#define MAX_HP_KEY_VOLUMES    64

// What a signature holds
struct HpOpenedSignature {
    HpOpenedSignature() : algorithm(TCG_HASH_ALGORITHM_ID_NULL) { }

    UINT16 algorithm; // Mostly SHA-1 in older firmware, SHA-256 in newer one
    UByteArray hash;  // Empty if no key opens the signature
    UString keyLine;  // For the Security tab, where the key is
    UModelIndex bootVolume;
};

// Whether the letters of a marker start there
bool hasHpMarker(const char* bytes, const char* marker);

// The hash that a signature holds, or nothing if no key of the image opens it. The line for the Security tab says
// where the key is
UByteArray openHpSignature(const ParserContext & context, const std::string & signature, UString & keyLine);

// Opens a signature with a key, whose bytes have the highest one first. Returns whether that works
bool openHpSignatureWithKey(const std::string & key, const std::string & signature, HpOpenedSignature & opened);

// Opens a signature with the key of older firmware
HpOpenedSignature openHpSignatureWithBootKey(const ParserContext & context, const UModelIndex & root,
                                             const std::string & signature);

// The volumes of the flash in the item, without the ones inside of volumes or unpacked data
std::vector<UModelIndex> hpFlashVolumes(const TreeModel* model, const UModelIndex & index);

// Records the range a signature covers, or the ranges of one that leaves something out
void addHpSignedRange(ParserContext & context, const UModelIndex & item, const UINT32 offset, const UINT32 size,
                      const bool valid);
void addHpSignedRanges(ParserContext & context, const UModelIndex & item, const UINT16 algorithm,
                       const UINT8 result, const ByteRanges & ranges);

#endif // HP_SIGNATURE_H
