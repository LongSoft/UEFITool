/* uefi_file.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the files of firmware volumes.
 */

#include "uefi_file.h"

#include "../../rawarea.h"
#include "../../bytereader.h"
#include <map>
#include <set>
#include <algorithm>
#include <iostream>
#include <iterator>
#include "uefi_acpi.h"
#include "uefi_pe.h"
#include "../hp/hp_rom_layout.h"
#include "../insyde/insyde_key_file.h"
#include "../phoenix/phoenix_cmos_map.h"
#include "../phoenix/phoenix_key_file.h"
#include "../phoenix/phoenix_hash_file.h"
#include "uefi_secure_boot_keys.h"
#include "uefi_startup_ap.h"
#include "../../iteminfo.h"
#include "../../records.h"
#include "../../types.h"
#include "../../updatepackage.h"
#include "../../utility.h"
#include "../../nvramparser.h"
#include "uefi_volume.h"
#include "uefi_section.h"
#include "../ami/ami_nvar.h"
#include "../../parsercontext.h"

// PEI apriori file
extern const UByteArray EFI_PEI_APRIORI_FILE_GUID // 1B45CC0A-156A-428A-AF62-49864DA0E6E6
    ("\x0A\xCC\x45\x1B\x6A\x15\x8A\x42\xAF\x62\x49\x86\x4D\xA0\xE6\xE6", 16);
// DXE apriori file
extern const UByteArray EFI_DXE_APRIORI_FILE_GUID // FC510EE7-FFDC-11D4-BD41-0080C73C8881
    ("\xE7\x0E\x51\xFC\xDC\xFF\xD4\x11\xBD\x41\x00\x80\xC7\x3C\x88\x81", 16);
// Volume top file
extern const UByteArray EFI_FFS_VOLUME_TOP_FILE_GUID // 1BA0062E-C779-4582-8566-336AE8F78F09
    ("\x2E\x06\xA0\x1B\x79\xC7\x82\x45\x85\x66\x33\x6A\xE8\xF7\x8F\x09", 16);
// Padding file GUID
extern const UByteArray EFI_FFS_PAD_FILE_GUID // E4536585-7909-4A60-B5C6-ECDEA6EBFB54
    ("\x85\x65\x53\xE4\x09\x79\x60\x4A\xB5\xC6\xEC\xDE\xA6\xEB\xFB\x54", 16);
// AMI DXE core file
extern const UByteArray AMI_CORE_DXE_GUID // 5AE3F37E-4EAE-41AE-8240-35465B5E81EB
    ("\x7E\xF3\xE3\x5A\xAE\x4E\xAE\x41\x82\x40\x35\x46\x5B\x5E\x81\xEB", 16);
// EDK2 DXE core file
extern const UByteArray EFI_DXE_CORE_GUID // D6A2CB7F-6A18-4E2F-B43B-9920A733700A
    ("\x7F\xCB\xA2\xD6\x18\x6A\x2F\x4E\xB4\x3B\x99\x20\xA7\x33\x70\x0A", 16);
// AMD compressed raw file
extern const UByteArray AMD_COMPRESSED_RAW_FILE_GUID // 20BC8AC9-94D1-4208-AB28-5D673FD73487
    ("\xC9\x8A\xBC\x20\xD1\x94\x08\x42\xAB\x28\x5D\x67\x3F\xD7\x34\x87", 16);
// TE/PE files containing AMD microcode
extern const UByteArray AMD_MICROCODE_FILE_GUID // DE3E049C-A218-4891-8658-5FC0FA84C788
    ("\x9C\x04\x3E\xDE\x18\xA2\x91\x48\x86\x58\x5F\xC0\xFA\x84\xC7\x88", 16);
