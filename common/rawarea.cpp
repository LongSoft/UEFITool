/* rawarea.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "rawarea.h"

#include "messagenumbers.h"
#include "resolver.h"
#include "bytereader.h"
#include <map>
#include <set>
#include <algorithm>
#include <iostream>
#include <iterator>
#include "compression/tiano.h"
#include "formats/amd/amd_psp_directory.h"
#include "ffs.h"
#include "formats/uefi/uefi_acpi.h"
#include "formats/uefi/uefi_capsule.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "formats/uefi/uefi_depex.h"
#include "formats/uefi/uefi_pe.h"
#include "formats/controllers/ene_firmware.h"
#include "formats/formats.h"
#include "formats/controllers/microchip_manifest.h"
#include "formats/ami/ami_capsule_header.h"
#include "formats/ami/ami_hash_file.h"
#include "formats/ami/ami_rom_layout.h"
#include "formats/dell/dell_hash_table.h"
#include "formats/dell/dell_sist_block.h"
#include "formats/hp/hp_boot_block.h"
#include "formats/hp/hp_copy_table.h"
#include "formats/hp/hp_range_table.h"
#include "formats/hp/hp_rom_layout.h"
#include "formats/hp/hp_signature_page.h"
#include "formats/hp/hp_version_block.h"
#include "formats/insyde/insyde_stored_file.h"
#include "formats/intel/intel_bios_info.h"
#include "formats/intel/intel_bpdt.h"
#include "formats/intel/intel_cpd.h"
#include "formats/intel/intel_cse_extension.h"
#include "formats/intel/intel_fpt.h"
#include "formats/intel/intel_ifwi.h"
#include "formats/intel/intel_image.h"
#include "formats/intel/intel_fit.h"
#include "formats/intel/intel_fsp.h"
#include "formats/intel/intel_key_signature.h"
#include "formats/intel/intel_me_code.h"
#include "formats/intel/intel_me_manifest.h"
#include "formats/intel/intel_microcode.h"
#include "formats/intel/intel_pfr.h"
#include "formats/intel/intel_string_packs.h"
#include "formats/microsoft/microsoft_slic.h"
#include "formats/misc/pictures.h"
#include "formats/misc/smbios_table.h"
#include "formats/msi/msi_data.h"
#include "formats/phoenix/phoenix_cmos_map.h"
#include "formats/phoenix/phoenix_evsa.h"
#include "formats/phoenix/phoenix_hash_file.h"
#include "formats/phoenix/phoenix_volume.h"
#include "formats/uefi/uefi_default_settings.h"
#include "formats/uefi/uefi_nsdb.h"
#include "formats/uefi/uefi_package_offsets.h"
#include "formats/uefi/uefi_pcd_database.h"
#include "formats/uefi/uefi_option_rom.h"
#include "formats/uefi/uefi_build_path.h"
#include "formats/uefi/uefi_trusted_key_hash.h"
#include "formats/uefi/uefi_fmp_capsule.h"
#include "formats/uefi/uefi_startup_ap.h"
#include "formats/uefi/uefi_volume_entry.h"
#include "formats/uefi/uefi_vss.h"
#include "guiddatabase.h"
#include "iteminfo.h"
#include "nvram.h"
#include "peimage.h"
#include "records.h"
#include "types.h"
#include "utility.h"
#include "keydatabase.h"
#include "nvramparser.h"
#include "crypto/rsa.h"
#include "crypto/sha1.h"
#include "crypto/sha2.h"
#include "crypto/sm3.h"
#include "parserinvariants.h"
#include "protectedranges.h"

// Whether a volume cut short by the end of its data can only be missing free space: in a scratch tree,
// its header and the files that are there parse, and its free space is empty up to the cut
static bool onlyFreeSpaceIsCutOff(const UByteArray & volume)
{
    TreeModel scratchModel;
    ParserContext scratchContext(&scratchModel);
    UModelIndex volumeIndex;
    VOLUME_RECORD volumeRecord;
    if (parseVolumeHeader(scratchContext, volume, 0, UModelIndex(), volumeIndex) != U_SUCCESS
        || !scratchModel.record(volumeIndex, volumeRecord))
        return false;

    // Only FFS volumes can tell free space from data
    if (volumeRecord.ffsVersion != FFS_VERSION_2 && volumeRecord.ffsVersion != FFS_VERSION_3)
        return false;
    return parseVolumeBody(scratchContext, volumeIndex, true) == U_SUCCESS;
}

USTATUS parseImage(ParserContext & context, const UByteArray & buffer, const UINT32 localOffset,
                   const UModelIndex & parent, UModelIndex & index)
{
    // Try parsing as Intel image, once the image is in the tree its data can't be parsed as another image
    USTATUS result = parseIntelImage(context, buffer, localOffset, parent, index);
    if (U_SUCCESS != result && !index.isValid()) {
        // Try parsing as AMD image, then as an ME region or update image, then as generic UEFI image or file
        result = parseAMDImage(context, buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid() && isMeRegionFile(buffer))
            result = parseMeRegion(context, buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid())
            result = parseMeUpdateImage(context, buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid())
            result = parseCpdFile(context, buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid())
            result = parseGenericImage(context, buffer, localOffset, parent, index);
    }

    return result;
}

USTATUS parseGenericImage(ParserContext & context, const UByteArray & buffer, const UINT32 localOffset,
                          const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    // Parse as generic UEFI image
    UString name("UEFI image");

    // Add tree item
    index = model->addItem(localOffset, Types::Image, Subtypes::UefiImage, name, UString(), UString(),
                           UByteArray(), buffer, UByteArray(), Fixed, parent);

    // Parse the image as raw area
    context.imageState.imageBase = model->base(parent) + localOffset;
    context.imageState.protectedRegionsBase = context.imageState.imageBase;
    return parseRawArea(context, index);
}

// The parse around an image found inside of another one goes on with the state of its own image afterwards, and
// with the model's insertion point
USTATUS parseNestedImage(ParserContext & context, const NestedImageKind kind, const UByteArray & image,
                         const UINT32 localOffset, const UModelIndex & parent, UModelIndex & imageIndex)
{
    TreeModel* model = context.model;
    const UModelIndex insertionPoint = model->getInsertionPoint();
    const ImageState outerState = context.imageState;
    USTATUS result;
    switch (kind) {
        case NestedIntelImage: result = parseIntelImage(context, image, localOffset, parent, imageIndex); break;
        case NestedAmdImage: result = parseAMDImage(context, image, localOffset, parent, imageIndex, true); break;
        default:             result = parseAmdFlashEnd(context, image, localOffset, parent, imageIndex); break;
    }
    context.imageState = outerState;
    model->setInsertionPoint(insertionPoint);
    return result;
}

// A volume can't hold the start of another that runs past its end. When one does and its header is suspect, as its
// length and block map differ or its checksum is wrong, it ends where its block map does, or at the other volume.
// Volumes start on 4 KB boundaries, a signature elsewhere is data that looks like one, and a volume that runs past
// the end of the data would only become padding
static UINT32 volumeSizeBeforeNextVolume(const UByteArray & data, const UINT32 offset, const UINT32 size,
                                         const UINT32 blockMapSize)
{
    const ByteReader reader(data);
    EFI_FIRMWARE_VOLUME_HEADER header;
    if (!reader.read(offset, header)
        || header.HeaderLength < sizeof(header)
        || header.HeaderLength % sizeof(UINT16) != 0
        || (UINT64)offset + header.HeaderLength > (UINT64)data.size())
        return size;
    const UByteArray headerBytes = data.mid(offset, header.HeaderLength);
    if (size == blockMapSize
        && calculateChecksum16(reinterpret_cast<const UINT16*>(headerBytes.constData()), header.HeaderLength) == 0)
        return size;

    const UINT64 end = (UINT64)offset + size;
    EFI_FIRMWARE_VOLUME_HEADER next;
    for (UINT64 at = (UINT64)offset + 0x1000; at < end && reader.read(at, next); at += 0x1000) {
        const bool isVolume = next.Signature == EFI_FV_SIGNATURE && (next.Revision == 1 || next.Revision == 2);
        const bool runsPastEnd =
            next.FvLength < UINT32_MAX && at + next.FvLength > end && at + next.FvLength <= (UINT64)data.size();
        if (!isVolume || !runsPastEnd)
            continue;
        const UINT32 nextOffset = (UINT32)(at - offset);
        return blockMapSize >= header.HeaderLength && blockMapSize <= nextOffset ? blockMapSize : nextOffset;
    }
    return size;
}

// Whether nothing ties items of the type to their place in a raw area: the FIT points to some, and the others are
// searched for
static bool isMovableInRawArea(const UINT8 type)
{
    switch (type) {
        case Types::IntelFit:
        case Types::IntelAcm:
        case Types::BootGuardKeyManifest:
        case Types::BootGuardBootPolicy:
        case Types::PlatformBootPolicy:
        case Types::FasrManifest:
        case Types::FspManifest:
        case Types::FspInfoHeader:
        case Types::ImageDescriptor:
        case Types::AmiFirmwareId:
        case Types::BiosId:
        case Types::NsdbStore:
        case Types::DellWlanFirmware:
        case Types::PcdDatabase:          return true;
        default:                          return false;
    }
}

// Adds the bytes of a raw area that are in no item as padding. Between the items of an AMD image or of one of its
// directory regions they can hold PSP files no directory lists
static void addRawAreaPadding(ParserContext & context, const UINT32 offset, const UByteArray & data,
                              const UModelIndex & index)
{
    TreeModel* model = context.model;
    UINT32 covered = 0;
    if (isAmdContainer(context, index) && model->type(index) != Types::PspFile) {
        PSP_FILE_ITEM file;
        while (pspNextUnlistedFile(data, offset, covered, file)) {
            if (file.offset > covered)
                addPadding(model, offset + covered, data.mid(covered, file.offset - covered), index);
            const UModelIndex fileIndex =
                model->addItem(offset + file.offset, Types::PspFile, file.subtype, file.name, UString(), file.info,
                               UByteArray(), data.mid(file.offset, file.size), UByteArray(), Fixed, index);
            pspParseFile(context, data, file, fileIndex);
            covered = file.offset + file.size;
        }
    }
    if (covered < (UINT32)data.size())
        addPadding(model, offset + covered, data.mid(covered), index);
}

USTATUS parseRawArea(ParserContext & context, const UModelIndex & index, const UINT32 areaOffset,
                     const UINT32 areaSize)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    if (context.nestedTooDeep(index))
        return U_SUCCESS;
    if (areaOffset == 0 && areaSize == UINT32_MAX && parsePhoenixFlash(context, index))
        return U_SUCCESS;

    // Get item data, items of a part of the body are at their offset from the start of the item as well
    // The default size, and any other an int can't hold, take the rest of the body
    const int length = areaSize > (UINT32)INT32_MAX ? -1 : (int)areaSize;
    UByteArray data = model->wholeBody(index).mid(areaOffset, length);
    UINT32 headerSize = model->headerSize(index) + areaOffset;

    // Search for the first item
    RawAreaSearch search(context, data, index);
    RawAreaItem found;
    USTATUS result = findNextRawAreaItem(context, search, 0, found);
    if (result) {
        // No need to parse further
        return U_STORES_NOT_FOUND;
    }

    // Set base of protected regions to be the first volume
    if (model->type(index) == Types::Region && model->subtype(index) == Subtypes::BiosRegion) {
        context.imageState.protectedRegionsBase = (UINT64)model->base(index) + areaOffset + found.offset;
    }

    // Paddings fix the items above them in place, which an area of nothing but NSDB stores, FITs and components a
    // FIT can list doesn't need. Those the FIT does list are fixed once it is parsed
    const std::vector<ParserContext::AncestorState> ancestorStates = context.saveAncestorStates(index);

    // First item is not at the beginning of this raw area
    if (found.offset > 0) {
        UByteArray padding = data.left(found.offset);
        // Add tree item
        addRawAreaPadding(context, headerSize, padding, index);
    }

    // Search for and parse all items
    UINT32 itemsEnd = found.offset; // Of the items added so far
    std::vector<SplitPartitionPart> splitPartitions;
    bool onlyMovableItems = true;

    while (!result) {
        const UINT8 itemType = found.type;
        const UINT32 itemOffset = found.offset;
        const UINT32 itemAltSize = found.alternativeSize;
        UINT32 itemSize = found.size;
        onlyMovableItems = onlyMovableItems && isMovableInRawArea(itemType);

        // Padding between items
        if (itemOffset > itemsEnd)
            addRawAreaPadding(context, headerSize + itemsEnd, data.mid(itemsEnd, itemOffset - itemsEnd), index);

        // A volume whose length runs into the next one must not swallow it
        const UINT32 headerItemSize = itemSize;
        if (itemType == Types::Volume)
            itemSize = volumeSizeBeforeNextVolume(data, itemOffset, itemSize, itemAltSize);

        // Check that item is fully present in input. A volume cut short in its free space is parsed as far as
        // it goes, Intel FIT builds IFWI 2.0 images with the last volume cut like that.
        UINT32 cutSize = 0;
        if ((itemSize > (UINT32)data.size() || itemOffset + itemSize > (UINT32)data.size())
            && itemType == Types::Volume
            && onlyFreeSpaceIsCutOff(data.mid(itemOffset))) {
            cutSize = (UINT32)((UINT64)itemOffset + itemSize - (UINT32)data.size());
            itemSize -= cutSize;
        }
        if (itemSize > (UINT32)data.size() || itemOffset + itemSize > (UINT32)data.size()) {
            // Mark the rest as padding and finish parsing
            UByteArray padding = data.mid(itemOffset);

            // Add tree item
            UModelIndex paddingIndex = addPadding(model, headerSize + itemOffset, padding, index);
            context.msgError(
                RawAreaMessages::ItemCutShort,
                itemTypeToUString(itemType)
                    + usprintf(" at offset %Xh with size %Xh overlaps the end of data, only %Xh bytes are left",
                               headerSize + itemOffset, itemSize, (UINT32)data.size() - itemOffset),
                paddingIndex);

            itemsEnd = (UINT32)data.size();
            break;
        }

        // Add the items of the data
        if (const RawAreaFormat* format = found.format) {
            const UByteArray block = data.mid(itemOffset, itemSize);
            result = format->parse(context, block, headerSize + itemOffset, index);
            if (result) {
                addPadding(model, headerSize + itemOffset, block, index);
            }
            else if (format->alignment != 0
                     && (model->base(index) + headerSize + itemOffset - context.imageState.imageBase)
                             % format->alignment
                         == 0
                     && itemSize % format->alignment != 0) {
                const UINT32 restSize = format->alignment - itemSize % format->alignment;
                const UByteArray rest = data.mid(itemOffset + itemSize, restSize);
                if ((UINT32)rest.size() == restSize && isUniformByte(rest, ERASED_BYTE)) {
                    model->setAlignmentBytes(model->index(model->rowCount(index) - 1, 0, index), rest);
                    itemSize += restSize;
                }
            }
        }
        else if (itemType == Types::Volume) {
            UModelIndex volumeIndex;
            UByteArray volume = data.mid(itemOffset, itemSize);
            result = parseVolumeHeader(context, volume, headerSize + itemOffset, index, volumeIndex);
            if (result) {
                context.msgError(RawAreaMessages::VolumeFailed,
                                 UString("Volume header parsing failed with error ") + errorCodeToUString(result),
                                 index);
                // Parsing failed, need to add the candidate as Padding
                if (!volumeIndex.isValid()) {
                    addPadding(model, headerSize + itemOffset, volume, index);
                }
            }
            else {
                // Show messages, and keep the cut for the builder
                if (cutSize > 0) {
                    context.msgError(
                        VolumeMessages::CutShortByFreeSpace,
                        usprintf("Volume size stored in header %Xh is cut short by %Xh bytes of free space",
                                 itemSize + cutSize, cutSize),
                        volumeIndex);
                    VOLUME_CUT_RECORD cutRecord = { };
                    cutRecord.cutSize = cutSize;
                    model->addRecord(volumeIndex, cutRecord);
                }
                if (itemSize + cutSize != headerItemSize)
                    context.msgError(
                        VolumeMessages::OverlapsNextVolume,
                        usprintf("Volume size stored in header %Xh runs into the next volume, taken as %Xh",
                                 headerItemSize, itemSize),
                        volumeIndex);
                else if (itemSize + cutSize != itemAltSize)
                    context.msgError(
                        VolumeMessages::SizeDiffersFromBlockMap,
                        usprintf("Volume size stored in header %Xh differs from calculated using block map %Xh",
                                 itemSize + cutSize, itemAltSize),
                        volumeIndex);

                // Parse volume body
                parseVolumeBody(context, volumeIndex);
            }
        }
        else if (itemType == Types::AmdMicrocode) {
            UModelIndex microcodeIndex;
            UByteArray microcode = data.mid(itemOffset, itemSize);
            result = parseAmdMicrocodeHeader(context, microcode, headerSize + itemOffset, index, microcodeIndex);
            if (result) {
                context.msgError(RawAreaMessages::AmdMicrocodeFailed,
                                 UString("AMD microcode header parsing failed with error ")
                                     + errorCodeToUString(result),
                                 index);
                // Parsing failed, need to add the candidate as Padding
                if (!microcodeIndex.isValid()) {
                    addPadding(model, headerSize + itemOffset, microcode, index);
                }
            }
        }
        else if (itemType == Types::BpdtStore) {
            UByteArray bpdtStore = data.mid(itemOffset, itemSize);

            // Add tree item
            UModelIndex bpdtIndex =
                model->addItem(headerSize + itemOffset, Types::BpdtStore, 0, UString("BPDT region"), UString(),
                               UString(), UByteArray(), bpdtStore, UByteArray(), Fixed, index);

            // Parse BPDT region
            UModelIndex bpdtPtIndex;
            UString meVersion;
            result =
                parseBpdtRegion(context, bpdtStore, 0, 0, bpdtIndex, bpdtPtIndex, meVersion, &splitPartitions);
            if (result) {
                context.msgError(RawAreaMessages::BpdtStoreFailed,
                                 UString("BPDT store parsing failed with error ") + errorCodeToUString(result),
                                 index);
            }
        }
        else {
            return U_UNKNOWN_ITEM_TYPE;
        }

        // Go to next item
        if (model->rowCount(index) > 0)
            context.reportFirstPassProgress(model->index(model->rowCount(index) - 1, 0, index));
        itemsEnd = itemOffset + itemSize;
        result = findNextRawAreaItem(context, search, itemsEnd, found);
    }

    // Padding at the end of raw area
    if ((UINT32)data.size() > itemsEnd)
        addRawAreaPadding(context, headerSize + itemsEnd, data.mid(itemsEnd), index);

    if (onlyMovableItems)
        context.restoreAncestorStates(ancestorStates);
    parseSplitPartitions(context, splitPartitions);
    return U_SUCCESS;
}

// No parser looks for tables in the code and data of an executable, but for those known to lie there. They become
// items between paddings with the rest of the executable. The map has their offsets and sizes
static void splitExecutable(ParserContext & context, const UModelIndex & index,
                            const std::map<UINT32, UINT32> & tables)
{
    TreeModel* model = context.model;
    const UINT32 headerSize = model->headerSize(index);
    const UByteArray body = model->wholeBody(index);
    UINT32 end = 0;
    for (std::map<UINT32, UINT32>::const_iterator i = tables.begin(); i != tables.end(); ++i) {
        // A FIT inside of a BIOS info table, or the other way around, is none
        if (i->first < end)
            continue;
        if (i->first > end)
            addPadding(model, headerSize + end, body.mid(end, i->first - end), index);
        const UByteArray table = body.mid(i->first, i->second);
        RawAreaSearch search(context, table, index);
        if (intelFitSize(search, 0) != 0)
            (void)parseIntelFit(context, table, headerSize + i->first, index);
        else
            parseBiosInfoTable(context, table, headerSize + i->first, index);
        end = i->first + i->second;
    }
    if (end < (UINT32)body.size())
        addPadding(model, headerSize + end, body.mid(end), index);
}

// A module with a BIOS info table can have the FIT next to it
void splitExecutableAtBiosInfo(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!context.nonPiParsing || model->rowCount(index) != 0)
        return;
    const UByteArray body = model->wholeBody(index);
    std::map<UINT32, UINT32> tables;
    UINT32 size = 0;
    for (UINT32 offset = 0; findBiosInfoTable(body, offset, size); offset += size)
        tables[offset] = size;
    if (tables.empty())
        return;

    const UINT64 fitSignatureValue = INTEL_FIT_SIGNATURE;
    const UByteArray fitSignature(reinterpret_cast<const char*>(&fitSignatureValue), sizeof(fitSignatureValue));
    RawAreaSearch search(context, body, index);
    for (int offset = (int)body.indexOf(fitSignature); offset >= 0;
         offset = (int)body.indexOf(fitSignature, offset + 1)) {
        size = intelFitSize(search, (UINT32)offset);
        if (size != 0)
            tables[(UINT32)offset] = size;
    }
    splitExecutable(context, index, tables);
}

// Some vendors keep the FIT in the data of an executable without a BIOS info table. The FIT pointer leads there
void splitExecutableAtFit(ParserContext & context)
{
    TreeModel* model = context.model;
    const UINT64 fitBase = (UINT64)context.imageState.fitPointer - context.imageState.addressDiff;
    if (!context.nonPiParsing
        || context.imageState.fitPointer < context.imageState.addressDiff
        || fitBase >= (UINT64)context.openedImage.size())
        return;
    const UModelIndex index = model->findByBase((UINT32)fitBase);
    const bool executable = model->type(index) == Types::ExecutableImage
        || (model->type(index) == Types::Section
            && (model->subtype(index) == EFI_SECTION_PE32 || model->subtype(index) == EFI_SECTION_TE));
    const UINT32 headerSize = model->headerSize(index);
    if (!executable || model->rowCount(index) != 0 || fitBase < (UINT64)model->base(index) + headerSize)
        return;

    const UINT32 offset = (UINT32)fitBase - model->base(index) - headerSize;
    const UByteArray body = model->body(index);
    RawAreaSearch search(context, body, index);
    const UINT32 size = intelFitSize(search, offset);
    if (size == 0)
        return;
    std::map<UINT32, UINT32> tables;
    tables[offset] = size;
    splitExecutable(context, index, tables);
}

// Finds the next item at the start or behind it
USTATUS findNextRawAreaItem(ParserContext & context, RawAreaSearch & search, const UINT32 start,
                            RawAreaItem & item)
{
    const UByteArray & data = search.data;
    const ByteReader & reader = search.reader;
    const UINT32 dataSize = (UINT32)data.size();

    if (dataSize < sizeof(UINT32))
        return U_STORES_NOT_FOUND;

    item = RawAreaItem();
    // UEFIFind's default mode parses UEFI PI and what leads to it, so it looks only for the formats that hold
    // volumes, besides volumes and the BPDT stores of IFWI images
    const RawAreaFormats & formats = context.nonPiParsing ? rawAreaFormats : volumeContainerFormats;
    UINT32 offset = start;
    for (; offset < dataSize - sizeof(UINT32); offset++) {
        // The formats with a folder of their own go in front of the ones below
        if (formats.find(search, start, offset, item)
            || (context.nonPiParsing && looseNvramFormats.find(search, start, offset, item)))
            break;
        UINT32 signature = 0;
        (void)reader.read(offset, signature);
        UINT32 restSize = dataSize - offset;
        if (signature == EFI_FV_SIGNATURE) {
            // The signature is inside the header, so the volume must not start before the search start
            if (offset < start + EFI_FV_SIGNATURE_OFFSET)
                continue;

            // The smallest volume header holds one block map entry and the zero entry that ends the map
            const UINT32 volumeOffset = offset - EFI_FV_SIGNATURE_OFFSET;
            EFI_FIRMWARE_VOLUME_HEADER volumeHeader;
            if (dataSize - volumeOffset < sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY)
                || !reader.read(volumeOffset, volumeHeader)) {
                continue;
            }
            if (volumeHeader.FvLength < sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY)
                || volumeHeader.FvLength >= UINT32_MAX) {
                continue;
            }
            if (volumeHeader.Revision != 1 && volumeHeader.Revision != 2) {
                continue;
            }

            // Calculate alternative volume size using its BlockMap, which must end before the data does
            item.alternativeSize = 0;
            UINT64 entryOffset = (UINT64)volumeOffset + sizeof(EFI_FIRMWARE_VOLUME_HEADER);
            EFI_FV_BLOCK_MAP_ENTRY entry;
            bool blockMapEnds = false;
            while (reader.read(entryOffset, entry)) {
                if (entry.NumBlocks == 0 || entry.Length == 0) {
                    blockMapEnds = true;
                    break;
                }
                item.alternativeSize += entry.NumBlocks * entry.Length;
                entryOffset += sizeof(EFI_FV_BLOCK_MAP_ENTRY);
            }
            if (!blockMapEnds) {
                continue;
            }

            // All checks passed, volume found
            item.type = Types::Volume;
            item.size = (UINT32)volumeHeader.FvLength;
            item.offset = volumeOffset;
            break;
        }
        if (signature == BPDT_GREEN_SIGNATURE || signature == BPDT_YELLOW_SIGNATURE) {
            const UINT32 bpdtSize = bpdtStoreSize(search, offset);
            if (bpdtSize == 0)
                continue;

            // All checks passed, BPDT found
            item.type = Types::BpdtStore;
            item.size = bpdtSize;
            item.alternativeSize = bpdtSize;
            item.offset = offset;
            break;
        }

        // Since the AMD microcode header lacks a clear signature, we attempt to parse it as a last resort. Its
        // loader ID, which amdMicrocodeHeaderValid() checks too, rules out most offsets before anything else.
        // UEFIFind's default mode doesn't look for it, as it holds no volumes
        if (context.nonPiParsing) {
            const UINT32 tagSize = amdMicrocodeTagSize(reader, offset);
            const UINT64 headerOffset = (UINT64)offset + tagSize;
            UINT16 loaderId = 0;
            AMD_MICROCODE_HEADER ucodeHeader;
            if (!reader.read(headerOffset + offsetof(AMD_MICROCODE_HEADER, LoaderID), loaderId)
                || (loaderId >> 8) != 0x80
                || !reader.read(headerOffset, ucodeHeader)
                || FALSE == amdMicrocodeHeaderValid(&ucodeHeader)) {
                continue;
            }

            UINT32 microcodeLen = amdMicrocodeGetSize(&ucodeHeader);
            // A microcode can't be smaller than its own header, parseAmdMicrocodeHeader() would reject it anyway
            if (microcodeLen < sizeof(AMD_MICROCODE_HEADER) || restSize < (UINT64)tagSize + microcodeLen) {
                continue;
            }

            item.type = Types::AmdMicrocode;
            item.size = tagSize + microcodeLen;
            item.alternativeSize = item.size;
            item.offset = offset;
            break;
        }
    }

    // No more stores found
    if (offset >= dataSize - sizeof(UINT32)) {
        return U_STORES_NOT_FOUND;
    }

    return U_SUCCESS;
}

// Adds a PE or TE image found outside of a section, which parseExecutableImage fills then
UModelIndex addExecutableImage(ParserContext & context, const UByteArray & image, const UINT32 localOffset,
                               const UModelIndex & parent)
{
    TreeModel* model = context.model;
    UINT16 signature = 0;
    (void)ByteReader(image).read(0, signature);
    const bool te = (signature == EFI_IMAGE_TE_SIGNATURE);
    const UINT8 subtype = te ? Subtypes::TeExecutableImage : Subtypes::Pe32ExecutableImage;
    const UString name = te ? UString("TE image") : UString("PE32 image");
    return model->addItem(localOffset, Types::ExecutableImage, subtype, name, UString(), UString(), UByteArray(),
                          image, UByteArray(), Movable, parent);
}

void parseExecutable(ParserContext & context, const UByteArray & image, const UINT32 localOffset,
                     const UModelIndex & parent)
{
    parseExecutableImage(context, addExecutableImage(context, image, localOffset, parent));
}

// The image sections' parsers add the info, as they read only the body of an item
void parseExecutableImage(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (model->subtype(index) == Subtypes::TeExecutableImage)
        (void)parseTeImageSectionBody(context, index, false);
    else
        (void)parsePeImageSectionBody(context, index, false);

    // They add it after a section's own, so it starts with a line break this item has no use for
    const UString info = model->info(index);
    if (info.length() > 0 && info[0] == '\n')
        model->setInfo(index, info.mid(1, info.length() - 1));
}

// Fills the gaps between the children of an item, which are in offset order, with raw area items or padding.
// Gap items go right before the child that follows them.
void parseGaps(ParserContext & context, const UModelIndex & index, const bool rawArea, const bool recursive)
{
    TreeModel* model = context.model;
    std::vector<UModelIndex> children;
    for (int i = 0; i < model->rowCount(index); i++)
        children.push_back(model->index(i, 0, index));
    const UINT32 headerSize = model->headerSize(index);
    const UINT32 bodyEnd = headerSize + model->bodySize(index);
    UINT32 covered = headerSize;
    for (size_t i = 0; i <= children.size(); i++) {
        const UINT32 next = i < children.size() ? model->offset(children[i]) : bodyEnd;
        if (next > covered) {
            const UModelIndex before = i < children.size() ? children[i] : UModelIndex();
            parseGap(context, index, covered - headerSize, next - covered, before, rawArea);
        }
        if (i < children.size()) {
            if (recursive)
                parseAmdRawAreas(context, children[i]);
            covered = std::max(covered, next + model->fullSize(children[i]));
        }
    }
}

void parseGap(ParserContext & context, const UModelIndex & index, const UINT32 areaOffset, const UINT32 areaSize,
              const UModelIndex & before, const bool rawArea)
{
    TreeModel* model = context.model;
    model->setInsertionPoint(before);
    if (!rawArea || U_STORES_NOT_FOUND == parseRawArea(context, index, areaOffset, areaSize)) {
        const UByteArray padding = model->body(index).mid(areaOffset, areaSize);
        if (rawArea)
            addRawAreaPadding(context, model->headerSize(index) + areaOffset, padding, index);
        else
            addPadding(model, model->headerSize(index) + areaOffset, padding, index);
    }
    model->setInsertionPoint(UModelIndex());
}
