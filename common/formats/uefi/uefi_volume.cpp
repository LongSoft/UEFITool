/* uefi_volume.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of firmware volumes.
 */

#include "uefi_volume.h"

#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../rawarea.h"
#include "../../bytereader.h"
#include <map>
#include <set>
#include <algorithm>
#include <iostream>
#include <iterator>
#include "../formats.h"
#include "../hp/hp_boot_block.h"
#include "../intel/intel_microcode.h"
#include "../phoenix/phoenix_hash_file.h"
#include "uefi_volume_entry.h"
#include "uefi_vss.h"
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../nvramparser.h"
#include "uefi_file.h"
#include "../../parsercontext.h"

// Intel's microcode volumes have a file system GUID of zeros
static const UByteArray ZERO_GUID // 00000000-0000-0000-0000-000000000000
    ("\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00", 16);

// Standard file system GUIDs
extern const UByteArray EFI_FIRMWARE_FILE_SYSTEM_GUID // 7A9354D9-0468-444A-81CE-0BF617D890DF
    ("\xD9\x54\x93\x7A\x68\x04\x4A\x44\x81\xCE\x0B\xF6\x17\xD8\x90\xDF", 16);
extern const UByteArray EFI_FIRMWARE_FILE_SYSTEM2_GUID // 8C8CE578-8A3D-4F1C-9935-896185C32DD3
    ("\x78\xE5\x8C\x8C\x3D\x8A\x1C\x4F\x99\x35\x89\x61\x85\xC3\x2D\xD3", 16);
extern const UByteArray EFI_FIRMWARE_FILE_SYSTEM3_GUID // 5473C07A-3DCB-4DCA-BD6F-1E9689E7349A
    ("\x7A\xC0\x73\x54\xCB\x3D\xCA\x4D\xBD\x6F\x1E\x96\x89\xE7\x34\x9A", 16);
// Vendor-specific file system GUIDs
extern const UByteArray EFI_APPLE_IMMUTABLE_FV_GUID // 04ADEEAD-61FF-4D31-B6BA-64F8BF901F5A
    ("\xAD\xEE\xAD\x04\xFF\x61\x31\x4D\xB6\xBA\x64\xF8\xBF\x90\x1F\x5A", 16);
extern const UByteArray EFI_APPLE_AUTHENTICATION_FV_GUID // BD001B8C-6A71-487B-A14F-0C2A2DCF7A5D
    ("\x8C\x1B\x00\xBD\x71\x6A\x7B\x48\xA1\x4F\x0C\x2A\x2D\xCF\x7A\x5D", 16);
extern const UByteArray EFI_APPLE_MICROCODE_VOLUME_GUID // 153D2197-29BD-44DC-AC59-887F70E41A6B
    ("\x97\x21\x3D\x15\xBD\x29\xDC\x44\xAC\x59\x88\x7F\x70\xE4\x1A\x6B", 16);
extern const UByteArray EFI_APPLE_E3B980A9_FV_GUID // E3B980A9-5FE3-48E5-9B92-2798385A9027
    ("\xA9\x80\xB9\xE3\xE3\x5F\xE5\x48\x9B\x92\x27\x98\x38\x5A\x90\x27", 16);
extern const UByteArray EFI_APPLE_ROM_INFO_FILE_GUID // B535ABF6-967D-43F2-B494-A1EB8E21A28E
    ("\xF6\xAB\x35\xB5\x7D\x96\xF2\x43\xB4\x94\xA1\xEB\x8E\x21\xA2\x8E", 16);
extern const UByteArray EFI_INTEL_FILE_SYSTEM_GUID // AD3FFFFF-D28B-44C4-9F13-9EA98A97F9F0
    ("\xFF\xFF\x3F\xAD\x8B\xD2\xC4\x44\x9F\x13\x9E\xA9\x8A\x97\xF9\xF0", 16);
extern const UByteArray EFI_INTEL_FILE_SYSTEM2_GUID // D6A1CD70-4B33-4994-A6EA-375F2CCC5437
    ("\x70\xCD\xA1\xD6\x33\x4B\x94\x49\xA6\xEA\x37\x5F\x2C\xCC\x54\x37", 16);
extern const UByteArray EFI_SONY_FILE_SYSTEM_GUID // 4F494156-AED6-4D64-A537-B8A5557BCEEC
    ("\x56\x41\x49\x4F\xD6\xAE\x64\x4D\xA5\x37\xB8\xA5\x55\x7B\xCE\xEC", 16);
extern const UByteArray EFI_HP_FILE_SYSTEM_GUID // 372B56DF-CC9F-4817-AB97-0A10A92CEAA5
    ("\xDF\x56\x2B\x37\x9F\xCC\x17\x48\xAB\x97\x0A\x10\xA9\x2C\xEA\xA5", 16);
extern const UByteArray EFI_LENOVO_IA32_FILE_SYSTEM_GUID // 16B45DA2-7D70-4AEA-A58D-760E9ECB841D
    ("\xA2\x5D\xB4\x16\x70\x7D\xEA\x4A\xA5\x8D\x76\x0E\x9E\xCB\x84\x1D", 16);
extern const UByteArray EFI_LENOVO_X64_FILE_SYSTEM_GUID // E360BDBA-C3CE-46BE-8F37-B231E5CB9F35
    ("\xBA\xBD\x60\xE3\xCE\xC3\xBE\x46\x8F\x37\xB2\x31\xE5\xCB\x9F\x35", 16);
const std::vector<UByteArray>
    FFSv2Volumes({ EFI_FIRMWARE_FILE_SYSTEM_GUID, EFI_FIRMWARE_FILE_SYSTEM2_GUID, EFI_APPLE_AUTHENTICATION_FV_GUID,
                   EFI_APPLE_IMMUTABLE_FV_GUID, EFI_APPLE_E3B980A9_FV_GUID, EFI_INTEL_FILE_SYSTEM_GUID,
                   EFI_INTEL_FILE_SYSTEM2_GUID, EFI_SONY_FILE_SYSTEM_GUID, EFI_HP_FILE_SYSTEM_GUID,
                   EFI_LENOVO_IA32_FILE_SYSTEM_GUID, EFI_LENOVO_X64_FILE_SYSTEM_GUID });
