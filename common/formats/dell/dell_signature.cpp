/* dell_signature.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The signature in front of Dell's tables.
 */

#include "dell_signature.h"

#include <string>

#include "../../crypto/ecdsa.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../utility.h"

// clang-format off
const UINT8 dellPublicKey[DELL_PUBLIC_KEY_SIZE] = {
    0xC0, 0xFA, 0x73, 0xD1, 0x34, 0xD9, 0x5C, 0xE2, 0x97, 0x37, 0x6E, 0x4E, 0x4A, 0x45, 0x85, 0x0F,
    0x9B, 0xE5, 0xAF, 0x8D, 0xE0, 0x7E, 0xB9, 0x4F, 0x92, 0x3E, 0xE4, 0xDE, 0x0B, 0x0E, 0xED, 0x72,
    0xB4, 0x14, 0x2D, 0x4F, 0x59, 0xF2, 0x52, 0x6B, 0x2D, 0xBD, 0x4C, 0x2C, 0xA2, 0xFF, 0xB7, 0x95,
    0xD0, 0x39, 0x6A, 0xAB, 0x04, 0xD6, 0x31, 0x5E, 0x22, 0x1C, 0xF4, 0xD2, 0x96, 0x7A, 0x65, 0xF1,
};
// clang-format on

bool isDellSignatureValid(const UByteArray & data, const UINT8* key)
{
    if (data.size() <= DELL_SIGNATURE_SIZE)
        return false;
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.constData() + DELL_SIGNATURE_SIZE, (size_t)data.size() - DELL_SIGNATURE_SIZE, hash);
    const UINT8* signature = reinterpret_cast<const UINT8*>(data.constData());
    return ecdsa_check_signature(ECDSA_P256_SIZE, key, signature, hash, sizeof(hash)) == ECDSA_SIGNATURE_VALID;
}

void verifyDellSignature(ParserContext & context, const UModelIndex & item)
{
    const TreeModel* model = context.model;
    const UByteArray bytes = model->header(item) + model->body(item);
    const bool valid = isDellSignatureValid(bytes, dellPublicKey);
    ItemInfo info;
    info.result("Signature", valid);
    context.model->addInfoLine(item, info.toString());
    if (bytes.size() > DELL_SIGNATURE_SIZE) {
        const ItemProtection protection = { IntegrityMechanisms::DellSignature,
                                            TCG_HASH_ALGORITHM_ID_SHA256,
                                            integrityResultOf(valid),
                                            { DELL_SIGNATURE_SIZE, (UINT32)bytes.size() - DELL_SIGNATURE_SIZE },
                                            { 0, DELL_SIGNATURE_SIZE } };
        context.addOwnProtection(item, protection);
    }
    const std::string signature(bytes.constData(), DELL_SIGNATURE_SIZE);
    context.securityInfo += model->name(item) + usprintf(" found at base %Xh\n", model->base(item));
    context.securityInfo += UString("ECDSA signature:") + hexBytes(signature, true) + UString("\n");
    context.securityInfo += info.toString();
    if (!valid)
        context.msgError(DellMessages::SignatureInvalid,
                         UString("Signature of the ") + model->name(item) + UString(" is invalid"), item);
}
