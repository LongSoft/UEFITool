/* apple_sysf.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Apple's SysF and Diag stores.
 */

#include "apple_sysf.h"

#include <algorithm>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../third-party/zlib/zlib.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

struct SysfVariable {
    UINT32 headerSize;
    UINT32 dataSize;
    bool isInvalid;
    UString name;
};

struct SysfStore {
    APPLE_SYSF_STORE_HEADER header;
    UINT32 crc;
    std::vector<SysfVariable> variables;
};

// Reads the variable at the offset, which lies in front of the end given and has to fit there
static bool readVariable(const UByteArray & data, const UINT32 offset, const UINT32 end, SysfVariable & variable)
{
    const ByteReader reader(data);
    UINT8 nameLength = 0;
    if (!reader.read(offset, nameLength))
        return false;
    variable.isInvalid = (nameLength & APPLE_SYSF_INVALID_FLAG) != 0;
    nameLength &= APPLE_SYSF_NAME_LENGTH_MASK;
    variable.headerSize = (UINT32)sizeof(nameLength) + nameLength;
    variable.dataSize = 0;
    const UINT32 restSize = end - offset;
    if (variable.headerSize > restSize)
        return false;

    variable.name = uFromLatin1(data.constData() + offset + sizeof(nameLength), nameLength);
    if (variable.name == UString(APPLE_SYSF_LAST_NAME))
        return true;

    UINT16 dataSize = 0;
    if (restSize - variable.headerSize < sizeof(dataSize)
        || !reader.read((UINT64)offset + variable.headerSize, dataSize))
        return false;
    variable.headerSize += (UINT32)sizeof(dataSize);
    variable.dataSize = dataSize;
    return dataSize <= restSize - variable.headerSize;
}

// Reads the store at the start of the data. If it is damaged, the reason says why
static bool readStore(const UByteArray & data, SysfStore & store, UString & reason)
{
    const ByteReader reader(data);
    if (!reader.read(0, store.header))
        return false;
    if (store.header.Size <= sizeof(store.header) + sizeof(store.crc)) {
        reason = usprintf("its size %Xh is too small", store.header.Size);
        return false;
    }
    const UINT32 variablesEnd = store.header.Size - (UINT32)sizeof(store.crc);
    if (!reader.read(variablesEnd, store.crc)) {
        reason = usprintf("its size %Xh is larger than the rest of the volume", store.header.Size);
        return false;
    }

    UINT32 offset = sizeof(store.header);
    do {
        SysfVariable variable;
        if (!readVariable(data, offset, variablesEnd, variable)) {
            reason = usprintf("its variable at %Xh doesn't fit in it", offset);
            return false;
        }
        store.variables.push_back(variable);
        offset += variable.headerSize + variable.dataSize;
    } while (store.variables.back().name != UString(APPLE_SYSF_LAST_NAME) && offset < variablesEnd);
    return true;
}

UINT32 appleSysfStoreSize(RawAreaSearch & search, const UINT32 offset)
{
    APPLE_SYSF_STORE_HEADER header;
    if (!search.reader.read(offset, header)
        || !search.mayRead(std::min<UINT64>(header.Size, search.reader.size() - offset)))
        return 0;

    SysfStore store;
    UString reason;
    if (readStore(search.data.mid(offset, std::max<UINT32>(header.Size, sizeof(header))), store, reason))
        return header.Size;
    search.context.msgError(
        SysfMessages::Unreadable,
        usprintf("Apple SysF store candidate at offset %Xh can't be parsed: ", search.dataOffset + offset)
            + reason,
        search.index);
    return 0;
}

// The name of a variable that was made invalid is still there, but isn't its name any more
static void addVariable(ParserContext & context, const UByteArray & data, const UINT32 offset,
                        const SysfVariable & variable, const UModelIndex & parent)
{
    UINT8 subtype = Subtypes::NormalSysFEntry;
    UString name = variable.name;
    if (variable.isInvalid) {
        subtype = Subtypes::InvalidSysFEntry;
        name = UString("Invalid");
    }
    const UByteArray header = data.mid(offset, variable.headerSize);
    const UByteArray body = data.mid(offset + variable.headerSize, variable.dataSize);
    context.model->addItem(offset, Types::SysFEntry, subtype, name, UString(), UString(), header, body,
                           UByteArray(), parent);
}

USTATUS parseAppleSysfStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    SysfStore store;
    UString reason;
    if (!readStore(data, store, reason))
        return U_INVALID_STORE;

    const UINT32 crcOffset = (UINT32)(data.size() - sizeof(store.crc));
    const UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const UINT8*>(data.constData()), crcOffset);
    ItemInfo info;
    info.hex("Unknown", store.header.Unknown, 2);
    info.hex("Unknown1", store.header.Unknown1, 8);
    const bool isValid = info.checksum("CRC32", store.crc, crc, 8);
    const bool isDiag = store.header.Signature == APPLE_DIAG_STORE_SIGNATURE;
    const char* name = isDiag ? "Apple Diag store" : "Apple SysF store";
    const UModelIndex index = context.model->addItem(localOffset, Types::SysFStore, 0, UString(name), UString(),
                                                     info.lines(), data.left(sizeof(store.header)),
                                                     data.mid(sizeof(store.header)), UByteArray(), parent);
    if (!isValid)
        context.msgError(SysfMessages::ChecksumInvalid, UString(name) + UString(" checksum is invalid"), index);

    if (!context.hasRoomForItems(store.variables.size(), index))
        return U_SUCCESS;
    UINT32 offset = sizeof(store.header);
    for (size_t i = 0; i < store.variables.size(); i++) {
        addVariable(context, data, offset, store.variables[i], index);
        offset += store.variables[i].headerSize + store.variables[i].dataSize;
    }

    // The checksum is a part of the rest, which is free space if it has nothing but zeros in front of it
    const UByteArray rest = data.mid(offset);
    if (isUniformByte(data.mid(offset, crcOffset - offset), 0))
        context.model->addItem(offset, Types::FreeSpace, 0, UString("Free space"), UString(), UString(),
                               UByteArray(), rest, UByteArray(), index);
    else
        addPadding(context.model, offset, rest, index);
    return U_SUCCESS;
}
