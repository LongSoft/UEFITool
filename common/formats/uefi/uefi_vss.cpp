/* uefi_vss.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Stores of UEFI variables (VSS and VSS2).
 */

#include "uefi_vss.h"

#include <algorithm>
#include <vector>

#include "../../bytereader.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../third-party/zlib/zlib.h"
#include "../formats.h"
#include "uefi_secure_boot_keys.h"

#define UNWRITTEN_SIZE 0xFFFFFFFF

extern const UByteArray NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID // AAF32C78-947B-439A-A180-2E144EC37792
    ("\x78\x2C\xF3\xAA\x7B\x94\x9A\x43\xA1\x80\x2E\x14\x4E\xC3\x77\x92");

extern const UByteArray NVRAM_VSS2_STORE_GUID // DDCF3617-3275-4164-98B6-FE85707FFE7D
    ("\x17\x36\xCF\xDD\x75\x32\x64\x41\x98\xB6\xFE\x85\x70\x7F\xFE\x7D");

extern const UByteArray NVRAM_FDC_STORE_GUID // DDCF3616-3275-4164-98B6-FE85707FFE7D
    ("\x16\x36\xCF\xDD\x75\x32\x64\x41\x98\xB6\xFE\x85\x70\x7F\xFE\x7D");

ItemInfo vssAttributesInfo(const UINT32 attributes, const UINT32 digits)
{
    static const std::vector<ItemInfo::BitName> names = {
        { NVRAM_VSS_VARIABLE_NON_VOLATILE, "NonVolatile" },
        { NVRAM_VSS_VARIABLE_BOOTSERVICE_ACCESS, "BootService" },
        { NVRAM_VSS_VARIABLE_RUNTIME_ACCESS, "Runtime" },
        { NVRAM_VSS_VARIABLE_HARDWARE_ERROR_RECORD, "HwErrorRecord" },
        { NVRAM_VSS_VARIABLE_AUTHENTICATED_WRITE_ACCESS, "AuthWrite" },
        { NVRAM_VSS_VARIABLE_TIME_BASED_AUTHENTICATED_WRITE_ACCESS, "TimeBasedAuthWrite" },
        { NVRAM_VSS_VARIABLE_APPEND_WRITE, "AppendWrite" },
        { NVRAM_VSS_VARIABLE_APPLE_DATA_CHECKSUM, "AppleChecksum" },
    };
    ItemInfo info;
    info.bitsByMask("Attributes", attributes, names, digits);
    return info;
}

// The fields both kinds of store have behind their signatures
struct VssStore {
    bool isVss2;
    UString name;
    UINT32 headerSize; // With the zeros that align the first variable
    UINT32 size;
    UINT8 format;
    UINT8 state;
    UINT16 reserved;
    UINT32 reserved1;
};

template <typename HEADER> static void takeFields(const HEADER & header, VssStore & store)
{
    store.headerSize = (UINT32)sizeof(header);
    store.size = header.Size;
    store.format = header.Format;
    store.state = header.State;
    store.reserved = header.Reserved;
    store.reserved1 = header.Reserved1;
}

static const char* vssStoreName(const UINT32 signature)
{
    if (signature == NVRAM_VSS_STORE_SIGNATURE)
        return "VSS store";
    if (signature == NVRAM_APPLE_SVS_STORE_SIGNATURE)
        return "Apple SVS store";
    if (signature == NVRAM_APPLE_NSS_STORE_SIGNATURE)
        return "Apple NSS store";
    return NULL;
}

static bool isVss2Signature(const EFI_GUID & guid)
{
    const UByteArray signature(reinterpret_cast<const char*>(&guid), sizeof(guid));
    return signature == NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID
        || signature == NVRAM_VSS2_STORE_GUID
        || signature == NVRAM_FDC_STORE_GUID;
}

bool readVss2StoreHeader(const ByteReader & reader, const UINT64 offset, VSS2_VARIABLE_STORE_HEADER & header)
{
    return reader.read(offset, header)
        && header.Format == NVRAM_VSS_VARIABLE_STORE_FORMATTED
        && isVss2Signature(header.Signature);
}

