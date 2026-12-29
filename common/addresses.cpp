/* addresses.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "addresses.h"

#include "messages.h"
#include "rawarea.h"
#include "resolver.h"
#include "bytereader.h"
#include <map>
#include <set>
#include <algorithm>
#include <iostream>
#include <iterator>
#include "formats/amd/amd_psp_directory.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "formats/intel/intel_fit.h"
#include "iteminfo.h"
#include "formats/uefi/uefi_pe.h"
#include "records.h"
#include "types.h"
#include "utility.h"
#include "protectedranges.h"

// Each item is compared with all mapped partitions. Real images have one loader for each boot partition
static const size_t MAX_IBB_LOADERS = 16;

// The IBB loader partitions below an item, each with its last VTF
static void findIbbLoaders(const TreeModel* model, const UModelIndex & index,
                           std::vector<std::pair<UModelIndex, UModelIndex>> & loaders)
{
    if (model->compressed(index))
        return;
    if (model->type(index) == Types::CpdPartition
        && model->subtype(index) == Subtypes::CodeCpdPartition
        && model->name(index) == UString("IBBL")) {
        const UModelIndex vtf = lastVtfBelow(model, index);
        if (vtf.isValid())
            loaders.push_back(std::make_pair(index, vtf));
        return;
    }
    for (int i = 0; i < model->rowCount(index); i++)
        findIbbLoaders(model, model->index(i, 0, index), loaders);
}

static bool fitSignatureAt(const ParserContext & context, const UINT32 address, const UINT64 diff)
{
    UINT64 signature = 0;
    return address >= diff
        && ByteReader(context.openedImage).read(address - diff, signature)
        && signature == INTEL_FIT_SIGNATURE;
}

// With the last VTF ending at 4 GB, the FIT pointer at its end leads to a FIT
static bool lastVtfLeadsToFit(const ParserContext & context)
{
    TreeModel* model = context.model;
    const ImageState & imageState = context.imageState;
    if (!imageState.lastVtf.isValid() || model->compressed(imageState.lastVtf))
        return false;
    const UByteArray body = model->body(imageState.lastVtf);
    UINT32 pointer = 0;
    return body.size() >= INTEL_FIT_POINTER_OFFSET
        && ByteReader(body).read(body.size() - INTEL_FIT_POINTER_OFFSET, pointer)
        && fitSignatureAt(context, pointer,
                          0x100000000ULL - model->base(imageState.lastVtf) - model->fullSize(imageState.lastVtf));
}

// The FIT pointer at the end of the image leads to a FIT, if that end is at 4 GB
static bool imageEndLeadsToFit(const ParserContext & context, UINT32 & pointer)
{
    const UINT32 size = (UINT32)context.openedImage.size();
    return size >= INTEL_FIT_POINTER_OFFSET
        && ByteReader(context.openedImage).read(size - INTEL_FIT_POINTER_OFFSET, pointer)
        && fitSignatureAt(context, pointer, 0x100000000ULL - size);
}

// Older firmware has code or text where others have these fields, so a field is a reference only if it leads to an
// item. A field of FFh bytes isn't set, though the last byte below 4 GB has that address
static void addFoundReference(ParserContext & context, const UModelIndex & source, const UINT32 field,
                              const UINT8 width, const UINT64 value, const UINT8 encoding, const UINT8 purpose)
{
    TreeModel* model = context.model;
    REFERENCE_RECORD referenceRecord = { };
    referenceRecord.value = value;
    referenceRecord.field = field;
    referenceRecord.width = width;
    referenceRecord.encoding = encoding;
    ReferenceTarget target;
    if (value != UINT32_MAX && resolveReference(model, source, referenceRecord, target))
        (void)context.addReference(source, field, width, value, encoding, purpose);
}

// The first instruction jumps to the startup code, behind two NOPs or a WBINVD at most
static void addResetVectorJump(ParserContext & context, const UModelIndex & item, const UINT32 field,
                               const X86_RESET_VECTOR_DATA & resetVectorData)
{
    const UINT8* reset = resetVectorData.ResetVector;
    const bool skipped = (reset[0] == X86_NOP_OPCODE && reset[1] == X86_NOP_OPCODE)
        || (reset[0] == X86_TWO_BYTE_OPCODE && reset[1] == X86_WBINVD_OPCODE);
    const UINT32 jump = skipped ? 2 : 0;
    UINT8 jumpWidth = 0;
    if (reset[jump] == X86_JMP_NEAR_OPCODE)
        jumpWidth = 2;
    else if (reset[jump] == X86_JMP_SHORT_OPCODE)
        jumpWidth = 1;
    const UINT32 distance = jumpWidth == 2 ? reset[jump + 1] | reset[jump + 2] << 8 : reset[jump + 1];
    if (jumpWidth != 0)
        addFoundReference(context, item, field + offsetof(X86_RESET_VECTOR_DATA, ResetVector) + jump + 1,
                          jumpWidth, distance, ReferenceEncodings::RelativeJump, ReferencePurposes::ResetVector);
}

static USTATUS parseResetVectorData(ParserContext & context, const UModelIndex & vtf)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!vtf.isValid())
        return U_SUCCESS;

    // Check VTF to have enough space at the end to fit Reset Vector Data
    const UByteArray data = model->full(vtf);
    X86_RESET_VECTOR_DATA resetVectorData;
    if ((UINT32)data.size() < sizeof(X86_RESET_VECTOR_DATA)
        || !ByteReader(data).read(data.size() - sizeof(X86_RESET_VECTOR_DATA), resetVectorData))
        return U_SUCCESS;
    const UINT32 resetField = (UINT32)(data.size() - sizeof(X86_RESET_VECTOR_DATA));

    // Add info, after an empty line below the file's own
    ItemInfo info;
    info.text("AP entry vector",
              spacedHexBytes(data.mid(resetField + offsetof(X86_RESET_VECTOR_DATA, ApEntryVector),
                                      sizeof(resetVectorData.ApEntryVector))));
    info.text("Reset vector",
              spacedHexBytes(data.mid(resetField + offsetof(X86_RESET_VECTOR_DATA, ResetVector),
                                      sizeof(resetVectorData.ResetVector))));
    info.hex("PEI core entry point", resetVectorData.PeiCoreEntryPoint, 8);
    info.hex("AP startup segment", resetVectorData.ApStartupSegment, 8);
    info.hex("Boot FV base address", resetVectorData.BootFvBaseAddress, 8);
    model->addInfo(vtf, UString("\n") + info.toString());

    addResetVectorJump(context, vtf, resetField, resetVectorData);
    addFoundReference(context, vtf, resetField + offsetof(X86_RESET_VECTOR_DATA, PeiCoreEntryPoint),
                      sizeof(UINT32), resetVectorData.PeiCoreEntryPoint, ReferenceEncodings::PhysicalAddress,
                      ReferencePurposes::PeiCoreEntryPoint);
    addFoundReference(context, vtf, resetField + offsetof(X86_RESET_VECTOR_DATA, BootFvBaseAddress),
                      sizeof(UINT32), resetVectorData.BootFvBaseAddress, ReferenceEncodings::PhysicalAddress,
                      ReferencePurposes::BootVolume);
    addFoundReference(context, vtf, resetField + offsetof(X86_RESET_VECTOR_DATA, ApStartupSegment), sizeof(UINT32),
                      resetVectorData.ApStartupSegment, ReferenceEncodings::StartupPage,
                      ReferencePurposes::ApStartupCode);
    return U_SUCCESS;
}

// The relocations of an image, as its parser recorded them
static UINT8 imageRelocations(const TreeModel* model, const UModelIndex & index)
{
    IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
    return model->record(index, relocationsRecord) ? relocationsRecord.relocations : (UINT8)ImageRelocations::None;
}

// A TE image and the address its data lies at
struct TeImageBase {
    UModelIndex index;
    UINT32 address;
    UINT32 original;
    UINT32 adjusted;
};

// The images of a volume that are linked one distance away from where they lie, and those of them that a top swap
// explains
struct TeImagesAtDistance {
    UINT32 images;
    UINT32 swapped;
};

// Images are linked by their adjusted base or by their original one, and a volume is moved as a whole. Finds the
// distance most images share by either base: of equals none at all, then a top swap, then one of adjusted bases
static UINT32 commonTeDistance(const std::vector<TeImageBase> & images, TeImagesAtDistance & common)
{
    std::map<UINT32, TeImagesAtDistance> distances;
    for (size_t i = 0; i < images.size(); i++) {
        const UINT32 bases[] = { images[i].adjusted, images[i].original };
        const size_t baseCount = images[i].adjusted == images[i].original ? 1 : 2;
        for (size_t b = 0; b < baseCount; b++) {
            TeImagesAtDistance & at = distances[bases[b] - images[i].address];
            at.images++;
            if (topSwapped(images[i].address, bases[b]))
                at.swapped++;
        }
    }

    UINT32 distance = 0;
    common = distances[0];
    for (size_t i = 0; i < 2 * images.size(); i++) {
        const TeImageBase & image = images[i % images.size()];
        const UINT32 base = i < images.size() ? image.adjusted : image.original;
        const UINT32 candidate = base - image.address;
        const TeImagesAtDistance & at = distances[candidate];
        // Of two distances as many images share, none at all stays, and one a top swap explains for all images
        // wins over one it doesn't
        const bool swapWins = at.images == common.images
            && distance != 0
            && at.swapped == at.images
            && common.swapped != common.images;
        if (at.images > common.images || swapWins) {
            distance = candidate;
            common = at;
        }
    }
    return distance;
}

// Finds the uncompressed TE images, and pins the uncompressed PE32 images that run in place
static void findImagesWithBases(ParserContext & context, const UModelIndex & index, const UINT64 diff,
                                std::vector<UModelIndex> & teImages)
{
    TreeModel* model = context.model;
    if (model->compressed(index) == false && model->type(index) == Types::Section) {
        if (model->subtype(index) == EFI_SECTION_TE) {
            teImages.push_back(index);
        }
        // A PE32 image linked for where it lies, now or after a top swap, runs in place
        else if (model->subtype(index) == EFI_SECTION_PE32) {
            PE32_IMAGE_SECTION_RECORD peRecord = { };
            if (model->record(index, peRecord)) {
                const UINT64 address = diff + model->base(index) + model->headerSize(index);
                if (peRecord.imageBase == address || topSwapped(address, peRecord.imageBase))
                    context.addPin(index, PinReasons::RunsInPlace, imageRelocations(model, index));
            }
        }
    }

    for (int i = 0; i < model->rowCount(index); i++)
        findImagesWithBases(context, model->index(i, 0, index), diff, teImages);
}

static USTATUS checkImageBases(ParserContext & context, const UModelIndex & index, const UINT64 diff)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Take the images by volume, in tree order
    std::vector<UModelIndex> teImages;
    findImagesWithBases(context, index, diff, teImages);
    std::vector<std::pair<UModelIndex, std::vector<UModelIndex>>> volumes;
    std::map<UModelIndex, size_t> volumeNumbers;
    for (size_t i = 0; i < teImages.size(); i++) {
        const UModelIndex volume = model->findParentOfType(teImages[i], Types::Volume);
        const std::map<UModelIndex, size_t>::const_iterator known = volumeNumbers.find(volume);
        if (volume.isValid() && known != volumeNumbers.end()) {
            volumes[known->second].second.push_back(teImages[i]);
            continue;
        }
        volumeNumbers[volume] = volumes.size();
        volumes.push_back(std::make_pair(volume, std::vector<UModelIndex>(1, teImages[i])));
    }

    for (size_t v = 0; v < volumes.size(); v++) {
        // An image linked at 0 without relocations has no address to correct, so its base says nothing about where
        // it runs. One with relocations needs them applied first
        std::vector<TeImageBase> linked;
        for (size_t i = 0; i < volumes[v].second.size(); i++) {
            const UModelIndex & image = volumes[v].second[i];
            TE_IMAGE_SECTION_RECORD teRecord = { };
            (void)model->record(image, teRecord);
            if (teRecord.originalImageBase != 0) {
                const TeImageBase base = { image, (UINT32)(diff + model->base(image) + model->headerSize(image)),
                                           teRecord.originalImageBase, teRecord.adjustedImageBase };
                linked.push_back(base);
            }
            else if (imageRelocations(model, image) != ImageRelocations::Present) {
                model->addInfoLine(image, UString("Link address: 0h, no relocations"));
            }
            else {
                model->addInfoLine(image, UString("Link address: 0h, has relocations"));
                context.msgWarning(AddressMessages::TeLinkedAtZero,
                                   UString("TE image is linked at 0, but has relocations"), image);
            }
        }
        if (linked.empty())
            continue;

        // The images of a volume linked for one other place of it are reported once, on the volume
        TeImagesAtDistance common = { };
        const UINT32 commonDistance = commonTeDistance(linked, common);
        const bool together = common.images > 1;
        const bool commonSwap = common.swapped == common.images;
        // Coreboot copies the volumes of its files to memory and relocates them there, except for those that are
        // linked for their place
        const bool copied = model->findParentOfType(volumes[v].first, Types::CbfsFile).isValid();
        if (together && commonDistance != 0 && !commonSwap && !copied) {
            const size_t total = volumes[v].second.size();
            const UINT32 address = (UINT32)(diff + model->base(volumes[v].first));
            UString images = usprintf("All %u", common.images);
            if (common.images != total)
                images = usprintf("%u of %u", common.images, (UINT32)total);
            else if (total == 2)
                images = UString("Both");
            const UString atZero =
                total > linked.size() ? usprintf(" (%u linked at 0)", (UINT32)(total - linked.size())) : UString();
            const UString linkedElsewhere =
                usprintf(" TE images of the volume are linked for volume address %Xh, but the volume is at %Xh",
                         address + commonDistance, address);
            context.msgWarning(AddressMessages::VolumeLinkedElsewhere, images + linkedElsewhere + atZero,
                               volumes[v].first);
        }

        for (size_t i = 0; i < linked.size(); i++) {
            const TeImageBase & image = linked[i];
            const UINT32 byOriginal = image.original - image.address;
            const UINT32 byAdjusted = image.adjusted - image.address;
            const bool sharesDistance = together && (byOriginal == commonDistance || byAdjusted == commonDistance);
            UINT32 distance = byAdjusted;
            if (sharesDistance)
                distance = commonDistance;
            else if (byOriginal == 0)
                distance = 0;
            bool swap = sharesDistance && commonSwap;
            // An image with no others to compare it with is judged by its own two bases
            if (!together && distance != 0) {
                swap = topSwapped(image.address, image.original) || topSwapped(image.address, image.adjusted);
                if (topSwapped(image.address, image.original))
                    distance = byOriginal;
            }

            TE_IMAGE_BASE_TYPE_RECORD baseTypeRecord = { };
            baseTypeRecord.imageBaseType = EFI_IMAGE_TE_BASE_OTHER;
            if (distance == 0 || swap) {
                baseTypeRecord.imageBaseType =
                    byOriginal == distance ? EFI_IMAGE_TE_BASE_ORIGINAL : EFI_IMAGE_TE_BASE_ADJUSTED;
                UString linkAddress = usprintf("Link address: %Xh, valid", image.address + distance);
                if (distance != 0)
                    linkAddress += UString(" after a top swap");
                model->addInfoLine(image.index, linkAddress);
                if (together && !sharesDistance)
                    context.msgWarning(
                        AddressMessages::TeLinkedUnlikeOthers,
                        UString("TE image is linked for its own address, but others of its volume aren't"),
                        image.index);
            }
            else {
                model->addInfoLine(image.index,
                                   usprintf("Link address: %Xh, but the image is at %Xh", image.address + distance,
                                            image.address));
                if (!sharesDistance)
                    context.msgWarning(AddressMessages::TeLinkedElsewhere,
                                       usprintf("TE image is linked for address %Xh, but is at %Xh",
                                                image.address + distance, image.address),
                                       image.index);
            }

            // The base type needs the image's address, so it is learned here, after the image's own record
            model->addRecord(image.index, baseTypeRecord);
            if (baseTypeRecord.imageBaseType != EFI_IMAGE_TE_BASE_OTHER)
                context.addPin(image.index, PinReasons::RunsInPlace, imageRelocations(model, image.index));
        }
    }
    return U_SUCCESS;
}

// Maps an IBB loader partition, whose last VTF ends at 4 GB, and does the checks that need addresses in it
static void mapIbbLoader(ParserContext & context, const UModelIndex & partition, const UModelIndex & vtf)
{
    TreeModel* model = context.model;
    const UINT64 diff = 0x100000000ULL - model->base(vtf) - model->fullSize(vtf);
    context.imageState.indexesAddressDiffs.push_back(std::make_pair(partition, diff));
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = diff + model->base(partition);
    model->addRecord(partition, mappingRecord);
    context.addRecoveryPath(model->findParentOfType(vtf, Types::Volume), RecoveryPathReasons::ResetVectorVolume);
    parseResetVectorData(context, vtf);
    checkImageBases(context, partition, diff);
}

// The FIT pointer sits right below 4 GB, at the end of the item that ends there
static void readFitPointer(ParserContext & context, const UModelIndex & item)
{
    ImageState & imageState = context.imageState;
    const UByteArray body = context.model->body(item);
    if (body.size() < INTEL_FIT_POINTER_OFFSET
        || !ByteReader(body).read(body.size() - INTEL_FIT_POINTER_OFFSET, imageState.fitPointer))
        return;
    imageState.fitPointerSource = item;
    imageState.fitPointerField = context.model->headerSize(item) + (UINT32)body.size() - INTEL_FIT_POINTER_OFFSET;
}

// The image's place in the address space is final here, and references by address resolve through it
static void addAddressMapping(const ParserContext & context, const UModelIndex & index)
{
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = context.imageState.addressDiff;
    context.model->addRecord(index, mappingRecord);
}

static void checkMappedImage(ParserContext & context, const UModelIndex & index)
{
    splitExecutableAtFit(context);
    followIntelFit(context, index);

    // Check protected ranges
    checkProtectedRanges(context, index);

    // Check TE and PE32 images to have their base where they lie, and pin those that run in place
    checkImageBases(context, index, context.imageState.addressDiff);
}

// The boot block of a coreboot image is what ends at 4 GB. A VTF of such an image belongs to an FSP, and that lies
// where the file system has it
static void mapBootBlock(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    ImageState & imageState = context.imageState;
    const UModelIndex & block = imageState.bootBlock;
    imageState.addressDiff = 0x100000000ULL - model->base(block) - model->fullSize(block);
    readFitPointer(context, block);
    addAddressMapping(context, index);
    context.addRecoveryPath(block, RecoveryPathReasons::BootBlock);

    const UINT32 field = model->fullSize(block) - sizeof(X86_RESET_VECTOR_DATA);
    const UByteArray data = model->full(block);
    X86_RESET_VECTOR_DATA resetVectorData;
    if (ByteReader(data).read(field, resetVectorData)) {
        addResetVectorJump(context, block, field, resetVectorData);
        addFoundReference(context, block, field + offsetof(X86_RESET_VECTOR_DATA, BootFvBaseAddress),
                          sizeof(UINT32), resetVectorData.BootFvBaseAddress, ReferenceEncodings::PhysicalAddress,
                          ReferencePurposes::MasterHeader);
    }
    checkMappedImage(context, index);
}

// The end of the image is at 4 GB, and the FIT pointer there is the one to follow
static void takeImageEnd(ParserContext & context, const UModelIndex & index, const UINT32 pointer)
{
    const TreeModel* model = context.model;
    ImageState & imageState = context.imageState;
    imageState.addressDiff = 0x100000000ULL - (UINT64)context.openedImage.size();
    imageState.fitPointer = pointer;
    // The pointer lies in the deepest item holding all four of its bytes, or in the root itself: the last volume
    // can end inside it
    const UINT32 pointerBase = (UINT32)context.openedImage.size() - INTEL_FIT_POINTER_OFFSET;
    imageState.fitPointerSource = model->findByBase(pointerBase);
    while (imageState.fitPointerSource.isValid()
           && (UINT64)model->base(imageState.fitPointerSource) + model->fullSize(imageState.fitPointerSource)
               < (UINT64)pointerBase + sizeof(UINT32))
        imageState.fitPointerSource = model->parent(imageState.fitPointerSource);
    if (!imageState.fitPointerSource.isValid())
        imageState.fitPointerSource = index;
    imageState.fitPointerField = pointerBase - model->base(imageState.fitPointerSource);
}

bool hasKnownAddresses(const ParserContext & context)
{
    const ImageState & imageState = context.imageState;
    if (imageState.lastVtf.isValid() || imageState.bootBlock.isValid() || imageState.cutFlashEnd != 0)
        return true;
    // Only the descriptor says that the file is the whole flash. An update can have it in parts, and then its end
    // tells nothing about the bytes further in front
    const UModelIndex root = context.model->index(0, 0);
    const bool isFlash =
        context.model->type(root) == Types::Image && context.model->subtype(root) == Subtypes::IntelImage;
    UINT32 pointer = 0;
    return isFlash && imageEndLeadsToFit(context, pointer);
}

USTATUS performSecondPass(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    ImageState & imageState = context.imageState;
    // Sanity check
    if (!index.isValid() || !hasKnownAddresses(context))
        return U_INVALID_PARAMETER;

    // The CSE of Apollo Lake and Gemini Lake loads the startup code from the flash itself: an IBB loader partition
    // to right below 4 GB, and the IBB partition to another address. So the loader's VTF maps only its partition,
    // and each of several boot partitions has a loader of its own
    std::vector<std::pair<UModelIndex, UModelIndex>> loaders;
    findIbbLoaders(model, index, loaders);
    if (!loaders.empty()) {
        for (size_t i = 0; i < loaders.size() && i < MAX_IBB_LOADERS; i++)
            mapIbbLoader(context, loaders[i].first, loaders[i].second);
        if (loaders.size() > MAX_IBB_LOADERS)
            context.msgWarning(AddressMessages::TooManyIbbLoaders,
                               usprintf("The image has %u IBB loader partitions, the first %u are mapped",
                                        (UINT32)loaders.size(), (UINT32)MAX_IBB_LOADERS),
                               loaders[MAX_IBB_LOADERS].first);
        // HP's table and the ranges of other formats name the places of the whole BIOS region all the same
        for (size_t i = 0; i < context.deferredReferences.size(); i++) {
            if (context.deferredReferences[i].second.encoding == ReferenceEncodings::PhysicalAddress)
                context.deferredReferences[i].second.encoding = ReferenceEncodings::BiosRegionAddress;
        }
        verifyVendorTables(context, index);
        return U_SUCCESS;
    }

    if (imageState.bootBlock.isValid()) {
        mapBootBlock(context, index);
        return U_SUCCESS;
    }

    // In an image without the end of its BIOS region, the last VTF is most likely not the one the processor starts
    // from. The flash still ends at 4 GB, and the descriptor tells where that is. A VTF that leads to a FIT knows
    // better, as bytes can be missing anywhere in a dump
    if (imageState.cutFlashEnd != 0 && !lastVtfLeadsToFit(context)) {
        imageState.addressDiff = 0x100000000ULL - imageState.cutFlashEnd;
        addAddressMapping(context, index);
        checkProtectedRanges(context, index);
        checkImageBases(context, index, imageState.addressDiff);
        return U_SUCCESS;
    }

    // The dump of a flash can lack the volume with the VTF and still end with the bytes the processor starts from
    UINT32 imageEndPointer = 0;
    const bool isEndPointerGood = imageEndLeadsToFit(context, imageEndPointer);
    if (!imageState.lastVtf.isValid()) {
        takeImageEnd(context, index, imageEndPointer);
        addAddressMapping(context, index);
        checkMappedImage(context, index);
        return U_SUCCESS;
    }

    // Check for compressed lastVtf
    if (model->compressed(imageState.lastVtf)) {
        // The PSP loads and decompresses an AMD BIOS itself, so there a VTF in compressed data is expected
        bool amdBios = false;
        for (UModelIndex parent = imageState.lastVtf.parent(); parent.isValid() && !amdBios;
             parent = parent.parent())
            amdBios = isAmdContainer(context, parent);
        if (!amdBios)
            context.msgInfo(AddressMessages::LastVtfCompressed,
                            UString("The last VTF appears inside compressed item"), imageState.lastVtf);
        checkUnmappedProtectedRanges(context, index);
        return U_SUCCESS;
    }

    // Calculate address difference
    const UINT32 vtfSize = model->fullSize(imageState.lastVtf);
    imageState.addressDiff = 0x100000000ULL - model->base(imageState.lastVtf) - vtfSize;

    // The PSP copies the BIOS binary it starts an AMD processor in to RAM, so the VTF in there says nothing about
    // the flash. Each bank of the image ends at 4 GB, and the first pass mapped it like that
    if (model->findParentOfType(imageState.lastVtf, Types::PspFile).isValid()) {
        for (size_t i = 0; i < imageState.indexesAddressDiffs.size(); i++) {
            const UINT64 bankBase = model->base(imageState.indexesAddressDiffs[i].first);
            if (model->base(imageState.lastVtf) >= bankBase
                && model->base(imageState.lastVtf)
                    < bankBase + model->fullSize(imageState.indexesAddressDiffs[i].first))
                imageState.addressDiff = imageState.indexesAddressDiffs[i].second;
        }
    }

    // Most images have the FIT pointer at the end of the last VTF. Some keep reset code of their own after the
    // last volume, and there the end of the image is the top of the address space
    readFitPointer(context, imageState.lastVtf);
    const UINT64 imageEndDiff = 0x100000000ULL - (UINT64)context.openedImage.size();
    if (isEndPointerGood
        && imageEndDiff != imageState.addressDiff
        && !fitSignatureAt(context, imageState.fitPointer, imageState.addressDiff)) {
        context.msgWarning(AddressMessages::FitPointerMovesImageEnd,
                           UString("The FIT pointer of the last VTF leads nowhere, but the one at the end of the "
                                   "image does, so the image ends at 4 GB"),
                           index);
        takeImageEnd(context, index, imageEndPointer);
    }

    addAddressMapping(context, index);
    // The CPU runs its first instructions from the volume holding the last VTF
    context.addRecoveryPath(model->findParentOfType(imageState.lastVtf, Types::Volume),
                            RecoveryPathReasons::ResetVectorVolume);

    // Parse reset vector data
    parseResetVectorData(context, imageState.lastVtf);
    checkMappedImage(context, index);
    return U_SUCCESS;
}

void addDeferredReferences(ParserContext & context)
{
    for (size_t i = 0; i < context.deferredReferences.size(); i++) {
        const REFERENCE_RECORD & reference = context.deferredReferences[i].second;
        (void)context.addReference(context.deferredReferences[i].first, reference.field, reference.width,
                                   reference.value, reference.encoding);
    }
    context.deferredReferences.clear();
}

// Firmware loads microcode before there is memory. Without a FIT that names it, or an address to follow the FIT
// by, nothing tells whether it looks for the update or keeps its address
void pinUnknownMicrocode(ParserContext & context, const UModelIndex & index)
{
    const TreeModel* model = context.model;
    if (!index.isValid() || context.bruteForceImages.count(index.internalPointer()) > 0)
        return;
    const bool isMicrocode = model->type(index) == Types::IntelMicrocode;
    if (isMicrocode && context.referencedItems.count(index.internalPointer()) == 0)
        context.addPin(index, PinReasons::NotUnderstood, NotUnderstoodCauses::UnknownPointer);
    for (int i = 0; i < model->rowCount(index); i++)
        pinUnknownMicrocode(context, model->index(i, 0, index));
}

// The AMD directories the PSP reads first: those the embedded firmware structure or a combo directory names
static bool isFirstLevelDirectoryCookie(const UINT32 cookie)
{
    return cookie == AMD_PSP_DIRECTORY_HEADER_SIGNATURE
        || cookie == AMD_BIOS_HEADER_SIGNATURE
        || cookie == AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE
        || cookie == AMD_PSP_BHD2_DIRECTORY_HEADER_SIGNATURE;
}

// The firmware finds a volume outside files, and a region of an Intel image, at its address, so neither may move;
// data between them that the parser can't explain stays where it is too. Nothing in a file or section is found
// that way, and images there or found by brute-force search elsewhere are not the platform's layout
void addPlacementRecords(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!index.isValid() || context.bruteForceImages.count(index.internalPointer()) > 0)
        return;
    const UINT8 type = model->type(index);
    if (type == Types::File || type == Types::Section)
        return;

    const UINT8 subtype = model->subtype(index);
    const UModelIndex parent = model->parent(index);
    const UINT8 parentType = parent.isValid() ? model->type(parent) : (UINT8)0;
    const UINT8 parentSubtype = parent.isValid() ? model->subtype(parent) : (UINT8)0;
    const bool inImageOrBiosRegion =
        parentType == Types::Image || (parentType == Types::Region && parentSubtype == Subtypes::BiosRegion);
    if (type == Types::Volume && model->inImage(index)) {
        context.addPin(index, PinReasons::LocatedByAddress);
    }
    else if (type == Types::Region) {
        if (parentType == Types::Image && parentSubtype == Subtypes::IntelImage) {
            context.addPin(index, PinReasons::LocatedByAddress);
            // The chipset reads the descriptor at reset, and the ME starts from its region before the CPU does
            if (subtype == Subtypes::DescriptorRegion)
                context.addRecoveryPath(index, RecoveryPathReasons::Descriptor);
            else if (subtype == Subtypes::MeRegion)
                context.addRecoveryPath(index, RecoveryPathReasons::MeRegion);
        }
        // The descriptor names no purpose for the reserved regions
        if (subtype == Subtypes::Reserved1Region || subtype == Subtypes::Reserved2Region)
            context.addPin(index, PinReasons::NotUnderstood, NotUnderstoodCauses::UnknownRegion);
    }
    // The PSP finds the embedded firmware structure at fixed offsets and reads the first-level directories it
    // names; a directory with a region of its own is kept whole through that region
    else if (type == Types::DirectoryTable && subtype == Subtypes::FirmwareEntryTable) {
        context.addRecoveryPath(index, RecoveryPathReasons::AmdEmbeddedFirmware);
    }
    else if (type == Types::DirectoryRegion
             && (subtype == Subtypes::PspL1DirectoryRegion || subtype == Subtypes::BiosL1DirectoryRegion)) {
        context.addRecoveryPath(index, RecoveryPathReasons::AmdDirectory);
    }
    else if (type == Types::DirectoryTable && parentType != Types::DirectoryRegion) {
        const UByteArray header = model->header(index);
        UINT32 cookie = 0;
        if (ByteReader(header).read(0, cookie) && isFirstLevelDirectoryCookie(cookie))
            context.addRecoveryPath(index, RecoveryPathReasons::AmdDirectory);
    }
    else if (type == Types::Padding && subtype == Subtypes::DataPadding && inImageOrBiosRegion) {
        context.addPin(index, PinReasons::NotUnderstood, NotUnderstoodCauses::DataPadding);
    }

    for (int i = 0; i < model->rowCount(index); i++)
        addPlacementRecords(context, model->index(i, 0, index));
}

// The uncompressed volumes that hold files other than pad files, in tree order. Items marked for removal are in
// the tree a second time, in the image the brute-force search found at their place
static void findVolumesWithFiles(const TreeModel* model, const UModelIndex & index,
                                 std::vector<UModelIndex> & volumes)
{
    if (model->compressed(index) || model->action(index) == Actions::Remove)
        return;

    bool hasFiles = false;
    for (int i = 0; i < model->rowCount(index) && !hasFiles; i++) {
        const UModelIndex child = model->index(i, 0, index);
        hasFiles = model->type(child) == Types::File && model->subtype(child) != EFI_FV_FILETYPE_PAD;
    }
    if (hasFiles && model->type(index) == Types::Volume)
        volumes.push_back(index);
    for (int i = 0; i < model->rowCount(index); i++)
        findVolumesWithFiles(model, model->index(i, 0, index), volumes);
}

// Whether two volumes of one size differ only by the distance between them: in 32-bit addresses, in the
// checksums of the volume and of its files, and in the startup segment, which counts 4 KB pages
static bool relocatedVolumes(const TreeModel* model, const UModelIndex & volume, const UByteArray & first,
                             const UByteArray & second, const UINT32 distance)
{
    if (model->subtype(volume) == Subtypes::PhoenixVolume) // Its checksums are in other places
        return false;

    std::set<UINT32> checksums;
    const UINT32 volumeChecksum = offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum);
    checksums.insert(volumeChecksum);
    checksums.insert(volumeChecksum + 1);
    for (int i = 0; i < model->rowCount(volume); i++) {
        const UModelIndex file = model->index(i, 0, volume);
        if (model->type(file) != Types::File)
            continue;
        const UINT32 fileChecksums =
            model->base(file) - model->base(volume) + offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck);
        checksums.insert(fileChecksums);
        checksums.insert(fileChecksums + 1);
    }

    const UINT32 size = (UINT32)first.size();
    const ByteReader firstReader(first);
    const ByteReader secondReader(second);
    const UINT32 startupSegment =
        size - (sizeof(X86_RESET_VECTOR_DATA) - offsetof(X86_RESET_VECTOR_DATA, ApStartupSegment));
    UINT32 next = 0; // The first byte no address found so far covers
    for (UINT32 i = 0; i < size; i++) {
        if (i < next || first[i] == second[i])
            continue;
        UINT32 firstValue = 0;
        UINT32 secondValue = 0;
        bool explained = false;
        // A value of four bytes that holds this byte starts up to three bytes before it
        const UINT32 earliest = i + 1 < sizeof(UINT32) ? 0 : i + 1 - (UINT32)sizeof(UINT32);
        for (UINT32 start = std::max(next, earliest); start <= i && !explained; start++) {
            if (firstReader.read(start, firstValue) && secondReader.read(start, secondValue))
                explained = secondValue - firstValue == distance;
            if (explained)
                next = start + sizeof(UINT32);
        }
        if (!explained && i >= startupSegment && i < startupSegment + sizeof(UINT32)) {
            explained = firstReader.read(startupSegment, firstValue)
                && secondReader.read(startupSegment, secondValue)
                && secondValue - firstValue == distance / 0x1000;
            next = startupSegment + sizeof(UINT32);
        }
        if (!explained && checksums.find(i) == checksums.end())
            return false;
    }
    return true;
}

static void addVolumeCopy(ParserContext & context, const UModelIndex & volume, const UINT32 base,
                          const bool relocated)
{
    TreeModel* model = context.model;
    VOLUME_COPY_RECORD copyRecord = { };
    copyRecord.base = base;
    copyRecord.relocated = relocated;
    UString line = usprintf("Copy of the volume at base %Xh", base);
    if (relocated)
        line += UString(", relocated");
    if (context.addRecord(volume, copyRecord))
        model->addInfoLine(volume, line);
}

void findVolumeCopies(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Copies have the same file system GUID and size. The volumes of each group are compared with each other, so
    // only its first ones are taken
    const size_t maxGroupSize = 32;
    std::vector<UModelIndex> volumes;
    findVolumesWithFiles(model, index, volumes);
    std::map<std::pair<std::string, UINT32>, std::vector<UModelIndex>> groups;
    for (size_t i = 0; i < volumes.size(); i++) {
        const UByteArray guid =
            model->header(volumes[i]).mid(offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid), sizeof(EFI_GUID));
        std::vector<UModelIndex> & group =
            groups[std::make_pair(std::string(guid.constData(), guid.size()), model->fullSize(volumes[i]))];
        if (group.size() < maxGroupSize)
            group.push_back(volumes[i]);
    }

    UINT32 copied = 0;
    UINT32 nearest = UINT32_MAX;
    UINT32 farthest = 0;
    std::map<std::pair<std::string, UINT32>, std::vector<UModelIndex>>::const_iterator group;
    for (group = groups.begin(); group != groups.end(); ++group) {
        const std::vector<UModelIndex> & members = group->second;
        if (members.size() < 2)
            continue;
        std::vector<UByteArray> data;
        for (size_t i = 0; i < members.size(); i++)
            data.push_back(model->full(members[i]));

        std::vector<bool> counted(members.size(), false);
        for (size_t i = 0; i < members.size(); i++) {
            bool first = !counted[i];
            for (size_t j = i + 1; j < members.size(); j++) {
                const UINT32 firstBase = model->base(members[i]);
                const UINT32 secondBase = model->base(members[j]);
                const bool same = data[i] == data[j];
                if (!same && !relocatedVolumes(model, members[i], data[i], data[j], secondBase - firstBase))
                    continue;
                addVolumeCopy(context, members[i], secondBase, !same);
                addVolumeCopy(context, members[j], firstBase, !same);
                counted[j] = true;
                copied += first ? 1 : 0;
                first = false;
                const UINT32 distance = secondBase > firstBase ? secondBase - firstBase : firstBase - secondBase;
                nearest = std::min(nearest, distance);
                farthest = std::max(farthest, distance);
            }
        }
    }
    if (copied == 0)
        return;
    const UString distances =
        nearest == farthest ? usprintf("%Xh", nearest) : usprintf("%Xh to %Xh", nearest, farthest);
    const UString copiedVolumes = copied == 1 ? UString("1 volume") : usprintf("%u volumes", copied);
    context.msgInfo(AddressMessages::VolumeCopies,
                    UString("The image holds copies of ")
                        + copiedVolumes
                        + UString(", ")
                        + distances
                        + UString(" bytes apart"),
                    index);
}

// Brute-force search finds Intel and AMD images in data of the image, which the image's own address mapping
// doesn't apply to, so no item below one gets CPU addresses
USTATUS addInfoRecursive(ParserContext & context, const UModelIndex & index, bool enableCpuAddresses,
                         bool cpuAddressesAllowed)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    if (context.bruteForceImages.count(index.internalPointer()) > 0)
        cpuAddressesAllowed = false;

    // Add tail size for elements with non-empty tails
    if (!model->hasEmptyTail(index)) {
        UINT32 tailSize = model->tailSize(index);
        model->addInfo(index, usprintf("Tail size: %Xh (%u)\n", tailSize, tailSize), false);
    }

    // Add body size for elements with non-empty bodies
    if (!model->hasEmptyBody(index)) {
        UINT32 bodySize = model->bodySize(index);
        model->addInfo(index, usprintf("Body size: %Xh (%u)\n", bodySize, bodySize), false);
    }

    // Add header size for elements with non-empty headers
    if (!model->hasEmptyHeader(index)) {
        UINT32 headerSize = model->headerSize(index);
        model->addInfo(index, usprintf("Header size: %Xh (%u)\n", headerSize, headerSize), false);
    }

    // Add full size for all elements
    {
        UINT32 fullSize = model->fullSize(index);
        model->addInfo(index, usprintf("Full size: %Xh (%u)\n", fullSize, fullSize), false);
        if (fullSize == 0)
            context.msgWarning(ImageMessages::ZeroSizeItem, UString("Tree item of zero size"), index);
    }

    // Add offset
    model->addInfo(index, usprintf("Offset: %Xh\n", model->offset(index)), false);

    // Add current base if the element is not compressed
    // or it's compressed, but its parent isn't
    if ((!model->compressed(index)) || (index.parent().isValid() && !model->compressed(index.parent()))) {
        if (!enableCpuAddresses) {
            const UINT8 type = model->type(index);
            const UINT8 subtype = model->subtype(index);
            ADDRESS_MAPPING_RECORD mappingRecord = { };
            const bool uefiImage = type == Types::Image && subtype == Subtypes::UefiImage;
            const bool biosRegion = type == Types::Region && subtype == Subtypes::BiosRegion;
            const bool mappedPartition = type == Types::CpdPartition && model->record(index, mappingRecord);
            enableCpuAddresses = uefiImage || biosRegion || mappedPartition;
        }
        if (enableCpuAddresses && cpuAddressesAllowed) {
            // Add physical address of the whole item or its header and data portions separately
            const UINT64 address = context.itemAddress(index);
            if (address <= UINT32_MAX) {
                model->setAddress(index, address);
                UINT32 headerSize = model->headerSize(index);
                if (headerSize) {
                    if (!model->hasEmptyBody(index))
                        model->addInfo(index, usprintf("Data address: %08Xh\n", (UINT32)address + headerSize),
                                       false);
                    model->addInfo(index, usprintf("Header address: %08Xh\n", (UINT32)address), false);
                }
                else {
                    model->addInfo(index, usprintf("Address: %08Xh\n", (UINT32)address), false);
                }
            }
        }
        // Add base, and both places of an item across the cut of split data
        const std::vector<std::pair<UINT32, UINT32>> ranges = model->imageRanges(index);
        if (ranges.size() == 2) {
            ItemInfo splitInfo;
            splitInfo.phrases("Split",
                              usprintf("%Xh bytes at base %Xh, %Xh bytes at base %Xh", ranges[0].second,
                                       ranges[0].first, ranges[1].second, ranges[1].first));
            model->addInfo(index, splitInfo.toString(), false);
        }
        model->addInfo(index, usprintf("Base: %Xh\n", model->base(index)), false);
    }

    // Process child items
    for (int i = 0; i < model->rowCount(index); i++) {
        addInfoRecursive(context, index.model()->index(i, 0, index), enableCpuAddresses, cpuAddressesAllowed);
    }

    return U_SUCCESS;
}
