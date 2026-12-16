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
#include "uefi_volume.h"
#include "uefi_section.h"

UINT32 getFileSize(const UByteArray & volume, const UINT32 fileOffset, const UINT8 ffsVersion,
                   const UINT8 revision)
{
    const ByteReader reader(volume);
    EFI_FFS_FILE_HEADER fileHeader;
    if (!reader.read(fileOffset, fileHeader)) {
        return 0;
    }

    if (ffsVersion == 2) {
        UINT32 size = uint24ToUint32(fileHeader.Size);
        // Special case of Lenovo large file insize FFSv2 Rev2 volume
        if (revision == 2 && (fileHeader.Attributes & FFS_ATTRIB_LARGE_FILE)) {
            EFI_FFS_FILE_HEADER2_LENOVO fileHeader2Lenovo;
            if (!reader.read(fileOffset, fileHeader2Lenovo)) {
                return 0;
            }
            return (UINT32)fileHeader2Lenovo.ExtendedSize;
        }

        return size;
    }
    else if (ffsVersion == 3) {
        if (fileHeader.Attributes & FFS_ATTRIB_LARGE_FILE) {
            EFI_FFS_FILE_HEADER2 fileHeader2;
            if (!reader.read(fileOffset, fileHeader2)) {
                return 0;
            }
            return (UINT32)fileHeader2.ExtendedSize;
        }

        return uint24ToUint32(fileHeader.Size);
    }

    return 0;
}

