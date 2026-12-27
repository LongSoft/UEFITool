/* amd_microcode.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of AMD microcode updates.
 */

#include "amd_microcode.h"

#include <cstring>

#include "../../basetypes.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../wantedsamples.h"
#include "../uefi/uefi_file.h"

// The size of the updates of the families whose headers give none, by the byte of the processor signature that
// holds the extended family and model. The first range that holds the byte counts, and the third one takes in the
// older families as well
static const struct {
    UINT8 first;
    UINT8 last;
    UINT32 size;
} AMD_MICROCODE_FAMILY_SIZES[] = {
    // clang-format off
    { 0x50, 0x50, 0x620 },
    { 0x58, 0x58, 0x567 },
    { 0x00, 0x67, 0xA20 },
    { 0x68, 0x69, 0x980 },
    { 0x70, 0x70, 0xD60 },
    { 0x73, 0x73, 0xD60 },
    { 0x80, 0x83, 0xC80 },
    { 0x85, 0x8A, 0xC80 },
    { 0xA0, 0xA7, 0x15C0 },
    { 0xAA, 0xAA, 0x15C0 },
    { 0xB4, 0xB4, 0x3820 },
    // clang-format on
};

// The fields of a date
enum AmdMicrocodeDateField { DateYear, DateMonth, DateDay };

// Headers of updates that hold a wrong date, with the value of the field in the header and the right one
static const struct {
    UINT32 cpuId;
    UINT32 revision;
    AmdMicrocodeDateField field;
    UINT16 wrong;
    UINT16 right;
} AMD_MICROCODE_DATE_FIXES[] = {
    // clang-format off
    { 0x00800F11, 0x08001105, DateYear,  0x2016, 0x2017 },
    { 0x00300F10, 0x03000027, DateMonth, 0x13,   0x12 },
    { 0x00730F01, 0x07030106, DateMonth, 0x09,   0x02 },
    { 0x00730F01, 0x07030106, DateDay,   0x02,   0x09 },
    // clang-format on
};

UINT32 amdMicrocodeGetDataSize(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    if (ucodeHeader->LoaderID < AMD_MICROCODE_LOADER_ID_LARGE_DATA)
        return ucodeHeader->DataSize;
    const UINT32 units = ((UINT32)ucodeHeader->InitializationFlag << 8) | ucodeHeader->DataSize;
    return units * AMD_MICROCODE_DATA_SIZE_UNIT;
}

UINT32 amdMicrocodeGetSize(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    const UINT32 dataSize = amdMicrocodeGetDataSize(ucodeHeader);
    if (dataSize == AMD_MICROCODE_DATA_SIZE_LARGE)
        return AMD_MICROCODE_SIZE_LARGE;
    if (dataSize == AMD_MICROCODE_DATA_SIZE_SMALL)
        return AMD_MICROCODE_SIZE_SMALL;
    if (dataSize != 0)
        return dataSize;

    const UINT8 family = (UINT8)(amdMicrocodeGetCpuId(ucodeHeader) >> 16);
    for (size_t i = 0; i < sizeof(AMD_MICROCODE_FAMILY_SIZES) / sizeof(AMD_MICROCODE_FAMILY_SIZES[0]); i++) {
        if (family >= AMD_MICROCODE_FAMILY_SIZES[i].first && family <= AMD_MICROCODE_FAMILY_SIZES[i].last)
            return AMD_MICROCODE_FAMILY_SIZES[i].size;
    }
    return 0;
}

UINT32 amdMicrocodeGetCpuId(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    // The high byte of the short form holds the extended family and model, the low byte the model and stepping
    const UINT32 extended = (UINT8)(ucodeHeader->ProcessorSignature >> 8);
    const UINT32 modelAndStepping = (UINT8)ucodeHeader->ProcessorSignature;
    return (extended << 16) | (AMD_CPUID_BASE_FAMILY << 8) | modelAndStepping;
}

// A field of the date in the header, or the right value where the header of the update is known to be wrong
static UINT16 correctedDate(const AMD_MICROCODE_HEADER* ucodeHeader, const AmdMicrocodeDateField field,
                            const UINT16 value)
{
    const UINT32 cpuId = amdMicrocodeGetCpuId(ucodeHeader);
    for (size_t i = 0; i < sizeof(AMD_MICROCODE_DATE_FIXES) / sizeof(AMD_MICROCODE_DATE_FIXES[0]); i++) {
        const bool sameUpdate = AMD_MICROCODE_DATE_FIXES[i].cpuId == cpuId
            && AMD_MICROCODE_DATE_FIXES[i].revision == ucodeHeader->UpdateRevision;
        if (sameUpdate && AMD_MICROCODE_DATE_FIXES[i].field == field && AMD_MICROCODE_DATE_FIXES[i].wrong == value)
            return AMD_MICROCODE_DATE_FIXES[i].right;
    }
    return value;
}