static bool isVariableAt(const ByteReader & reader, const UINT64 offset)
{
    UINT16 startId = 0;
    return reader.read(offset, startId) && startId == NVRAM_VSS_VARIABLE_START_ID;
}

// The firmware aligns the variables of VSS2 stores to 4 bytes of their address. Default settings can start 2 bytes
// off that, and then have two zeros in front of the first variable
static UINT32 vss2AlignmentSize(const ByteReader & reader, const UINT64 offset)
{
    UINT16 alignment = 0;
    const bool isZero = reader.read(offset, alignment) && alignment == 0;
    return isZero && isVariableAt(reader, offset + sizeof(alignment)) ? (UINT32)sizeof(alignment) : 0;
}

// Reads the header of a formatted store of either kind
static bool readStore(const ByteReader & reader, const UINT32 offset, VssStore & store)
{
    VSS_VARIABLE_STORE_HEADER header;
    if (!reader.read(offset, header))
        return false;
    const char* name = vssStoreName(header.Signature);
    store.isVss2 = name == NULL;
    if (!store.isVss2) {
        takeFields(header, store);
        store.name = UString(name);
        return store.format == NVRAM_VSS_VARIABLE_STORE_FORMATTED;
    }

    VSS2_VARIABLE_STORE_HEADER vss2Header;
    if (!readVss2StoreHeader(reader, offset, vss2Header))
        return false;
    takeFields(vss2Header, store);
    store.headerSize += vss2AlignmentSize(reader, (UINT64)offset + store.headerSize);
    store.name = UString("VSS2 store");
    return true;
}

struct VssVariable {
    UINT8 subtype;
    UINT8 state;
    UINT8 reserved;
    UINT32 attributes;
    EFI_GUID guid;
    UString name;
    UINT32 headerSize; // With the name
    UINT32 dataSize;
    UINT32 alignmentSize;
    // Of an authenticated variable
    UINT64 monotonicCounter;
    EFI_TIME timestamp;
    UINT32 publicKeyIndex;
    // Of an Apple variable
    UINT32 dataCrc32;
};

// An authenticated variable has its monotonic counter where the others have their sizes. The counter can be zero
// or was never written, and no name and data have such sizes
static bool isAuthenticated(const VSS_VARIABLE_HEADER & header)
{
    const UINT32 attributes = NVRAM_VSS_VARIABLE_AUTHENTICATED_WRITE_ACCESS
        | NVRAM_VSS_VARIABLE_TIME_BASED_AUTHENTICATED_WRITE_ACCESS
        | NVRAM_VSS_VARIABLE_APPEND_WRITE;
    const bool areSizesUnwritten = header.NameSize == UNWRITTEN_SIZE && header.DataSize == UNWRITTEN_SIZE;
    return (header.Attributes & attributes) != 0
        || header.NameSize == 0
        || header.DataSize == 0
        || areSizesUnwritten;
}

// The size of a name in UCS-2 with the zero at its end, or all of the bytes if there is none
static UINT32 sizeUpToZero(const ByteReader & reader, const UINT32 offset, const UINT32 maxSize)
{
    UINT16 letter = 0;
    for (UINT32 size = sizeof(letter); size <= maxSize; size += sizeof(letter)) {
        if (reader.read(offset + size - sizeof(letter), letter) && letter == 0)
            return size;
    }
    return maxSize;
}