const std::vector<UByteArray> FFSv3Volumes({ EFI_FIRMWARE_FILE_SYSTEM3_GUID });

// The facts of the nearest volume at or above an item, which the files and sections in it follow: FFS version,
// erase polarity and alignment. Files the brute-force search found outside volumes have their run's instead,
// and outside both there are none, and the callers keep their defaults
bool volumeFacts(ParserContext & context, const UModelIndex & index, VOLUME_RECORD & facts)
{
    TreeModel* model = context.model;
    for (UModelIndex current = index; current.isValid(); current = current.parent()) {
        const std::map<const void*, VOLUME_RECORD>::const_iterator found =
            context.bruteForceFileFacts.find(current.internalPointer());
        if (found != context.bruteForceFileFacts.end()) {
            facts = found->second;
            return true;
        }
        if (model->type(current) == Types::Volume)
            return model->record(current, facts);
    }
    return false;
}

// The signature behind encrypted data is a DER sequence of two integers, each with a tag and a length in front,
// and the first of at most 33 bytes
static bool isEncryptedDataSignature(const std::vector<UINT8> & signature)
{
    const UINT8 firstLength = signature[ENCRYPTED_DATA_DER_HEADER_SIZE + 1];
    const bool firstInteger = signature[0] == ENCRYPTED_DATA_DER_SEQUENCE
        && signature[ENCRYPTED_DATA_DER_HEADER_SIZE] == ENCRYPTED_DATA_DER_INTEGER
        && firstLength <= ENCRYPTED_DATA_DER_INTEGER_MAX_SIZE;
    if (!firstInteger)
        return false;
    const UINT32 second = 2 * ENCRYPTED_DATA_DER_HEADER_SIZE + firstLength;
    if (signature[second] != ENCRYPTED_DATA_DER_INTEGER)
        return false;
    const UINT32 sequenceLength =
        ENCRYPTED_DATA_DER_HEADER_SIZE + firstLength + ENCRYPTED_DATA_DER_HEADER_SIZE + signature[second + 1];
    return signature[1] == sequenceLength
        && signature[1] <= ENCRYPTED_DATA_SIGNATURE_SIZE - ENCRYPTED_DATA_DER_HEADER_SIZE;
}

// The size of an encrypted volume in the body of a file, or 0 when there is none. The data comes in whole blocks,
// with the signature behind it
UINT32 encryptedDataSize(const ByteReader & reader, const UINT64 offset)
{
    const UINT32 overhead = sizeof(ENCRYPTED_DATA_HEADER) + ENCRYPTED_DATA_SIGNATURE_SIZE;
    ENCRYPTED_DATA_HEADER header;
    if (!reader.read(offset, header) || header.Signature != ENCRYPTED_DATA_SIGNATURE)
        return 0;
    const bool wholeBlocks =
        header.TotalSize > overhead && (header.TotalSize - overhead) % ENCRYPTED_DATA_BLOCK_SIZE == 0;
    if (!wholeBlocks)
        return 0;
    std::vector<UINT8> signature;
    if (!reader.readArray(offset + header.TotalSize - ENCRYPTED_DATA_SIGNATURE_SIZE, ENCRYPTED_DATA_SIGNATURE_SIZE,
                          signature))
        return 0;
    if (!isEncryptedDataSignature(signature))
        return 0;
    return header.TotalSize;
}

// A signature of the volume covers it from the end of its extended header. Records are about bytes of the image,
// which a volume in decompressed data has none of
void addVolumeSignatureRecord(ParserContext & context, const UModelIndex & index, const VolumeEntries & entries,
                              const UINT32 signedOffset, const UINT32 volumeSize)
{
    TreeModel* model = context.model;
    if (entries.signature == 0 || signedOffset > volumeSize || !model->inImage(index))
        return;
    context.integrityGroups += 1;
    context.addIntegrity(index, IntegrityMechanisms::VolumeSignature, entries.hashAlgorithm, entries.signature,
                         context.integrityGroups, model->base(index) + signedOffset, volumeSize - signedOffset);
}

// HP marks its NVRAM volume with its file system GUID too, and that volume holds a VSS2 store right after the
// header instead of files
static bool holdsVss2Store(const UByteArray & volume, const UINT32 offset)
{
    const UByteArray storeSignature = volume.mid(offset, sizeof(EFI_GUID));
    const bool vss2 =
        storeSignature == NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID || storeSignature == NVRAM_VSS2_STORE_GUID;
    VSS2_VARIABLE_STORE_HEADER storeHeader;
    return vss2
        && ByteReader(volume).read(offset, storeHeader)
        && storeHeader.Format == NVRAM_VSS_VARIABLE_STORE_FORMATTED;
}

// The kind of a volume, by its file system GUID and what follows its header
static UINT8 volumeSubtype(const UByteArray & volume, const EFI_FIRMWARE_VOLUME_HEADER & volumeHeader,
                           const UINT32 headerSize)
{
    const UByteArray guid(reinterpret_cast<const char*>(&volumeHeader.FileSystemGuid), sizeof(EFI_GUID));
    if (guid == EFI_HP_FILE_SYSTEM_GUID && holdsVss2Store(volume, headerSize))
        return Subtypes::NvramVolume;
    if (std::find(FFSv2Volumes.begin(), FFSv2Volumes.end(), guid) != FFSv2Volumes.end())
        return Subtypes::Ffs2Volume;
    if (std::find(FFSv3Volumes.begin(), FFSv3Volumes.end(), guid) != FFSv3Volumes.end())
        return Subtypes::Ffs3Volume;
    const bool nvram = guid == NVRAM_MAIN_STORE_VOLUME_GUID
        || guid == NVRAM_ADDITIONAL_STORE_VOLUME_GUID
        || guid == NVRAM_SYSTEM_NV_DATA_VOLUME_GUID;
    if (nvram)
        return Subtypes::NvramVolume;
    // Older Apple images mark their microcode volume with a file system GUID of all zeros
    const bool appleMicrocode = guid == EFI_APPLE_MICROCODE_VOLUME_GUID
        || (guid == ZERO_GUID && isIntelMicrocodeVolume(volume, volumeHeader.HeaderLength));
    if (appleMicrocode)
        return Subtypes::AppleMicrocodeVolume;
    return Subtypes::UnknownVolume;
}