UINT16 amdMicrocodeGetYear(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    return correctedDate(ucodeHeader, DateYear, ucodeHeader->DateYear);
}

UINT8 amdMicrocodeGetMonth(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    return (UINT8)correctedDate(ucodeHeader, DateMonth, ucodeHeader->DateMonth);
}

UINT8 amdMicrocodeGetDay(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    return (UINT8)correctedDate(ucodeHeader, DateDay, ucodeHeader->DateDay);
}

UINT32 amdMicrocodeTagSize(const ByteReader & reader, const UINT64 offset)
{
    UINT8 tag[AMD_MICROCODE_TAG_SIZE];
    const bool isTag = reader.read(offset, tag) && memcmp(tag, AMD_MICROCODE_TAG, sizeof(tag)) == 0;
    return isTag ? AMD_MICROCODE_TAG_SIZE : 0;
}

#define BCD_DIGIT_BITS 4 // A digit of a BCD number is a hexadecimal one
#define BCD_LAST_DIGIT 9

// Whether a value lies in a range and is BCD, each of its hexadecimal digits up to 9
static bool isBcdInRange(const UINT32 value, const UINT32 first, const UINT32 last)
{
    if (value < first || value > last)
        return false;
    for (UINT32 digits = value; digits != 0; digits >>= BCD_DIGIT_BITS) {
        if (digits % (1u << BCD_DIGIT_BITS) > BCD_LAST_DIGIT)
            return false;
    }
    return true;
}

bool amdMicrocodeHeaderValid(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    const bool dateValid = isBcdInRange(amdMicrocodeGetDay(ucodeHeader), 1, AMD_MICROCODE_LAST_DAY)
        && isBcdInRange(amdMicrocodeGetMonth(ucodeHeader), 1, AMD_MICROCODE_LAST_MONTH)
        && isBcdInRange(amdMicrocodeGetYear(ucodeHeader), AMD_MICROCODE_FIRST_YEAR, AMD_MICROCODE_LAST_YEAR);
    if (!dateValid)
        return false;

    // An update for no processor has one of the sizes of older loaders
    const UINT32 dataSize = amdMicrocodeGetDataSize(ucodeHeader);
    const bool olderLoaderSize =
        dataSize == AMD_MICROCODE_DATA_SIZE_SMALL || dataSize == AMD_MICROCODE_DATA_SIZE_LARGE;
    if (ucodeHeader->ProcessorSignature == 0 && !olderLoaderSize)
        return false;

    if ((UINT8)(ucodeHeader->LoaderID >> 8) != AMD_MICROCODE_LOADER_ID_HIGH_BYTE)
        return false;
    const bool northBridgeValid =
        ucodeHeader->NorthBridgeVEN_ID == 0 || ucodeHeader->NorthBridgeVEN_ID == AMD_PCI_VENDOR_ID;
    const bool southBridgeValid =
        ucodeHeader->SouthBridgeVEN_ID == 0 || ucodeHeader->SouthBridgeVEN_ID == AMD_PCI_VENDOR_ID;
    if (!northBridgeValid || !southBridgeValid || ucodeHeader->BiosApiRevision > 1)
        return false;
    const bool reservedValid = ucodeHeader->Reserved_1E == ucodeHeader->Reserved_1F
        && (ucodeHeader->Reserved_1E == 0 || ucodeHeader->Reserved_1E == AMD_MICROCODE_RESERVED_OTHER);
    if (!reservedValid)
        return false;
    return ucodeHeader->LoadControl <= AMD_MICROCODE_LOAD_CONTROL_MAX
        || ucodeHeader->LoadControl == AMD_MICROCODE_LOAD_CONTROL_OTHER;
}

