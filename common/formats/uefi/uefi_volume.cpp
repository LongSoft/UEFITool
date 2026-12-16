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
#include "../../messagenumbers.h"
#include "../../resolver.h"
#include "../../bytereader.h"
#include <map>
#include <set>
#include <algorithm>
#include <iostream>
#include <iterator>
#include "../../compression/tiano.h"
#include "../amd/amd_psp_directory.h"
#include "../../ffs.h"
#include "uefi_acpi.h"
#include "uefi_capsule.h"
#include "uefi_depex.h"
#include "uefi_pe.h"
#include "../controllers/ene_firmware.h"
#include "../formats.h"
#include "../controllers/microchip_manifest.h"
#include "../ami/ami_capsule_header.h"
#include "../ami/ami_hash_file.h"
#include "../ami/ami_rom_layout.h"
#include "../dell/dell_hash_table.h"
#include "../dell/dell_sist_block.h"
#include "../hp/hp_boot_block.h"
#include "../hp/hp_copy_table.h"
#include "../hp/hp_range_table.h"
#include "../hp/hp_rom_layout.h"
#include "../hp/hp_signature_page.h"
#include "../hp/hp_version_block.h"
#include "../insyde/insyde_stored_file.h"
#include "../intel/intel_bios_info.h"
#include "../intel/intel_bpdt.h"
#include "../intel/intel_cpd.h"
#include "../intel/intel_cse_extension.h"
#include "../intel/intel_fpt.h"
#include "../intel/intel_ifwi.h"
#include "../intel/intel_image.h"
#include "../intel/intel_fit.h"
#include "../intel/intel_fsp.h"
#include "../intel/intel_key_signature.h"
#include "../intel/intel_me_code.h"
#include "../intel/intel_me_manifest.h"
#include "../intel/intel_microcode.h"
#include "../intel/intel_pfr.h"
#include "../intel/intel_string_packs.h"
#include "../microsoft/microsoft_slic.h"
#include "../misc/pictures.h"
#include "../misc/smbios_table.h"
#include "../msi/msi_data.h"
#include "../phoenix/phoenix_cmos_map.h"
#include "../phoenix/phoenix_evsa.h"
#include "../phoenix/phoenix_hash_file.h"
#include "../phoenix/phoenix_volume.h"
#include "uefi_default_settings.h"
#include "uefi_nsdb.h"
#include "uefi_package_offsets.h"
#include "uefi_pcd_database.h"
#include "uefi_option_rom.h"
#include "uefi_build_path.h"
#include "uefi_trusted_key_hash.h"
#include "uefi_fmp_capsule.h"
#include "uefi_startup_ap.h"
#include "uefi_volume_entry.h"
#include "uefi_vss.h"
#include "../../guiddatabase.h"
#include "../../iteminfo.h"
#include "../../nvram.h"
#include "../../peimage.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../keydatabase.h"
#include "../../nvramparser.h"
#include "../../crypto/rsa.h"
#include "../../crypto/sha1.h"
#include "../../crypto/sha2.h"
#include "../../crypto/sm3.h"
#include "../../parserinvariants.h"
#include "../../protectedranges.h"
#include "uefi_file.h"
#include "uefi_section.h"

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

