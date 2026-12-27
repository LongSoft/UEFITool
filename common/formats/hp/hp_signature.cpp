/* hp_signature.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 HP's signatures, which its signed blocks in the flash share.
 */

#include "hp_signature.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "../../crypto/rsa.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"

// File with the RSA-2048 public key of HP's signatures
extern const UByteArray HP_PUBLIC_KEY_FILE_GUID // D1500A61-B121-4468-819C-FA54D7513E51
    ("\x61\x0A\x50\xD1\x21\xB1\x68\x44\x81\x9C\xFA\x54\xD7\x51\x3E\x51", 16);

bool hasHpMarker(const char* bytes, const char* marker)
{
    return memcmp(bytes, marker, strlen(marker)) == 0;
}

// A signature is little-endian and a key big-endian, and crafted images can repeat the GUID of the key's file
// everywhere
UByteArray openHpSignature(const ParserContext & context, const std::string & signature, UString & keyLine)
{
    const std::string value(signature.rbegin(), signature.rend());
    const UByteArray & image = context.openedImage;
    int file = image.indexOf(HP_PUBLIC_KEY_FILE_GUID);
    for (size_t i = 0; file >= 0 && i < MAX_HP_KEY_FILES; i++) {
        const UByteArray key = image.mid(file + sizeof(EFI_FFS_FILE_HEADER), (int)signature.size());
        UINT8 hash[SHA256_HASH_SIZE];
        const int result = rsa_signed_hash(reinterpret_cast<const UINT8*>(key.constData()), (UINT32)key.size(),
                                           HP_SIGNATURE_EXPONENT, reinterpret_cast<const UINT8*>(value.data()),
                                           (UINT32)value.size(), TCG_HASH_ALGORITHM_ID_SHA256, hash, sizeof(hash));
        if (result == RSA_SIGNATURE_VALID) {
            keyLine = usprintf("Public key: in the file at base %Xh\n", file);
            return UByteArray(reinterpret_cast<const char*>(hash), sizeof(hash));
        }
        file = image.indexOf(HP_PUBLIC_KEY_FILE_GUID, file + 1);
    }
    return UByteArray();
}

bool openHpSignatureWithKey(const std::string & key, const std::string & signature, HpOpenedSignature & opened)
{
    const struct {
        UINT16 algorithm;
        UINT32 hashSize;
    } kinds[] = { { TCG_HASH_ALGORITHM_ID_SHA256, SHA256_HASH_SIZE },
                  { TCG_HASH_ALGORITHM_ID_SHA1, SHA1_HASH_SIZE } };
    const std::string value(signature.rbegin(), signature.rend());
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        UINT8 hash[SHA256_HASH_SIZE];
        const int result = rsa_signed_hash(reinterpret_cast<const UINT8*>(key.data()), (UINT32)key.size(),
                                           HP_SIGNATURE_EXPONENT, reinterpret_cast<const UINT8*>(value.data()),
                                           (UINT32)value.size(), kinds[i].algorithm, hash, kinds[i].hashSize);
        if (result != RSA_SIGNATURE_VALID)
            continue;
        opened.algorithm = kinds[i].algorithm;
        opened.hash = UByteArray(reinterpret_cast<const char*>(hash), (int)kinds[i].hashSize);
        return true;
    }
    return false;
}

std::vector<UModelIndex> hpFlashVolumes(const TreeModel* model, const UModelIndex & index)
{
    std::vector<UModelIndex> volumes;
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        if (!model->inImage(child))
            continue;
        if (model->type(child) == Types::Volume) {
            volumes.push_back(child);
            continue;
        }
        const std::vector<UModelIndex> inner = hpFlashVolumes(model, child);
        volumes.insert(volumes.end(), inner.begin(), inner.end());
    }
    return volumes;
}

// Nothing says which volume has the boot block. It is the last one of the flash, so the search begins there
HpOpenedSignature openHpSignatureWithBootKey(const ParserContext & context, const UModelIndex & root,
                                             const std::string & signature)
{
    static const UINT32 distances[] = { HP_BOOT_KEY_DISTANCE, HP_BOOT_KEY_DISTANCE2 };
    const TreeModel* model = context.model;
    const std::vector<UModelIndex> volumes = hpFlashVolumes(model, root);
    const size_t count = std::min(volumes.size(), (size_t)MAX_HP_KEY_VOLUMES);
    HpOpenedSignature opened;
    for (size_t i = 0; i < count; i++) {
        const UModelIndex & volume = volumes[volumes.size() - 1 - i];
        for (size_t j = 0; j < sizeof(distances) / sizeof(distances[0]); j++) {
            if (model->fullSize(volume) < distances[j])
                continue;
            const UINT32 keyOffset = model->base(volume) + model->fullSize(volume) - distances[j];
            const std::string key = byteString(context.openedImage.mid(keyOffset, HP_SIGNATURE_SIZE));
            if (!openHpSignatureWithKey(std::string(key.rbegin(), key.rend()), signature, opened))
                continue;
            opened.keyLine = usprintf("Public key: at base %Xh\n", keyOffset);
            opened.bootVolume = volume;
            return opened;
        }
    }
    return opened;
}

void addHpSignedRanges(ParserContext & context, const UModelIndex & item, const UINT16 algorithm,
                       const UINT8 result, const ByteRanges & ranges)
{
    context.integrityGroups++;
    for (size_t i = 0; i < ranges.size(); i++)
        context.addIntegrity(item, IntegrityMechanisms::HpSignature, algorithm, result, context.integrityGroups,
                             (UINT32)ranges[i].first, (UINT32)(ranges[i].second - ranges[i].first));
}

void addHpSignedRange(ParserContext & context, const UModelIndex & item, const UINT32 offset, const UINT32 size,
                      const bool valid)
{
    const ByteRanges range(1, std::make_pair((UINT64)offset, (UINT64)offset + size));
    addHpSignedRanges(context, item, TCG_HASH_ALGORITHM_ID_SHA256, integrityResultOf(valid), range);
}