USTATUS searchForAmdMicrocode(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    UModelIndex fileIndex = model->parent(index);
    // The image in a raw section is an item of its own
    if (model->type(index) == Types::ExecutableImage && model->type(fileIndex) == Types::Section)
        fileIndex = model->parent(fileIndex);
    if (!fileIndex.isValid()) {
        return U_INVALID_PARAMETER;
    }

    if (model->type(fileIndex) != Types::File) {
        return U_INVALID_PARAMETER;
    }

    UByteArray fileHeader = model->header(fileIndex);
    if ((UINT32)fileHeader.size() < sizeof(EFI_GUID)) {
        return U_INVALID_PARAMETER;
    }

    USTATUS status = U_ITEM_NOT_FOUND;

    // A file named by its GUID isn't UEFI PI, so UEFIFind's default mode leaves the microcode in it whole
    UByteArray fileGuid = UByteArray(fileHeader.constData(), sizeof(EFI_GUID));
    if (!context.nonPiParsing || fileGuid != AMD_MICROCODE_FILE_GUID) {
        return status;
    }

    UByteArray body = model->body(index);
    UINT32 dataSize = (UINT32)body.size();
    if (dataSize < sizeof(AMD_MICROCODE_HEADER)) {
        return U_INVALID_PARAMETER;
    }

    // Patches become children of the image section, bytes between them become padding
    const UINT32 headerSize = model->headerSize(index);
    UINT32 paddingOffset = 0;
    const ByteReader reader(body);
    for (UINT32 offset = 0; offset <= dataSize - sizeof(AMD_MICROCODE_HEADER); offset++) {
        const UINT32 tagSize = amdMicrocodeTagSize(reader, offset);
        AMD_MICROCODE_HEADER ucodeHeader;
        if (!reader.read((UINT64)offset + tagSize, ucodeHeader) || !amdMicrocodeHeaderValid(&ucodeHeader)) {
            continue;
        }
        UINT32 microcodeSize = amdMicrocodeGetSize(&ucodeHeader);
        if (microcodeSize < sizeof(AMD_MICROCODE_HEADER) || (UINT64)tagSize + microcodeSize > dataSize - offset) {
            continue;
        }
        microcodeSize += tagSize;

        if (offset > paddingOffset) {
            UByteArray padding = body.mid(paddingOffset, offset - paddingOffset);
            addPadding(model, headerSize + paddingOffset, padding, index);
        }
        UModelIndex microcodeIndex;
        if (parseAmdMicrocodeHeader(context, body.mid(offset, microcodeSize), headerSize + offset, index,
                                    microcodeIndex)) {
            continue;
        }

        // Several patches can follow each other, keep scanning after this one
        status = U_SUCCESS;
        paddingOffset = offset + microcodeSize;
        offset = paddingOffset - 1;
    }

    // Padding after the last patch, only if any were found, so other images stay without children
    if (status == U_SUCCESS && paddingOffset < dataSize) {
        UByteArray padding = body.mid(paddingOffset);
        addPadding(model, headerSize + paddingOffset, padding, index);
    }

    return status;
}

USTATUS parseAmdMicrocodeHeader(ParserContext & context, const UByteArray & microcode, const UINT32 localOffset,
                                const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    // We have enough data to fit the header
    const ByteReader reader(microcode);
    const UINT32 tagSize = amdMicrocodeTagSize(reader, 0);
    AMD_MICROCODE_HEADER ucodeHeader;
    if (!reader.read(tagSize, ucodeHeader)) {
        return U_INVALID_MICROCODE;
    }

    if (!amdMicrocodeHeaderValid(&ucodeHeader)) {
        return U_INVALID_MICROCODE;
    }

    // We have enough data to fit the whole TotalSize, and the microcode isn't smaller than its own header
    UINT32 microcodeSize = amdMicrocodeGetSize(&ucodeHeader);
    if (microcodeSize < sizeof(AMD_MICROCODE_HEADER)
        || (UINT64)microcode.size() < (UINT64)tagSize + microcodeSize) {
        return U_INVALID_MICROCODE;
    }

    // Add info
    ItemInfo info;
    info.text("Date",
              usprintf("%02X.%02X.%04x", amdMicrocodeGetDay(&ucodeHeader), amdMicrocodeGetMonth(&ucodeHeader),
                       amdMicrocodeGetYear(&ucodeHeader)));
    info.hex("CPU signature", ucodeHeader.ProcessorSignature, 8);
    info.hex("Revision", ucodeHeader.UpdateRevision, 8);
    if (tagSize != 0)
        info.text("Tag", AMD_MICROCODE_TAG);

    // Add tree item
    index = model->addItem(localOffset, Types::AmdMicrocode, 0, UString("AMD microcode"), UString(), info.lines(),
                           microcode.left(tagSize), microcode.mid(tagSize, microcodeSize), UByteArray(), parent);
    noteAmdProcessor(context, ucodeHeader.ProcessorSignature, amdMicrocodeGetCpuId(&ucodeHeader), index);

    // No need to parse the body further for now
    return U_SUCCESS;
}