// The name of an Intel variable has no size, and ends with a zero in front of the data
static bool readIntelVariable(const UByteArray & variables, const UINT32 offset, VssVariable & variable)
{
    const ByteReader reader(variables);
    VSS_INTEL_VARIABLE_HEADER header;
    if (!reader.read(offset, header)
        || header.TotalSize < sizeof(header)
        || !reader.fits(offset, header.TotalSize))
        return false;
    const UINT32 restSize = header.TotalSize - (UINT32)sizeof(header);
    variable.subtype = Subtypes::IntelVssEntry;
    variable.guid = header.VendorGuid;
    variable.name = uFromUcs2(variables.constData() + offset + sizeof(header), restSize);
    const UINT32 nameSize = sizeUpToZero(reader, offset + (UINT32)sizeof(header), restSize);
    variable.headerSize = (UINT32)sizeof(header) + nameSize;
    variable.dataSize = restSize - nameSize;
    return true;
}

// Takes the fields that all headers with a size of the name have, and reads the name behind the header
template <typename HEADER>
static bool takeVariable(const UByteArray & variables, const UINT32 offset, const HEADER & header,
                         const UINT8 subtype, VssVariable & variable)
{
    const UINT64 nameOffset = (UINT64)offset + sizeof(header);
    if (!ByteReader(variables).fits(nameOffset, (UINT64)header.NameSize + header.DataSize))
        return false;
    variable.subtype = subtype;
    variable.guid = header.VendorGuid;
    variable.name = uFromUcs2(variables.constData() + nameOffset, header.NameSize);
    variable.headerSize = (UINT32)sizeof(header) + header.NameSize;
    variable.dataSize = header.DataSize;
    return true;
}

static bool readSizedVariable(const UByteArray & variables, const UINT32 offset, const bool isVss2,
                              VssVariable & variable)
{
    const ByteReader reader(variables);
    VSS_VARIABLE_HEADER header;
    if (!reader.read(offset, header))
        return false;
    if (isAuthenticated(header)) {
        VSS_AUTH_VARIABLE_HEADER authHeader;
        if (!reader.read(offset, authHeader))
            return false;
        variable.monotonicCounter = authHeader.MonotonicCounter;
        variable.timestamp = authHeader.Timestamp;
        variable.publicKeyIndex = authHeader.PubKeyIndex;
        return takeVariable(variables, offset, authHeader, Subtypes::AuthVssEntry, variable);
    }
    if (!isVss2 && (header.Attributes & NVRAM_VSS_VARIABLE_APPLE_DATA_CHECKSUM)) {
        VSS_APPLE_VARIABLE_HEADER appleHeader;
        if (!reader.read(offset, appleHeader))
            return false;
        variable.dataCrc32 = appleHeader.DataCrc32;
        return takeVariable(variables, offset, appleHeader, Subtypes::AppleVssEntry, variable);
    }
    return takeVariable(variables, offset, header, Subtypes::StandardVssEntry, variable);
}

// The variables of VSS2 stores are aligned to 4 bytes, but those of stores with default settings aren't
static UINT32 alignmentSize(const ByteReader & reader, const UINT32 offset, const UINT32 size)
{
    if (isVariableAt(reader, (UINT64)offset + size))
        return 0;
    return std::min<UINT32>(ALIGN4(size), (UINT32)reader.size() - offset) - size;
}

// Reads the variable whose start ID is at the offset, and that has to end in front of the end of the variables
static bool readVariable(const UByteArray & variables, const UINT32 offset, const bool isVss2,
                         VssVariable & variable)
{
    const ByteReader reader(variables);
    VSS_INTEL_VARIABLE_HEADER header; // The shortest of them all
    if (!reader.read(offset, header))
        return false;
    variable.state = header.State;
    variable.reserved = header.Reserved;
    variable.attributes = header.Attributes;
    variable.alignmentSize = 0;
    const bool isIntelState =
        header.State == NVRAM_VSS_INTEL_VARIABLE_VALID || header.State == NVRAM_VSS_INTEL_VARIABLE_INVALID;
    if (!isVss2 && isIntelState)
        return readIntelVariable(variables, offset, variable);
    if (!readSizedVariable(variables, offset, isVss2, variable))
        return false;
    if (isVss2)
        variable.alignmentSize = alignmentSize(reader, offset, variable.headerSize + variable.dataSize);
    return true;
}

