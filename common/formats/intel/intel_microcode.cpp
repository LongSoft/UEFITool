/* intel_microcode.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Intel's microcode updates, called through the table of formats and by name.
 */

#include "intel_microcode.h"

#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../wantedsamples.h"
#include "../formats.h"
#include "../uefi/uefi_volume.h"

#define MAX_LISTED_PROCESSORS 16 // Real updates name a few more processors, a crafted one can name a million

struct IntelMicrocode {
    INTEL_MICROCODE_HEADER header;
    UINT32 dataSize; // The one in the header can be 0
    UByteArray bytes;
};

// The size of an update whose header leaves both sizes at 0. So little of such a header is fixed that its checksum
// has to be right too
static UINT32 sizeWithoutSizes(const ByteReader & reader, const UINT64 offset)
{
    const UINT32 size = sizeof(INTEL_MICROCODE_HEADER) + INTEL_MICROCODE_REAL_DATA_SIZE_ON_ZERO;
    std::vector<UINT8> bytes;
    if (!reader.readArray(offset, size, bytes)
        || calculateChecksum32(reinterpret_cast<const UINT32*>(&bytes[0]), size) != 0)
        return 0;
    return size;
}

UINT32 readIntelMicrocodeHeader(const ByteReader & reader, const UINT64 offset, INTEL_MICROCODE_HEADER & header)
{
    if (!reader.read(offset, header)
        || header.HeaderType != INTEL_MICROCODE_HEADER_VERSION_1
        || header.LoaderRevision != INTEL_MICROCODE_LOADER_REVISION_1)
        return 0;
    if (header.DataSize % sizeof(UINT32) != 0
        || header.DataSize > header.TotalSize
        || header.TotalSize % INTEL_MICROCODE_SIZE_UNIT != 0
        || header.TotalSize > INTEL_MICROCODE_MAX_SIZE)
        return 0;
    if (!isBcdDate(header.DateDay, header.DateMonth, header.DateYear, INTEL_MICROCODE_FIRST_YEAR,
                   INTEL_MICROCODE_LAST_YEAR))
        return 0;
    if (header.TotalSize == 0)
        return sizeWithoutSizes(reader, offset);
    return header.TotalSize;
}

bool isIntelMicrocodeUpdate(const UByteArray & bytes)
{
    INTEL_MICROCODE_HEADER header = { };
    return !bytes.isEmpty() && readIntelMicrocodeHeader(ByteReader(bytes), 0, header) == (UINT32)bytes.size();
}

static bool readUpdate(const UByteArray & data, IntelMicrocode & update)
{
    const ByteReader reader(data);
    const INTEL_MICROCODE_HEADER & header = update.header;
    const UINT32 size = readIntelMicrocodeHeader(reader, 0, update.header);
    if (size == 0 || !reader.fits(0, size))
        return false;
    update.dataSize = header.DataSize;
    if (update.dataSize == 0)
        update.dataSize = INTEL_MICROCODE_REAL_DATA_SIZE_ON_ZERO;
    if (size < sizeof(header) + update.dataSize)
        return false;
    update.bytes = data.left((int)size);
    return true;
}

// What has to be added to the DWORDs of the bytes for a sum of 0
static UINT32 checksumOf(const UByteArray & bytes)
{
    return calculateChecksum32(reinterpret_cast<const UINT32*>(bytes.constData()), (UINT32)bytes.size());
}

bool hasRightMicrocodeChecksum(const UByteArray & update)
{
    return checksumOf(update) == 0;
}

// The table behind the data names more processors that the update is for. It has no size, so it has to fill the
// rest of the update. Returns whether it does
static bool readProcessors(const UByteArray & table, INTEL_MICROCODE_EXTENDED_HEADER & header,
                           std::vector<INTEL_MICROCODE_EXTENDED_HEADER_ENTRY> & entries)
{
    const ByteReader reader(table);
    if (!reader.read(0, header) || header.EntryCount == 0)
        return false;
    for (size_t i = 0; i < sizeof(header.Reserved); i++) {
        if (header.Reserved[i] != 0)
            return false;
    }
    const UINT64 size = sizeof(header) + (UINT64)header.EntryCount * sizeof(entries[0]);
    return size == (UINT64)table.size() && reader.readArray(sizeof(header), header.EntryCount, entries);
}