UINT64 blockMapSizeWith(const UINT64 size, const EFI_FV_BLOCK_MAP_ENTRY & run)
{
    const UINT64 runSize = (UINT64)run.NumBlocks * run.Length;
    return runSize > UINT64_MAX - size ? UINT64_MAX : size + runSize;
}

// In a block map of one run, the number of blocks times their length should be the size of the volume. When it
// isn't, the field that the volume's size can be divided by is the one shown as right
static void addBlockMapInfo(const EFI_FV_BLOCK_MAP_ENTRY & entry, const UINT32 volumeSize, ItemInfo & info)
{
    UString numBlocks = usprintf("%Xh (%u)", entry.NumBlocks, entry.NumBlocks);
    UString length = usprintf("%Xh (%u)", entry.Length, entry.Length);
    const UString zero(", invalid, can not be zero");
    const UString valid(", valid");
    if (entry.NumBlocks == 0)
        numBlocks += zero;
    if (entry.Length == 0)
        length += zero;
    const bool bothSet = entry.NumBlocks != 0 && entry.Length != 0;
    if (bothSet && blockMapSizeWith(0, entry) == volumeSize) {
        numBlocks += valid;
        length += valid;
    }
    else if (bothSet && volumeSize % entry.Length == 0) {
        numBlocks += usprintf(", invalid, should be %Xh", volumeSize / entry.Length);
        length += valid;
    }
    else if (bothSet && volumeSize % entry.NumBlocks == 0) {
        numBlocks += valid;
        length += usprintf(", invalid, should be %Xh", volumeSize / entry.NumBlocks);
    }
    info.text("Number of blocks", numBlocks);
    info.text("Length", length);
}

// The runs of a block map, up to one without blocks, which ends it, or to the end of the header
static std::vector<EFI_FV_BLOCK_MAP_ENTRY> readBlockMap(const ByteReader & reader, const UINT16 headerLength)
{
    std::vector<EFI_FV_BLOCK_MAP_ENTRY> runs;
    EFI_FV_BLOCK_MAP_ENTRY run;
    UINT32 offset = sizeof(EFI_FIRMWARE_VOLUME_HEADER);
    while (offset + sizeof(run) <= headerLength && reader.read(offset, run)) {
        if (run.NumBlocks == 0 || run.Length == 0)
            break;
        runs.push_back(run);
        offset += sizeof(run);
    }
    return runs;
}

// A volume on blocks of different sizes has a run for each, whose sizes add up to that of the volume
static void addBlockMapRuns(const std::vector<EFI_FV_BLOCK_MAP_ENTRY> & runs, const UINT32 volumeSize,
                            ItemInfo & info)
{
    std::vector<UString> rows;
    UINT64 blocksSize = 0;
    for (size_t i = 0; i < runs.size(); i++) {
        const UINT32 blocks = runs[i].NumBlocks;
        const UINT32 length = runs[i].Length;
        blocksSize = blockMapSizeWith(blocksSize, runs[i]);
        if (i < MAX_SHOWN_BLOCK_MAP_RUNS)
            rows.push_back(usprintf("%Xh (%u) blocks of %Xh (%u)", blocks, blocks, length, length));
    }
    if (runs.size() > MAX_SHOWN_BLOCK_MAP_RUNS)
        rows.push_back(usprintf("and %u more", (UINT32)(runs.size() - MAX_SHOWN_BLOCK_MAP_RUNS)));
    info.rows("Block map", rows);
    info.checksum("Block map size", blocksSize, volumeSize, 0);
}

bool hasHpVolumeMarker(const UByteArray & volume)
{
    return volume.startsWith(UByteArray(HP_BOOT_BLOCK_MARKER2));
}

UINT16 volumeHeaderSum(const UByteArray & volume, const UINT32 headerLength)
{
    const UINT32 markerSize = sizeof(EFI_FIRMWARE_VOLUME_HEADER().ZeroVector);
    UByteArray header = volume.left(headerLength);
    if (hasHpVolumeMarker(header) && headerLength >= markerSize)
        memset(header.data(), 0, markerSize);
    return (UINT16)(0 - calculateChecksum16(reinterpret_cast<const UINT16*>(header.constData()), headerLength));
}

UINT16 volumeHeaderChecksum(const UByteArray & volume, const EFI_FIRMWARE_VOLUME_HEADER & volumeHeader)
{
    return (UINT16)(volumeHeader.Checksum - volumeHeaderSum(volume, volumeHeader.HeaderLength));
}

void addVolumeHeaderInfo(const UByteArray & volume, const EFI_FIRMWARE_VOLUME_HEADER & volumeHeader,
                         const UINT32 volumeSize, ItemInfo & info)
{
    const UINT32 zeroVector = offsetof(EFI_FIRMWARE_VOLUME_HEADER, ZeroVector);
    const UINT32 vectorRow = sizeof(volumeHeader.ZeroVector) / 2;
    std::vector<UString> zeroVectorRows;
    zeroVectorRows.push_back(spacedHexBytes(volume.mid(zeroVector, vectorRow)));
    zeroVectorRows.push_back(spacedHexBytes(volume.mid(zeroVector + vectorRow, vectorRow)));
    info.rows("Zero vector", zeroVectorRows);
    if (hasHpVolumeMarker(volume))
        info.text("Marker", UString(HP_BOOT_BLOCK_MARKER2));
    info.text("File system GUID", guidToUString(volumeHeader.FileSystemGuid, false));
    info.number("Revision", volumeHeader.Revision);
    info.hex("Attributes", volumeHeader.Attributes, 8);
    info.number("Erase polarity", (volumeHeader.Attributes & EFI_FVB_ERASE_POLARITY) != 0);
    info.checksum("Checksum", volumeHeader.Checksum, volumeHeaderChecksum(volume, volumeHeader), 4);
    const ByteReader reader(volume);
    const std::vector<EFI_FV_BLOCK_MAP_ENTRY> runs = readBlockMap(reader, volumeHeader.HeaderLength);
    if (runs.size() > 1) {
        addBlockMapRuns(runs, volumeSize, info);
        return;
    }
    EFI_FV_BLOCK_MAP_ENTRY entry = { };
    (void)reader.read(sizeof(EFI_FIRMWARE_VOLUME_HEADER), entry);
    addBlockMapInfo(entry, volumeSize, info);
}

