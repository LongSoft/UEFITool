/* nvramparser.cpp

 Copyright (c) 2016, Nikolaj Schlej. All rights reserved.

 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php.

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "nvramparser.h"

#include "bytereader.h"
#include "ffs.h"
#include "formats/formats.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "messagenumbers.h"
#include "nvram.h"
#include "records.h"
#include "types.h"
#include "utility.h"

// Between the stores of a volume lies other data, such as a FIT with the components it lists, which a raw area is
// searched for
void NvramParser::addOtherData(const UModelIndex & index, const UByteArray & data, const UINT32 start,
                               const UINT32 end)
{
    if (start == end)
        return;
    const bool isVolume = model->type(index) == Types::Volume;
    if (isVolume && ffsParser->parseRawArea(index, start, end - start) != U_STORES_NOT_FOUND)
        return;
    addPadding(model, (UINT32)model->headerSize(index) + start, data.mid(start, end - start), index);
}

// The volume takes the length its header gives, which must hold the header, as in raw areas. Some images start
// their boot block volume inside the NVRAM volume, so one that runs past the end of the data is parsed as far as
// it goes
static UINT64 volumeLengthAt(const ByteReader & reader, const UINT32 offset)
{
    EFI_FIRMWARE_VOLUME_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature != EFI_FV_SIGNATURE
        || header.FvLength < sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY)
        || header.FvLength >= UINT32_MAX)
        return 0;
    return header.FvLength;
}

UINT32 NvramParser::parseVolume(const UModelIndex & index, const UByteArray & data, const UINT32 offset,
                                const UINT64 length)
{
    const UINT32 restSize = (UINT32)data.size() - offset;
    UINT32 cutSize = 0;
    if (length > restSize)
        cutSize = (UINT32)(length - restSize);
    const UByteArray volume = data.mid(offset, (UINT32)length - cutSize);
    UModelIndex volumeIndex;
    const UINT32 localOffset = (UINT32)model->headerSize(index) + offset;
    if (parseVolumeHeader(*ffsParser, volume, localOffset, index, volumeIndex) != U_SUCCESS)
        return 0;
    if (cutSize > 0) {
        ffsParser->msgError(
            NvramMessages::VolumeCutShort,
            usprintf("Volume size stored in header %Xh is cut short by %Xh bytes at the end of the data",
                     restSize + cutSize, cutSize),
            volumeIndex);
        // The builder needs the size back
        VOLUME_CUT_RECORD cutRecord = { };
        cutRecord.cutSize = cutSize;
        model->addRecord(volumeIndex, cutRecord);
    }
    (void)parseVolumeBody(*ffsParser, volumeIndex);
    return (UINT32)(model->headerSize(volumeIndex) + model->bodySize(volumeIndex));
}

USTATUS NvramParser::parseNvramVolumeBody(const UModelIndex & index)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    const UINT32 localOffset = (UINT32)model->headerSize(index);
    const UByteArray body = model->wholeBody(index);
    const UINT32 bodySize = (UINT32)body.size();
    const ByteReader reader(body);
    const bool isInFdcStore = model->type(index) == Types::FdcStore;
    // UEFIFind's default mode leaves the stores whole, and looks only for the volumes some images keep in the
    // NVRAM volume, which can run past its end as in the normal parse
    const bool parseStores = ffsParser->nonPiParsing;
    RawAreaSearch search(*ffsParser, body, index);
    search.dataOffset = localOffset;

    // A store can start at any byte
    UINT32 itemsEnd = 0;
    UINT32 offset = 0;
    while (offset < bodySize) {
        UINT32 itemSize = 0;
        RawAreaItem found;
        // An FDC store holds nothing but variable stores
        const bool storeFound = parseStores
            && (variableStoreFormats.find(search, offset, offset, found)
                || (!isInFdcStore && nvramFormats.find(search, offset, offset, found)));
        if (storeFound) {
            addOtherData(index, body, itemsEnd, offset);
            itemsEnd = offset;
            if (found.format->parse(*ffsParser, body.mid(offset, found.size), localOffset + offset, index)
                == U_SUCCESS)
                itemSize = found.size;
        }
        UINT64 volumeLength = 0;
        if (itemSize == 0 && !isInFdcStore)
            volumeLength = volumeLengthAt(reader, offset);
        if (volumeLength != 0) {
            addOtherData(index, body, itemsEnd, offset);
            itemsEnd = offset;
            itemSize = parseVolume(index, body, offset, volumeLength);
        }

        if (itemSize == 0) {
            offset++;
            continue;
        }
        offset += itemSize;
        itemsEnd = offset;
    }

    // An FDC store without any store in it stays a single item, as does an NVRAM volume without a volume in it
    // in UEFIFind's default mode
    const bool staysWhole = (isInFdcStore || !parseStores) && model->rowCount(index) == 0;
    if (itemsEnd >= bodySize || staysWhole)
        return U_SUCCESS;
    const UByteArray rest = body.mid(itemsEnd);
    if (isUniformByte(rest, NVRAM_ERASED_BYTE))
        addStoreRest(model, localOffset + itemsEnd, rest, index);
    else
        addOtherData(index, body, itemsEnd, bodySize);
    return U_SUCCESS;
}