// The checksum of a processor is the one the update would have with that processor in its header, and without this
// table. The data count the same in all of them, so they are summed up only once. Returns whether all are valid
static bool addProcessors(const IntelMicrocode & update, const UByteArray & table,
                          const INTEL_MICROCODE_EXTENDED_HEADER & extendedHeader,
                          const std::vector<INTEL_MICROCODE_EXTENDED_HEADER_ENTRY> & entries, ItemInfo & info)
{
    info.number("Extended header entries", extendedHeader.EntryCount);
    bool isValid = info.checksum("Extended header checksum", extendedHeader.Checksum,
                                 extendedHeader.Checksum + checksumOf(table), 8);

    const UINT32 dataChecksum = checksumOf(update.bytes.mid(sizeof(update.header), (int)update.dataSize));
    INTEL_MICROCODE_HEADER header = update.header;
    header.Checksum = 0;
    UINT32 invalidUnlisted = 0;
    for (size_t i = 0; i < entries.size(); i++) {
        const INTEL_MICROCODE_EXTENDED_HEADER_ENTRY & entry = entries[i];
        header.ProcessorSignature = entry.ProcessorSignature;
        header.PlatformIds = entry.PlatformIds;
        const UINT32 checksum =
            dataChecksum + checksumOf(UByteArray(reinterpret_cast<const char*>(&header), sizeof(header)));
        isValid = isValid && entry.Checksum == checksum;
        if (i >= MAX_LISTED_PROCESSORS) {
            if (entry.Checksum != checksum)
                invalidUnlisted++;
            continue;
        }
        const UINT32 number = (UINT32)i + 1;
        info.hex(usprintf("CPU signature #%u", number).toLocal8Bit(), entry.ProcessorSignature, 8);
        info.hex(usprintf("CPU platform ID #%u", number).toLocal8Bit(), entry.PlatformIds, 8);
        info.checksum(usprintf("Checksum #%u", number).toLocal8Bit(), entry.Checksum, checksum, 8);
    }
    if (entries.size() > MAX_LISTED_PROCESSORS) {
        info.number("Entries not listed", entries.size() - MAX_LISTED_PROCESSORS);
        info.number("  Invalid checksums", invalidUnlisted);
    }
    return isValid;
}

// The processor in the header and those in the table behind the data
static std::vector<UINT32> processorsOf(const INTEL_MICROCODE_HEADER & header,
                                        const std::vector<INTEL_MICROCODE_EXTENDED_HEADER_ENTRY> & entries)
{
    std::vector<UINT32> cpuIds(1, header.ProcessorSignature);
    for (size_t i = 0; i < entries.size(); i++)
        cpuIds.push_back(entries[i].ProcessorSignature);
    return cpuIds;
}