// AMI ROM Hole files
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_0 // 05CA01FC-0FC1-11DC-9011-00173153EBA8
    ("\xFC\x01\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_1 // 05CA01FD-0FC1-11DC-9011-00173153EBA8
    ("\xFD\x01\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_2 // 05CA01FE-0FC1-11DC-9011-00173153EBA8
    ("\xFE\x01\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_3 // 05CA01FF-0FC1-11DC-9011-00173153EBA8
    ("\xFF\x01\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_4 // 05CA0200-0FC1-11DC-9011-00173153EBA8
    ("\x00\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_5 // 05CA0201-0FC1-11DC-9011-00173153EBA8
    ("\x01\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_6 // 05CA0202-0FC1-11DC-9011-00173153EBA8
    ("\x02\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_7 // 05CA0203-0FC1-11DC-9011-00173153EBA8
    ("\x03\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_8 // 05CA0204-0FC1-11DC-9011-00173153EBA8
    ("\x04\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_9 // 05CA0205-0FC1-11DC-9011-00173153EBA8
    ("\x05\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_10 // 05CA0206-0FC1-11DC-9011-00173153EBA8
    ("\x06\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_11 // 05CA0207-0FC1-11DC-9011-00173153EBA8
    ("\x07\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_12 // 05CA0208-0FC1-11DC-9011-00173153EBA8
    ("\x08\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_13 // 05CA0209-0FC1-11DC-9011-00173153EBA8
    ("\x09\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_14 // 05CA020A-0FC1-11DC-9011-00173153EBA8
    ("\x0A\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_15 // 05CA020B-0FC1-11DC-9011-00173153EBA8
    ("\x0B\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
const UINT8 ffsAlignmentTable[] = { 0, 4, 7, 9, 10, 12, 15, 16 };
const UINT8 ffsAlignment2Table[] = { 17, 18, 19, 20, 21, 22, 23, 24 };
// Reads the header of a file that fits into the data and has a right header checksum
bool readValidFileHeader(const ByteReader & reader, const UINT64 offset, EFI_FFS_FILE_HEADER & header)
{
    if (!reader.read(offset, header))
        return false;
    const UINT32 fileSize = uint24ToUint32(header.Size);
    if (fileSize < sizeof(header) || !reader.fits(offset, fileSize))
        return false;
    // The checksum leaves out the one of the body and the state
    EFI_FFS_FILE_HEADER summed = header;
    summed.IntegrityCheck.Checksum.File = 0;
    summed.State = 0;
    return calculateSum8(reinterpret_cast<const UINT8*>(&summed), sizeof(summed)) == 0;
}

bool isBodyOfRawFile(const ByteReader & reader, const UINT32 offset, const UINT32 size)
{
    EFI_FFS_FILE_HEADER header;
    return offset >= sizeof(header)
        && readValidFileHeader(reader, offset - sizeof(header), header)
        && header.Type == EFI_FV_FILETYPE_RAW
        && uint24ToUint32(header.Size) >= sizeof(header) + (UINT64)size;
}

// Version 3 keeps the size of a large file in a field behind the header. Lenovo did the same in volumes of version
// 2 and revision 2, with a field of 32 bits
static bool hasExtendedSize(const UINT8 attributes, const UINT8 ffsVersion, const UINT8 volumeRevision)
{
    if ((attributes & FFS_ATTRIB_LARGE_FILE) == 0)
        return false;
    return ffsVersion == FFS_VERSION_3 || (ffsVersion == FFS_VERSION_2 && volumeRevision == 2);
}

UINT32 getFileSize(const UByteArray & volume, const UINT32 fileOffset, const UINT8 ffsVersion,
                   const UINT8 revision)
{
    const ByteReader reader(volume);
    EFI_FFS_FILE_HEADER fileHeader;
    if (!reader.read(fileOffset, fileHeader))
        return 0;
    if (ffsVersion != FFS_VERSION_2 && ffsVersion != FFS_VERSION_3)
        return 0;
    if (!hasExtendedSize(fileHeader.Attributes, ffsVersion, revision))
        return uint24ToUint32(fileHeader.Size);
    if (ffsVersion == FFS_VERSION_2) {
        EFI_FFS_FILE_HEADER2_LENOVO fileHeader2Lenovo;
        if (!reader.read(fileOffset, fileHeader2Lenovo))
            return 0;
        return fileHeader2Lenovo.ExtendedSize;
    }
    EFI_FFS_FILE_HEADER2 fileHeader2;
    if (!reader.read(fileOffset, fileHeader2))
        return 0;
    // No image holds a file of 4 GB, and the low half of such a size can look like that of a smaller one
    if (fileHeader2.ExtendedSize > UINT32_MAX)
        return 0;
    return (UINT32)fileHeader2.ExtendedSize;
}

UINT32 fileHeaderSize(const UINT8 attributes, const UINT8 ffsVersion, const UINT8 volumeRevision)
{
    if (!hasExtendedSize(attributes, ffsVersion, volumeRevision))
        return sizeof(EFI_FFS_FILE_HEADER);
    if (ffsVersion == FFS_VERSION_2)
        return sizeof(EFI_FFS_FILE_HEADER2_LENOVO);
    return sizeof(EFI_FFS_FILE_HEADER2);
}

UINT32 fileAlignment(const UINT8 attributes, const UINT8 volumeRevision)
{
    const UINT8 entry = (attributes & FFS_ATTRIB_DATA_ALIGNMENT) >> FFS_ATTRIB_DATA_ALIGNMENT_SHIFT;
    UINT8 alignmentPower = ffsAlignmentTable[entry];
    if (volumeRevision > 1 && (attributes & FFS_ATTRIB_DATA_ALIGNMENT2))
        alignmentPower = ffsAlignment2Table[entry];
    return (UINT32)(1UL << alignmentPower);
}

// The state a file is in, or NULL for one that is simply valid. The bits are set one after the other, from the
// creation of the file to its end, and the highest one counts. A bit is set when it differs from the empty byte
static const char* fileStateName(const UINT8 state, const UINT8 emptyByte)
{
    const struct {
        UINT8 bits;
        const char* name;
    } states[] = {
        { EFI_FILE_UNUSED_STATE_BITS, "of the other erase polarity" },
        { EFI_FILE_HEADER_INVALID, "header invalid" },
        { EFI_FILE_DELETED, "deleted" },
        { EFI_FILE_MARKED_FOR_UPDATE, "marked for update" },
        { EFI_FILE_DATA_VALID, NULL },
        { EFI_FILE_HEADER_VALID, "data not written" },
        { EFI_FILE_HEADER_CONSTRUCTION, "header not written" },
    };
    const UINT8 set = state ^ emptyByte;
    for (size_t i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        if (set & states[i].bits)
            return states[i].name;
    }
    return "not written";
}

bool isValidFileState(const UINT8 state, const UINT8 emptyByte)
{
    return fileStateName(state, emptyByte) == NULL;
}

// What the header of a file says about it, and what is wrong with it, in the order of its messages
struct FileHeaderFacts {
    FileHeaderFacts()
        : alignment(0),
          volumeAlignment(0),
          calculatedHeader(0),
          calculatedData(0),
          tailValue(0),
          unaligned(false),
          alignmentAboveVolume(false),
          invalidHeaderChecksum(false),
          invalidDataChecksum(false),
          olderFixedChecksum(false),
          invalidTail(false),
          unknownType(false),
          tooSmallForTail(false),
          emptyWithDataChecksum(false)
    { }
    UINT32 alignment;
    UINT32 volumeAlignment;
    UINT8 calculatedHeader;
    UINT8 calculatedData;
    UINT16 tailValue;
    bool unaligned;
    bool alignmentAboveVolume;
    bool invalidHeaderChecksum;
    bool invalidDataChecksum;
    bool olderFixedChecksum;
    bool invalidTail;
    bool unknownType;
    bool tooSmallForTail;
    bool emptyWithDataChecksum;
};

// Revision 1 volumes keep a tail of 2 bytes behind the data of a file that says it has one, the inverse of the
// tail reference in its header
static void splitFileTail(const EFI_FFS_FILE_HEADER & fileHeader, UByteArray & body, UByteArray & tail,
                          FileHeaderFacts & facts)
{
    if ((UINT32)body.size() < sizeof(UINT16)) {
        facts.tooSmallForTail = true;
        return;
    }
    tail = body.right(sizeof(UINT16));
    body = body.left(body.size() - sizeof(UINT16));
    const bool read = ByteReader(tail).read(0, facts.tailValue);
    facts.invalidTail = read && fileHeader.IntegrityCheck.TailReference != (UINT16)~facts.tailValue;
}

// The header checksum leaves out the data checksum and the state, which change after the header is written.
// Data with the checksum attribute is summed, and the checksum of other data is a fixed value of its volume's
// revision. Firmware checks it in files without data too
static void checkFileChecksums(const EFI_FFS_FILE_HEADER & fileHeader, const UByteArray & header,
                               const UByteArray & body, const UINT8 volumeRevision, FileHeaderFacts & facts)
{
    const UINT8 storedHeader = fileHeader.IntegrityCheck.Checksum.Header;
    const UINT8 storedData = fileHeader.IntegrityCheck.Checksum.File;
    facts.calculatedHeader = 0x100
        - (calculateSum8(reinterpret_cast<const UINT8*>(header.constData()), (UINT32)header.size())
           - storedHeader
           - storedData
           - fileHeader.State);
    facts.invalidHeaderChecksum = storedHeader != facts.calculatedHeader;

    const bool summed = (fileHeader.Attributes & FFS_ATTRIB_CHECKSUM) != 0;
    facts.emptyWithDataChecksum = summed && body.isEmpty();
    if (summed)
        facts.calculatedData =
            calculateChecksum8(reinterpret_cast<const UINT8*>(body.constData()), (UINT32)body.size());
    else if (volumeRevision == 1)
        facts.calculatedData = FFS_FIXED_CHECKSUM;
    else
        facts.calculatedData = FFS_FIXED_CHECKSUM2;
    // A fixed value says nothing about the data. Some tools write the one of revision 1 into volumes of revision 2
    facts.olderFixedChecksum = !summed && volumeRevision != 1 && storedData == FFS_FIXED_CHECKSUM;
    facts.invalidDataChecksum = !facts.olderFixedChecksum && storedData != facts.calculatedData;
}

bool hasRightHeaderChecksum(const UByteArray & volume, const UINT32 fileOffset, const UINT8 ffsVersion,
                            const UINT8 revision)
{
    EFI_FFS_FILE_HEADER fileHeader;
    if (!ByteReader(volume).read(fileOffset, fileHeader))
        return false;
    size_t size = sizeof(fileHeader);
    if (hasExtendedSize(fileHeader.Attributes, ffsVersion, revision))
        size = ffsVersion == FFS_VERSION_2 ? sizeof(EFI_FFS_FILE_HEADER2_LENOVO) : sizeof(EFI_FFS_FILE_HEADER2);
    const UByteArray header = volume.mid((int)fileOffset, (int)size);
    const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(header.constData()), (UINT32)header.size());
    return (size_t)header.size() == size
        && sum == (UINT8)(fileHeader.IntegrityCheck.Checksum.File + fileHeader.State);
}

// Files that the processor reads by their address, such as an ACM, are aligned by their place in the image,
// whatever the volume around them is aligned to. Where unpacked data goes isn't known, but for the parts of an
// update package
static bool isAlignedInImage(const ParserContext & context, const UModelIndex & parent, const UINT32 dataOffset,
                             const UINT32 alignment)
{
    if (context.model->inImage(parent))
        return placeForAlignment(context, parent, dataOffset) % alignment == 0;
    UINT64 place = 0;
    return placeInPackage(*context.model, parent, dataOffset, place) && place % alignment == 0;
}

static void reportFileHeader(ParserContext & context, const EFI_FFS_FILE_HEADER & fileHeader,
                             const FileHeaderFacts & facts, const UModelIndex & index)
{
    if (facts.unaligned)
        context.msgWarning(FileMessages::Unaligned, UString("Unaligned file"), index);
    if (facts.alignmentAboveVolume)
        context.msgWarning(FileMessages::AlignmentAboveVolume,
                           usprintf("File alignment %Xh is greater than parent volume alignment %Xh",
                                    facts.alignment, facts.volumeAlignment),
                           index);
    if (facts.invalidHeaderChecksum)
        context.msgError(FileMessages::HeaderChecksumInvalid,
                         usprintf("Invalid file header checksum %02Xh, should be %02Xh",
                                  fileHeader.IntegrityCheck.Checksum.Header, facts.calculatedHeader),
                         index);
    if (facts.invalidDataChecksum)
        context.msgError(FileMessages::DataChecksumInvalid,
                         usprintf("Invalid file data checksum %02Xh, should be %02Xh",
                                  fileHeader.IntegrityCheck.Checksum.File, facts.calculatedData),
                         index);
    if (facts.olderFixedChecksum)
        context.msgWarning(FileMessages::FixedChecksumOfRevision1,
                           usprintf("File has the fixed data checksum %02Xh of revision 1 volumes, should be "
                                    "%02Xh",
                                    fileHeader.IntegrityCheck.Checksum.File, facts.calculatedData),
                           index);
    if (facts.invalidTail)
        context.msgError(FileMessages::TailInvalid, usprintf("Invalid file tail value %04Xh", facts.tailValue),
                         index);
    if (facts.unknownType)
        context.msgWarning(FileMessages::TypeUnknown, usprintf("Unknown file type %02Xh", fileHeader.Type), index);
    if (facts.tooSmallForTail)
        context.msgError(FileMessages::TooSmallForTail, UString("File with a tail is too small"), index);
    if (facts.emptyWithDataChecksum)
        context.msgError(FileMessages::EmptyWithDataChecksum,
                         UString("Data checksum attribute set for empty file"), index);
}

USTATUS parseFileHeader(ParserContext & context, const UByteArray & file, const UINT32 localOffset,
                        const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    if (file.isEmpty())
        return U_INVALID_PARAMETER;
    EFI_FFS_FILE_HEADER fileHeader;
    if (!ByteReader(file).read(0, fileHeader))
        return U_INVALID_FILE;

    // A file outside of a volume, such as one a brute-force search found, is taken as one of version 2
    VOLUME_RECORD volumeRecord = { };
    const bool inVolume = volumeFacts(context, parent, volumeRecord);
    const UINT8 ffsVersion = inVolume ? volumeRecord.ffsVersion : FFS_VERSION_2;
    const UINT8 volumeRevision = inVolume ? volumeRecord.revision : 2;
    const UINT8 ownEmptyByte = (fileHeader.State & EFI_FILE_ERASE_POLARITY) ? ERASED_BYTE : 0;
    const UINT8 emptyByte = inVolume ? volumeRecord.emptyByte : ownEmptyByte;
    const UINT32 headerSize = fileHeaderSize(fileHeader.Attributes, ffsVersion, volumeRevision);
    if ((UINT32)file.size() < headerSize)
        return U_INVALID_FILE;
    const UByteArray header = file.left(headerSize);

    FileHeaderFacts facts;
    facts.alignment = fileAlignment(fileHeader.Attributes, volumeRevision);
    const UINT32 dataOffset = localOffset + headerSize;
    const bool alignedInImage = isAlignedInImage(context, parent, dataOffset, facts.alignment);
    facts.unaligned = !alignedInImage && dataOffset % facts.alignment != 0;
    facts.volumeAlignment = volumeRecord.alignment;
    facts.alignmentAboveVolume =
        !alignedInImage && inVolume && !volumeRecord.isWeakAligned && volumeRecord.alignment < facts.alignment;

    // Files without data are allowed
    UByteArray body;
    if ((UINT32)file.size() > headerSize)
        body = file.mid(headerSize);
    UByteArray tail;
    if (volumeRevision == 1 && (fileHeader.Attributes & FFS_ATTRIB_TAIL_PRESENT))
        splitFileTail(fileHeader, body, tail, facts);
    checkFileChecksums(fileHeader, header, body, volumeRevision, facts);
    const bool isPad = fileHeader.Type == EFI_FV_FILETYPE_PAD;
    facts.unknownType = fileHeader.Type > EFI_FV_FILETYPE_MM_CORE_STANDALONE && !isPad;

    ItemInfo info;
    info.text("File GUID", guidToUString(fileHeader.Name, false));
    info.hex("Type", fileHeader.Type, 2);
    info.hex("Attributes", fileHeader.Attributes, 2);
    const char* stateName = fileStateName(fileHeader.State, emptyByte);
    if (stateName)
        info.named("State", fileHeader.State, UString(stateName), 2);
    else
        info.hex("State", fileHeader.State, 2);
    info.checksum("Header checksum", fileHeader.IntegrityCheck.Checksum.Header, facts.calculatedHeader, 2);
    info.checksum("Data checksum", fileHeader.IntegrityCheck.Checksum.File, facts.calculatedData, 2);

    // The last byte of the last Volume Top File is mapped to 4 GB, which gives the addresses of the items outside
    // of compressed data
    const UByteArray fileGuid(reinterpret_cast<const char*>(&fileHeader.Name), sizeof(EFI_GUID));
    const bool isVtf = fileGuid == EFI_FFS_VOLUME_TOP_FILE_GUID;
    const UString name = isPad ? UString("Padding file") : guidToUString(fileHeader.Name);
    const UString text = isVtf ? UString("Volume Top File") : UString();
    index = model->addItem(localOffset, Types::File, fileHeader.Type, name, text, info.lines(), header, body, tail,
                           parent);

    FILE_RECORD fileRecord = { };
    fileRecord.emptyByte = ownEmptyByte;
    fileRecord.guid = fileHeader.Name;
    model->addRecord(index, fileRecord);
    if (fileHeader.Attributes & FFS_ATTRIB_FIXED)
        context.addPin(index, PinReasons::FfsFixedAttribute);

    // Only the highest VTF outside of compressed data ends right below 4 GB, where the image is mapped from, and
    // files the PSP loads are parsed before the volumes around them
    const bool keepLastVtf = context.imageState.lastVtf.isValid()
        && !model->compressed(context.imageState.lastVtf)
        && (model->compressed(index) || model->base(index) < model->base(context.imageState.lastVtf));
    if (isVtf && !keepLastVtf)
        context.imageState.lastVtf = index;
    if (isVtf && !model->compressed(index))
        context.imageState.vtfEnds.insert((UINT64)model->base(index) + model->fullSize(index));

    // The first DXE core tells where the DXE volume of older AMI firmware is, and where the ranges after the IBB
    // protected by Boot Guard are
    const bool isDxeCore = fileHeader.Type == EFI_FV_FILETYPE_DXE_CORE
        || fileGuid == EFI_DXE_CORE_GUID
        || fileGuid == AMI_CORE_DXE_GUID;
    if (isDxeCore && !context.imageState.dxeCore.isValid())
        context.imageState.dxeCore = index;

    reportFileHeader(context, fileHeader, facts, index);
    return U_SUCCESS;
}

// A body that starts with an NVAR entry, or is erased, as an NVAR store file holds
static bool nvarStoreOrErased(const UByteArray & body)
{
    UINT32 signature = 0;
    return (ByteReader(body).read(0, signature) && signature == NVRAM_NVAR_ENTRY_SIGNATURE)
        || isUniformByte(body, NVRAM_ERASED_BYTE);
}

USTATUS parseFile(ParserContext & context, const UByteArray & file, const UINT32 localOffset,
                  const UModelIndex & parent)
{
    UModelIndex index;
    const USTATUS result = parseFileHeader(context, file, localOffset, parent, index);
    if (result != U_SUCCESS)
        return result;
    (void)parseFileBody(context, index);
    return U_SUCCESS;
}

// AMI keeps data at a fixed place of the flash in a raw file of one of these GUIDs
static bool isAmiRomHoleGuid(const UByteArray & fileGuid)
{
    const UByteArray* const guids[] = {
        &AMI_ROM_HOLE_FILE_GUID_0,  &AMI_ROM_HOLE_FILE_GUID_1,  &AMI_ROM_HOLE_FILE_GUID_2,
        &AMI_ROM_HOLE_FILE_GUID_3,  &AMI_ROM_HOLE_FILE_GUID_4,  &AMI_ROM_HOLE_FILE_GUID_5,
        &AMI_ROM_HOLE_FILE_GUID_6,  &AMI_ROM_HOLE_FILE_GUID_7,  &AMI_ROM_HOLE_FILE_GUID_8,
        &AMI_ROM_HOLE_FILE_GUID_9,  &AMI_ROM_HOLE_FILE_GUID_10, &AMI_ROM_HOLE_FILE_GUID_11,
        &AMI_ROM_HOLE_FILE_GUID_12, &AMI_ROM_HOLE_FILE_GUID_13, &AMI_ROM_HOLE_FILE_GUID_14,
        &AMI_ROM_HOLE_FILE_GUID_15,
    };
    for (size_t i = 0; i < sizeof(guids) / sizeof(guids[0]); i++) {
        if (fileGuid == *guids[i])
            return true;
    }
    return false;
}

// The raw files that are known by their GUID. Returns false when the file isn't one of them, or a parser of its
// GUID didn't recognize its data, which is then parsed as other raw files
static bool parseNamedRawFile(ParserContext & context, const UByteArray & fileGuid, const UModelIndex & index,
                              USTATUS & result)
{
    TreeModel* model = context.model;
    if (fileGuid == NVRAM_NVAR_STORE_FILE_GUID)
        context.addPin(index, PinReasons::WrittenAtRunTime);
    // A file of the NVAR store GUID that holds something else, such as a DVAR store after erased bytes, is parsed
    // as other raw files
    if (fileGuid == NVRAM_NVAR_STORE_FILE_GUID && nvarStoreOrErased(model->body(index))) {
        model->setText(index, UString("NVAR store"));
        result = parseAmiNvar(context, index);
        context.verifyLater(ItemLists::NvarStores, index);
        return true;
    }
    if (fileGuid == NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID) {
        model->setText(index, UString("NVRAM external defaults"));
        result = parseAmiNvar(context, index);
        return true;
    }
    if (fileGuid == NVRAM_NVAR_BB_DEFAULTS_FILE_GUID) {
        model->setText(index, UString("NVAR BB defaults"));
        result = parseAmiNvar(context, index);
        return true;
    }
    if (fileGuid == PHOENIX_HASH_FILE_GUID) {
        result = parsePhoenixHashFile(context, index);
        return true;
    }
    result = U_SUCCESS;
    if (fileGuid == PHOENIX_CMOS_MAP_FILE_GUID && parsePhoenixCmosMap(context, index) == U_SUCCESS)
        return true;
    if (fileGuid == PHOENIX_KEY_FILE_GUID && parsePhoenixKeyFile(context, index) == U_SUCCESS)
        return true;
    if (fileGuid == INSYDE_KEY_FILE_GUID && parseInsydeKeyFile(context, index) == U_SUCCESS)
        return true;
    // A file of the HP ROM layout GUID without the table's signature is parsed as other raw files
    return fileGuid == HP_ROM_LAYOUT_FILE_GUID && parseHpRomLayoutFile(context, index) == U_SUCCESS;
}

// Without sections, a raw file holds the same data a raw section can: vendors put PE images, NVAR stores and ACPI
// tables into raw files without a section around them
static USTATUS parseRawFileData(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (parseAmiNvar(context, index, true) == U_SUCCESS) {
        model->setText(index, UString("NVAR store"));
        // Files of other types hold default values, which firmware only reads
        if (model->subtype(index) == EFI_FV_FILETYPE_RAW)
            context.addPin(index, PinReasons::WrittenAtRunTime);
        return U_SUCCESS;
    }
    if (parseExecutableBody(context, index))
        return U_SUCCESS;
    // An image that is cut short, or whose end isn't known for another reason, is shown as the file itself
    if (parsePeImageSectionBody(context, index, true) == U_SUCCESS) {
        model->setText(index, UString("PE32 image"));
        return U_SUCCESS;
    }
    if (parseTeImageSectionBody(context, index, true) == U_SUCCESS) {
        model->setText(index, UString("TE image"));
        return U_SUCCESS;
    }
    if (parseAcpiTableBody(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (parseCertificateBody(context, index) == U_SUCCESS)
        return U_SUCCESS;
    return parseRawArea(context, index);
}

// Parses a raw file, unless it holds sections, which are parsed as those of other files. Returns false then
static bool parseRawFileBody(ParserContext & context, const UModelIndex & index, USTATUS & result)
{
    TreeModel* model = context.model;
    FILE_RECORD fileRecord = { };
    (void)model->record(index, fileRecord);
    const UByteArray fileGuid(reinterpret_cast<const char*>(&fileRecord.guid), sizeof(EFI_GUID));

    // The data an AMI ROM hole is kept for can be a volume or other known items
    if (isAmiRomHoleGuid(fileGuid)) {
        model->setText(index, UString("AMI ROM hole"));
        context.addPin(index, PinReasons::RomHole);
        result = parseRawArea(context, index);
        return true;
    }
    if (parseNamedRawFile(context, fileGuid, index, result))
        return true;

    // Brute-force mode tries the body as an image once the normal parse is done, which it keeps
    if (context.bruteForce)
        context.bruteForceImageBodies.push_back(index);
    if (parseSections(context, model->body(index), index, true) == U_SUCCESS)
        return false;
    result = parseRawFileData(context, index);
    return true;
}

// An encrypted volume is all there is to show of a file that holds one
static bool parseEncryptedFileBody(TreeModel* model, const UModelIndex & index, const UByteArray & body)
{
    const UINT32 encryptedSize = encryptedDataSize(ByteReader(body), 0);
    if (encryptedSize == 0 || encryptedSize != (UINT32)body.size())
        return false;
    const UINT32 dataSize = encryptedSize - (UINT32)sizeof(ENCRYPTED_DATA_HEADER) - ENCRYPTED_DATA_SIGNATURE_SIZE;
    model->setText(index, UString("Encrypted data"));
    ItemInfo info;
    info.size("Encrypted data size", dataSize);
    info.text("Encrypted data signature", UString("ECDSA"));
    const UByteArray header = model->header(index);
    EFI_FFS_FILE_HEADER fileHeader = { };
    (void)ByteReader(header).read(0, fileHeader);
    const UINT32 statedSize = uint24ToUint32(fileHeader.Size);
    if (header.size() == sizeof(fileHeader) && statedSize != sizeof(fileHeader) + encryptedSize)
        info.size("Size in the file header", statedSize);
    model->addInfo(index, info.below());
    return true;
}

USTATUS parseFileBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    if (model->type(index) != Types::File)
        return U_SUCCESS;
    if (model->subtype(index) == EFI_FV_FILETYPE_PAD)
        return parsePadFileBody(context, index);

    const bool raw = model->subtype(index) == EFI_FV_FILETYPE_RAW || model->subtype(index) == EFI_FV_FILETYPE_ALL;
    USTATUS result = U_SUCCESS;
    if (raw && parseRawFileBody(context, index, result))
        return result;
    const UByteArray body = model->body(index);
    if (parseEncryptedFileBody(model, index, body))
        return U_SUCCESS;
    // Some vendors keep an ACM or a variable store in a file whose type says that it holds sections
    const bool sectioned = startsWithSection(context, body, index);
    if (!sectioned)
        result = parseRawFileData(context, index);
    if (!sectioned && result != U_STORES_NOT_FOUND)
        return result;
    return parseSections(context, body, index);
}

// Data of the startup code that some firmware puts into a padding file, with nothing behind it
struct PAD_FILE_DATA {
    UINT32 size;
    const char* name;
    UString info;
};

// The startup code of a top swap block fills the end of the block below the top one. It jumps at a fixed offset,
// and switches to protected mode
static bool isTopSwapStartupCode(const UByteArray & data, const UINT64 distance)
{
    const ByteReader reader(data);
    const bool endsAtBlock =
        distance + (UINT64)data.size() == TOP_SWAP_STARTUP_BLOCK_SIZE + TOP_SWAP_STARTUP_CODE_SIZE;
    UINT8 jump = 0;
    if (!endsAtBlock || !reader.read(TOP_SWAP_STARTUP_CODE_JUMP_OFFSET, jump))
        return false;
    const bool jumps = jump == X86_JMP_NEAR_OPCODE || jump == X86_JMP_SHORT_OPCODE;
    if (!jumps || !reader.fits(0, TOP_SWAP_STARTUP_CODE_SIZE))
        return false;
    const UByteArray protectedMode(TOP_SWAP_STARTUP_CODE_PROTECTED_MODE,
                                   TOP_SWAP_STARTUP_CODE_PROTECTED_MODE_SIZE);
    return data.left(TOP_SWAP_STARTUP_CODE_SIZE).indexOf(protectedMode) >= 0;
}

// Finds out if the data of a padding file, which ends distance bytes before the end of its volume, is such data
static bool isStartupCodeData(const UByteArray & data, const UINT64 distance, const UINT8 emptyByte,
                              PAD_FILE_DATA & found)
{
    UINT64 address = 0;
    if (!ByteReader(data).read(0, address))
        return false;
    ItemInfo info;
    if (address == RESET_VECTOR_ADDRESS) {
        found.size = sizeof(address);
        found.name = "Reset vector address";
        info.hex("Address", (UINT32)address, 8);
    }
    else if (isTopSwapStartupCode(data, distance)) {
        found.size = TOP_SWAP_STARTUP_CODE_SIZE;
        found.name = "Top swap startup code";
        info.size("Top swap block size", TOP_SWAP_STARTUP_BLOCK_SIZE);
    }
    else {
        return false;
    }
    found.info = info.lines();
    return isUniformByte(data.mid(found.size), emptyByte);
}

// The first data in a raw area that no parser knows, which is the area itself when it has no items
static UModelIndex firstUnknownData(const TreeModel & model, const UModelIndex & area)
{
    if (model.rowCount(area) == 0)
        return area;
    for (int i = 0; i < model.rowCount(area); i++) {
        const UModelIndex item = model.index(i, 0, area);
        if (model.type(item) == Types::Padding && model.subtype(item) == Subtypes::DataPadding)
            return item;
    }
    return UModelIndex();
}

USTATUS parsePadFileBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // The bytes of the file are empty by the erase polarity of the volume it is in
    const UByteArray body = model->body(index);
    UINT8 emptyByte = ERASED_BYTE;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(context, index, volumeRecord))
        emptyByte = volumeRecord.emptyByte;
    if (isUniformByte(body, emptyByte))
        return U_SUCCESS;

    // The empty bytes before the data are free space, in whole steps of 8 bytes
    const UINT32 size = (UINT32)body.size();
    UINT32 firstData = 0;
    while (firstData < size && (UINT8)body.at(firstData) == emptyByte)
        firstData++;
    const UINT32 dataOffset = firstData - firstData % 8;
    const UINT32 headerSize = model->headerSize(index);
    if (dataOffset > 0)
        model->addItem(headerSize, Types::FreeSpace, 0, UString("Free space"), UString(), UString(), UByteArray(),
                       body.left(dataOffset), UByteArray(), index);
    const UByteArray padding = body.mid(dataOffset);

    // Check for that data to be recovery startup AP data for x86
    // https://github.com/tianocore/edk2/blob/stable/202011/BaseTools/Source/C/GenFv/GenFvInternalLib.c#L106
    // The data is found as an item of the raw area, as are the FIT and the components it lists behind it
    if (padding.left(STARTUP_AP_DATA_SIZE) == STARTUP_AP_DATA_X86_128K) {
        model->setName(index, UString("Startup AP data padding file"));
        const USTATUS result = parseRawArea(context, index, dataOffset);
        if (result == U_STORES_NOT_FOUND)
            addPadding(model, headerSize + dataOffset, padding, index);
        return result;
    }

    const UINT64 fileEnd = (UINT64)model->offset(index) + headerSize + size;
    const UINT64 volumeSize = model->fullSize(model->parent(index));
    PAD_FILE_DATA found;
    if (fileEnd <= volumeSize && isStartupCodeData(padding, volumeSize - fileEnd, emptyByte, found)) {
        model->setName(index, UString(found.name) + UString(" padding file"));
        const UINT32 foundOffset = headerSize + dataOffset;
        const UModelIndex code =
            model->addItem(foundOffset, Types::Padding, Subtypes::DataPadding, UString(found.name), UString(),
                           found.info, UByteArray(), padding.left(found.size), UByteArray(), index);
        context.addPin(code, PinReasons::LocatedByAddress);
        if ((UINT32)padding.size() > found.size)
            model->addItem(foundOffset + found.size, Types::FreeSpace, 0, UString("Free space"), UString(),
                           UString(), UByteArray(), padding.mid(found.size), UByteArray(), index);
        return U_SUCCESS;
    }

    // Padding files keep the place of microcode updates, the FIT and other items that firmware finds by address,
    // so the data is parsed as a raw area. Only what isn't known after that is worth a message
    const UModelIndex dataIndex =
        model->addItem(headerSize + dataOffset, Types::Padding, Subtypes::DataPadding, UString("Non-UEFI data"),
                       UString(), UString(), UByteArray(), padding, UByteArray(), index);
    context.addPin(dataIndex, PinReasons::NotUnderstood, NotUnderstoodCauses::DataPadding);
    model->setName(index, UString("Non-empty padding file"));
    (void)parseRawArea(context, dataIndex);
    const UModelIndex unknownData = firstUnknownData(*model, dataIndex);
    if (unknownData.isValid())
        context.msgWarning(FileMessages::NonUefiDataInPadFile, UString("Non-UEFI data found in padding file"),
                           unknownData);
    return U_SUCCESS;
}

bool isKnownFileType(const UINT8 type)
{
    const bool isStandard = type >= EFI_FV_FILETYPE_RAW && type <= EFI_FV_FILETYPE_MM_CORE_STANDALONE;
    return isStandard || type == EFI_FV_FILETYPE_PAD || type == PHOENIX_FILETYPE_FLASH_CODE;
}

UString fileTypeToUString(const UINT8 type)
{
    switch (type) {
        case EFI_FV_FILETYPE_RAW:                   return UString("Raw");
        case EFI_FV_FILETYPE_FREEFORM:              return UString("Freeform");
        case EFI_FV_FILETYPE_SECURITY_CORE:         return UString("SEC core");
        case EFI_FV_FILETYPE_PEI_CORE:              return UString("PEI core");
        case EFI_FV_FILETYPE_DXE_CORE:              return UString("DXE core");
        case EFI_FV_FILETYPE_PEIM:                  return UString("PEI module");
        case EFI_FV_FILETYPE_DRIVER:                return UString("DXE driver");
        case EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER:  return UString("Combined PEI/DXE");
        case EFI_FV_FILETYPE_APPLICATION:           return UString("Application");
        case EFI_FV_FILETYPE_MM:                    return UString("SMM module");
        case EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE: return UString("Volume image");
        case EFI_FV_FILETYPE_COMBINED_MM_DXE:       return UString("Combined SMM/DXE");
        case EFI_FV_FILETYPE_MM_CORE:               return UString("SMM core");
        case EFI_FV_FILETYPE_MM_STANDALONE:         return UString("MM standalone module");
        case EFI_FV_FILETYPE_MM_CORE_STANDALONE:    return UString("MM standalone core");
        case EFI_FV_FILETYPE_PAD:                   return UString("Pad");
        case PHOENIX_FILETYPE_FLASH_CODE:           return UString("Phoenix flash code");
    };
    return usprintf("Unknown %02Xh", type);
}