// The size of an encrypted volume in the body of a file, or 0 when there is none. The signature behind the data is
// two numbers, each with a type, a size and at most 33 bytes, in a sequence that has a type and a size too
UINT32 encryptedDataSize(const ByteReader & reader, const UINT64 offset)
{
    const UINT32 overhead = sizeof(ENCRYPTED_DATA_HEADER) + ENCRYPTED_DATA_SIGNATURE_SIZE;
    ENCRYPTED_DATA_HEADER header;
    std::vector<UINT8> signature;
    if (!reader.read(offset, header)
        || header.Signature != ENCRYPTED_DATA_SIGNATURE
        || header.TotalSize <= overhead
        || (header.TotalSize - overhead) % ENCRYPTED_DATA_BLOCK_SIZE != 0
        || !reader.readArray(offset + header.TotalSize - ENCRYPTED_DATA_SIGNATURE_SIZE,
                             ENCRYPTED_DATA_SIGNATURE_SIZE, signature))
        return 0;
    const UINT32 second = 4 + signature[3];
    if (signature[0] != 0x30
        || signature[2] != 0x02
        || signature[3] > 33
        || signature[second] != 0x02
        || signature[1] != 2 + signature[3] + 2 + signature[second + 1]
        || signature[1] > ENCRYPTED_DATA_SIGNATURE_SIZE - 2)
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

USTATUS parseVolumeHeader(ParserContext & context, const UByteArray & volume, const UINT32 localOffset,
                          const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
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

    // Check sanity of HeaderLength value
    if ((UINT32)ALIGN8(volumeHeader.HeaderLength) > (UINT32)volume.size()) {
        context.msgError(VolumeMessages::HeaderTooBig, UString("Volume header overlaps the end of data"));
        return U_INVALID_VOLUME;
    }
    // Check sanity of ExtHeaderOffset value
    const bool hasExtendedHeader = volumeHeader.Revision > 1 && volumeHeader.ExtHeaderOffset;
    EFI_FIRMWARE_VOLUME_EXT_HEADER extendedHeader;
    if (hasExtendedHeader
        && ((UINT32)ALIGN8(volumeHeader.ExtHeaderOffset + sizeof(EFI_FIRMWARE_VOLUME_EXT_HEADER))
                > (UINT32)volume.size()
            || !reader.read(volumeHeader.ExtHeaderOffset, extendedHeader))) {
        context.msgError(VolumeMessages::ExtendedHeaderTooBig,
                         UString("Extended volume header overlaps the end of data"));
        return U_INVALID_VOLUME;
    }

    // Calculate volume header size
    UINT32 headerSize;
    EFI_GUID extendedHeaderGuid = { 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0 } };
    if (hasExtendedHeader) {
        headerSize = volumeHeader.ExtHeaderOffset + extendedHeader.ExtHeaderSize;
        extendedHeaderGuid = extendedHeader.FvName;
    }
    else {
        headerSize = volumeHeader.HeaderLength;
    }

    // Extended header end can be unaligned
    headerSize = ALIGN8(headerSize);

    // Check for volume structure to be known
    bool isUnknown = true;
    bool isNvramVolume = false;
    bool isAppleMicrocodeVolume = false;
    UINT8 ffsVersion = 0;

    // HP marks its NVRAM volume with its file system GUID too, and that volume holds a VSS2 store right after the
    // header instead of files
    UByteArray guid = UByteArray(reinterpret_cast<const char*>(&volumeHeader.FileSystemGuid), sizeof(EFI_GUID));
    const UByteArray storeSignature = volume.mid(headerSize, sizeof(EFI_GUID));
    VSS2_VARIABLE_STORE_HEADER storeHeader;
    if (guid == EFI_HP_FILE_SYSTEM_GUID
        && (storeSignature == NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID || storeSignature == NVRAM_VSS2_STORE_GUID)
        && reader.read(headerSize, storeHeader)
        && storeHeader.Format == NVRAM_VSS_VARIABLE_STORE_FORMATTED) {
        isUnknown = false;
        isNvramVolume = true;
    }
    // Check for FFS v2 volume
    else if (std::find(FFSv2Volumes.begin(), FFSv2Volumes.end(), guid) != FFSv2Volumes.end()) {
        isUnknown = false;
        ffsVersion = 2;
    }
    // Check for FFS v3 volume
    else if (std::find(FFSv3Volumes.begin(), FFSv3Volumes.end(), guid) != FFSv3Volumes.end()) {
        isUnknown = false;
        ffsVersion = 3;
    }
    // Check for VSS NVRAM volume
    else if (guid == NVRAM_MAIN_STORE_VOLUME_GUID
             || guid == NVRAM_ADDITIONAL_STORE_VOLUME_GUID
             || guid == NVRAM_SYSTEM_NV_DATA_VOLUME_GUID) {
        isUnknown = false;
        isNvramVolume = true;
    }
    // Check for Apple Microcode volume, which older Apple images mark with a file system GUID of all zeros
    else if (guid == EFI_APPLE_MICROCODE_VOLUME_GUID
             || (guid == ZERO_GUID && isIntelMicrocodeVolume(volume, volumeHeader.HeaderLength))) {
        isUnknown = false;
        isAppleMicrocodeVolume = true;
        headerSize = EFI_APPLE_MICROCODE_VOLUME_HEADER_SIZE;
    }

    // Check volume revision and alignment
    bool msgAlignmentBitsSet = false;
    bool msgUnaligned = false;
    bool msgUnknownRevision = false;
    UINT32 alignment = 0x10000; // Default volume alignment is 64K
    if (volumeHeader.Revision == 1) {
        // Acquire alignment capability bit
        bool alignmentCap = (volumeHeader.Attributes & EFI_FVB_ALIGNMENT_CAP) != 0;
        if (!alignmentCap) {
            if (volumeHeader.Attributes & 0xFFFF0000)
                msgAlignmentBitsSet = true;
        }
        // Do not check for volume alignment on revision 1 volumes
        // No one gives a single damn about setting it correctly
    }
    else if (volumeHeader.Revision == 2) {
        // Acquire alignment
        alignment = (UINT32)(1UL << ((volumeHeader.Attributes & EFI_FVB2_ALIGNMENT) >> 16));
        // Check alignment. Volumes in compressed data are copied into memory before use, and whatever unpacks
        // them is unlikely to misalign them, so their alignment isn't checked
        if (!isUnknown
            && !model->compressed(parent)
            && ((model->base(parent) + localOffset - context.imageState.imageBase) % alignment) != 0)
            msgUnaligned = true;
    }
    else {
        msgUnknownRevision = true;
    }

    // Check attributes
    // Determine value of empty byte
    UINT8 emptyByte = volumeHeader.Attributes & EFI_FVB_ERASE_POLARITY ? 0xFF : 0x00;

    // Check for AppleCRC32 and UsedSpace in ZeroVector
    bool hasAppleCrc32 = false;
    UINT32 volumeSize = (UINT32)volume.size();
    UINT32 appleCrc32;
    UINT32 usedSpace;
    memcpy(&appleCrc32, volumeHeader.ZeroVector + 8, sizeof(appleCrc32));
    memcpy(&usedSpace, volumeHeader.ZeroVector + 12, sizeof(usedSpace));
    if (appleCrc32 != 0) {
        // Calculate CRC32 of the volume body
        UINT32 crc =
            (UINT32)crc32(0, reinterpret_cast<const UINT8*>(volume.constData() + volumeHeader.HeaderLength),
                          volumeSize - volumeHeader.HeaderLength);
        if (crc == appleCrc32) {
            hasAppleCrc32 = true;
        }
    }

    // Check header checksum by recalculating it
    bool msgInvalidChecksum = false;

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
    UByteArray tempHeader = volume.left(volumeHeader.HeaderLength);
    reinterpret_cast<EFI_FIRMWARE_VOLUME_HEADER*>(tempHeader.data())->Checksum = 0;
    UINT16 calculated =
        calculateChecksum16(reinterpret_cast<const UINT16*>(tempHeader.constData()), volumeHeader.HeaderLength);
    if (volumeHeader.Checksum != calculated)
        msgInvalidChecksum = true;

    // Get info. A volume can hold nothing but its header, which names an area that has no files yet
    if (headerSize > (UINT32)volume.size()) {
        return U_INVALID_VOLUME;
    }
    UByteArray header = volume.left(headerSize);
    UByteArray body = volume.mid(headerSize);
    UString name = guidToUString(volumeHeader.FileSystemGuid);
    const UINT8* zeroVector = volumeHeader.ZeroVector;
    UString info =
        usprintf("Zero vector:\n%02X %02X %02X %02X %02X %02X %02X %02X\n"
                 "%02X %02X %02X %02X %02X %02X %02X %02X\nFile system GUID: ",
                 zeroVector[0], zeroVector[1], zeroVector[2], zeroVector[3], zeroVector[4], zeroVector[5],
                 zeroVector[6], zeroVector[7], zeroVector[8], zeroVector[9], zeroVector[10], zeroVector[11],
                 zeroVector[12], zeroVector[13], zeroVector[14], zeroVector[15])
        + guidToUString(volumeHeader.FileSystemGuid, false)
        + usprintf("\nRevision: %u\nAttributes: %08Xh\nErase polarity: %u\nChecksum: %04Xh", volumeHeader.Revision,
                   volumeHeader.Attributes, (emptyByte ? 1 : 0), volumeHeader.Checksum)
        + (msgInvalidChecksum ? usprintf(", invalid, should be %04Xh", calculated) : UString(", valid"));

    // Block size and blocks number
    UString infoNumBlocks = usprintf("Number of blocks: %Xh (%u)", entry.NumBlocks, entry.NumBlocks);
    UString infoLength = usprintf("Length: %Xh (%u)", entry.Length, entry.Length);
    if (entry.NumBlocks == 0) {
        infoNumBlocks += UString(", invalid, can not be zero");
    }
    if (entry.Length == 0) {
        infoLength += UString(", invalid, can not be zero");
    }
    if (entry.NumBlocks != 0 && entry.Length != 0) {
        UINT32 volumeAltSize = entry.NumBlocks * entry.Length;
        if (volumeSize != volumeAltSize) {
            if (volumeAltSize % entry.Length == 0 && volumeSize % entry.Length == 0) {
                infoNumBlocks += usprintf(", invalid, should be %Xh", volumeSize / entry.Length);
                infoLength += ", valid";
            }
            else if (volumeAltSize % entry.NumBlocks == 0 && volumeSize % entry.NumBlocks == 0) {
                infoNumBlocks += ", valid";
                infoLength += usprintf(", invalid, should be %Xh", volumeSize / entry.NumBlocks);
            }
        }
        else {
            infoNumBlocks += ", valid";
            infoLength += ", valid";
        }
    }
    info += "\n" + infoNumBlocks + "\n" + infoLength;

    // Extended header
    VolumeEntries entries = { };
    UINT32 signedOffset = 0;
    if (hasExtendedHeader) {
        info += usprintf("\nExtended header size: %Xh (%u)\nVolume GUID: ", extendedHeader.ExtHeaderSize,
                         extendedHeader.ExtHeaderSize)
            + guidToUString(extendedHeader.FvName, false);
        name = guidToUString(extendedHeader.FvName); // Replace FFS GUID with volume GUID
        ItemInfo entriesInfo;
        signedOffset = volumeHeader.ExtHeaderOffset + extendedHeader.ExtHeaderSize;
        entries = readVolumeEntries(volume, volumeHeader.ExtHeaderOffset + (UINT32)sizeof(extendedHeader),
                                    signedOffset, context.verifiedVolumes < MAX_VERIFIED_VOLUMES, entriesInfo);
        info += entriesInfo.below();
        if (entries.signatureChecked)
            context.verifiedVolumes += 1;
    }

    // Add text
    UString text = entries.name;
    if (hasAppleCrc32)
        text = UString("AppleCRC32");

    // Add tree item
    UINT8 subtype = Subtypes::UnknownVolume;
    if (!isUnknown) {
        if (ffsVersion == 2)
            subtype = Subtypes::Ffs2Volume;
        else if (ffsVersion == 3)
            subtype = Subtypes::Ffs3Volume;
        else if (isNvramVolume)
            subtype = Subtypes::NvramVolume;
        else if (isAppleMicrocodeVolume)
            subtype = Subtypes::AppleMicrocodeVolume;
    }
    index = model->addItem(localOffset, Types::Volume, subtype, name, text, info, header, body, UByteArray(),
                           Movable, parent);

    // Add the record of the created volume
    VOLUME_RECORD volumeRecord = { };
    volumeRecord.emptyByte = emptyByte;
    volumeRecord.ffsVersion = ffsVersion;
    volumeRecord.hasExtendedHeader = hasExtendedHeader ? TRUE : FALSE;
    volumeRecord.extendedHeaderGuid = extendedHeaderGuid;
    volumeRecord.alignment = alignment;
    volumeRecord.revision = volumeHeader.Revision;
    volumeRecord.hasAppleCrc32 = hasAppleCrc32;
    volumeRecord.usedSpace = usedSpace;
    volumeRecord.isWeakAligned =
        (volumeHeader.Revision > 1 && (volumeHeader.Attributes & EFI_FVB2_WEAK_ALIGNMENT));
    model->addRecord(index, volumeRecord);
    addVolumeSignatureRecord(context, index, entries, signedOffset, volumeSize);

    // Show messages
    if (isUnknown)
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
    if (msgInvalidChecksum)
        context.msgError(VolumeMessages::HeaderChecksumInvalid, UString("Volume header checksum is invalid"),
                         index);
    if (msgAlignmentBitsSet)
        context.msgWarning(VolumeMessages::AlignmentWithoutCapability,
                           UString("Alignment bits set on volume without alignment capability"), index);
    if (msgUnaligned)
        context.msgWarning(VolumeMessages::Unaligned, UString("Unaligned volume"), index);
    if (msgUnknownRevision)
        context.msgWarning(VolumeMessages::RevisionUnknown,
                           usprintf("Unknown volume revision %u", volumeHeader.Revision), index);

    return U_SUCCESS;
}

