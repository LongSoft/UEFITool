/* absolute_agent.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Absolute's packed agent, called through the table of formats.
 */

#include "absolute_agent.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_section.h"

UINT32 absoluteAgentSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    ABSOLUTE_AGENT_HEADER header;
    if (!reader.read(offset, header) || header.Unknown != ABSOLUTE_AGENT_VALUE)
        return 0;
    if (header.Size <= sizeof(header) || !reader.fits(offset, header.Size))
        return 0;
    if (!isLzmaStream(reader, (UINT64)offset + sizeof(header), ABSOLUTE_AGENT_MAX_UNPACKED))
        return 0;
    return header.Size;
}

USTATUS parseAbsoluteAgent(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent)
{
    TreeModel* model = context.model;
    ABSOLUTE_AGENT_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;

    const UByteArray stream = data.mid(sizeof(header));
    UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
    UINT32 dictionarySize = 0;
    UByteArray unpacked;
    const bool isSkipped = context.unpackingStopped;
    const bool isUnpacked = !isSkipped
        && decompress(stream, EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize, unpacked) == U_SUCCESS
        && algorithm == COMPRESSION_ALGORITHM_LZMA;

    ItemInfo info;
    info.hex("Unknown", header.Unknown);
    info.text("Compression algorithm", UString("LZMA"));
    if (isUnpacked) {
        info.hex("LZMA dictionary size", dictionarySize);
        info.size("Uncompressed size", (UINT32)unpacked.size());
    }
    const UModelIndex index =
        model->addItem(localOffset, Types::AbsoluteAgent, 0, UString("Absolute agent"), UString(), info.toString(),
                       data.left(sizeof(header)), stream, UByteArray(), parent);
    model->setPacking(index, COMPRESSION_ALGORITHM_LZMA);
    if (isUnpacked)
        context.parseUnpackedData(index, unpacked, COMPRESSION_ALGORITHM_LZMA);
    else if (!isSkipped)
        context.msgError(AbsoluteMessages::UnpackFailed, UString("Absolute agent can't be unpacked"), index);
    return U_SUCCESS;
}
