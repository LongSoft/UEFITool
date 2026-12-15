/* intel_image.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The Intel image: the regions its flash descriptor places, the paddings between them, and the parsers
 of the regions.
 */

#include "intel_image.h"

#include <algorithm>
#include <iterator>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messagenumbers.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_flash_descriptor.h"
#include "intel_fpt.h"
#include "intel_ifwi.h"
#include "intel_imd.h"

static USTATUS parseGbeRegion(ParserContext & context, const UByteArray & gbe, const UINT32 localOffset,
                              const UModelIndex & parent, UModelIndex & index)
{
    // Check sanity
    if (gbe.isEmpty())
        return U_EMPTY_REGION;
    const ByteReader reader(gbe);
    GBE_MAC_ADDRESS mac;
    GBE_VERSION version;
    if (!reader.read(0, mac) || !reader.read(GBE_VERSION_OFFSET, version))
        return U_INVALID_REGION;

    // Get info
    UString name("GbE region");
    UString info =
        usprintf("MAC: %02X:%02X:%02X:%02X:%02X:%02X\nVersion: %u.%u", mac.vendor[0], mac.vendor[1], mac.vendor[2],
                 mac.device[0], mac.device[1], mac.device[2], version.major, version.minor);

    // Add tree item
    index = context.model->addItem(localOffset, Types::Region, Subtypes::GbeRegion, name, UString(), info,
                                   UByteArray(), gbe, UByteArray(), Fixed, parent);

    return U_SUCCESS;
}

USTATUS parseMeRegion(ParserContext & context, const UByteArray & me, const UINT32 localOffset,
                      const UModelIndex & parent, UModelIndex & index)
{
    // Check sanity
    if (me.isEmpty())
        return U_EMPTY_REGION;

    // Get info
    UString name("ME region");
    UString info;

    // Parse region
    bool emptyRegion = false;
    // Check for empty region
    auto c = uniformByte(me);
    if (c <= UINT8_MAX) {
        // Further parsing not needed
        emptyRegion = true;
        info = usprintf("State: empty (%02Xh)", (UINT8)c);
    }

    // Add tree item
    index = context.model->addItem(localOffset, Types::Region, Subtypes::MeRegion, name, UString(), info,
                                   UByteArray(), me, UByteArray(), Fixed, parent);

    // Show messages
    if (emptyRegion) {
        context.msgWarning(MeMessages::RegionEmpty, UString("ME region is empty"), index);
    }
    else {
        parseMeRegionBody(context, index);
    }

    return U_SUCCESS;
}

static USTATUS parseOsseRegion(ParserContext & context, const UByteArray & osse, const UINT32 localOffset,
                               const UModelIndex & parent, UModelIndex & index)
{
    // The region was told from an Innovation Engine one by its layout, so it is never empty, and the ME parser
    // reads its partitions
    index = context.model->addItem(localOffset, Types::Region, Subtypes::OsseRegion, UString("OSSE region"),
                                   UString(), UString(), UByteArray(), osse, UByteArray(), Fixed, parent);
    parseOsseRegionBody(context, index);
    return U_SUCCESS;
}

static USTATUS parseImdRegion(ParserContext & context, const UByteArray & imd, const UINT32 localOffset,
                              const UModelIndex & parent, UModelIndex & index)
{
    index = context.model->addItem(localOffset, Types::Region, Subtypes::ImdRegion, UString("IMD region"),
                                   UString(), UString(), UByteArray(), imd, UByteArray(), Fixed, parent);
    return parseImdRegionBody(context, index);
}

