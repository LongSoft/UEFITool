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

#include <cstring>

#include "../../crypto/rsa.h"
#include "../../crypto/sha2.h"
#include "../../parsercontext.h"
#include "../../records.h"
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

void addHpSignedRange(ParserContext & context, const UModelIndex & root, const UModelIndex & item,
                      const UINT32 offset, const UINT32 size, const bool valid)
{
    PROTECTED_RANGE range = { };
    range.Offset = offset;
    range.Size = size;
    range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
    range.Type = PROTECTED_RANGE_VENDOR_SIGNED_HP;
    range.Source = item;
    const UINT8 result = valid ? IntegrityResults::Valid : IntegrityResults::Invalid;
    context.integrityGroups++;
    context.addIntegrity(item, IntegrityMechanisms::HpSignature, range.AlgorithmId, result,
                         context.integrityGroups, offset, size);
    context.markProtectedRange(root, range);
}
