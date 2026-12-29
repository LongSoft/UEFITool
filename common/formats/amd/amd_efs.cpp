/* amd_efs.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the embedded firmware structure of AMD flash images.
 */

#include "amd_efs.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "amd_chipset_firmware.h"
#include "amd_image.h"
#include "amd_psp_directory.h"
#include "amd_psp_file.h"

// Whether an image slot header with a checksum that holds is at the offset
static bool isAmdSlotHeader(const UByteArray & amdImage, const UINT32 offset)
{
    AMD_ISH_DIRECTORY_TABLE tbl;
    if (!ByteReader(amdImage).read(offset, tbl))
        return false;
    const UINT32 checksumOffset =
        offsetof(AMD_ISH_DIRECTORY_TABLE, Checksum) + sizeof(AMD_ISH_DIRECTORY_TABLE::Checksum);
    // Erased bytes and zeros have the checksum FFFFFFFFh, the value an erased checksum field holds too
    return tbl.Checksum != AMD_ERASED_DWORD
        && fletcher32(amdImage.mid(offset + checksumOffset, sizeof(AMD_ISH_DIRECTORY_TABLE) - checksumOffset))
        == tbl.Checksum;
}

// An unused pointer is 0 or erased. Some have an erased one without its highest byte
static bool isUnusedPointer(const UINT32 pointer)
{
    return pointer == 0 || pointer == AMD_ERASED_DWORD || pointer == AMD_ERASED_24_BITS;
}

// Adds a pointer of the embedded firmware structure as a line of its info, with the offset it leads to
static void addEfsPointer(ItemInfo & info, const UString & name, const UINT32 pointer, const UINT32 offset,
                          const bool found)
{
    UString value = usprintf("%08Xh, ", pointer);
    if (isUnusedPointer(pointer))
        value += UString("not provided");
    else if (offset == UINT32_MAX)
        value += UString("outside of the image");
    else if (!found)
        value += usprintf("no directory at offset %Xh", offset);
    else
        value += usprintf("offset %Xh", offset);
    const UString label = name + UString(" pointer");
    info.phrases(label.toLocal8Bit(), value);
}

// Some images have the xHCI firmware right behind the first 20h bytes of the structure, so the later pointers and
// the generation aren't there. Its first two bytes can't be those of a pointer, as directories are aligned
static bool endsAtXhciFirmware(const ByteReader & reader, const UINT64 structure)
{
    LE_UINT16 magic = { };
    return reader.read(structure + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS2_Entry), magic) && magic == AMD_XHCI_MAGIC;
}

// The probe of an embedded firmware structure at efsOffset of a ROM of span bytes at start succeeds only when one
// of its PSP directory pointers leads to a directory header, which this checks in place. Copying the ROM to probe
// each structure made data that repeats the structure's signature take time growing with the square of its size.
// With validChecksum, the directory's checksum must be valid too
bool amdEfsMayPointToDirectory(const UByteArray & image, const UINT32 start, const UINT32 span,
                               const UINT32 efsOffset, const bool validChecksum)
{
    if (efsOffset >= span || (UINT64)start + span > (UINT64)image.size())
        return false;
    const ByteReader reader(image);
    const UINT32 romSize = amdRomSize(span);
    UINT64 fetEnd = efsOffset
        + (std::min((UINT64)sizeof(AMD_EMBEDDED_FIRMWARE), (UINT64)span - efsOffset)
           & ~(UINT64)(sizeof(UINT32) - 1));
    if (endsAtXhciFirmware(reader, (UINT64)start + efsOffset))
        fetEnd = std::min(fetEnd, (UINT64)efsOffset + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS2_Entry));
    const UINT32 pointers[] = { offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
                                offsetof(AMD_EMBEDDED_FIRMWARE, NewPSP_Directory),
                                offsetof(AMD_EMBEDDED_FIRMWARE, BackupPSP_Directory) };
    for (size_t i = 0; i < sizeof(pointers) / sizeof(pointers[0]); i++) {
        const UINT64 field = (UINT64)efsOffset + pointers[i];
        UINT32 pointer = 0;
        if (field >= fetEnd || !reader.read((UINT64)start + field, pointer))
            continue;
        const UINT64 directory = amdPhysicalOffset(pointer, romSize);
        UINT32 cookie = 0;
        if (directory % 16 || directory + sizeof(UINT32) > span || !reader.read((UINT64)start + directory, cookie))
            continue;
        bool directoryThere = isAmdDirectoryCookie(cookie);
        if (validChecksum)
            directoryThere = pspDirectoryChecksumValid(image, (UINT32)(start + directory));
        if (directoryThere)
            return true;
    }
    return false;
}