static UINT32 fullSize(const VssVariable & variable)
{
    return variable.headerSize + variable.dataSize + variable.alignmentSize;
}

static void reportStore(RawAreaSearch & search, const VssStore & store, const UINT32 offset,
                        const UString & reason)
{
    search.context.msgError(
        VssMessages::SizeInvalid,
        store.name + usprintf(" candidate at offset %Xh can't be parsed: ", search.dataOffset + offset) + reason,
        search.index);
}

// The size of a store whose own was never written: it ends with the blank bytes behind its last variable, where
// the next store starts. A header with nothing behind it belongs to an unused store and has no message
static UINT32 unwrittenStoreSize(RawAreaSearch & search, const VssStore & store, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    UINT32 end = offset + store.headerSize;
    if (!isVariableAt(reader, end)) {
        const bool hasNext = reader.fits(end, sizeof(UINT16));
        if (hasNext && !isFilledWith(reader, end, sizeof(UINT16), ERASED_BYTE))
            reportStore(search, store, offset, UString("its size was never written"));
        return 0;
    }
    if (search.isCovered(CoveringFormats::VssStore, offset))
        return 0;

    while (isVariableAt(reader, end)) {
        VssVariable variable;
        if (!readVariable(search.data, end, store.isVss2, variable)) {
            search.covered.ends[CoveringFormats::VssStore] = end;
            search.context.msgError(
                VssMessages::Unreadable,
                store.name
                    + usprintf(" candidate at offset %Xh can't be parsed: its size was never "
                               "written, and its entry at offset %Xh doesn't fit in the volume",
                               search.dataOffset + offset, end - offset),
                search.index);
            return 0;
        }
        end += fullSize(variable);
    }
    while (end < (UINT32)search.data.size() && (UINT8)search.data.at(end) == ERASED_BYTE)
        end++;
    return end - offset;
}

UINT32 vssStoreSizeInVolume(RawAreaSearch & search, const UINT32 offset)
{
    VssStore store;
    if (!readStore(search.reader, offset, store))
        return 0;
    const UINT32 restSize = (UINT32)search.data.size() - offset;
    if (store.size > store.headerSize && store.size <= restSize)
        return store.size;
    // The stores in an FDC store were copied from a larger volume, and keep the sizes they have there
    if (store.size > restSize && search.context.model->type(search.index) == Types::FdcStore)
        return restSize;
    if (store.size == UNWRITTEN_SIZE)
        return unwrittenStoreSize(search, store, offset);

    if (store.size <= store.headerSize)
        reportStore(search, store, offset, usprintf("its size %Xh is too small", store.size));
    else {
        reportStore(search, store, offset,
                    usprintf("its size %Xh is larger than the rest of the volume", store.size));
    }
    return 0;
}

// A signature alone also turns up in code and data, so a variable has to start right behind the header
UINT32 vssStoreSize(RawAreaSearch & search, const UINT32 offset)
{
    VssStore store;
    if (!readStore(search.reader, offset, store)
        || store.size <= store.headerSize
        || !search.reader.fits(offset, store.size)
        || !isVariableAt(search.reader, (UINT64)offset + store.headerSize))
        return 0;
    return store.size;
}

// The trailer has to leave room for the header, or it could be one that the fields of the header look like
static bool readTrailer(const UByteArray & data, const VssStore & store, VSS_STORE_TRAILER & trailer)
{
    if (store.size <= store.headerSize + sizeof(trailer) || (store.reserved1 >> 16) != sizeof(trailer))
        return false;
    return ByteReader(data).read(store.size - sizeof(trailer), trailer)
        && trailer.Signature == NVRAM_VSS_TRAILER_SIGNATURE
        && trailer.Size == sizeof(trailer);
}

static bool isValid(const VssVariable & variable, const bool isVss2)
{
    return variable.state == NVRAM_VSS_VARIABLE_HEADER_VALID
        || variable.state == NVRAM_VSS_VARIABLE_ADDED
        || (!isVss2 && variable.state == NVRAM_VSS_INTEL_VARIABLE_VALID);
}