USTATUS parseFileHeader(ParserContext & context, const UByteArray & file, const UINT32 localOffset,
                        const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
    if (file.isEmpty()) {
        return U_INVALID_PARAMETER;
    }
    EFI_FFS_FILE_HEADER fileHeader;
    if (!ByteReader(file).read(0, fileHeader)) {
        return U_INVALID_FILE;
    }

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    bool isWeakAligned = false;
    UINT32 volumeAlignment = 0xFFFFFFFF;
    UINT8 volumeRevision = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(context, parent, volumeRecord)) {
        ffsVersion = volumeRecord.ffsVersion;
        volumeAlignment = volumeRecord.alignment;
        volumeRevision = volumeRecord.revision;
        isWeakAligned = volumeRecord.isWeakAligned;
    }

    // Get file header
    UByteArray header = file.left(sizeof(EFI_FFS_FILE_HEADER));
    if (fileHeader.Attributes & FFS_ATTRIB_LARGE_FILE) {
        if (ffsVersion == 2 && volumeRevision == 2) {
            if ((UINT32)file.size() < sizeof(EFI_FFS_FILE_HEADER2_LENOVO))
                return U_INVALID_FILE;
            header = file.left(sizeof(EFI_FFS_FILE_HEADER2_LENOVO));
        }
        if (ffsVersion == 3) {
            if ((UINT32)file.size() < sizeof(EFI_FFS_FILE_HEADER2))
                return U_INVALID_FILE;
            header = file.left(sizeof(EFI_FFS_FILE_HEADER2));
        }
    }

    // Check file alignment
    bool msgUnalignedFile = false;
    UINT8 alignmentPower = ffsAlignmentTable[(fileHeader.Attributes & FFS_ATTRIB_DATA_ALIGNMENT) >> 3];
    if (volumeRevision > 1 && (fileHeader.Attributes & FFS_ATTRIB_DATA_ALIGNMENT2)) {
        alignmentPower = ffsAlignment2Table[(fileHeader.Attributes & FFS_ATTRIB_DATA_ALIGNMENT) >> 3];
    }

    UINT32 alignment = (UINT32)(1UL << alignmentPower);
    if ((localOffset + header.size()) % alignment) {
        msgUnalignedFile = true;
    }

    // Check file alignment against volume alignment
    bool msgFileAlignmentIsGreaterThanVolumeAlignment = false;
    if (!isWeakAligned && volumeAlignment < alignment) {
        msgFileAlignmentIsGreaterThanVolumeAlignment = true;
    }

    // Get file body
    UByteArray body;
    // Zero-body-sized files are OK per UEFI PI spec
    if (file.size() > header.size()) {
        body = file.mid(header.size());
    }

    // Check for file tail presence
    UByteArray tail;
    bool msgInvalidTailValue = false;
    UINT16 tailValue = 0;
    bool msgTailedFileTooSmall = false;
    if (volumeRevision == 1 && (fileHeader.Attributes & FFS_ATTRIB_TAIL_PRESENT)) {
        // Check if the file actually has at least 2 bytes of body
        if ((UINT32)body.size() < sizeof(UINT16)) {
            msgTailedFileTooSmall = true;
        }
        else {
            // Get tail and remove it from file body
            tail = body.right(sizeof(UINT16));
            body = body.left(body.size() - sizeof(UINT16));

            // Check file tail
            if (ByteReader(tail).read(0, tailValue)
                && fileHeader.IntegrityCheck.TailReference != (UINT16)~tailValue)
                msgInvalidTailValue = true;
        }
    }

    // Check header checksum
    UINT8 calculatedHeader = 0x100
        - (calculateSum8(reinterpret_cast<const UINT8*>(header.constData()), (UINT32)header.size())
           - fileHeader.IntegrityCheck.Checksum.Header
           - fileHeader.IntegrityCheck.Checksum.File
           - fileHeader.State);
    bool msgInvalidHeaderChecksum = false;
    if (fileHeader.IntegrityCheck.Checksum.Header != calculatedHeader) {
        msgInvalidHeaderChecksum = true;
    }

    // Check data checksum
    // Data checksum must be calculated
    bool msgInvalidDataChecksum = false;
    bool msgDataChecksumForEmptyFile = false;
    UINT8 calculatedData = 0;
    if (fileHeader.Attributes & FFS_ATTRIB_CHECKSUM) {
        if (body.size() == 0)
            msgDataChecksumForEmptyFile = true;
        else
            calculatedData =
                calculateChecksum8(reinterpret_cast<const UINT8*>(body.constData()), (UINT32)body.size());
    }
    // Data checksum must be one of predefined values
    else if (volumeRevision == 1) {
        calculatedData = FFS_FIXED_CHECKSUM;
    }
    else {
        calculatedData = FFS_FIXED_CHECKSUM2;
    }

    if (body.size() > 0 && fileHeader.IntegrityCheck.Checksum.File != calculatedData) {
        msgInvalidDataChecksum = true;
    }

    // Check file type
    bool msgUnknownType = false;
    if (fileHeader.Type > EFI_FV_FILETYPE_MM_CORE_STANDALONE && fileHeader.Type != EFI_FV_FILETYPE_PAD) {
        msgUnknownType = true;
    };

    // Get info
    UString name;
    if (fileHeader.Type != EFI_FV_FILETYPE_PAD) {
        name = guidToUString(fileHeader.Name);
    }
    else {
        name = UString("Padding file");
    }

    UString info = UString("File GUID: ")
        + guidToUString(fileHeader.Name, false)
        + usprintf("\nType: %02Xh\nAttributes: %02Xh\nState: %02Xh", fileHeader.Type, fileHeader.Attributes,
                   fileHeader.State)
        + usprintf("\nHeader checksum: %02Xh", fileHeader.IntegrityCheck.Checksum.Header)
        + (msgInvalidHeaderChecksum ? usprintf(", invalid, should be %02Xh", calculatedHeader)
                                    : UString(", valid"))
        + usprintf("\nData checksum: %02Xh", fileHeader.IntegrityCheck.Checksum.File)
        + (msgInvalidDataChecksum ? usprintf(", invalid, should be %02Xh", calculatedData) : UString(", valid"));

    UString text;
    bool isVtf = false;
    bool isDxeCore = false;
    // Check if the file is a Volume Top File
    UByteArray fileGuid = UByteArray(reinterpret_cast<const char*>(&fileHeader.Name), sizeof(EFI_GUID));
    if (fileGuid == EFI_FFS_VOLUME_TOP_FILE_GUID) {
        // Mark it as the last VTF
        // This information will later be used to determine memory addresses of uncompressed image elements
        // Because the last byte of the last VFT is mapped to 0xFFFFFFFF physical memory address
        isVtf = true;
        text = UString("Volume Top File");
    }
    // Check if the file is the first DXE Core
    else if (fileGuid == EFI_DXE_CORE_GUID || fileGuid == AMI_CORE_DXE_GUID) {
        // Mark is as first DXE core
        // This information may be used to determine DXE volume offset for old AMI or post-IBB protected ranges
        isDxeCore = true;
    }

    // Construct fixed state
    ItemFixedState fixed = (ItemFixedState)((fileHeader.Attributes & FFS_ATTRIB_FIXED) != 0);

    // Add tree item
    index = model->addItem(localOffset, Types::File, fileHeader.Type, name, text, info, header, body, tail, fixed,
                           parent);

    // Add the record of the created file
    FILE_RECORD fileRecord = { };
    fileRecord.emptyByte = (fileHeader.State & EFI_FILE_ERASE_POLARITY) ? 0xFF : 0x00;
    fileRecord.guid = fileHeader.Name;
    model->addRecord(index, fileRecord);
    if (fileHeader.Attributes & FFS_ATTRIB_FIXED)
        context.addPin(index, PinReasons::FfsFixedAttribute);

    // Override lastVtf index, if needed. Only the highest VTF outside of compressed data ends right below 4 GB,
    // where the image is mapped from, and files the PSP loads are parsed before the volumes around them
    const bool keepLastVtf = context.imageState.lastVtf.isValid()
        && !model->compressed(context.imageState.lastVtf)
        && (model->compressed(index) || model->base(index) < model->base(context.imageState.lastVtf));
    if (isVtf && !keepLastVtf) {
        context.imageState.lastVtf = index;
    }

    // Override first DXE core index, if needed
    if (isDxeCore && !context.imageState.dxeCore.isValid()) {
        context.imageState.dxeCore = index;
    }

    // Show messages
    if (msgUnalignedFile)
        context.msgWarning(FileMessages::Unaligned, UString("Unaligned file"), index);
    if (msgFileAlignmentIsGreaterThanVolumeAlignment)
        context.msgWarning(
            FileMessages::AlignmentAboveVolume,
            usprintf("File alignment %Xh is greater than parent volume alignment %Xh", alignment, volumeAlignment),
            index);
    if (msgInvalidHeaderChecksum)
        context.msgError(FileMessages::HeaderChecksumInvalid,
                         usprintf("Invalid file header checksum %02Xh, should be %02Xh",
                                  fileHeader.IntegrityCheck.Checksum.Header, calculatedHeader),
                         index);
    if (msgInvalidDataChecksum)
        context.msgError(FileMessages::DataChecksumInvalid,
                         usprintf("Invalid file data checksum %02Xh, should be %02Xh",
                                  fileHeader.IntegrityCheck.Checksum.File, calculatedData),
                         index);
    if (msgInvalidTailValue)
        context.msgError(FileMessages::TailInvalid, usprintf("Invalid file tail value %04Xh", tailValue), index);
    if (msgUnknownType)
        context.msgWarning(FileMessages::TypeUnknown, usprintf("Unknown file type %02Xh", fileHeader.Type), index);
    if (msgTailedFileTooSmall)
        context.msgError(FileMessages::TooSmallForTail, UString("File with a tail is too small"), index);
    if (msgDataChecksumForEmptyFile)
        context.msgError(FileMessages::EmptyWithDataChecksum,
                         UString("Data checksum attribute set for empty file"), index);

    return U_SUCCESS;
}