// What is wrong with the header of a volume, in the order of its messages
struct VolumeHeaderFacts {
    VolumeHeaderFacts() : invalidChecksum(false), alignmentBitsSet(false), unaligned(false), unknownRevision(false)
    { }
    bool invalidChecksum;
    bool alignmentBitsSet;
    bool unaligned;
    bool unknownRevision;
};

static void reportVolumeHeader(ParserContext & context, const EFI_FIRMWARE_VOLUME_HEADER & volumeHeader,
                               const VolumeHeaderFacts & facts, const VolumeEntries & entries,
                               const UModelIndex & index)
{
    if (context.model->subtype(index) == Subtypes::UnknownVolume)
        context.msgWarning(VolumeMessages::FileSystemUnknown,
                           UString("Unknown file system ") + guidToUString(volumeHeader.FileSystemGuid), index);
    if (entries.invalidOffset != 0)
        context.msgError(
            VolumeMessages::EntrySizeInvalid,
            usprintf("Entry of the extended volume header at %Xh has an invalid size", entries.invalidOffset),
            index);
    if (entries.signature == IntegrityResults::Invalid)
        context.msgError(VolumeMessages::SignatureInvalid, UString("RSA signature of the volume is invalid"),
                         index);
    if (facts.invalidChecksum)
        context.msgError(VolumeMessages::HeaderChecksumInvalid, UString("Volume header checksum is invalid"),
                         index);
    if (facts.alignmentBitsSet)
        context.msgWarning(VolumeMessages::AlignmentWithoutCapability,
                           UString("Alignment bits set on volume without alignment capability"), index);
    if (facts.unaligned)
        context.msgWarning(VolumeMessages::Unaligned, UString("Unaligned volume"), index);
    if (facts.unknownRevision)
        context.msgWarning(VolumeMessages::RevisionUnknown,
                           usprintf("Unknown volume revision %u", volumeHeader.Revision), index);
}

UINT64 placeForAlignment(const ParserContext & context, const UModelIndex & parent, const UINT32 localOffset)
{
    const TreeModel* model = context.model;
    const UINT32 base = model->base(parent) + localOffset;
    for (UModelIndex item = parent; item.isValid(); item = model->parent(item)) {
        ADDRESS_MAPPING_RECORD mappingRecord = { };
        if (model->type(item) == Types::ElfSegment && model->record(item, mappingRecord))
            return mappingRecord.addressDiff + (base - model->base(item));
    }
    return base - context.imageState.imageBase;
}