static void addVariable(ParserContext & context, const UByteArray & variables, const UINT32 offset,
                        const bool isVss2, const VssVariable & variable, const UModelIndex & storeIndex)
{
    const UByteArray header = variables.mid(offset, variable.headerSize);
    const UByteArray body = variables.mid(offset + variable.headerSize, variable.dataSize);
    bool isDataValid = true;
    ItemInfo info;
    if (!variable.name.isEmpty())
        info.text("Variable name", variable.name);
    info.text("Variable GUID", guidToUString(variable.guid, false));
    info.hex("State", variable.state, 2);
    info.hex("Reserved", variable.reserved, 2);
    info.add(vssAttributesInfo(variable.attributes));
    if (variable.subtype == Subtypes::AuthVssEntry) {
        info.hex("Monotonic counter", variable.monotonicCounter);
        info.text("Timestamp", efiTimeToUString(variable.timestamp));
        info.number("Public key index", variable.publicKeyIndex);
    }
    else if (variable.subtype == Subtypes::AppleVssEntry) {
        const UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const UINT8*>(body.constData()), (uInt)body.size());
        isDataValid = info.checksum("Data checksum", variable.dataCrc32, crc, 8);
    }

    const bool isInUse = isValid(variable, isVss2);
    UINT8 subtype = Subtypes::InvalidVssEntry;
    UString name("Invalid");
    UString text;
    if (isInUse) {
        subtype = variable.subtype;
        name = guidToUString(variable.guid);
        text = variable.name;
    }
    const UModelIndex index = context.model->addItem(offset, Types::VssEntry, subtype, name, text, info.lines(),
                                                     header, body, UByteArray(), storeIndex);
    if (variable.alignmentSize > 0) {
        const UINT32 end = offset + variable.headerSize + variable.dataSize;
        context.model->setAlignmentBytes(index, variables.mid(end, variable.alignmentSize));
    }
    // Nothing reads the data of a deleted variable any more
    if (isInUse && !isDataValid)
        context.msgError(VssMessages::DataChecksumInvalid, UString("VSS entry data checksum is invalid"), index);
    parseSecureBootKeyVariable(context, text, index);
}

USTATUS parseVssStore(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent)
{
    VssStore store;
    if (!readStore(ByteReader(data), 0, store))
        return U_INVALID_STORE;
    VSS_STORE_TRAILER trailer = { };
    const bool hasTrailer = readTrailer(data, store, trailer);
    const UINT32 trailerSize = hasTrailer ? (UINT32)sizeof(trailer) : 0;
    const UByteArray variables = data.left((UINT32)data.size() - trailerSize);

    ItemInfo info;
    info.hex("Format", store.format, 2);
    info.hex("State", store.state, 2);
    info.hex("Reserved", store.reserved, 2);
    info.hex("Reserved1", store.reserved1, 4);
    if (hasTrailer) {
        info.text("Trailer", "$EVS");
        info.hex("SKU ID", trailer.SkuId);
        info.number("Default ID", store.reserved);
    }
    const UINT8 type = store.isVss2 ? Types::Vss2Store : Types::VssStore;
    const UModelIndex index = context.model->addItem(localOffset, type, 0, store.name, UString(), info.lines(),
                                                     data.left(store.headerSize), variables.mid(store.headerSize),
                                                     data.mid(variables.size()), parent);

    UINT32 offset = store.headerSize;
    while (isVariableAt(ByteReader(variables), offset) && !context.hasMaxItems(index)) {
        VssVariable variable;
        if (!readVariable(variables, offset, store.isVss2, variable)) {
            context.msgError(VssMessages::EntryCutShort,
                             usprintf("VSS entry at offset %Xh doesn't fit in its store", offset), index);
            break;
        }
        addVariable(context, variables, offset, store.isVss2, variable, index);
        offset += fullSize(variable);
    }
    addStoreRest(context.model, offset, variables.mid(offset), index);
    return U_SUCCESS;
}
