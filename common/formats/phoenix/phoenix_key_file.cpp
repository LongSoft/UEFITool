/* phoenix_key_file.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the file with the keys that Phoenix's firmware verifies updates with.
 */

#include "phoenix_key_file.h"

#include <algorithm>

#include "../../bytereader.h"
#include "../../certificates.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"

extern const UByteArray PHOENIX_KEY_FILE_GUID // 934D938A-AFEB-4445-A108-4B100C375E73
    ("\x8A\x93\x4D\x93\xEB\xAF\x45\x44\xA1\x08\x4B\x10\x0C\x37\x5E\x73", 16);

static const char* keyTypeName(const UINT32 type)
{
    switch (type) {
        case PHOENIX_KEY_TYPE_SYMMETRIC: return "symmetric";
        case PHOENIX_KEY_TYPE_PUBLIC:    return "public";
        case PHOENIX_KEY_TYPE_PRIVATE:   return "private";
    }
    return "unknown";
}

USTATUS parsePhoenixKeyFile(ParserContext & context, const UModelIndex & index)
{
    const UByteArray data = context.model->body(index);
    PHOENIX_KEY_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    const UByteArray body = data.mid(sizeof(header));
    if (header.ModulusSize != (UINT32)body.size() || header.KeyBits != (UINT64)body.size() * 8)
        return U_INVALID_PARAMETER;
    UByteArray modulus = body;
    std::reverse(modulus.begin(), modulus.end());
    if (!isRsaModulus(modulus))
        return U_INVALID_PARAMETER;
    const RsaKeyItem key = { context.model->headerSize(index), data.left(sizeof(header)), body };
    const UModelIndex item = addRsaKeyItem(context, key, modulus, PhoenixMessages::UpdateKeyLeaked, index);
    const std::vector<ItemInfo::BitName> flags = { { PHOENIX_KEY_FLAG_EXPORTABLE, "exportable" },
                                                   { PHOENIX_KEY_FLAG_ENCRYPTION, "encryption" },
                                                   { PHOENIX_KEY_FLAG_SIGNATURE, "signature" },
                                                   { PHOENIX_KEY_FLAG_HASHING, "hashing" } };
    ItemInfo info;
    info.named("Key type", header.KeyType, UString(keyTypeName(header.KeyType)));
    info.bitsByMask("Key flags", header.KeyFlags, flags, 0);
    context.model->addInfoLine(item, info.lines());
    return U_SUCCESS;
}
