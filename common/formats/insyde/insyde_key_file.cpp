/* insyde_key_file.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the file with the keys that Insyde's firmware verifies updates with.
 */

#include "insyde_key_file.h"

#include <vector>

#include "../../bytereader.h"
#include "../../certificates.h"
#include "../../messages.h"
#include "../../parsercontext.h"

extern const UByteArray INSYDE_KEY_FILE_GUID // A78F3C36-F878-4B6B-B1D6-7E2F27C09A20
    ("\x36\x3C\x8F\xA7\x78\xF8\x6B\x4B\xB1\xD6\x7E\x2F\x27\xC0\x9A\x20", 16);

// Reads the keys, each behind its size, that have to fill the data
static bool readKeys(const UByteArray & data, const UINT32 dataOffset, std::vector<RsaKeyItem> & keys)
{
    const ByteReader reader(data);
    UINT32 offset = 0;
    while (offset < (UINT32)data.size()) {
        LE_UINT32 size = 0;
        const UINT32 keyOffset = offset + (UINT32)sizeof(size);
        if (!reader.read(offset, size) || !reader.fits(keyOffset, size))
            return false;
        const RsaKeyItem key = { dataOffset + offset, data.mid(offset, sizeof(size)), data.mid(keyOffset, size) };
        if (!isRsaModulus(key.body))
            return false;
        keys.push_back(key);
        offset = keyOffset + size;
    }
    return !keys.empty();
}

USTATUS parseInsydeKeyFile(ParserContext & context, const UModelIndex & index)
{
    const UByteArray data = context.model->body(index);
    const UINT32 offset = context.model->headerSize(index);
    std::vector<RsaKeyItem> keys;
    if (!readKeys(data, offset, keys)) {
        // Older files hold one key without its size
        if (!isRsaModulus(data))
            return U_INVALID_PARAMETER;
        const RsaKeyItem key = { offset, UByteArray(), data };
        keys.assign(1, key);
    }
    for (size_t i = 0; i < keys.size(); i++)
        addRsaKeyItem(context, keys[i], keys[i].body, InsydeMessages::ListedKeyLeaked, index);
    return U_SUCCESS;
}