USTATUS parseVolumeHeader(ParserContext & context, const UByteArray & volume, const UINT32 localOffset,
                          const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    if (volume.isEmpty())
        return U_INVALID_PARAMETER;

    // Check that there is space for the volume header and the first entry of its block map
    const ByteReader reader(volume);
    EFI_FIRMWARE_VOLUME_HEADER volumeHeader;
    EFI_FV_BLOCK_MAP_ENTRY entry;
    if (!reader.read(0, volumeHeader) || !reader.read(sizeof(EFI_FIRMWARE_VOLUME_HEADER), entry)) {
        context.msgError(VolumeMessages::SmallerThanHeader,
                         usprintf("Input volume size %Xh (%u) is smaller than volume header size 40h (64)",
                                  (UINT32)volume.size(), (UINT32)volume.size()));
        return U_INVALID_VOLUME;
    }
    if ((UINT32)ALIGN8(volumeHeader.HeaderLength) > (UINT32)volume.size()) {
        context.msgError(VolumeMessages::HeaderTooBig, UString("Volume header overlaps the end of data"));
        return U_INVALID_VOLUME;
    }
    const bool hasExtendedHeader = volumeHeader.Revision > 1 && volumeHeader.ExtHeaderOffset;
    EFI_FIRMWARE_VOLUME_EXT_HEADER extendedHeader = { };
    const bool extendedHeaderFits = !hasExtendedHeader
        || ((UINT32)ALIGN8(volumeHeader.ExtHeaderOffset + sizeof(EFI_FIRMWARE_VOLUME_EXT_HEADER))
                <= (UINT32)volume.size()
            && reader.read(volumeHeader.ExtHeaderOffset, extendedHeader)
            && reader.fits(volumeHeader.ExtHeaderOffset, extendedHeader.ExtHeaderSize));
    if (!extendedHeaderFits) {
        context.msgError(VolumeMessages::ExtendedHeaderTooBig,
                         UString("Extended volume header overlaps the end of data"));
        return U_INVALID_VOLUME;
    }
    if (volumeHeader.HeaderLength < sizeof(EFI_FIRMWARE_VOLUME_HEADER)) {
        context.msgError(VolumeMessages::HeaderLengthTooSmall,
                         usprintf("Input volume header length %04Xh (%hu) is smaller than volume header size",
                                  volumeHeader.HeaderLength, volumeHeader.HeaderLength));
        return U_INVALID_VOLUME;
    }
    // The checksum sums the header as 16-bit words, which would leave the last byte of an odd length out
    if (volumeHeader.HeaderLength % sizeof(UINT16) != 0) {
        context.msgError(VolumeMessages::HeaderLengthOdd,
                         usprintf("Input volume header length %04Xh (%hu) is not a multiple of 2",
                                  volumeHeader.HeaderLength, volumeHeader.HeaderLength));
        return U_INVALID_VOLUME;
    }

    // The header ends with the extended header, whose end can be unaligned. A volume can hold nothing but its
    // header, which names an area that has no files yet
    UINT32 headerSize = volumeHeader.HeaderLength;
    if (hasExtendedHeader)
        headerSize = volumeHeader.ExtHeaderOffset + extendedHeader.ExtHeaderSize;
    headerSize = ALIGN8(headerSize);
    const UINT8 subtype = volumeSubtype(volume, volumeHeader, headerSize);
    if (subtype == Subtypes::AppleMicrocodeVolume)
        headerSize = EFI_APPLE_MICROCODE_VOLUME_HEADER_SIZE;
    if (headerSize > (UINT32)volume.size())
        return U_INVALID_VOLUME;

    // The alignment of revision 1 volumes isn't checked, as their alignment bits are seldom set right. Revision 2
    // volumes in compressed data are copied into memory before use, and whatever unpacks them is unlikely to
    // misalign them, so their alignment isn't checked either. A weakly aligned volume can lie anywhere: it keeps
    // its files aligned only at the address it was linked for
    const bool isWeakAligned =
        volumeHeader.Revision > 1 && (volumeHeader.Attributes & EFI_FVB2_WEAK_ALIGNMENT) != 0;
    VolumeHeaderFacts facts;
    UINT32 alignment = VOLUME_DEFAULT_ALIGNMENT;
    if (volumeHeader.Revision == 1) {
        const bool alignmentCap = (volumeHeader.Attributes & EFI_FVB_ALIGNMENT_CAP) != 0;
        facts.alignmentBitsSet = !alignmentCap && (volumeHeader.Attributes & EFI_FVB_ALIGNMENT_BITS) != 0;
    }
    else if (volumeHeader.Revision == 2) {
        alignment = (UINT32)(1UL << ((volumeHeader.Attributes & EFI_FVB2_ALIGNMENT) >> 16));
        facts.unaligned = subtype != Subtypes::UnknownVolume
            && !isWeakAligned
            && !model->compressed(parent)
            && placeForAlignment(context, parent, localOffset) % alignment != 0;
    }
    else {
        facts.unknownRevision = true;
    }

    // Some firmware keeps an Apple CRC32 of the body and the used space of the volume in the zero vector
    const UINT32 volumeSize = (UINT32)volume.size();
    const UINT32 zeroVector = offsetof(EFI_FIRMWARE_VOLUME_HEADER, ZeroVector);
    UINT32 appleCrc32 = 0;
    UINT32 usedSpace = 0;
    (void)reader.read(zeroVector + VOLUME_ZERO_VECTOR_APPLE_CRC32_OFFSET, appleCrc32);
    (void)reader.read(zeroVector + VOLUME_ZERO_VECTOR_USED_SPACE_OFFSET, usedSpace);
    bool hasAppleCrc32 = false;
    if (appleCrc32 != 0) {
        const UINT32 crc =
            (UINT32)crc32(0, reinterpret_cast<const UINT8*>(volume.constData() + volumeHeader.HeaderLength),
                          volumeSize - volumeHeader.HeaderLength);
        hasAppleCrc32 = crc == appleCrc32;
    }

    facts.invalidChecksum = volumeHeader.Checksum != volumeHeaderChecksum(volume, volumeHeader);
    const bool erasePolarity = (volumeHeader.Attributes & EFI_FVB_ERASE_POLARITY) != 0;
    ItemInfo info;
    addVolumeHeaderInfo(volume, volumeHeader, volumeSize, info);

    // The extended header names the volume, and its entries can name and sign it
    UString name = guidToUString(volumeHeader.FileSystemGuid);
    VolumeEntries entries = { };
    UINT32 signedOffset = 0;
    if (hasExtendedHeader) {
        name = guidToUString(extendedHeader.FvName);
        info.size("Extended header size", extendedHeader.ExtHeaderSize);
        info.text("Volume GUID", guidToUString(extendedHeader.FvName, false));
        signedOffset = volumeHeader.ExtHeaderOffset + extendedHeader.ExtHeaderSize;
        entries = readVolumeEntries(volume, volumeHeader.ExtHeaderOffset + (UINT32)sizeof(extendedHeader),
                                    signedOffset, context.verifiedVolumes < MAX_VERIFIED_VOLUMES, info);
        if (entries.signatureChecked)
            context.verifiedVolumes += 1;
    }
    UString text = entries.name;
    if (hasAppleCrc32)
        text = UString("AppleCRC32");
    index = model->addItem(localOffset, Types::Volume, subtype, name, text, info.lines(), volume.left(headerSize),
                           volume.mid(headerSize), UByteArray(), parent);

    VOLUME_RECORD volumeRecord = { };
    volumeRecord.emptyByte = erasePolarity ? ERASED_BYTE : 0;
    volumeRecord.ffsVersion = 0;
    if (subtype == Subtypes::Ffs2Volume)
        volumeRecord.ffsVersion = FFS_VERSION_2;
    if (subtype == Subtypes::Ffs3Volume)
        volumeRecord.ffsVersion = FFS_VERSION_3;
    volumeRecord.hasExtendedHeader = hasExtendedHeader ? TRUE : FALSE;
    if (hasExtendedHeader)
        volumeRecord.extendedHeaderGuid = extendedHeader.FvName;
    volumeRecord.alignment = alignment;
    volumeRecord.revision = volumeHeader.Revision;
    volumeRecord.hasAppleCrc32 = hasAppleCrc32;
    volumeRecord.usedSpace = usedSpace;
    volumeRecord.isWeakAligned = isWeakAligned;
    model->addRecord(index, volumeRecord);
    addVolumeSignatureRecord(context, index, entries, signedOffset, volumeSize);
    reportVolumeHeader(context, volumeHeader, facts, entries, index);
    return U_SUCCESS;
}