// Parses the directories an embedded firmware structure points to. Their files are only listed, because files of
// one structure can cover directories of another one in the same ROM
USTATUS pspParseEFSDirectories(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                               const UModelIndex & parent, UModelIndex & index, AmdEfsItem & efs, const bool probe)
{
    TreeModel* model = context.model;
    if ((UINT64)offset + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory) > (UINT64)amdImage.size())
        return U_INVALID_FLASH_DESCRIPTOR;

    const ByteReader reader(amdImage);
    UINT32 fetSignature = 0;
    if (!reader.read(offset, fetSignature) || fetSignature != AMD_EMBEDDED_FIRMWARE_SIGNATURE)
        return U_INVALID_FLASH_DESCRIPTOR;

    // The structure has directory and firmware pointers up to 40h and SPI settings after them. It is cut short
    // by the end of the image, by xHCI firmware behind its first 20h bytes, or by a directory table it points
    // to that starts inside it.
    const UINT32 fetFullSize = sizeof(AMD_EMBEDDED_FIRMWARE);
    UINT32 fetSize = (UINT32)std::min((UINT64)fetFullSize, (UINT64)amdImage.size() - offset);
    fetSize &= ~(UINT32)(sizeof(UINT32) - 1);
    if (fetSize <= offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory)) {
        if (!probe)
            context.msgError(
                AmdImageMessages::EmbeddedFirmwareTooSmall,
                usprintf("FET candidate found at offset %Xh, too small to contain at least one directory "
                         "table pointer",
                         offset),
                parent);
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    UINT32 endOffset = offset + fetSize;
    UString fetStrippedBy;
    if (endsAtXhciFirmware(reader, offset)) {
        endOffset = offset + (UINT32)offsetof(AMD_EMBEDDED_FIRMWARE, BIOS2_Entry);
        fetStrippedBy = usprintf("xHCI firmware at offset %Xh", endOffset);
    }
    if (probe)
        context.imageState.amd.probedRanges.push_back(std::make_pair(offset, endOffset));

    // Get some info about root firmwares
    USTATUS result;
    struct EfsPointer {
        const char* name;
        const UINT32 ptrOffs;
    };
    if (!probe) {
        // Its tables and files go right into the AMD image or bank, a copy in an EFS backup file gets its own item
        if (model->type(parent) == Types::Image) {
            index = parent;
        }
        else {
            UModelIndex containerIndex = imageIndex(context, parent);
            const AmdItem item = { Types::Image,
                                   Subtypes::AmdImage,
                                   UString("Embedded firmware structure"),
                                   UString(),
                                   UString(),
                                   0,
                                   (UINT32)amdImage.size() };
            result =
                insertByRange(context, model->base(parent) - model->base(containerIndex), item, parent, index);
            if (result == U_DIR_ALREADY_EXIST) {
                const UINT32 efsOffset = model->base(parent) - model->base(containerIndex);
                context.msgInfo(AmdImageMessages::EmbeddedFirmwareAlreadyParsed,
                                model->name(index) + usprintf(" at offset %Xh was already parsed", efsOffset),
                                index);
                return U_SUCCESS;
            }
            if (result != U_SUCCESS)
                return result;
        }

        const EfsPointer firmwares[] = { { "IMC", offsetof(AMD_EMBEDDED_FIRMWARE, IMC_Firmware) },
                                         { "GEC", offsetof(AMD_EMBEDDED_FIRMWARE, GEC_Firmware) },
                                         { "xHCI", offsetof(AMD_EMBEDDED_FIRMWARE, xHCI_Firmware) } };
        for (const auto & fw : firmwares) {
            const UINT32 fwPtrOffs = fw.ptrOffs + offset;
            UINT32 fwPtr = 0;
            (void)reader.read(fwPtrOffs, fwPtr);
            const UINT32 fwOffs = pspDirectoryOffset(context, amdImage, fwPtr);
            addEfsPointer(efs.pointers, UString(fw.name) + UString(" firmware"), fwPtr, fwOffs, true);
        }
    }

    // The specification between SoCs changed a lot, and at this point the
    // SoC/PSP ID isn't known. Attempt to decode all tables without assuming
    // to find a specific type
    int foundDirs = 0;
    USTATUS overall = U_INVALID_STORE;
    UModelIndex childIndex;
    std::vector<std::pair<UINT32, UString>> fetDirectories;

    // At least, one PSP directory is mandatory (but on very ancient platforms
    // FET can be without any PSP or BIOS dirs, only firmwares)
    const EfsPointer pspDirs[] = { { "PSP", offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory) },
                                   { "New PSP", offsetof(AMD_EMBEDDED_FIRMWARE, NewPSP_Directory) },
                                   { "Backup PSP", offsetof(AMD_EMBEDDED_FIRMWARE, BackupPSP_Directory) } };
    for (const auto & dir : pspDirs) {
        const UINT32 dirPtrOffs = dir.ptrOffs + offset;
        if (dirPtrOffs >= endOffset)
            continue;
        result = U_INVALID_PARAMETER;
        UINT32 dirPtr = 0;
        (void)reader.read(dirPtrOffs, dirPtr);
        if (isUnusedPointer(dirPtr)) {
            addEfsPointer(efs.pointers, UString(dir.name) + UString(" directory"), dirPtr, 0, false);
            continue;
        }
        const UINT32 dirOffs = pspDirectoryOffset(context, amdImage, dirPtr);
        // The backup pointer of an A/B recovery layout leads to the ISH table of a slot, which has no cookie
        const bool backupPointer =
            dir.ptrOffs == offsetof(AMD_EMBEDDED_FIRMWARE, BackupPSP_Directory) && dirOffs < UINT32_MAX;
        UINT32 cookie = 0;
        const bool directoryThere = reader.read(dirOffs, cookie) && isAmdDirectoryCookie(cookie);
        const bool slotHeader = backupPointer && !directoryThere && isAmdSlotHeader(amdImage, dirOffs);
        if (slotHeader)
            result = pspParseISHDirectory(context, amdImage, dirOffs, index, childIndex, probe);
        else if (dirOffs < UINT32_MAX)
            result =
                pspParseDirectory(context, amdImage, dirOffs, Subtypes::AnyDirectory, index, childIndex, probe);
        addEfsPointer(efs.pointers, UString(dir.name) + UString(" directory"), dirPtr, dirOffs,
                      result == U_SUCCESS);
        if (result == U_SUCCESS) {
            if (dirOffs > offset && dirOffs < endOffset) {
                fetStrippedBy = usprintf("%s directory table at offset %Xh", dir.name, dirOffs);
                endOffset = dirOffs;
            }
            if (!probe) {
                model->setText(childIndex, usprintf("FET %s", dir.name));
                model->addInfoLine(childIndex, usprintf("FET pointer: %s", dir.name));
                if (!slotHeader)
                    fetDirectories.push_back(std::make_pair(dirOffs, UString(dir.name)));
            }
            foundDirs++;
        }
        else {
            if (!probe && !isBlankCookie(amdImage, dirOffs))
                context.msgError(AmdImageMessages::PspDirectoryInvalid,
                                 usprintf("%s directory table is invalid (%08Xh)", dir.name, dirPtr), index);
            overall = result;
        }
    }
    if (foundDirs == 0)
        return overall;

    // BIOS directories is not mandatory for some ancient platforms, only count found dirs for now
    foundDirs = 0;
    const EfsPointer biosDirs[] = { { "BIOS0", offsetof(AMD_EMBEDDED_FIRMWARE, BIOS0_Entry) },
                                    { "BIOS1", offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry) },
                                    { "BIOS2", offsetof(AMD_EMBEDDED_FIRMWARE, BIOS2_Entry) },
                                    { "BIOS3", offsetof(AMD_EMBEDDED_FIRMWARE, BIOS3_Entry) } };
    for (const auto & dir : biosDirs) {
        const UINT32 dirPtrOffs = dir.ptrOffs + offset;
        if (dirPtrOffs >= endOffset)
            continue;
        result = U_INVALID_PARAMETER;
        UINT32 dirPtr = 0;
        (void)reader.read(dirPtrOffs, dirPtr);
        if (isUnusedPointer(dirPtr)) {
            addEfsPointer(efs.pointers, UString(dir.name) + UString(" directory"), dirPtr, 0, false);
            continue;
        }
        const UINT32 dirOffs = pspDirectoryOffset(context, amdImage, dirPtr);
        if (dirOffs < UINT32_MAX)
            result =
                pspParseDirectory(context, amdImage, dirOffs, Subtypes::AnyDirectory, index, childIndex, probe);
        addEfsPointer(efs.pointers, UString(dir.name) + UString(" directory"), dirPtr, dirOffs,
                      result == U_SUCCESS);
        if (result == U_SUCCESS) {
            if (dirOffs > offset && dirOffs < endOffset) {
                fetStrippedBy = usprintf("%s directory table at offset %Xh", dir.name, dirOffs);
                endOffset = dirOffs;
            }
            if (!probe) {
                model->setText(childIndex, usprintf("FET %s", dir.name));
                model->addInfoLine(childIndex, usprintf("FET pointer: %s", dir.name));
                fetDirectories.push_back(std::make_pair(dirOffs, UString(dir.name)));
            }
            foundDirs++;
        }
        else {
            // The pointers in an EFS backup file are the same in all images, and lead out of that file
            const bool isBackup = !probe && model->type(parent) != Types::Image;
            if (!probe && !isBackup && !isBlankCookie(amdImage, dirOffs))
                context.msgError(AmdImageMessages::BiosDirectoryInvalid,
                                 usprintf("%s directory table is invalid (%08Xh)", dir.name, dirPtr), index);
        }
    }

    // Only a structure of the ROM itself, a copy in an EFS backup file has offsets of its own
    if (!probe && model->type(parent) == Types::Image)
        pspParseHpCopies(context, amdImage, context.imageState.amd.hpRegions, fetDirectories, index);

    if (!probe) {
        efs.offset = offset;
        efs.endOffset = endOffset;
        efs.maxPspOffset = context.imageState.amd.maxOffset;
        efs.strippedBy = fetStrippedBy;
    }
    return U_SUCCESS;
}

