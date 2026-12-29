/* insyde_software_list.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Insyde's software list, called through the table of formats.
 */

#include "insyde_software_list.h"

#include <cstring>
#include <vector>

#include "../../bytereader.h"
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_section.h"

struct SoftwareList {
    INSYDE_SOFTWARE_LIST_HEADER header;
    UString vendor;
    UString product;
    UString version;
    USWID_HEADER uswid;
};

// Reads a text with its size in front, and moves the offset behind it
static bool readText(const ByteReader & reader, UINT64 & offset, UString & result)
{
    UINT8 size = 0;
    std::vector<char> text;
    if (!reader.read(offset, size) || size == 0 || !reader.readArray(offset + sizeof(size), size, text))
        return false;
    if (text.back() != 0)
        return false;
    result = fieldText(text.data(), text.size());
    offset += sizeof(size) + size;
    return true;
}

// Reads the headers and the texts between them. Returns false if they don't fit together
static bool readSoftwareList(const ByteReader & reader, const UINT32 offset, SoftwareList & list)
{
    if (!reader.read(offset, list.header)
        || list.header.Signature2 != INSYDE_SOFTWARE_LIST_SIGNATURE2
        || list.header.Version != INSYDE_SOFTWARE_LIST_VERSION)
        return false;
    UINT64 end = (UINT64)offset + sizeof(list.header);
    if (!readText(reader, end, list.vendor)
        || !readText(reader, end, list.product)
        || !readText(reader, end, list.version))
        return false;
    if (!reader.read(end, list.uswid) || memcmp(list.uswid.Signature, USWID_SIGNATURE, USWID_SIGNATURE_SIZE) != 0)
        return false;
    return list.uswid.Version == USWID_VERSION
        && list.uswid.HeaderSize == sizeof(list.uswid)
        && end + sizeof(list.uswid) == (UINT64)offset + list.header.HeaderSize;
}

UINT32 insydeSoftwareListSize(RawAreaSearch & search, const UINT32 offset)
{
    SoftwareList list;
    if (!readSoftwareList(search.reader, offset, list)
        || !search.reader.fits((UINT64)offset + list.header.HeaderSize, list.uswid.DataSize))
        return 0;
    return list.header.HeaderSize + list.uswid.DataSize;
}

// Unpacks the uSWID data and adds what is known of the compression. The result is empty if that fails
static UByteArray unpackUswid(const UByteArray & packed, ItemInfo & info)
{
    info.text("Compression algorithm", UString("LZMA"));
    UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
    UINT32 dictionarySize = 0;
    UByteArray unpacked;
    const USTATUS result = decompress(packed, EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize, unpacked);
    if (result != U_SUCCESS || algorithm != COMPRESSION_ALGORITHM_LZMA)
        return UByteArray();
    info.hex("LZMA dictionary size", dictionarySize);
    info.size("Uncompressed size", (UINT32)unpacked.size());
    return unpacked;
}

USTATUS parseInsydeSoftwareList(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent)
{
    TreeModel* model = context.model;
    SoftwareList list;
    if (!readSoftwareList(ByteReader(data), 0, list))
        return U_INVALID_PARAMETER;

    ItemInfo info;
    info.text("Vendor", list.vendor);
    info.text("Product", list.product);
    info.text("Version", list.version);
    info.text("GUID", guidToUString(list.header.Guid, false));
    info.number("uSWID version", list.uswid.Version);
    const UByteArray header = data.left(list.header.HeaderSize);
    const UByteArray body = data.mid(list.header.HeaderSize);
    const bool packed =
        (list.uswid.Flags & USWID_FLAG_COMPRESSED) != 0 && list.uswid.Compression == USWID_COMPRESSION_LZMA;
    UByteArray unpacked;
    const bool isSkipped = context.unpackingStopped;
    if (packed && !isSkipped)
        unpacked = unpackUswid(body, info);
    const UModelIndex index =
        model->addItem(localOffset, Types::InsydeSoftwareList, 0, UString("Insyde software list"), list.version,
                       info.toString(), header, body, UByteArray(), parent);
    if (packed)
        model->setPacking(index, COMPRESSION_ALGORITHM_LZMA);
    if (!unpacked.isEmpty())
        context.parseUnpackedData(index, unpacked, COMPRESSION_ALGORITHM_LZMA);
    else if (packed && !isSkipped)
        context.msgError(InsydeMessages::SoftwareListUnpackFailed,
                         UString("Insyde software list can't be unpacked"), index);
    return U_SUCCESS;
}