USTATUS addIntelMicrocode(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent)
{
    IntelMicrocode update;
    if (!readUpdate(data, update))
        return U_INVALID_MICROCODE;
    const INTEL_MICROCODE_HEADER & header = update.header;
    const UINT32 checksum = header.Checksum + checksumOf(update.bytes);
    ItemInfo info;
    info.text("Date", bcdDateText(header.DateYear, header.DateMonth, header.DateDay));
    info.hex("CPU signature", header.ProcessorSignature, 8);
    info.hex("Revision", header.UpdateRevision, 8);
    info.hex("Minimal update revision", header.UpdateRevisionMin, 8);
    info.hex("CPU platform ID", header.PlatformIds, 8);
    info.checksum("Checksum", header.Checksum, checksum, 8);

    const UByteArray table = update.bytes.mid((int)(sizeof(header) + update.dataSize));
    INTEL_MICROCODE_EXTENDED_HEADER extendedHeader;
    std::vector<INTEL_MICROCODE_EXTENDED_HEADER_ENTRY> entries;
    const bool hasProcessors = readProcessors(table, extendedHeader, entries);
    const bool areProcessorsValid = !hasProcessors || addProcessors(update, table, extendedHeader, entries, info);

    const UModelIndex index =
        context.model->addItem(localOffset, Types::IntelMicrocode, 0, UString("Intel microcode"), UString(),
                               info.lines(), UByteArray(), update.bytes, UByteArray(), parent);
    if (header.Checksum != checksum)
        context.msgError(MicrocodeMessages::ChecksumInvalid,
                         usprintf("Invalid microcode checksum %08Xh, should be %08Xh", header.Checksum, checksum),
                         index);
    else
        noteIntelProcessors(context, processorsOf(header, entries), index);
    if (!areProcessorsValid)
        context.msgError(MicrocodeMessages::ProcessorChecksumInvalid,
                         UString("Invalid checksum in the extended header of the microcode"), index);
    if (!table.isEmpty() && !hasProcessors)
        context.msgError(MicrocodeMessages::ExtendedHeaderUnknown,
                         usprintf("Extended header of size %Xh (%u) found, but it's damaged or has unknown format",
                                  (UINT32)table.size(), (UINT32)table.size()),
                         index);
    return U_SUCCESS;
}

UINT32 intelMicrocodeSize(RawAreaSearch & search, const UINT32 offset)
{
    INTEL_MICROCODE_HEADER header;
    return readIntelMicrocodeHeader(search.reader, offset, header);
}

UINT32 intelMicrocodeSizeInVolume(RawAreaSearch & search, const UINT32 offset)
{
    const UINT32 size = intelMicrocodeSize(search, offset);
    return search.reader.fits(offset, size) ? size : 0;
}

USTATUS parseIntelMicrocode(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    const USTATUS result = addIntelMicrocode(context, data, localOffset, parent);
    if (result)
        context.msgError(RawAreaMessages::IntelMicrocodeFailed,
                         UString("Intel microcode header parsing failed with error ") + errorCodeToUString(result),
                         parent);
    return result;
}

bool isIntelMicrocodeVolume(const UByteArray & volume, const UINT16 headerLength)
{
    INTEL_MICROCODE_HEADER header;
    return headerLength < EFI_APPLE_MICROCODE_VOLUME_HEADER_SIZE
        && isUniformByte(volume.mid(headerLength, EFI_APPLE_MICROCODE_VOLUME_HEADER_SIZE - headerLength),
                         ERASED_BYTE)
        && readIntelMicrocodeHeader(ByteReader(volume), EFI_APPLE_MICROCODE_VOLUME_HEADER_SIZE, header) != 0;
}

void parseIntelMicrocodeVolume(ParserContext & context, const UModelIndex & volume)
{
    TreeModel* model = context.model;
    const UINT32 headerSize = model->headerSize(volume);
    const UByteArray body = model->body(volume);
    const ByteReader reader(body);
    UINT32 offset = 0;
    while (offset < (UINT32)body.size()) {
        INTEL_MICROCODE_HEADER header;
        const UINT32 size = readIntelMicrocodeHeader(reader, offset, header);
        if (size == 0
            || context.hasMaxItems(volume)
            || addIntelMicrocode(context, body.mid((int)offset, (int)size), headerSize + offset, volume)) {
            addPadding(model, headerSize + offset, body.mid((int)offset), volume);
            return;
        }
        offset += size;
    }
}

USTATUS intelMicrocodeFitInfo(const ByteReader & reader, const UINT64 offset, ItemInfo & info, UINT32 & size)
{
    INTEL_MICROCODE_HEADER header;
    size = readIntelMicrocodeHeader(reader, offset, header);
    if (size == 0 || !reader.fits(offset, size))
        return U_INVALID_MICROCODE;
    info.hex("CPU signature", header.ProcessorSignature, 8);
    info.hex("Revision", header.UpdateRevision, 8);
    info.text("Date", bcdDateText(header.DateYear, header.DateMonth, header.DateDay));
    return U_SUCCESS;
}