// A body that starts with an NVAR entry, or is erased, as an NVAR store file holds
static bool nvarStoreOrErased(const UByteArray & body)
{
    UINT32 signature = 0;
    return (ByteReader(body).read(0, signature) && signature == NVRAM_NVAR_ENTRY_SIGNATURE)
        || isUniformByte(body, 0xFF);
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

USTATUS parseFileBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Do not parse non-file bodies
    if (model->type(index) != Types::File)
        return U_SUCCESS;

    // Parse padding file body
    if (model->subtype(index) == EFI_FV_FILETYPE_PAD)
        return parsePadFileBody(context, index);

    // Parse raw files as raw areas
    if (model->subtype(index) == EFI_FV_FILETYPE_RAW || model->subtype(index) == EFI_FV_FILETYPE_ALL) {
        FILE_RECORD fileRecord = { };
        (void)model->record(index, fileRecord);
        const UByteArray fileGuid(reinterpret_cast<const char*>(&fileRecord.guid), sizeof(EFI_GUID));

        // Parse AMI ROM hole. The data the hole is kept for can be a volume or other known items, so UEFIFind's
        // default mode, which parses UEFI PI and what leads to it, parses it too
        if (isAmiRomHoleGuid(fileGuid)) {
            model->setText(index, UString("AMI ROM hole"));
            // Mark ROM hole file as Fixed in the image
            model->setFixed(index, Fixed);
            context.addPin(index, PinReasons::RomHole);
            return context.parseRawArea(index);
        }

        // The other files named by their GUID hold nothing that leads to UEFI PI, so UEFIFind's default mode
        // leaves them whole
        if (context.nonPiParsing) {
            // Parse NVAR store. A file of its GUID holding something else, such as a DVAR store after erased
            // bytes, is parsed as other raw files
            if (fileGuid == NVRAM_NVAR_STORE_FILE_GUID && nvarStoreOrErased(model->body(index))) {
                model->setText(index, UString("NVAR store"));
                return context.parseNvarStore(index);
            }
            if (fileGuid == NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID) {
                model->setText(index, UString("NVRAM external defaults"));
                return context.parseNvarStore(index);
            }
            if (fileGuid == NVRAM_NVAR_BB_DEFAULTS_FILE_GUID) {
                model->setText(index, UString("NVAR BB defaults"));
                return context.parseNvarStore(index);
            }
            // Parse vendor hash file
            if (fileGuid == PHOENIX_HASH_FILE_GUID) {
                return parsePhoenixHashFile(context, index);
            }
            if (fileGuid == PHOENIX_CMOS_MAP_FILE_GUID && parsePhoenixCmosMap(context, index) == U_SUCCESS) {
                return U_SUCCESS;
            }
            // Parse HP ROM layout table, a file of its GUID without the table's signature is parsed as other raw
            // files
            if (fileGuid == HP_ROM_LAYOUT_FILE_GUID && parseHpRomLayoutFile(context, index) == U_SUCCESS) {
                return U_SUCCESS;
            }
        }

        // Brute-force mode tries the body as an image once the normal parse is done, which it keeps
        if (context.bruteForce)
            context.bruteForceImageBodies.push_back(index);
        if (parseSections(context, model->body(index), index, true) != U_SUCCESS) {
            // UEFIFind's default mode searches the body for volumes only, which it then looks for
            if (!context.nonPiParsing)
                return context.parseRawArea(index);
            // Without sections, a raw file holds the same data a raw section can: vendors put PE images,
            // NVAR stores and ACPI tables into raw files without a section around them
            if (parseAmiNvar(context, index, true) == U_SUCCESS) {
                model->setText(index, UString("NVAR store"));
                return U_SUCCESS;
            }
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
            return context.parseRawArea(index);
        }
    }

    // An encrypted volume is all there is to show of a file that holds one
    const UByteArray body = model->body(index);
    const UINT32 encryptedSize = encryptedDataSize(ByteReader(body), 0);
    if (encryptedSize != 0 && encryptedSize == (UINT32)body.size()) {
        const UINT32 dataSize =
            encryptedSize - (UINT32)sizeof(ENCRYPTED_DATA_HEADER) - ENCRYPTED_DATA_SIGNATURE_SIZE;
        model->setText(index, UString("Encrypted data"));
        model->addInfo(
            index,
            usprintf("\nEncrypted data size: %Xh (%u)\nEncrypted data signature: ECDSA", dataSize, dataSize));
        const UByteArray header = model->header(index);
        EFI_FFS_FILE_HEADER fileHeader;
        (void)ByteReader(header).read(0, fileHeader);
        const UINT32 statedSize = uint24ToUint32(fileHeader.Size);
        if (header.size() == sizeof(fileHeader) && statedSize != sizeof(fileHeader) + encryptedSize)
            model->addInfo(index, usprintf("\nSize in the file header: %Xh (%u)", statedSize, statedSize));
        return U_SUCCESS;
    }

    // Parse sections
    return parseSections(context, body, index);
}