// Adds the item of an embedded firmware structure whose directories are parsed
void pspAddEFSTable(ParserContext & context, const UByteArray & amdImage, const AmdEfsItem & efs,
                    const UModelIndex & index)
{
    const UINT32 fetHdrSize = sizeof(AMD_EMBEDDED_FIRMWARE::Signature);
    const UINT32 fetFullSize = sizeof(AMD_EMBEDDED_FIRMWARE);
    const UINT32 offset = efs.offset;
    const UINT32 fetSize = efs.endOffset - offset;
    ItemInfo info;
    UINT32 efsGeneration = 0;
    const bool generationThere = fetSize >= offsetof(AMD_EMBEDDED_FIRMWARE, BIOS3_Entry)
        && ByteReader(amdImage).read(offset + offsetof(AMD_EMBEDDED_FIRMWARE, EFS_Generation), efsGeneration);
    if (generationThere)
        info.hex("EFS generation", efsGeneration);
    else
        info.text("EFS generation", UString("not present"));
    info.add(efs.pointers);
    info.hex("Maximum PSP offset", efs.maxPspOffset - 1);
    if (fetSize < fetFullSize && !efs.strippedBy.isEmpty())
        info.text("Stripped by", efs.strippedBy);
    if (fetSize > AMD_EFS_SPI_SETTINGS_OFFSET) {
        UString settings;
        for (UINT32 i = AMD_EFS_SPI_SETTINGS_OFFSET; i < fetSize; i++)
            settings += usprintf(" %02X", (UINT8)amdImage.at(offset + i));
        info.text("SPI settings", settings.mid(1));
    }
    UModelIndex childIndex;
    const AmdItem item = { Types::DirectoryTable,
                           Subtypes::FirmwareEntryTable,
                           UString("Firmware entry table"),
                           UString(),
                           info.toString(),
                           fetHdrSize,
                           fetSize - fetHdrSize };
    insertByRange(context, offset, item, index, childIndex);
}