// Whether the next file starts right at the end of the one before, where the bytes up to the aligned place should
// be blank. Some old volumes are built like that. A file at the aligned place comes first, and the size of a file
// whose own header is wrong tells nothing
static bool nextFileIsUnaligned(const UByteArray & volumeBody, const UINT32 fileOffset, const UINT32 fileEnd,
                                const UINT8 emptyByte)
{
    const UINT32 aligned = ALIGN8(fileEnd);
    if (aligned == fileEnd || isUniformByte(volumeBody.mid(fileEnd, aligned - fileEnd), emptyByte))
        return false;
    const ByteReader reader(volumeBody);
    EFI_FFS_FILE_HEADER header;
    return readValidFileHeader(reader, fileOffset, header)
        && readValidFileHeader(reader, fileEnd, header)
        && !readValidFileHeader(reader, aligned, header);
}

// Whether there is a file of this size, which fits. A size can be read from any data, but then neither the type
// nor the checksum of the header is right, and no other file follows. If one does, the file is only damaged
static bool isFileOfSize(const UByteArray & volumeBody, const UINT32 offset, const UINT32 size,
                         const UINT8 ffsVersion, const UINT8 revision)
{
    const ByteReader reader(volumeBody);
    EFI_FFS_FILE_HEADER header;
    if (!reader.read(offset, header))
        return false;
    if (isKnownFileType(header.Type) || hasRightHeaderChecksum(volumeBody, offset, ffsVersion, revision))
        return true;
    const UINT32 next = ALIGN8(offset + size);
    const UINT32 nextSize = getFileSize(volumeBody, next, ffsVersion, revision);
    return nextSize >= sizeof(EFI_FFS_FILE_HEADER)
        && reader.fits(next, nextSize)
        && hasRightHeaderChecksum(volumeBody, next, ffsVersion, revision);
}

USTATUS parseVolumeNonUefiData(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Data of a known format at the end of a volume need no padding around them
    RawAreaSearch search(context, data, index);
    search.placeOnly = true;
    RawAreaItem item;
    if (findNextRawAreaItem(search, 0, item) == U_SUCCESS && item.format && item.offset == 0) {
        const USTATUS result =
            parseRawArea(context, index, localOffset - model->headerSize(index), (UINT32)data.size());
        if (result != U_STORES_NOT_FOUND)
            return result;
    }

    // Other data is kept in a padding item, which is searched like other raw areas
    const UModelIndex paddingIndex =
        model->addItem(localOffset, Types::Padding, Subtypes::DataPadding, UString("Non-UEFI data"), UString(),
                       UString(), UByteArray(), data, UByteArray(), index);
    context.msgWarning(VolumeMessages::NonUefiDataInFreeSpace, UString("Non-UEFI data found in volume free space"),
                       paddingIndex);
    return parseRawArea(context, paddingIndex);
}

// What the files of a volume's body are parsed with
struct VolumeBody {
    UModelIndex index;
    UByteArray data;
    UINT32 headerSize;
    UINT32 usedSpace;
    UINT8 emptyByte;
    bool probe;
};

// Free space has to hold the byte of the erase polarity. Some volumes of erase polarity 0 are filled with FFh
// behind their files all the same, up to the end
static bool isFilledWrong(const VolumeBody & volume, const UINT32 offset)
{
    const int headerSize = sizeof(EFI_FFS_FILE_HEADER);
    return volume.emptyByte != ERASED_BYTE
        && isUniformByte(volume.data.mid((int)offset, headerSize), ERASED_BYTE)
        && isUniformByte(volume.data.mid((int)offset), ERASED_BYTE);
}

// The free space at the end of a volume, which ends the files. The used space the zero vector states is kept
// when it ends where the free space starts. Non-empty data in it starts at a place aligned to 8 bytes, as files do
static USTATUS parseVolumeFreeSpace(ParserContext & context, const VolumeBody & volume, const UINT32 offset)
{
    TreeModel* model = context.model;
    const bool usedSpaceEndsHere = volume.usedSpace > 0 && volume.usedSpace == offset + volume.headerSize;
    if (!volume.probe && usedSpaceEndsHere) {
        VOLUME_USED_SPACE_RECORD usedSpaceRecord = { };
        usedSpaceRecord.usedSpace = volume.usedSpace;
        model->addRecord(volume.index, usedSpaceRecord);
        const UString text = model->text(volume.index);
        const UString usedText = text.isEmpty() ? UString("UsedSpace") : text + UString(" UsedSpace");
        model->setText(volume.index, usedText);
    }

    const UByteArray freeSpace = volume.data.mid(offset);
    const bool filledWrong = isFilledWrong(volume, offset);
    if (filledWrong && volume.probe)
        return U_STORES_NOT_FOUND;
    if (filledWrong || isUniformByte(freeSpace, volume.emptyByte)) {
        const UString name("Volume free space");
        const UModelIndex index = model->addItem(volume.headerSize + offset, Types::FreeSpace, 0, name, UString(),
                                                 UString(), UByteArray(), freeSpace, UByteArray(), volume.index);
        if (filledWrong)
            context.msgWarning(VolumeMessages::FreeSpaceFilledWrong,
                               UString("Volume free space is filled with FFh instead of 00h, which the erase "
                                       "polarity asks for"),
                               index);
        return U_SUCCESS;
    }
    const UINT32 size = (UINT32)freeSpace.size();
    UINT32 firstData = 0;
    while (firstData < size && (UINT8)freeSpace.at(firstData) == volume.emptyByte)
        firstData++;
    const UINT32 dataOffset = firstData - firstData % 8;
    if (dataOffset > 0 && volume.probe)
        return U_STORES_NOT_FOUND;
    if (dataOffset > 0)
        model->addItem(volume.headerSize + offset, Types::FreeSpace, 0, UString("Volume free space"), UString(),
                       UString(), UByteArray(), freeSpace.left(dataOffset), UByteArray(), volume.index);
    parseVolumeNonUefiData(context, freeSpace.mid(dataOffset), volume.headerSize + offset + dataOffset,
                           volume.index);
    return U_SUCCESS;
}