static USTATUS parsePdrRegion(ParserContext & context, const UByteArray & pdr, const UINT32 localOffset,
                              const UModelIndex & parent, UModelIndex & index)
{
    // Check sanity
    if (pdr.isEmpty())
        return U_EMPTY_REGION;

    // Get info
    UString name("PDR region");
    UString info;

    // Check for empty region
    bool emptyRegion = false;
    auto c = uniformByte(pdr);
    if (c <= UINT8_MAX) {
        // Further parsing not needed
        emptyRegion = true;
        info = usprintf("State: empty (%02Xh)", (UINT8)c);
    }

    // Add tree item
    index = context.model->addItem(localOffset, Types::Region, Subtypes::PdrRegion, name, UString(), info,
                                   UByteArray(), pdr, UByteArray(), Fixed, parent);

    if (!emptyRegion) {
        // Parse PDR region as raw area
        USTATUS result = context.parseRawArea(index);
        if (result && result != U_VOLUMES_NOT_FOUND && result != U_INVALID_VOLUME && result != U_STORES_NOT_FOUND)
            return result;
    }

    return U_SUCCESS;
}

static USTATUS parseDevExp1Region(ParserContext & context, const UByteArray & devExp1, const UINT32 localOffset,
                                  const UModelIndex & parent, UModelIndex & index)
{
    // Check sanity
    if (devExp1.isEmpty())
        return U_EMPTY_REGION;

    // Get info
    UString name("DevExp1 region");
    UString info;

    // Check for empty region
    bool emptyRegion = false;
    auto c = uniformByte(devExp1);
    if (c <= UINT8_MAX) {
        // Further parsing not needed
        emptyRegion = true;
        info = usprintf("State: empty (%02Xh)", (UINT8)c);
    }

    // Add tree item
    index = context.model->addItem(localOffset, Types::Region, Subtypes::DevExp1Region, name, UString(), info,
                                   UByteArray(), devExp1, UByteArray(), Fixed, parent);

    // Client platforms keep ME data partitions here behind an FPT, but server platforms other data, such as
    // option ROMs, so only a region that starts with an FPT is parsed as ME data
    const ByteReader reader(devExp1);
    UINT32 signature = 0;
    UINT32 bypassedSignature = 0;
    const bool startsWithFpt = (reader.read(0, signature) && signature == FPT_HEADER_SIGNATURE)
        || (reader.read(ME_ROM_BYPASS_VECTOR_SIZE, bypassedSignature)
            && bypassedSignature == FPT_HEADER_SIGNATURE);
    if (!emptyRegion && startsWithFpt) {
        parseMeRegionBody(context, index);
    }
    return U_SUCCESS;
}

static USTATUS parseGenericRegion(ParserContext & context, const UINT8 subtype, const UByteArray & region,
                                  const UINT32 localOffset, const UModelIndex & parent, UModelIndex & index)
{
    // Check sanity
    if (region.isEmpty())
        return U_EMPTY_REGION;

    // Get info
    UString name = itemSubtypeToUString(Types::Region, subtype) + UString(" region");
    UString info;

    // Check for empty region
    auto c = uniformByte(region);
    if (c <= UINT8_MAX) {
        // Further parsing not needed
        info = usprintf("State: empty (%02Xh)", (UINT8)c);
    }

    // Add tree item
    index = context.model->addItem(localOffset, Types::Region, subtype, name, UString(), info, UByteArray(),
                                   region, UByteArray(), Fixed, parent);

    return U_SUCCESS;
}

static USTATUS parseBiosRegion(ParserContext & context, const UByteArray & bios, const UINT32 localOffset,
                               const UModelIndex & parent, UModelIndex & index)
{
    // Sanity check
    if (bios.isEmpty())
        return U_EMPTY_REGION;

    // Get info
    UString name("BIOS region");

    // Add tree item
    index = context.model->addItem(localOffset, Types::Region, Subtypes::BiosRegion, name, UString(), UString(),
                                   UByteArray(), bios, UByteArray(), Fixed, parent);

    return context.parseRawArea(index);
}