// Parses an embedded firmware structure with its directories and their files
USTATUS pspParseEFStructure(ParserContext & context, const UByteArray & amdImage, const UINT32 offset,
                            const UModelIndex & parent, UModelIndex & index)
{
    AmdEfsItem efs = AmdEfsItem();
    context.imageState.amd.files.clear();
    const USTATUS result = pspParseEFSDirectories(context, amdImage, offset, parent, index, efs);
    if (result != U_SUCCESS)
        return result;
    pspAddListedFiles(context, amdImage, index);
    pspAddEFSTable(context, amdImage, efs, index);
    return U_SUCCESS;
}

const UINT32 amdEfsOffsets[8] = { 0x20000, 0xFA0000, 0xF20000, 0xE20000, 0xC20000, 0x820000, 0x120000, 0x1000 };

// Whether a ROM starts at the first byte of an image of at most 32 MB, with an embedded firmware structure at
// efsOffset that points to a directory, as parseAMDImage probes each structure it finds
bool amdRomAt(ParserContext & context, const UByteArray & image, const UINT32 efsOffset)
{
    context.imageState.amd.romSize = amdRomSize((UINT32)image.size());
    context.imageState.amd.slotBase = 0;
    context.imageState.amd.maxOffset = 0;
    context.imageState.amd.outOfRange = 0;
    context.imageState.amd.probedDirectories.clear();
    context.imageState.amd.files.clear();
    UModelIndex efsIndex;
    AmdEfsItem efs = AmdEfsItem();
    return pspParseEFSDirectories(context, image, efsOffset, UModelIndex(), efsIndex, efs, true) == U_SUCCESS;
}
