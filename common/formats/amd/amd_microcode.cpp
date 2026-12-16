#include "amd_microcode.h"

#include <cstring>

#include "../../basetypes.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"

UINT32 amdMicrocodeGetDataSize(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    if (ucodeHeader->LoaderID >= 0x8005) {
        return ((ucodeHeader->InitializationFlag << 8) | ucodeHeader->DataSize) * 0x10;
    }

    return ucodeHeader->DataSize;
}

UINT32 amdMicrocodeGetSize(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    UINT32 microcodeDataLen = amdMicrocodeGetDataSize(ucodeHeader);
    UINT32 cpuIdByte = (amdMicrocodeGetCpuId(ucodeHeader) >> 16) & 0xFF;
    UINT32 microcodeLen = 0;

    if (microcodeDataLen == 0x20) {
        microcodeLen = 0x3C0;
    }
    else if (microcodeDataLen == 0x10) {
        microcodeLen = 0x200;
    }
    else if (microcodeDataLen) {
        microcodeLen = microcodeDataLen;
    }
    else if (cpuIdByte == 0x50) {
        microcodeLen = 0x620;
    }
    else if (cpuIdByte == 0x58) {
        microcodeLen = 0x567;
    }
    else if (cpuIdByte == 0x60
             || cpuIdByte == 0x61
             || cpuIdByte == 0x63
             || cpuIdByte == 0x66
             || cpuIdByte <= 0x67) {
        microcodeLen = 0xA20;
    }
    else if (cpuIdByte == 0x68 || cpuIdByte == 0x69) {
        microcodeLen = 0x980;
    }
    else if (cpuIdByte == 0x70 || cpuIdByte == 0x73) {
        microcodeLen = 0xD60;
    }
    else if ((cpuIdByte >= 0x80 && cpuIdByte <= 0x83) || (cpuIdByte >= 0x85 && cpuIdByte <= 0x8A)) {
        microcodeLen = 0xC80;
    }
    else if ((cpuIdByte >= 0xA0 && cpuIdByte <= 0xA7) || cpuIdByte == 0xAA) {
        microcodeLen = 0x15C0;
    }
    else if (cpuIdByte == 0xB4) {
        microcodeLen = 0x3820;
    }

    return microcodeLen;
}

UINT32 amdMicrocodeGetCpuId(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    return (((ucodeHeader->ProcessorSignature >> 8) & 0xFF) << 16)
        | (0x0f << 8)
        | (ucodeHeader->ProcessorSignature & 0xff);
}

UINT16 amdMicrocodeGetYear(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    if (amdMicrocodeGetCpuId(ucodeHeader) == 0x00800F11
        && ucodeHeader->UpdateRevision == 0x8001105
        && ucodeHeader->DateYear == 0x2016) {
        return 0x2017;
    }

    return ucodeHeader->DateYear;
}

UINT8 amdMicrocodeGetMonth(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    if (amdMicrocodeGetCpuId(ucodeHeader) == 0x00300F10
        && ucodeHeader->UpdateRevision == 0x3000027
        && ucodeHeader->DateMonth == 0x13) {
        return 0x12;
    }
    else if (amdMicrocodeGetCpuId(ucodeHeader) == 0x00730F01
             && ucodeHeader->UpdateRevision == 0x7030106
             && ucodeHeader->DateMonth == 0x09) {
        return 0x02;
    }

    return ucodeHeader->DateMonth;
}

UINT8 amdMicrocodeGetDay(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    if (amdMicrocodeGetCpuId(ucodeHeader) == 0x00730F01
        && ucodeHeader->UpdateRevision == 0x7030106
        && ucodeHeader->DateDay == 0x02) {
        return 0x09;
    }

    return ucodeHeader->DateDay;
}

UINT32 amdMicrocodeTagSize(const ByteReader & reader, const UINT64 offset)
{
    UINT8 tag[AMD_MICROCODE_TAG_SIZE];
    const bool isTag = reader.read(offset, tag) && memcmp(tag, AMD_MICROCODE_TAG, sizeof(tag)) == 0;
    return isTag ? AMD_MICROCODE_TAG_SIZE : 0;
}

bool amdMicrocodeHeaderValid(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    UINT8 DateDay = amdMicrocodeGetDay(ucodeHeader);
    UINT8 DateMonth = amdMicrocodeGetMonth(ucodeHeader);
    UINT16 DateYear = amdMicrocodeGetYear(ucodeHeader);

    // Check day to be in 0x01-0x09, 0x10-0x19, 0x20-0x29, 0x30-0x31
    if (DateDay < 0x01
        || (DateDay > 0x09 && DateDay < 0x10)
        || (DateDay > 0x19 && DateDay < 0x20)
        || (DateDay > 0x29 && DateDay < 0x30)
        || DateDay > 0x31) {
        return FALSE;
    }

    // Check month to be in 0x01-0x09, 0x10-0x12
    if (DateMonth < 0x01 || (DateMonth > 0x09 && DateMonth < 0x10) || DateMonth > 0x12) {
        return FALSE;
    }

    // Check year to be in 0x2001-0x2009, 0x2010-0x2019, 0x2020-0x2029
    if (DateYear < 0x2001
        || (DateYear > 0x2009 && DateYear < 0x2010)
        || (DateYear > 0x2019 && DateYear < 0x2020)
        || (DateYear > 0x2029)) {
        return FALSE;
    }

    UINT32 microcodeDataLen = amdMicrocodeGetDataSize(ucodeHeader);
    UINT32 cpuId = amdMicrocodeGetCpuId(ucodeHeader);

    if (cpuId == 0x00000F00 && microcodeDataLen != 0x10 && microcodeDataLen != 0x20) {
        return FALSE;
    }

    if (((ucodeHeader->LoaderID >> 8) & 0xFF) != 0x80) {
        return FALSE;
    }

    if (ucodeHeader->NorthBridgeVEN_ID != 0x0000 && ucodeHeader->NorthBridgeVEN_ID != 0x1022) {
        return FALSE;
    }

    if (ucodeHeader->SouthBridgeVEN_ID != 0x0000 && ucodeHeader->SouthBridgeVEN_ID != 0x1022) {
        return FALSE;
    }

    if (ucodeHeader->BiosApiRevision != 0x00 && ucodeHeader->BiosApiRevision != 0x01) {
        return FALSE;
    }

    if (ucodeHeader->LoadControl > 0x0F && ucodeHeader->LoadControl != 0xAA) {
        return FALSE;
    }

    return TRUE;
}

USTATUS searchForAmdMicrocode(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    UModelIndex fileIndex = model->parent(index);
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
                           microcode.left(tagSize), microcode.mid(tagSize, microcodeSize), UByteArray(), Fixed,
                           parent);

    // No need to parse the body further for now
    return U_SUCCESS;
}