// Files are aligned to 8 bytes in their volume, and the bytes that align them are empty by the volume's erase
// polarity. They are kept with the file in front of them, and its info shows unexpected ones
static void keepFileAlignmentBytes(ParserContext & context, const VolumeBody & volume, const UINT32 fileEnd,
                                   const UModelIndex & fileIndex)
{
    const UINT32 count = std::min((UINT32)ALIGN8(fileEnd) - fileEnd, (UINT32)volume.data.size() - fileEnd);
    if (count == 0)
        return;
    const UByteArray alignmentBytes = volume.data.mid(fileEnd, count);
    if (!isUniformByte(alignmentBytes, volume.emptyByte)) {
        const char* expected = volume.emptyByte ? "FFh" : "00h";
        context.msgWarning(FileMessages::AlignmentBytesUnexpected,
                           usprintf("Unexpected bytes found in file alignment area, should all be %s", expected),
                           fileIndex);
        context.addPin(fileIndex, PinReasons::NotUnderstood, NotUnderstoodCauses::AlignmentBytes);
        context.model->addInfoLine(fileIndex, UString("Alignment bytes: ") + spacedHexBytes(alignmentBytes));
    }
    // Every byte of the image is in an item
    context.model->setAlignmentBytes(fileIndex, alignmentBytes);
}

// A file whose size can't be right ends the files of the volume, and the rest is non-UEFI data. A volume can hold
// a vendor's table in place of files, which is no fault
static USTATUS parseVolumeRest(ParserContext & context, const VolumeBody & volume, const UINT32 offset,
                               const bool sizeInvalid)
{
    if (volume.probe)
        return U_STORES_NOT_FOUND;
    if (sizeInvalid) {
        RawAreaSearch search(context, volume.data, volume.index);
        RawAreaItem item;
        if (!rawAreaFormats.startAt(search, offset, item))
            context.msgError(FileMessages::SizeInvalid, UString("File header parsing failed with invalid size"),
                             volume.index);
    }
    parseVolumeNonUefiData(context, volume.data.mid(offset), volume.headerSize + offset, volume.index);
    return U_SUCCESS;
}

// Parses the header of the file at the offset, whose size can be wrong in two known ways: a Phoenix hash file can
// state only the size of its table, and a file with an encrypted volume the size of what stands before it
static USTATUS parseVolumeFile(ParserContext & context, const VolumeBody & volume, const UINT32 offset,
                               UINT32 & fileSize, UModelIndex & fileIndex)
{
    TreeModel* model = context.model;
    const UINT32 shortBy = phoenixHashFileShortBy(volume.data, offset, fileSize);
    fileSize += shortBy;
    const UINT32 encryptedSize =
        encryptedDataSize(ByteReader(volume.data), (UINT64)offset + sizeof(EFI_FFS_FILE_HEADER));
    if (encryptedSize > 0)
        fileSize = std::max(fileSize, (UINT32)sizeof(EFI_FFS_FILE_HEADER) + encryptedSize);
    const USTATUS result = parseFileHeader(context, volume.data.mid(offset, fileSize), volume.headerSize + offset,
                                           volume.index, fileIndex);
    if (!volume.probe && shortBy > 0) {
        const UModelIndex messageIndex = fileIndex.isValid() ? fileIndex : volume.index;
        context.msgWarning(PhoenixMessages::HashFileSizeDiffers,
                           usprintf("Phoenix protected ranges hash file has %Xh bytes, but its header states only "
                                    "the size of its table, %Xh",
                                    fileSize, fileSize - shortBy),
                           messageIndex);
    }
    if (result == U_SUCCESS)
        return U_SUCCESS;
    if (volume.probe)
        return U_STORES_NOT_FOUND;
    context.msgError(FileMessages::HeaderFailed,
                     UString("File header parsing failed with error ") + errorCodeToUString(result), volume.index);
    // Keep the bytes of a file that failed to parse in the tree, and continue after it as before
    if (!fileIndex.isValid())
        fileIndex = model->addItem(volume.headerSize + offset, Types::Padding, Subtypes::DataPadding,
                                   UString("Non-UEFI data"), UString(), UString(), UByteArray(),
                                   volume.data.mid(offset, fileSize), UByteArray(), volume.index);
    return U_SUCCESS;
}

// Reports a valid file once if an earlier valid one that isn't a pad file has its GUID, and keeps the GUIDs the
// pad files use, as a pad file written anew must take its volume's one. The GUIDs seen so far are kept in a set,
// as comparing every pair of files is quadratic, and a volume can hold thousands of small files
static void checkFileGuids(ParserContext & context, const VolumeBody & volume)
{
    TreeModel* model = context.model;
    const UModelIndex & index = volume.index;
    std::set<EFI_GUID, OperatorLessForGuids> seenGuids;
    std::map<EFI_GUID, UINT32, OperatorLessForGuids> padFileGuidCounts;
    std::vector<EFI_GUID> padFileGuids; // in the order each first appears
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex current = index.model()->index(i, 0, index);
        if (model->type(current) != Types::File)
            continue;
        const UByteArray fileHeader = model->header(current);
        EFI_FFS_FILE_HEADER header;
        if (!ByteReader(fileHeader).read(0, header))
            continue;
        const EFI_GUID guid = header.Name;
        const bool valid = isValidFileState(header.State, volume.emptyByte);
        if (valid && seenGuids.count(guid) > 0)
            context.msgWarning(FileMessages::DuplicateGuid,
                               UString("File with duplicate GUID ") + guidToUString(guid), current);
        // Pad files usually share one GUID, so they are checked against earlier files, but not remembered
        if (model->subtype(current) != EFI_FV_FILETYPE_PAD) {
            if (valid)
                seenGuids.insert(guid);
            continue;
        }
        UINT32 & count = padFileGuidCounts[guid];
        if (count == 0)
            padFileGuids.push_back(guid);
        count++;
    }

    for (size_t i = 0; i < padFileGuids.size() && !volume.probe; i++) {
        PAD_FILE_GUID_RECORD padFileGuidRecord = { };
        padFileGuidRecord.guid = padFileGuids[i];
        padFileGuidRecord.count = padFileGuidCounts[padFileGuids[i]];
        if (i == MAX_PAD_FILE_GUID_RECORDS || !model->addRecord(index, padFileGuidRecord)) {
            context.msgWarning(FileMessages::TooManyPadFileGuids,
                               UString("Too many pad file GUIDs to keep, the rest are left out"), index);
            break;
        }
    }
}

