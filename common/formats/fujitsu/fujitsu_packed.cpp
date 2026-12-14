/* fujitsu_packed.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Fujitsu's packed data, called through the table of formats.
 */

#include "fujitsu_packed.h"

#include <algorithm>

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../peimage.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The size of a piece that has to unpack to this many bytes, or 0 if its header says something else
static UINT64 pieceSize(const ByteReader & reader, const UINT64 offset, const UINT32 unpackedSize)
{
    FUJITSU_PACKED_PIECE piece;
    if (!reader.read(offset, piece)
        || piece.UnpackedSize != unpackedSize
        || piece.Stream.UnpackedSize != unpackedSize
        || (UINT64)piece.Stream.PackedSize + sizeof(piece.Stream) != piece.StreamSize)
        return 0;
    return sizeof(piece) - sizeof(piece.Stream) + (UINT64)piece.StreamSize;
}

UINT32 fujitsuPackedSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    FUJITSU_PACKED_HEADER header;
    if (!reader.read(offset, header) || header.PieceCount == 0 || header.PieceCount > FUJITSU_PACKED_MAX_PIECES)
        return 0;
    const UINT64 pieces =
        ((UINT64)header.UnpackedSize + FUJITSU_PACKED_PIECE_SIZE - 1) / FUJITSU_PACKED_PIECE_SIZE;
    if (pieces != header.PieceCount)
        return 0;
    UINT64 end = (UINT64)offset + sizeof(header);
    UINT32 sizeLeft = header.UnpackedSize;
    while (sizeLeft > 0) {
        const UINT32 unpackedSize = std::min(sizeLeft, (UINT32)FUJITSU_PACKED_PIECE_SIZE);
        const UINT64 size = pieceSize(reader, end, unpackedSize);
        if (size == 0)
            return 0;
        end += size;
        sizeLeft -= unpackedSize;
    }
    if (end != (UINT64)offset + header.Size || !reader.fits(offset, header.Size))
        return 0;
    return header.Size;
}

// Unpacks the pieces, whose sizes are checked already. Returns no data when one fails
static UByteArray unpackPieces(const UByteArray & data)
{
    const ByteReader reader(data);
    UByteArray unpacked;
    FUJITSU_PACKED_PIECE piece;
    UINT64 offset = sizeof(FUJITSU_PACKED_HEADER);
    UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN; // The same for all pieces
    while (reader.read(offset, piece)) {
        offset += sizeof(piece) - sizeof(piece.Stream);
        UINT32 dictionarySize = 0;
        UByteArray unpackedPiece;
        const char* damage = NULL;
        const UByteArray stream = data.mid((int)offset, (int)piece.StreamSize);
        if (decompress(stream, EFI_STANDARD_COMPRESSION, algorithm, dictionarySize, unpackedPiece, &damage)
                != U_SUCCESS
            || damage)
            return UByteArray();
        unpacked += unpackedPiece;
        offset += piece.StreamSize;
    }
    return unpacked;
}

static bool isPeImage(const UByteArray & data)
{
    const ByteReader reader(data);
    EFI_IMAGE_DOS_HEADER dosHeader;
    EFI_IMAGE_PE_HEADER peHeader;
    if (!reader.read(0, dosHeader) || dosHeader.e_magic != EFI_IMAGE_DOS_SIGNATURE)
        return false;
    return reader.read(dosHeader.e_lfanew, peHeader) && peHeader.Signature == EFI_IMAGE_PE_SIGNATURE;
}

// Unpacks the data and searches them like other raw data, unless the whole of them is a PE32 image
static void parseContent(ParserContext & context, const UByteArray & data, const UModelIndex & index)
{
    if (!context.mayUnpack(index))
        return;
    const UByteArray unpacked = unpackPieces(data);
    if (unpacked.isEmpty()) {
        context.msgError(FujitsuMessages::UnpackFailed, UString("Fujitsu packed data can't be unpacked"), index);
        return;
    }
    context.setUnpackedData(index, unpacked);
    const UByteArray settings(INSYDE_FLASH_SETTINGS, sizeof(INSYDE_FLASH_SETTINGS) - 1);
    if (unpacked.mid(INSYDE_FLASH_SETTINGS_OFFSET, settings.size()) == settings)
        context.model->addInfo(index, UString("Contents: Insyde flash tool settings\n"), false);
    if (isPeImage(unpacked))
        context.parseExecutable(unpacked, context.model->headerSize(index), index);
    else
        context.searchUnpackedData(index);
}

USTATUS parseFujitsuPacked(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent)
{
    FUJITSU_PACKED_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    ItemInfo info;
    info.number("Number of pieces", header.PieceCount);
    info.size("Unpacked size", header.UnpackedSize);
    const UModelIndex index =
        context.model->addItem(localOffset, Types::FujitsuPackedData, 0, UString("Fujitsu packed data"), UString(),
                               info.lines(), data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(),
                               fixedStateInRawArea(context.model, parent), parent);
    parseContent(context, data, index);
    return U_SUCCESS;
}
