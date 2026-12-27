/* lenovo_lenv.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Lenovo's LENV stores, called through the table of formats.
 */

#include "lenovo_lenv.h"

#include "../../bytereader.h"
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// A copy of a store fills a block of the flash, and the signature anywhere else is text in code or data
UINT32 lenovoLenvStoreSize(RawAreaSearch & search, const UINT32 offset)
{
    const bool isBlock = offset % LENV_STORE_COPY_SIZE == 0;
    return isBlock && search.reader.fits(offset, LENV_STORE_COPY_SIZE) ? LENV_STORE_COPY_SIZE : 0;
}

static bool isLicensingData(const UByteArray & data, MSDM_DATA & msdm)
{
    if (data.size() != sizeof(msdm) || !ByteReader(data).read(0, msdm))
        return false;
    const bool isKey = msdm.DataType == MSDM_DATA_TYPE_KEY && msdm.DataLength == MSDM_DATA_KEY_LENGTH;
    return isKey && msdm.Version == MSDM_DATA_VERSION && msdm.Reserved == 0 && msdm.DataReserved == 0;
}

// The data of a record as text when all of it is printable, or as the fields of software licensing data when it
// has their layout. Nothing else in a record tells what its data means
static ItemInfo recordData(const UByteArray & data)
{
    ItemInfo info;
    MSDM_DATA msdm;
    if (isLicensingData(data, msdm)) {
        info.number("Licensing data version", msdm.Version);
        info.number("Licensing data type", msdm.DataType);
        info.size("Licensing data length", msdm.DataLength);
        info.text("Product key", paddedString(msdm.Data, MSDM_DATA_KEY_LENGTH));
        return info;
    }
    for (int i = 0; i < data.size(); i++) {
        if (data.at(i) < ' ' || data.at(i) > '~')
            return info;
    }
    if (!data.isEmpty())
        info.text("Text", paddedString(data.constData(), (UINT32)data.size()));
    return info;
}

// Adds the records of the decoded body, which follow each other up to a zero GUID. Zeros fill the rest of the copy
static void addRecords(ParserContext & context, const UByteArray & decoded, const UINT32 recordCount,
                       const UModelIndex & index)
{
    const ByteReader reader(decoded);
    const UINT32 headerSize = sizeof(LENV_STORE_HEADER);
    UINT32 offset = 0;
    UINT32 count = 0;
    bool fits = true;
    LENV_RECORD_HEADER record;
    const std::vector<ItemInfo::BitName> attributeNames = { { LENV_RECORD_LOCKED, "locked" } };
    while (reader.read(offset, record) && !isFilledWith(reader, offset, sizeof(record.Guid), 0)) {
        const UINT64 dataOffset = (UINT64)offset + sizeof(record);
        if (record.DataSize > reader.size() - dataOffset) {
            context.msgError(LenvMessages::RecordTooBig,
                             usprintf("LENV record at %Xh doesn't fit in the store", headerSize + offset), index);
            fits = false;
            break;
        }
        const UByteArray data = decoded.mid((UINT32)dataOffset, record.DataSize);
        ItemInfo info;
        info.text("GUID", guidToUString(record.Guid, false));
        info.size("Data size", record.DataSize);
        if (record.Attributes == 0)
            info.named("Attributes", record.Attributes, UString("none"), 8);
        else
            info.bitsByMask("Attributes", record.Attributes, attributeNames, 8);
        info.add(recordData(data));
        context.model->addItem(headerSize + offset, Types::LenvEntry, 0, guidToUString(record.Guid), UString(),
                               info.toString(), decoded.mid(offset, sizeof(record)), data, UByteArray(), index);
        offset = (UINT32)dataOffset + record.DataSize;
        count++;
    }
    if (fits && count != recordCount) {
        context.msgError(LenvMessages::RecordCountDiffers,
                         usprintf("LENV store holds %u records, its header counts %u", count, recordCount), index);
    }

    const UByteArray rest = decoded.mid(offset);
    if (rest.isEmpty())
        return;
    if (!fits || !isUniformByte(rest, 0)) {
        addPadding(context.model, headerSize + offset, rest, index);
        return;
    }
    context.model->addItem(headerSize + offset, Types::FreeSpace, 0, UString("Free space"), UString(), UString(),
                           UByteArray(), rest, UByteArray(), index);
}

// The records are XORed with the key in the header. The decoded ones are the uncompressed data of the copy, so
// they are items of decoded bytes, as those of decompressed data are
USTATUS parseLenovoLenvStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    TreeModel* model = context.model;
    LENV_STORE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_STORE;
    const UByteArray body = data.mid(sizeof(header));
    UINT16 checksum = 0;
    for (int i = 0; i < body.size(); i++)
        checksum = (UINT16)(checksum + (UINT8)body.at(i));

    // A store never written has no checksum
    const bool isHeaderEmpty =
        isFilledWith(ByteReader(data), sizeof(header.Signature), sizeof(header) - sizeof(header.Signature), 0);
    const bool isEmpty = isHeaderEmpty && isUniformByte(body, ERASED_BYTE);
    ItemInfo info;
    info.hex("Sequence", header.Sequence);
    const bool isNewer = header.NewCount != 0;
    const UINT32 recordCount = isNewer ? header.NewCount : header.OldCount;
    info.number("Record count", recordCount);
    if (isNewer)
        info.hex("Unknown", header.OldCount, 4);
    info.hex("Reserved", header.Reserved, 2);
    info.hex("XOR key", header.Key, 2);
    if (isEmpty)
        info.phrases("Checksum", usprintf("%04Xh, the store is empty", header.Checksum));
    else
        info.checksum("Checksum", header.Checksum, checksum, 4);
    const UModelIndex index =
        model->addItem(localOffset, Types::LenvStore, 0, UString("LENV store"), UString(), info.toString(),
                       data.left(sizeof(header)), body, UByteArray(), parent);
    if (isEmpty) {
        model->addItem(sizeof(header), Types::FreeSpace, 0, UString("Free space"), UString(), UString(),
                       UByteArray(), body, UByteArray(), index);
        return U_SUCCESS;
    }
    if (checksum != header.Checksum)
        context.msgError(LenvMessages::ChecksumInvalid, UString("LENV store checksum is invalid"), index);

    UByteArray decoded = body;
    for (int i = 0; i < decoded.size(); i++)
        decoded[i] = (char)(decoded[i] ^ header.Key);
    model->setUncompressedData(index, decoded);
    model->setCompressed(index, true);
    addRecords(context, decoded, recordCount, index);
    return U_SUCCESS;
}