// Whether the next file starts right at the end of the one before, where the bytes up to the aligned place should
// be blank. Some old volumes are built like that. A file at the aligned place comes first, and the size of a file
// whose own header is wrong tells nothing
static bool nextFileIsUnaligned(const UByteArray & volumeBody, const UINT32 fileOffset, const UINT32 fileEnd,
                                const UINT8 emptyByte)
{
    const UINT32 aligned = ALIGN8(fileEnd);
    const ByteReader reader(volumeBody);
    EFI_FFS_FILE_HEADER header;
    return aligned != fileEnd
        && !isUniformByte(volumeBody.mid(fileEnd, aligned - fileEnd), emptyByte)
        && readValidFileHeader(reader, fileOffset, header)
        && readValidFileHeader(reader, fileEnd, header)
        && !readValidFileHeader(reader, aligned, header);
}

USTATUS parseVolumeNonUefiData(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Data of a known format at the end of a volume need no padding around them. HP's signature can stand in front
    // of such data
    RawAreaSearch search(context, data, index);
    search.placeOnly = true;
    RawAreaItem item;
    if (context.findNextRawAreaItem(search, 0, item) == U_SUCCESS
        && item.format
        && (item.offset == 0 || item.offset == HP_VERSION_SIGNATURE_SIZE))
        return context.parseRawArea(index, localOffset - model->headerSize(index), (UINT32)data.size());

    // Add padding tree item
    UModelIndex paddingIndex =
        model->addItem(localOffset, Types::Padding, Subtypes::DataPadding, UString("Non-UEFI data"), UString(),
                       UString(), UByteArray(), data, UByteArray(), Fixed, index);
    context.msgWarning(VolumeMessages::NonUefiDataInFreeSpace, UString("Non-UEFI data found in volume free space"),
                       paddingIndex);

    // Parse contents as raw area
    return context.parseRawArea(paddingIndex);
}