UINT32 endOfVolumeFiles(const UByteArray & volume)
{
    const ByteReader reader(volume);
    EFI_FIRMWARE_VOLUME_HEADER header;
    if (!reader.read(0, header) || header.Signature != EFI_FV_SIGNATURE)
        return 0;
    EFI_FIRMWARE_VOLUME_EXT_HEADER extendedHeader = { };
    UINT64 offset = header.HeaderLength;
    if (header.Revision > 1 && header.ExtHeaderOffset != 0) {
        if (!reader.read(header.ExtHeaderOffset, extendedHeader))
            return 0;
        offset = (UINT64)header.ExtHeaderOffset + extendedHeader.ExtHeaderSize;
    }
    offset = ALIGN8(offset);
    UINT8 ffsVersion = 0;
    const UINT8 subtype = volumeSubtype(volume, header, (UINT32)std::min(offset, reader.size()));
    if (subtype == Subtypes::Ffs2Volume)
        ffsVersion = FFS_VERSION_2;
    if (subtype == Subtypes::Ffs3Volume)
        ffsVersion = FFS_VERSION_3;
    const char emptyByte = (header.Attributes & EFI_FVB_ERASE_POLARITY) != 0 ? ERASED_BYTE : 0;
    UINT64 end = 0;
    while (reader.fits(offset, sizeof(EFI_FFS_FILE_HEADER))) {
        if (isUniformByte(volume.mid((int)offset, sizeof(EFI_FFS_FILE_HEADER)), emptyByte))
            return (UINT32)end;
        const UINT32 size = getFileSize(volume, (UINT32)offset, ffsVersion, header.Revision);
        if (size < sizeof(EFI_FFS_FILE_HEADER) || !reader.fits(offset, size))
            return 0;
        end = offset + size;
        offset = ALIGN8(end);
    }
    return 0;
}

USTATUS parseVolumeBody(ParserContext & context, const UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    if (!probe && context.nestedTooDeep(index))
        return U_SUCCESS;
    if (model->subtype(index) == Subtypes::NvramVolume)
        return parseNvramStores(context, index);
    if (model->subtype(index) == Subtypes::AppleMicrocodeVolume) {
        parseIntelMicrocodeVolume(context, index);
        return U_SUCCESS;
    }

    VolumeBody volume;
    volume.index = index;
    volume.data = model->body(index);
    volume.headerSize = model->headerSize(index);
    volume.usedSpace = 0;
    volume.emptyByte = ERASED_BYTE;
    volume.probe = probe;
    UINT8 ffsVersion = FFS_VERSION_2;
    UINT8 revision = 2;
    VOLUME_RECORD volumeRecord;
    if (model->record(index, volumeRecord)) {
        volume.emptyByte = volumeRecord.emptyByte;
        ffsVersion = volumeRecord.ffsVersion;
        volume.usedSpace = volumeRecord.usedSpace;
        revision = volumeRecord.revision;
    }
    // An unknown file system, which the message about its GUID names, has no files to look for
    if (ffsVersion != FFS_VERSION_2 && ffsVersion != FFS_VERSION_3)
        return U_SUCCESS;

    const UINT32 volumeBodySize = (UINT32)volume.data.size();
    UINT32 fileOffset = 0;
    bool unalignedFiles = false;
    while (fileOffset < volumeBodySize) {
        if (!probe && context.hasMaxItems(index)) {
            model->addItem(volume.headerSize + fileOffset, Types::Padding, Subtypes::DataPadding,
                           UString("Data not parsed"), UString(), UString(), UByteArray(),
                           volume.data.mid(fileOffset), UByteArray(), index);
            break;
        }
        UINT32 fileSize = getFileSize(volume.data, fileOffset, ffsVersion, revision);
        const UINT32 remaining = volumeBodySize - fileOffset;
        const UByteArray header =
            volume.data.mid(fileOffset, (int)std::min((UINT32)sizeof(EFI_FFS_FILE_HEADER), remaining));
        if (isUniformByte(header, volume.emptyByte) || isFilledWrong(volume, fileOffset)) {
            const USTATUS result = parseVolumeFreeSpace(context, volume, fileOffset);
            if (result != U_SUCCESS)
                return result;
            break;
        }
        // A size that can't even hold a file header means there is no file here
        const bool sizeInvalid = fileSize < sizeof(EFI_FFS_FILE_HEADER);
        if (sizeInvalid || remaining < sizeof(EFI_FFS_FILE_HEADER) || remaining < fileSize) {
            const USTATUS result = parseVolumeRest(context, volume, fileOffset, sizeInvalid);
            if (result != U_SUCCESS)
                return result;
            break;
        }
        if (!isFileOfSize(volume.data, fileOffset, fileSize, ffsVersion, revision)) {
            const USTATUS result = parseVolumeRest(context, volume, fileOffset, false);
            if (result != U_SUCCESS)
                return result;
            break;
        }

        UModelIndex fileIndex;
        const USTATUS result = parseVolumeFile(context, volume, fileOffset, fileSize, fileIndex);
        if (result != U_SUCCESS)
            return result;
        fileOffset += fileSize;
        if (nextFileIsUnaligned(volume.data, fileOffset - fileSize, fileOffset, volume.emptyByte)) {
            if (!probe && !unalignedFiles)
                context.msgWarning(FileMessages::FilesNotAligned,
                                   UString("Files follow each other without alignment to 8 bytes"), index);
            unalignedFiles = true;
            continue;
        }
        if (!probe)
            keepFileAlignmentBytes(context, volume, fileOffset, fileIndex);
        fileOffset = ALIGN8(fileOffset);
    }

    checkFileGuids(context, volume);
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex current = index.model()->index(i, 0, index);
        switch (model->type(current)) {
            case Types::File:    parseFileBody(context, current); break;
            case Types::Padding:
            case Types::FreeSpace:
                // No parsing required
                break;
            default: return U_UNKNOWN_ITEM_TYPE;
        }
        context.reportFirstPassProgress(current);
    }
    return U_SUCCESS;
}