USTATUS parseIntelImage(ParserContext & context, const UByteArray & intelImage, const UINT32 localOffset,
                        const UModelIndex & parent, UModelIndex & index)
{
    IntelDescriptor descriptor;
    USTATUS result = readIntelDescriptor(context, intelImage, descriptor);
    if (result)
        return result;
    const FLASH_DESCRIPTOR_REGION_SECTION & regionSection = descriptor.regionSection;
    const UINT32 regionSectionOffset = descriptor.regionSectionOffset;
    const ByteReader reader(intelImage);

    // Takes a region's data from the image. One of two flash chips, or a dump cut short, holds only a part of the
    // regions, so the part of one that is there stays, and one wholly past the end of the image is left out
    auto takeRegion = [&](IntelRegion & region) -> bool {
        const UINT32 imageSize = (UINT32)intelImage.size();
        if (region.offset + region.length > imageSize) {
            context.msgWarning(
                IntelImageMessages::RegionOutsideImage,
                itemSubtypeToUString(Types::Region, region.type)
                    + UString(region.offset >= imageSize ? " region is located outside of the opened image"
                                                         : " region goes on behind the end of the opened image")
                    + UString(
                        ". If your system uses dual-chip storage, please append another part to the opened image"),
                index);
            context.imageState.intelImageIsCut = true;
            if (region.offset >= imageSize)
                return false;
            region.missing = region.offset + region.length - imageSize;
            region.length -= region.missing;
        }
        region.data = intelImage.mid(region.offset, region.length);
        return true;
    };

    // Regions
    std::vector<IntelRegion> regions;

    // ME region
    IntelRegion me;
    UINT32 meEnd = 0;
    me.type = Subtypes::MeRegion;
    me.offset = 0;
    me.length = 0;
    // A limit below the base marks an unused region. Its size would wrap around, and
    // the region's end would come before its start, so that padding after it covered the region itself.
    if (regionSection.MeLimit && regionSection.MeLimit >= regionSection.MeBase) {
        me.offset = calculateRegionOffset(regionSection.MeBase);
        me.length = calculateRegionSize(regionSection.MeBase, regionSection.MeLimit);
        meEnd = me.offset + me.length;
        if (takeRegion(me)) {
            if (isImdRegion(me.data))
                me.type = Subtypes::ImdRegion;
            regions.push_back(me);
        }
    }

    // BIOS region
    bool biosRegionEmpty = false;
    UINT64 flashEnd = 0;
    if (regionSection.BiosLimit && regionSection.BiosLimit >= regionSection.BiosBase) {
        IntelRegion bios;
        bios.type = Subtypes::BiosRegion;
        bios.offset = calculateRegionOffset(regionSection.BiosBase);
        bios.length = calculateRegionSize(regionSection.BiosBase, regionSection.BiosLimit);

        // Gigabyte's descriptor gives the BIOS region the whole flash, and it starts where the ME region ends
        if (bios.offset == 0 && bios.length == (UINT32)intelImage.size()) {
            if (!me.offset) {
                context.msgWarning(IntelImageMessages::GigabyteBiosRegionUnknown,
                                   UString("Can't determine BIOS region start from Gigabyte-specific descriptor"));
                return U_INVALID_FLASH_DESCRIPTOR;
            }
            bios.offset = std::min(meEnd, (UINT32)intelImage.size());
            bios.length = (UINT32)intelImage.size() - bios.offset;
        }

        biosRegionEmpty = bios.length == 0;
        flashEnd = (UINT64)bios.offset + bios.length;
        if (!biosRegionEmpty && takeRegion(bios))
            regions.push_back(bios);
    }
    else {
        context.msgError(IntelImageMessages::BiosRegionMissing,
                         UString("Descriptor parsing failed, BIOS region not found in descriptor"));
        return U_INVALID_FLASH_DESCRIPTOR;
    }

    // Add all other regions
    for (UINT8 i = Subtypes::GbeRegion; i <= Subtypes::PttRegion; i++) {
        if (descriptor.version == 1 && i == Subtypes::MicrocodeRegion)
            break; // Do not parse Microcode and other following regions for legacy descriptors

        // The section holds a base and a limit for each region type
        UINT16 regionBase = 0;
        UINT16 regionLimit = 0;
        if (!reader.read(regionSectionOffset + 4 * i, regionBase)
            || !reader.read(regionSectionOffset + 4 * i + 2, regionLimit)) {
            return U_INVALID_FLASH_DESCRIPTOR;
        }
        if (regionLimit && regionLimit >= regionBase && !(regionBase == 0xFFFF && regionLimit == 0xFFFF)) {
            IntelRegion region;
            region.type = i;
            region.offset = calculateRegionOffset(regionBase);
            region.length = calculateRegionSize(regionBase, regionLimit);
            if (region.length != 0 && takeRegion(region)) {
                if (region.type == Subtypes::IeRegion && isOsseRegion(region.data))
                    region.type = Subtypes::OsseRegion;
                regions.push_back(region);
            }
        }
    }

    // Sort regions in ascending order
    std::sort(regions.begin(), regions.end());

    const UINT32 firstRegionOffset = regions.empty() ? (UINT32)intelImage.size() : regions.front().offset;
    const UINT32 descriptorRegionSize = intelDescriptorRegionSize(descriptor, firstRegionOffset);

    // The 16 KB layout names regions 9 and 10 padding and ESE recovery boot. Lunar Lake and later keep the OSSE
    // in region 10 instead, which its contents tell
    const bool resilientLayout = isResilientDescriptor(descriptor, descriptorRegionSize);
    for (size_t i = 0; i < regions.size(); i++) {
        if (resilientLayout && regions[i].type == Subtypes::DevExp2Region)
            regions[i].type = Subtypes::PaddingRegion;
        else if (resilientLayout && regions[i].type == Subtypes::IeRegion)
            regions[i].type = Subtypes::EseRegion;
    }

    // Check for intersections and paddings between regions
    IntelRegion region;
    // Check intersection with the descriptor
    if (firstRegionOffset < descriptorRegionSize) {
        context.msgError(IntelImageMessages::RegionOverlapsDescriptor,
                         itemSubtypeToUString(Types::Region, regions.front().type)
                             + UString(" region has intersection with flash descriptor"),
                         index);
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    // Check for padding between descriptor and the first region
    else if (firstRegionOffset > descriptorRegionSize) {
        region.offset = descriptorRegionSize;
        region.length = firstRegionOffset - descriptorRegionSize;
        region.data = intelImage.mid(region.offset, region.length);
        region.type = getPaddingType(region.data);
        regions.insert(regions.begin(), region);
    }
    // Check for intersections/paddings between regions
    for (size_t i = 1; i < regions.size(); i++) {
        UINT32 previousRegionEnd = regions[i - 1].offset + regions[i - 1].length;
        // Check for intersection with previous region
        if (regions[i].offset < previousRegionEnd) {
            context.msgError(IntelImageMessages::RegionsOverlap,
                             itemSubtypeToUString(Types::Region, regions[i].type)
                                 + UString(" region has intersection with ")
                                 + itemSubtypeToUString(Types::Region, regions[i - 1].type)
                                 + UString(" region"),
                             index);
            return U_INVALID_FLASH_DESCRIPTOR;
        }
        // Check for padding between current and previous regions
        else if (regions[i].offset > previousRegionEnd) {
            region.offset = previousRegionEnd;
            region.length = regions[i].offset - previousRegionEnd;
            region.data = intelImage.mid(region.offset, region.length);
            region.type = getPaddingType(region.data);
            std::vector<IntelRegion>::iterator iter = regions.begin();
            std::advance(iter, i);
            regions.insert(iter, region);
        }
    }
    // Check for padding after the last region
    if (!regions.empty()
        && (UINT64)regions.back().offset + (UINT64)regions.back().length < (UINT64)intelImage.size()) {
        region.offset = regions.back().offset + regions.back().length;
        region.length = (UINT32)(intelImage.size() - region.offset);
        region.data = intelImage.mid(region.offset, region.length);
        region.type = getPaddingType(region.data);
        regions.push_back(region);
    }

    // Region map is consistent

    // Intel image
    ItemInfo imageInfo;
    addIntelDescriptorCounts(imageInfo, descriptor, me.data, localOffset);

    // Set image base
    context.imageState.imageBase = context.model->base(parent) + localOffset;
    if (flashEnd > (UINT64)intelImage.size())
        context.imageState.cutFlashEnd = context.imageState.imageBase + flashEnd;

    // Add Intel image tree item
    index =
        context.model->addItem(localOffset, Types::Image, Subtypes::IntelImage, UString("Intel image"), UString(),
                               imageInfo.lines(), UByteArray(), intelImage, UByteArray(), Fixed, parent);
    // Only the Gigabyte layout can leave the BIOS region no bytes, when the ME region ends at the end of the image
    if (biosRegionEmpty)
        context.msgWarning(
            IntelImageMessages::GigabyteBiosRegionEmpty,
            UString("BIOS region is empty, as the Gigabyte-specific descriptor puts it after the ME region, "
                    "which ends at the end of the image"),
            index);

    // Descriptor
    ItemInfo descriptorInfo;
    result = addIntelDescriptorInfo(context, intelImage, descriptor, regions, descriptorRegionSize, localOffset,
                                    index, descriptorInfo);
    if (result)
        return result;
    const UByteArray body = intelImage.left(descriptorRegionSize);
    UModelIndex regionIndex =
        context.model->addItem(0, Types::Region, Subtypes::DescriptorRegion, UString("Descriptor region"),
                               UString(), descriptorInfo.lines(), UByteArray(), body, UByteArray(), Fixed, index);
    if (resilientLayout)
        addResilientDescriptorParts(context, body, regionIndex);

    // Parse regions
    USTATUS parseResult = U_SUCCESS;
    for (size_t i = 0; i < regions.size(); i++) {
        region = regions[i];
        switch (region.type) {
            case Subtypes::BiosRegion:
                result = parseBiosRegion(context, region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::MeRegion:
                result = parseMeRegion(context, region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::OsseRegion:
                result = parseOsseRegion(context, region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::ImdRegion:
                result = parseImdRegion(context, region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::GbeRegion:
                result = parseGbeRegion(context, region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::PdrRegion:
                result = parsePdrRegion(context, region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::DevExp1Region:
                result = parseDevExp1Region(context, region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::Bios2Region:
            case Subtypes::MicrocodeRegion:
            case Subtypes::EcRegion:
            case Subtypes::DevExp2Region:
            case Subtypes::IeRegion:
            case Subtypes::Tgbe1Region:
            case Subtypes::Tgbe2Region:
            case Subtypes::Reserved1Region:
            case Subtypes::Reserved2Region:
            case Subtypes::PttRegion:
            case Subtypes::PaddingRegion:
            case Subtypes::EseRegion:
                result = parseGenericRegion(context, region.type, region.data, region.offset, index, regionIndex);
                // Vendors keep copies of volumes and other firmware in them, and finding none is no error
                if (!result)
                    (void)context.parseRawArea(regionIndex);
                break;
            case Subtypes::ZeroPadding:
            case Subtypes::OnePadding:
                regionIndex =
                    addPadding(context.model, region.offset, intelImage.mid(region.offset, region.length), index);
                result = U_SUCCESS;
                break;
            case Subtypes::DataPadding:
                // Data outside of every region can hold volumes and firmware too, as a gap of an AMD image can
                context.parseGap(index, region.offset, region.length);
                result = U_SUCCESS;
                break;
            default:
                context.msgWarning(IntelImageMessages::RegionTypeUnknown, UString("Region of unknown type found"),
                                   index);
                result = U_INVALID_FLASH_DESCRIPTOR;
        }
        if (region.missing != 0)
            context.model->addInfoLine(regionIndex,
                                       usprintf("Missing at the end: %Xh (%u)", region.missing, region.missing));
        // Store the first failed result as a final result
        if (!parseResult && result) {
            parseResult = result;
        }
    }

    return parseResult;
}