USTATUS parseVolumeBody(ParserContext & context, const UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid()) {
        return U_INVALID_PARAMETER;
    }
    if (!probe && context.nestedTooDeep(index)) {
        return U_SUCCESS;
    }

    // Get volume header size and body
    UByteArray volumeBody = model->body(index);
    UINT32 volumeHeaderSize = model->headerSize(index);

    // Parse NVRAM volume with a dedicated function
    if (model->subtype(index) == Subtypes::NvramVolume) {
        return context.parseNvramStores(index);
    }

    // Parse Microcode volume with a dedicated function. Microcode isn't UEFI PI, so UEFIFind's default mode leaves
    // the body whole
    if (model->subtype(index) == Subtypes::AppleMicrocodeVolume) {
        if (context.nonPiParsing)
            parseIntelMicrocodeVolume(context, index);
        return U_SUCCESS;
    }

    // Get required values from the volume's record
    UINT8 emptyByte = 0xFF;
    UINT8 ffsVersion = 2;
    UINT32 usedSpace = 0;
    UINT8 revision = 2;
    VOLUME_RECORD volumeRecord;
    if (model->record(index, volumeRecord)) {
        emptyByte = volumeRecord.emptyByte;
        ffsVersion = volumeRecord.ffsVersion;
        usedSpace = volumeRecord.usedSpace;
        revision = volumeRecord.revision;
    }

    // Check for unknown FFS version
    if (ffsVersion != 2 && ffsVersion != 3) {
        context.msgWarning(VolumeMessages::FfsVersionUnknown, usprintf("Unknown FFS version %d", ffsVersion),
                           index);
        return U_SUCCESS;
    }

    // Search for and parse all files
    UINT32 volumeBodySize = (UINT32)volumeBody.size();
    UINT32 fileOffset = 0;
    bool unalignedFiles = false;

    while (fileOffset < volumeBodySize) {
        UINT32 fileSize = getFileSize(volumeBody, fileOffset, ffsVersion, revision);

        // Check that we are at the empty space
        UByteArray header = volumeBody.mid(
            fileOffset, (int)std::min(sizeof(EFI_FFS_FILE_HEADER), (size_t)volumeBodySize - fileOffset));
        if (isUniformByte(header, emptyByte)) { // Empty space
            // Check volume usedSpace entry to be valid
            if (!probe && usedSpace > 0 && usedSpace == fileOffset + volumeHeaderSize) {
                VOLUME_USED_SPACE_RECORD usedSpaceRecord = { };
                usedSpaceRecord.usedSpace = usedSpace;
                model->addRecord(index, usedSpaceRecord);
                const UString text = model->text(index);
                model->setText(index, text.isEmpty() ? UString("UsedSpace") : text + " UsedSpace");
            }

            // Check free space to be actually free
            UByteArray freeSpace = volumeBody.mid(fileOffset);
            if (!isUniformByte(freeSpace, emptyByte)) {
                // Search for the first non-empty byte
                UINT32 i;
                UINT32 size = (UINT32)freeSpace.size();
                const UINT8* current = reinterpret_cast<const UINT8*>(freeSpace.constData());
                for (i = 0; i < size; i++) {
                    if (*current++ != emptyByte) {
                        break; // Exit from parsing loop
                    }
                }

                // Align found index to file alignment
                // It must be possible because minimum 16 bytes of empty were found before
                if (i != ALIGN8(i)) {
                    i = ALIGN8(i) - 8;
                }

                // Add all bytes before as free space
                if (i > 0) {
                    if (probe)
                        return U_STORES_NOT_FOUND;
                    UByteArray free = freeSpace.left(i);

                    // Add free space item
                    model->addItem(volumeHeaderSize + fileOffset, Types::FreeSpace, 0,
                                   UString("Volume free space"), UString(), UString(), UByteArray(), free,
                                   UByteArray(), Movable, index);
                }

                // Parse non-UEFI data
                parseVolumeNonUefiData(context, freeSpace.mid(i), volumeHeaderSize + fileOffset + i, index);
            }
            else {
                // Add free space item
                model->addItem(volumeHeaderSize + fileOffset, Types::FreeSpace, 0, UString("Volume free space"),
                               UString(), UString(), UByteArray(), freeSpace, UByteArray(), Movable, index);
            }

            break; // Exit from parsing loop
        }

        // A size that can't even hold a file header means there is no file here, so the rest is non-UEFI data
        if (fileSize < sizeof(EFI_FFS_FILE_HEADER)) {
            if (probe)
                return U_STORES_NOT_FOUND;
            // A volume can hold a vendor's table in place of files
            RawAreaSearch search(context, volumeBody, index);
            RawAreaItem item;
            if (!rawAreaFormats.startAt(search, fileOffset, item))
                context.msgError(FileMessages::SizeInvalid,
                                 UString("File header parsing failed with invalid size"), index);
            parseVolumeNonUefiData(context, volumeBody.mid(fileOffset), volumeHeaderSize + fileOffset, index);
            break; // Exit from parsing loop
        }

        // We aren't at the end of empty space
        // Check that the remaining space can still have a file in it
        if (volumeBodySize - fileOffset
                < sizeof(EFI_FFS_FILE_HEADER) // Remaining space is smaller than the smallest possible file
            || volumeBodySize - fileOffset < fileSize) { // Remaining space is smaller than non-empty file size
            if (probe)
                return U_STORES_NOT_FOUND;
            // Parse non-UEFI data
            parseVolumeNonUefiData(context, volumeBody.mid(fileOffset), volumeHeaderSize + fileOffset, index);

            break; // Exit from parsing loop
        }

        // Parse current file's header
        const UINT32 shortBy = phoenixHashFileShortBy(volumeBody, fileOffset, fileSize);
        fileSize += shortBy;
        const UINT32 encryptedSize =
            encryptedDataSize(ByteReader(volumeBody), (UINT64)fileOffset + sizeof(EFI_FFS_FILE_HEADER));
        if (encryptedSize > 0)
            fileSize = std::max(fileSize, (UINT32)sizeof(EFI_FFS_FILE_HEADER) + encryptedSize);
        UModelIndex fileIndex;
        USTATUS result = parseFileHeader(context, volumeBody.mid(fileOffset, fileSize),
                                         volumeHeaderSize + fileOffset, index, fileIndex);
        if (!probe && shortBy > 0) {
            context.msgWarning(
                PhoenixMessages::HashFileSizeDiffers,
                usprintf("Phoenix protected ranges hash file states the size of its table, %Xh, as its own, "
                         "which is %Xh",
                         fileSize - shortBy, fileSize),
                fileIndex.isValid() ? fileIndex : index);
        }
        if (result) {
            if (probe)
                return U_STORES_NOT_FOUND;
            context.msgError(FileMessages::HeaderFailed,
                             UString("File header parsing failed with error ") + errorCodeToUString(result),
                             index);
            // Keep the bytes of a file that failed to parse in the tree, and continue after it as before
            if (!fileIndex.isValid()) {
                fileIndex = model->addItem(volumeHeaderSize + fileOffset, Types::Padding, Subtypes::DataPadding,
                                           UString("Non-UEFI data"), UString(), UString(), UByteArray(),
                                           volumeBody.mid(fileOffset, fileSize), UByteArray(), Fixed, index);
            }
        }

        // Move to next file
        fileOffset += fileSize;
        if (nextFileIsUnaligned(volumeBody, fileOffset - fileSize, fileOffset, emptyByte)) {
            if (!probe && !unalignedFiles)
                context.msgWarning(FileMessages::FilesNotAligned,
                                   UString("Files follow each other without alignment to 8 bytes"), index);
            unalignedFiles = true;
            continue;
        }

        if (!probe) {
            // Check for alignment bytes after the current file
            // Files must be aligned to 8 bytes boundary inside the FFS volume
            // The alignment byte should be equal to 0xFF (erasePolarity = 1) or 0x00 (erasePolarity = 0)
            UINT32 numAlignmentBytes = ALIGN8(fileOffset) - fileOffset;

            // We might be at the very end of the volume, need a check for it
            if (volumeBodySize < fileOffset + numAlignmentBytes) {
                numAlignmentBytes = volumeBodySize - fileOffset;
            }

            if (numAlignmentBytes > 0) {
                UByteArray alignmentBytes = volumeBody.mid(fileOffset, numAlignmentBytes);
                // Check alignment bytes to be sane
                if (!isUniformByte(alignmentBytes, emptyByte)) {
                    context.msgWarning(FileMessages::AlignmentBytesUnexpected,
                                       usprintf("Unexpected bytes found in file alignment area, should all be %s",
                                                emptyByte ? "FFh" : "00h"),
                                       fileIndex);
                    context.addPin(fileIndex, PinReasons::NotUnderstood, NotUnderstoodCauses::AlignmentBytes);

                    // Add unexpected alignment bytes to tree item info
                    UString info;
                    for (UINT32 i = 0; i < numAlignmentBytes; i++) {
                        info += usprintf(i ? " %02X" : "%02X", (UINT8)alignmentBytes.at(i));
                    }
                    model->addInfoLine(fileIndex, UString("Alignment bytes: ") + info);
                }

                // Store alignment bytes for upholding parsing pre/post-conditions (aka "every byte is
                // accounted for")
                model->setAlignmentBytes(fileIndex, alignmentBytes);
            }
        }

        // Adjust fileOffset
        fileOffset = ALIGN8(fileOffset);
    }

    // Check for duplicate GUIDs: report a file once if an earlier file that isn't a pad file has its GUID.
    // The GUIDs seen so far are kept in a set, as comparing every pair of files is quadratic, and
    // a volume can hold thousands of small files
    std::set<EFI_GUID, OperatorLessForGuids> seenGuids;
    std::map<EFI_GUID, UINT32, OperatorLessForGuids> padFileGuidCounts;
    std::vector<EFI_GUID> padFileGuids; // in the order each first appears
    for (int i = 0; i < model->rowCount(index); i++) {
        UModelIndex current = index.model()->index(i, 0, index);

        // Skip non-file entries
        if (model->type(current) != Types::File) {
            continue;
        }

        const UByteArray fileHeader = model->header(current);
        EFI_GUID guid;
        if (!ByteReader(fileHeader).read(0, guid))
            continue;
        if (seenGuids.count(guid) > 0) {
            context.msgWarning(FileMessages::DuplicateGuid,
                               UString("File with duplicate GUID ") + guidToUString(guid), current);
        }

        // Pad files usually share one GUID, so they are checked against earlier files, but not remembered
        if (model->subtype(current) != EFI_FV_FILETYPE_PAD) {
            seenGuids.insert(guid);
        }
        else if (padFileGuidCounts[guid]++ == 0) {
            padFileGuids.push_back(guid);
        }
    }

    // Keep the GUIDs the pad files use, as a pad file written anew must take its volume's one
    for (size_t i = 0; i < padFileGuids.size() && !probe; i++) {
        PAD_FILE_GUID_RECORD padFileGuidRecord = { };
        padFileGuidRecord.guid = padFileGuids[i];
        padFileGuidRecord.count = padFileGuidCounts[padFileGuids[i]];
        if (i == MAX_PAD_FILE_GUID_RECORDS || !model->addRecord(index, padFileGuidRecord)) {
            context.msgWarning(FileMessages::TooManyPadFileGuids,
                               UString("Too many pad file GUIDs to keep, the rest are left out"), index);
            break;
        }
    }

    // Parse bodies
    for (int i = 0; i < model->rowCount(index); i++) {
        UModelIndex current = index.model()->index(i, 0, index);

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