// Data of the startup code that some firmware puts into a padding file, with nothing behind it
struct PAD_FILE_DATA {
    UINT32 size;
    const char* name;
    UString info;
};

// Finds out if the data of a padding file, which ends distance bytes before the end of its volume, is such data
static bool isStartupCodeData(const UByteArray & data, const UINT64 distance, const UINT8 emptyByte,
                              PAD_FILE_DATA & found)
{
    const ByteReader reader(data);
    UINT64 address = 0;
    if (!reader.read(0, address))
        return false;
    if (address == RESET_VECTOR_ADDRESS) {
        found.size = sizeof(address);
        found.name = "Reset vector address";
        found.info = usprintf("Address: %08Xh", (UINT32)address);
    }
    else {
        UINT8 jump = 0;
        if (distance + (UINT64)data.size() != TOP_SWAP_STARTUP_BLOCK_SIZE + TOP_SWAP_STARTUP_CODE_SIZE
            || !reader.read(TOP_SWAP_STARTUP_CODE_JUMP_OFFSET, jump)
            || (jump != 0xE9 && jump != 0xEB)
            || !reader.fits(0, TOP_SWAP_STARTUP_CODE_SIZE)
            || data.left(TOP_SWAP_STARTUP_CODE_SIZE)
                    .indexOf(UByteArray(TOP_SWAP_STARTUP_CODE_PROTECTED_MODE,
                                        TOP_SWAP_STARTUP_CODE_PROTECTED_MODE_SIZE))
                < 0)
            return false;
        found.size = TOP_SWAP_STARTUP_CODE_SIZE;
        found.name = "Top swap startup code";
        found.info =
            usprintf("Top swap block size: %Xh (%u)", TOP_SWAP_STARTUP_BLOCK_SIZE, TOP_SWAP_STARTUP_BLOCK_SIZE);
    }
    return isUniformByte(data.mid(found.size), emptyByte);
}

