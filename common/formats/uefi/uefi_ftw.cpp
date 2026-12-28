/* uefi_ftw.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The stores for fault tolerant writes (FTW).
 */

#include "uefi_ftw.h"

#include <cinttypes>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../nvramparser.h"
#include "../../parsercontext.h"
#include "../../third-party/zlib/zlib.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

extern const UByteArray EDKII_WORKING_BLOCK_SIGNATURE_GUID // 9E58292B-7C68-497D-0ACE-6500FD9F1B95
    ("\x2B\x29\x58\x9E\x68\x7C\x7D\x49\x0A\xCE\x65\x00\xFD\x9F\x1B\x95", 16);
extern const UByteArray VSS2_WORKING_BLOCK_SIGNATURE_GUID // 9E58292B-7C68-497D-A0CE-6500FD9F1B95
    ("\x2B\x29\x58\x9E\x68\x7C\x7D\x49\xA0\xCE\x65\x00\xFD\x9F\x1B\x95", 16);

struct FtwHeader {
    UByteArray bytes;
    UINT32 crc;
    UINT32 computedCrc;
    UINT8 state;
    UINT64 queueSize;
    bool isSizeUnknown;
    bool isWrittenOver; // The checksum is the one of a header written over the 32-bit one
};

// The checksum of a header, made before it and the two bits of the state are written: the firmware takes them as
// FFh and 1 whatever erase polarity the volume states. Both kinds of header have these fields at one place
static UINT32 headerChecksum(UByteArray header)
{
    EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32* fields =
        reinterpret_cast<EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32*>(header.data());
    fields->Crc = UINT32_MAX;
    fields->State |= EFI_FAULT_TOLERANT_WORKING_BLOCK_VALID | EFI_FAULT_TOLERANT_WORKING_BLOCK_INVALID;
    return (UINT32)crc32(0, reinterpret_cast<const UINT8*>(header.constData()), (uInt)header.size());
}

// Firmware can write the 64-bit header of a store over the 32-bit one it came with, without an erase. Flash then
// keeps the bits that are set in both checksums. Chance doesn't: 32 bits have to agree
static bool isWrittenOverHeader32(const FtwHeader & header)
{
    if (header.crc == header.computedCrc
        || header.bytes.size() != sizeof(EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64))
        return false;
    UByteArray header32 = header.bytes.left(sizeof(EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32));
    reinterpret_cast<EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32*>(header32.data())->WriteQueueSize =
        (UINT32)(header.queueSize + header.bytes.size() - header32.size());
    return header.crc == (header.computedCrc & headerChecksum(header32));
}

static bool isSignature(const EFI_GUID & guid)
{
    const UByteArray signature(reinterpret_cast<const char*>(&guid), sizeof(guid));
    return signature == NVRAM_MAIN_STORE_VOLUME_GUID
        || signature == EDKII_WORKING_BLOCK_SIGNATURE_GUID
        || signature == VSS2_WORKING_BLOCK_SIGNATURE_GUID;
}

// Reads the header at the offset. If its size isn't known, nothing else is
static bool readHeader(const UByteArray & data, const UINT32 offset, FtwHeader & header)
{
    const ByteReader reader(data);
    EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32 header32;
    if (!reader.read(offset, header32))
        return false;
    const EFI_GUID signature = header32.Signature;
    if (!isSignature(signature))
        return false;

    header.crc = header32.Crc;
    header.state = header32.State;
    header.queueSize = header32.WriteQueueSize;
    const UINT32 sizeInUnit = header32.WriteQueueSize % FTW_SIZE_UNIT;
    const bool is32Bit = sizeInUnit == FTW_SIZE_UNIT - sizeof(header32) % FTW_SIZE_UNIT;
    header.isSizeUnknown = !is32Bit && sizeInUnit != 0;
    if (header.isSizeUnknown)
        return true;

    UINT32 headerSize = sizeof(header32);
    if (!is32Bit) {
        EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64 header64;
        if (!reader.read(offset, header64))
            return false;
        headerSize = sizeof(header64);
        header.queueSize = header64.WriteQueueSize;
    }
    header.bytes = data.mid(offset, headerSize);
    header.computedCrc = headerChecksum(header.bytes);
    header.isWrittenOver = isWrittenOverHeader32(header);
    return true;
}

UINT32 ftwStoreSize(RawAreaSearch & search, const UINT32 offset)
{
    FtwHeader header;
    if (!readHeader(search.data, offset, header))
        return 0;
    if (header.isSizeUnknown) {
        search.context.msgError(
            FtwMessages::SizeUnknown,
            usprintf("Can not determine FTW store size for candidate at offset %Xh", search.dataOffset + offset),
            search.index);
        return 0;
    }

    const UINT32 headerSize = (UINT32)header.bytes.size();
    const UINT32 availableSize = (UINT32)search.data.size() - offset - headerSize;
    if (header.queueSize <= availableSize)
        return headerSize + (UINT32)header.queueSize;

    // A store can be larger than what its volume has left for it. Only the checksum tells its header from a GUID
    // that is there by chance
    if (header.crc == header.computedCrc || header.isWrittenOver)
        return headerSize + availableSize;
    search.context.msgError(FtwMessages::RunsPastVolume,
                            usprintf("FTW store candidate at offset %Xh can't be parsed: it runs past the end of "
                                     "the volume, and its header checksum is invalid",
                                     search.dataOffset + offset),
                            search.index);
    return 0;
}

static UString stateToUString(const UINT8 state)
{
    if (!(state & EFI_FAULT_TOLERANT_WORKING_BLOCK_INVALID))
        return UString("marked as invalid");
    return state & EFI_FAULT_TOLERANT_WORKING_BLOCK_VALID ? UString("not valid yet") : UString("valid");
}

USTATUS parseFtwStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent)
{
    FtwHeader header;
    if (!readHeader(data, 0, header) || header.isSizeUnknown)
        return U_INVALID_STORE;
    const UByteArray queue = data.mid(header.bytes.size());
    const bool isCut = header.queueSize > (UINT64)queue.size();

    ItemInfo info;
    info.text("State", usprintf("%02Xh, ", header.state) + stateToUString(header.state));
    const bool isValid = info.checksum("Header CRC32", header.crc, header.computedCrc, 8);
    if (header.isWrittenOver)
        info.text("  Not erased", UString("written over the one of a 32-bit header"));
    if (isCut) {
        info.text("Write queue size", usprintf("%" PRIX64 "h, cut at the end of the volume", header.queueSize));
    }
    const UModelIndex index =
        context.model->addItem(localOffset, Types::FtwStore, 0, UString("FTW store"), UString(), info.lines(),
                               header.bytes, queue, UByteArray(), parent);
    if (!isValid)
        context.msgError(FtwMessages::ChecksumInvalid, UString("FTW store header checksum is invalid"), index);
    if (!isCut)
        return U_SUCCESS;
    context.msgError(FtwMessages::CutShort,
                     usprintf("FTW store at offset %Xh is cut at the end of the volume: its write queue is "
                              "%" PRIX64 "h bytes, %Xh fit",
                              localOffset, header.queueSize, (UINT32)queue.size()),
                     index);
    return U_SUCCESS;
}