USTATUS parsePadFileBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UByteArray body = model->body(index);

    // Check if all bytes of the file are empty, by the erase polarity of the volume it is in
    UINT8 emptyByte = 0xFF;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(context, index, volumeRecord))
        emptyByte = volumeRecord.emptyByte;

    // Check if the whole padding file is empty
    if (isUniformByte(body, emptyByte))
        return U_SUCCESS;

    // Search for the first non-empty byte
    UINT32 nonEmptyByteOffset;
    UINT32 size = (UINT32)body.size();
    const UINT8* current = reinterpret_cast<const UINT8*>(body.constData());
    for (nonEmptyByteOffset = 0; nonEmptyByteOffset < size; nonEmptyByteOffset++) {
        if (*current++ != emptyByte)
            break;
    }

    // Add all bytes before as free space...
    UINT32 headerSize = model->headerSize(index);
    if (nonEmptyByteOffset >= 8) {
        // Align free space to 8 bytes boundary
        if (nonEmptyByteOffset != ALIGN8(nonEmptyByteOffset))
            nonEmptyByteOffset = ALIGN8(nonEmptyByteOffset) - 8;

        UByteArray free = body.left(nonEmptyByteOffset);

        // Add tree item
        model->addItem(headerSize, Types::FreeSpace, 0, UString("Free space"), UString(), UString(), UByteArray(),
                       free, UByteArray(), Movable, index);
    }
    else {
        nonEmptyByteOffset = 0;
    }

    // ... and all bytes after as a padding
    UByteArray padding = body.mid(nonEmptyByteOffset);

    // Check for that data to be recovery startup AP data for x86
    // https://github.com/tianocore/edk2/blob/stable/202011/BaseTools/Source/C/GenFv/GenFvInternalLib.c#L106
    // The data is found as an item of the raw area, as are the FIT and the components it lists behind it.
    // UEFIFind's default mode looks for none of them, so there the data is like any other in a padding file
    if (context.nonPiParsing && padding.left(STARTUP_AP_DATA_SIZE) == STARTUP_AP_DATA_X86_128K) {
        // Rename the file
        model->setName(index, UString("Startup AP data padding file"));
        return context.parseRawArea(index, nonEmptyByteOffset);
    }

    const UINT64 fileEnd = (UINT64)model->offset(index) + headerSize + size;
    const UINT64 volumeSize = model->fullSize(model->parent(index));
    PAD_FILE_DATA found;
    if (fileEnd <= volumeSize && isStartupCodeData(padding, volumeSize - fileEnd, emptyByte, found)) {
        model->setName(index, UString(found.name) + UString(" padding file"));
        const UINT32 dataOffset = headerSize + nonEmptyByteOffset;
        model->addItem(dataOffset, Types::Padding, Subtypes::DataPadding, UString(found.name), UString(),
                       found.info, UByteArray(), padding.left(found.size), UByteArray(), Fixed, index);
        if ((UINT32)padding.size() > found.size)
            model->addItem(dataOffset + found.size, Types::FreeSpace, 0, UString("Free space"), UString(),
                           UString(), UByteArray(), padding.mid(found.size), UByteArray(), Movable, index);
        return U_SUCCESS;
    }
    else { // Not a data array
        // Add tree item
        UModelIndex dataIndex = model->addItem(headerSize + nonEmptyByteOffset, Types::Padding,
                                               Subtypes::DataPadding, UString("Non-UEFI data"), UString(),
                                               UString(), UByteArray(), padding, UByteArray(), Fixed, index);

        // Show message
        context.msgWarning(FileMessages::NonUefiDataInPadFile, UString("Non-UEFI data found in padding file"),
                           dataIndex);

        // Rename the file
        model->setName(index, UString("Non-empty padding file"));

        // Parse contents as raw area, some vendors keep microcode updates and other items in padding files
        (void)context.parseRawArea(dataIndex);
        return U_SUCCESS;
    }

    return U_SUCCESS;
}
