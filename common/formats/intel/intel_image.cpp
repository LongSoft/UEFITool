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
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_flash_descriptor.h"
#include "intel_fpt.h"
#include "intel_ifwi.h"
#include "intel_imd.h"

// The state of a region that holds one byte value only, which needs no further parsing. Returns whether it is
// empty
static bool addEmptyState(ItemInfo & info, const UByteArray & region)
{
    const UINT32 value = uniformByte(region);
    if (value > UINT8_MAX)
        return false;
    info.text("State", usprintf("empty (%02Xh)", value));
    return true;
}

static USTATUS parseGbeRegion(ParserContext & context, const UByteArray & gbe, const UINT32 localOffset,
                              const UModelIndex & parent, UModelIndex & index)
{
    if (gbe.isEmpty())
        return U_EMPTY_REGION;

    // A region cut short by the end of the image can end before its MAC address and version, and is an item all
    // the same, so that its bytes and what is missing of it stay in the tree
    ItemInfo info;
    const bool empty = addEmptyState(info, gbe);
    const ByteReader reader(gbe);
    GBE_MAC_ADDRESS mac;
    GBE_VERSION version;
    if (!empty && reader.read(0, mac) && reader.read(GBE_VERSION_OFFSET, version)) {
        info.text("MAC",
                  usprintf("%02X:%02X:%02X:%02X:%02X:%02X", mac.vendor[0], mac.vendor[1], mac.vendor[2],
                           mac.device[0], mac.device[1], mac.device[2]));
        info.text("Version", usprintf("%u.%u", (UINT32)version.major, (UINT32)version.minor));
    }
    index = context.model->addItem(localOffset, Types::Region, Subtypes::GbeRegion, UString("GbE region"),
                                   UString(), info.lines(), UByteArray(), gbe, UByteArray(), parent);
    return U_SUCCESS;
}

USTATUS parseMeRegion(ParserContext & context, const UByteArray & me, const UINT32 localOffset,
                      const UModelIndex & parent, UModelIndex & index)
{
    if (me.isEmpty())
        return U_EMPTY_REGION;

    ItemInfo info;
    const bool empty = addEmptyState(info, me);
    index = context.model->addItem(localOffset, Types::Region, Subtypes::MeRegion, UString("ME region"), UString(),
                                   info.lines(), UByteArray(), me, UByteArray(), parent);
    if (empty) {
        context.msgWarning(MeMessages::RegionEmpty, UString("ME region is empty"), index);
        return U_SUCCESS;
    }
    parseMeRegionBody(context, index);
    return U_SUCCESS;
}

static USTATUS parseOsseRegion(ParserContext & context, const UByteArray & osse, const UINT32 localOffset,
                               const UModelIndex & parent, UModelIndex & index)
{
    // The region was told from an Innovation Engine one by its layout, so it is never empty, and the ME parser
    // reads its partitions
    index = context.model->addItem(localOffset, Types::Region, Subtypes::OsseRegion, UString("OSSE region"),
                                   UString(), UString(), UByteArray(), osse, UByteArray(), parent);
    parseOsseRegionBody(context, index);
    return U_SUCCESS;
}

static USTATUS parseImdRegion(ParserContext & context, const UByteArray & imd, const UINT32 localOffset,
                              const UModelIndex & parent, UModelIndex & index)
{
    index = context.model->addItem(localOffset, Types::Region, Subtypes::ImdRegion, UString("IMD region"),
                                   UString(), UString(), UByteArray(), imd, UByteArray(), parent);
    return parseImdRegionBody(context, index);
}

static USTATUS parsePdrRegion(ParserContext & context, const UByteArray & pdr, const UINT32 localOffset,
                              const UModelIndex & parent, UModelIndex & index)
{
    if (pdr.isEmpty())
        return U_EMPTY_REGION;

    ItemInfo info;
    const bool empty = addEmptyState(info, pdr);
    index = context.model->addItem(localOffset, Types::Region, Subtypes::PdrRegion, UString("PDR region"),
                                   UString(), info.lines(), UByteArray(), pdr, UByteArray(), parent);
    if (empty)
        return U_SUCCESS;

    // Finding no volumes or stores in it is no error
    const USTATUS result = parseRawArea(context, index);
    if (result && result != U_VOLUMES_NOT_FOUND && result != U_INVALID_VOLUME && result != U_STORES_NOT_FOUND)
        return result;
    return U_SUCCESS;
}

static USTATUS parseDevExp1Region(ParserContext & context, const UByteArray & devExp1, const UINT32 localOffset,
                                  const UModelIndex & parent, UModelIndex & index)
{
    if (devExp1.isEmpty())
        return U_EMPTY_REGION;

    ItemInfo info;
    const bool empty = addEmptyState(info, devExp1);
    index = context.model->addItem(localOffset, Types::Region, Subtypes::DevExp1Region, UString("DevExp1 region"),
                                   UString(), info.lines(), UByteArray(), devExp1, UByteArray(), parent);
    if (empty)
        return U_SUCCESS;

    // Client platforms keep ME data partitions here behind an FPT, but server platforms other data, such as
    // option ROMs, so only a region that starts with an FPT is parsed as ME data
    const ByteReader reader(devExp1);
    UINT32 signature = 0;
    UINT32 bypassedSignature = 0;
    const bool startsWithFpt = (reader.read(0, signature) && signature == FPT_HEADER_SIGNATURE)
        || (reader.read(ME_ROM_BYPASS_VECTOR_SIZE, bypassedSignature)
            && bypassedSignature == FPT_HEADER_SIGNATURE);
    if (startsWithFpt)
        parseMeRegionBody(context, index);
    return U_SUCCESS;
}

static USTATUS parseGenericRegion(ParserContext & context, const UINT8 subtype, const UByteArray & region,
                                  const UINT32 localOffset, const UModelIndex & parent, UModelIndex & index)
{
    if (region.isEmpty())
        return U_EMPTY_REGION;

    ItemInfo info;
    (void)addEmptyState(info, region);
    const UString name = itemSubtypeToUString(Types::Region, subtype) + UString(" region");
    index = context.model->addItem(localOffset, Types::Region, subtype, name, UString(), info.lines(),
                                   UByteArray(), region, UByteArray(), parent);
    return U_SUCCESS;
}

static USTATUS parseBiosRegion(ParserContext & context, const UByteArray & bios, const UINT32 localOffset,
                               const UModelIndex & parent, UModelIndex & index)
{
    if (bios.isEmpty())
        return U_EMPTY_REGION;

    index = context.model->addItem(localOffset, Types::Region, Subtypes::BiosRegion, UString("BIOS region"),
                                   UString(), UString(), UByteArray(), bios, UByteArray(), parent);
    return parseRawArea(context, index);
}

// The regions an Intel image's descriptor places, and the paddings between them
struct IntelRegionMap {
    std::vector<IntelRegion> regions;
    IntelRegion me;      // Its data tells the form of the CPU straps
    UINT32 meEnd = 0;    // Where Gigabyte's layout starts the BIOS region
    UINT64 flashEnd = 0; // The end of the BIOS region, past the end of a dump cut short
    bool biosRegionEmpty = false;
    UINT32 descriptorRegionSize = 0;
    bool resilientLayout = false; // The 16 KB layout, which names regions 9 and 10 apart
    // Messages about the regions wait for the image item, which is added only once the map is usable
    std::vector<Message> messages;
};

// Keeps a message about the regions until the item it goes on is known
static void keepMessage(IntelRegionMap & map, const UINT8 level, const UINT32 number, const UString & text)
{
    const Message message = { level, number, text, UModelIndex() };
    map.messages.push_back(message);
}

// Adds the messages kept about the regions, in their order, to the item given
static void addRegionMessages(ParserContext & context, const IntelRegionMap & map, const UModelIndex & index)
{
    for (size_t i = 0; i < map.messages.size(); i++) {
        const Message & message = map.messages[i];
        if (message.level == MessageLevels::Error)
            context.msgError(message.number, message.text, index);
        else
            context.msgWarning(message.number, message.text, index);
    }
}

// A limit below the base marks an unused region. Its size would wrap around, and the region's end would come
// before its start, so that the padding after it covered the region itself
static bool regionEntryUsed(const UINT16 base, const UINT16 limit)
{
    const bool erased =
        base == FLASH_DESCRIPTOR_REGION_ENTRY_ERASED && limit == FLASH_DESCRIPTOR_REGION_ENTRY_ERASED;
    return !erased && limit != 0 && limit >= base;
}

static IntelRegion regionAt(const UINT8 type, const UINT16 base, const UINT16 limit)
{
    IntelRegion region;
    region.type = type;
    region.offset = calculateRegionOffset(base);
    region.length = calculateRegionSize(base, limit);
    return region;
}

// Takes a region's data from the image. One of two flash chips, or a dump cut short, holds only a part of the
// regions, so the part of one that is there stays, and one wholly past the end of the image is left out
static bool takeRegion(ParserContext & context, const UByteArray & image, IntelRegion & region,
                       IntelRegionMap & map)
{
    const UINT32 imageSize = (UINT32)image.size();
    if (region.offset + region.length > imageSize) {
        UString where(" region goes on behind the end of the opened image");
        if (region.offset >= imageSize)
            where = UString(" region is located outside of the opened image");
        keepMessage(map, MessageLevels::Warning, IntelImageMessages::RegionOutsideImage,
                    itemSubtypeToUString(Types::Region, region.type)
                        + where
                        + UString(". If your system uses dual-chip storage, please append another part to the "
                                  "opened image"));
        context.imageState.intelImageIsCut = true;
        if (region.offset >= imageSize)
            return false;
        region.missing = region.offset + region.length - imageSize;
        region.length -= region.missing;
    }
    region.data = image.mid(region.offset, region.length);
    return true;
}

// The ME region, or the $IMD image directory that server flash without a PCH keeps in region 2
static void addMeRegion(ParserContext & context, const UByteArray & image, const IntelDescriptor & descriptor,
                        IntelRegionMap & map)
{
    const FLASH_DESCRIPTOR_REGION_SECTION & section = descriptor.regionSection;
    map.me.type = Subtypes::MeRegion;
    if (!regionEntryUsed(section.MeBase, section.MeLimit))
        return;
    map.me = regionAt(Subtypes::MeRegion, section.MeBase, section.MeLimit);
    map.meEnd = map.me.offset + map.me.length;
    if (!takeRegion(context, image, map.me, map))
        return;
    if (isImdRegion(map.me.data))
        map.me.type = Subtypes::ImdRegion;
    map.regions.push_back(map.me);
}

// The BIOS region, which every image has. Gigabyte's descriptor gives it the whole flash, and it starts where the
// ME region ends
static USTATUS addBiosRegion(ParserContext & context, const UByteArray & image, const IntelDescriptor & descriptor,
                             IntelRegionMap & map)
{
    const FLASH_DESCRIPTOR_REGION_SECTION & section = descriptor.regionSection;
    if (!regionEntryUsed(section.BiosBase, section.BiosLimit)) {
        keepMessage(map, MessageLevels::Error, IntelImageMessages::BiosRegionMissing,
                    UString("Descriptor parsing failed, BIOS region not found in descriptor"));
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    IntelRegion bios = regionAt(Subtypes::BiosRegion, section.BiosBase, section.BiosLimit);
    const UINT32 imageSize = (UINT32)image.size();
    if (bios.offset == 0 && bios.length == imageSize) {
        if (!map.me.offset) {
            keepMessage(map, MessageLevels::Warning, IntelImageMessages::GigabyteBiosRegionUnknown,
                        UString("Can't determine BIOS region start from Gigabyte-specific descriptor"));
            return U_INVALID_FLASH_DESCRIPTOR;
        }
        bios.offset = std::min(map.meEnd, imageSize);
        bios.length = imageSize - bios.offset;
    }

    map.biosRegionEmpty = bios.length == 0;
    map.flashEnd = (UINT64)bios.offset + bios.length;
    if (!map.biosRegionEmpty && takeRegion(context, image, bios, map))
        map.regions.push_back(bios);
    return U_SUCCESS;
}

// Whether a region holds the firmware of an Ethernet controller, whose areas lie behind each other in the region
static bool isEthernetRegion(const UByteArray & region)
{
    ETHERNET_FIRMWARE_HEADER header;
    if (!ByteReader(region).read(0, header) || header.Validity != ETHERNET_CONTROL_WORD_VALID)
        return false;
    UINT64 previousEnd = 0;
    for (size_t i = 0; i < ETHERNET_AREAS; i++) {
        const ETHERNET_AREA & area = header.Areas[i];
        const UINT64 offset = (UINT64)area.Offset * ETHERNET_AREA_UNIT;
        if (!area.OffsetInUnits || area.CopySize == 0 || offset < previousEnd)
            return false;
        previousEnd = offset + (UINT64)area.CopySize * ETHERNET_COPIES * ETHERNET_AREA_UNIT;
    }
    return previousEnd <= (UINT64)region.size();
}

// Region 10 holds the Innovation Engine, if nothing in it tells otherwise: Lunar Lake and later keep the OSSE
// there, and servers with two Ethernet controllers in the processor the firmware of the second one
static UINT8 typeOfRegion10(const UByteArray & region)
{
    if (isOsseRegion(region))
        return Subtypes::OsseRegion;
    if (isEthernetRegion(region))
        return Subtypes::Tgbe2Region;
    return Subtypes::IeRegion;
}

// Regions 3 to 15, of which legacy descriptors have 3 to 6
static USTATUS addOtherRegions(ParserContext & context, const UByteArray & image,
                               const IntelDescriptor & descriptor, IntelRegionMap & map)
{
    const ByteReader reader(image);
    for (UINT8 i = Subtypes::GbeRegion; i <= Subtypes::PttRegion; i++) {
        if (descriptor.version == 1 && i == Subtypes::MicrocodeRegion)
            break;
        // The section holds a base and a limit for each region number
        const UINT32 entryOffset = descriptor.regionSectionOffset + i * sizeof(UINT32);
        UINT16 base = 0;
        UINT16 limit = 0;
        if (!reader.read(entryOffset, base) || !reader.read(entryOffset + sizeof(UINT16), limit))
            return U_INVALID_FLASH_DESCRIPTOR;
        if (!regionEntryUsed(base, limit))
            continue;
        IntelRegion region = regionAt(i, base, limit);
        if (region.length == 0 || !takeRegion(context, image, region, map))
            continue;
        if (region.type == Subtypes::IeRegion)
            region.type = typeOfRegion10(region.data);
        map.regions.push_back(region);
    }
    return U_SUCCESS;
}

// The data between two regions, or behind the last one, as a padding of the region list
static IntelRegion paddingRegion(const UByteArray & image, const UINT32 offset, const UINT32 length)
{
    IntelRegion padding;
    padding.offset = offset;
    padding.length = length;
    padding.data = image.mid(offset, length);
    padding.type = getPaddingType(padding.data);
    return padding;
}

// Adds the paddings between the descriptor and the first region, between regions and behind the last one. A
// region that overlaps the descriptor or another region leaves the region map unusable
static USTATUS addPaddingRegions(const UByteArray & image, IntelRegionMap & map)
{
    std::vector<IntelRegion> & regions = map.regions;
    const UINT32 descriptorRegionSize = map.descriptorRegionSize;
    const UINT32 firstRegionOffset = regions.empty() ? (UINT32)image.size() : regions.front().offset;
    if (firstRegionOffset < descriptorRegionSize) {
        keepMessage(map, MessageLevels::Error, IntelImageMessages::RegionOverlapsDescriptor,
                    itemSubtypeToUString(Types::Region, regions.front().type)
                        + UString(" region has intersection with flash descriptor"));
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    if (firstRegionOffset > descriptorRegionSize)
        regions.insert(regions.begin(),
                       paddingRegion(image, descriptorRegionSize, firstRegionOffset - descriptorRegionSize));

    for (size_t i = 1; i < regions.size(); i++) {
        const UINT32 previousRegionEnd = regions[i - 1].offset + regions[i - 1].length;
        if (regions[i].offset < previousRegionEnd) {
            keepMessage(map, MessageLevels::Error, IntelImageMessages::RegionsOverlap,
                        itemSubtypeToUString(Types::Region, regions[i].type)
                            + UString(" region has intersection with ")
                            + itemSubtypeToUString(Types::Region, regions[i - 1].type)
                            + UString(" region"));
            return U_INVALID_FLASH_DESCRIPTOR;
        }
        if (regions[i].offset > previousRegionEnd) {
            const IntelRegion padding =
                paddingRegion(image, previousRegionEnd, regions[i].offset - previousRegionEnd);
            std::vector<IntelRegion>::iterator place = regions.begin();
            std::advance(place, i);
            regions.insert(place, padding);
        }
    }

    if (regions.empty())
        return U_SUCCESS;
    const UINT64 lastRegionEnd = (UINT64)regions.back().offset + regions.back().length;
    if (lastRegionEnd < (UINT64)image.size())
        regions.push_back(paddingRegion(image, (UINT32)lastRegionEnd, (UINT32)(image.size() - lastRegionEnd)));
    return U_SUCCESS;
}

// Reads the regions the descriptor places, in the order of their offsets, and adds the paddings between them
static USTATUS readRegionMap(ParserContext & context, const UByteArray & image, const IntelDescriptor & descriptor,
                             IntelRegionMap & map)
{
    addMeRegion(context, image, descriptor, map);
    USTATUS result = addBiosRegion(context, image, descriptor, map);
    if (result)
        return result;
    result = addOtherRegions(context, image, descriptor, map);
    if (result)
        return result;
    std::vector<IntelRegion> & regions = map.regions;
    std::sort(regions.begin(), regions.end());

    const UINT32 firstRegionOffset = regions.empty() ? (UINT32)image.size() : regions.front().offset;
    map.descriptorRegionSize = intelDescriptorRegionSize(descriptor, firstRegionOffset);

    // The 16 KB layout names regions 9 and 10 padding and ESE recovery boot. Lunar Lake and later keep the OSSE
    // in region 10 instead, which its contents tell
    map.resilientLayout = isResilientDescriptor(descriptor, map.descriptorRegionSize);
    for (size_t i = 0; i < regions.size(); i++) {
        if (map.resilientLayout && regions[i].type == Subtypes::DevExp2Region)
            regions[i].type = Subtypes::PaddingRegion;
        else if (map.resilientLayout && regions[i].type == Subtypes::IeRegion)
            regions[i].type = Subtypes::EseRegion;
    }
    return addPaddingRegions(image, map);
}

// Adds the item of a region or of a padding between regions, and parses its contents. The index of the region
// item added last is kept for the line about what of it is missing
static USTATUS addRegion(ParserContext & context, const UByteArray & image, const IntelRegion & region,
                         const UModelIndex & imageIndex, UModelIndex & regionIndex)
{
    USTATUS result = U_SUCCESS;
    switch (region.type) {
        case Subtypes::BiosRegion:
            return parseBiosRegion(context, region.data, region.offset, imageIndex, regionIndex);
        case Subtypes::MeRegion:
            return parseMeRegion(context, region.data, region.offset, imageIndex, regionIndex);
        case Subtypes::OsseRegion:
            return parseOsseRegion(context, region.data, region.offset, imageIndex, regionIndex);
        case Subtypes::ImdRegion:
            return parseImdRegion(context, region.data, region.offset, imageIndex, regionIndex);
        case Subtypes::GbeRegion:
            return parseGbeRegion(context, region.data, region.offset, imageIndex, regionIndex);
        case Subtypes::PdrRegion:
            return parsePdrRegion(context, region.data, region.offset, imageIndex, regionIndex);
        case Subtypes::DevExp1Region:
            return parseDevExp1Region(context, region.data, region.offset, imageIndex, regionIndex);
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
            result = parseGenericRegion(context, region.type, region.data, region.offset, imageIndex, regionIndex);
            // Vendors keep copies of volumes and other firmware in them, and finding none is no error
            if (!result)
                (void)parseRawArea(context, regionIndex);
            return result;
        case Subtypes::ZeroPadding:
        case Subtypes::OnePadding:
            regionIndex =
                addPadding(context.model, region.offset, image.mid(region.offset, region.length), imageIndex);
            return U_SUCCESS;
        case Subtypes::DataPadding:
            // Data outside of every region can hold volumes and firmware too, as a gap of an AMD image can
            parseGap(context, imageIndex, region.offset, region.length);
            return U_SUCCESS;
        default:
            context.msgWarning(IntelImageMessages::RegionTypeUnknown, UString("Region of unknown type found"),
                               imageIndex);
            return U_INVALID_FLASH_DESCRIPTOR;
    }
}

// The info of the descriptor in each slot of the 16 KB layout when they differ, as the region has only that of the
// first one. Each is read as if it were the only one of the image. The messages are about the descriptor in use,
// so what these would say is dropped
static std::vector<ItemInfo> infosOfOtherDescriptors(const UByteArray & image, const UINT32 localOffset)
{
    std::vector<ItemInfo> infos(FlashDescriptorSlots);
    std::vector<UByteArray> descriptors;
    bool isAnyOther = false;
    for (UINT32 slot = 0; slot < FlashDescriptorSlots; slot++) {
        descriptors.push_back(descriptorInSlot(image, slot));
        if (!descriptors[slot].isEmpty() && descriptors[slot] != descriptors[0])
            isAnyOther = true;
    }
    if (!isAnyOther)
        return infos;
    const UByteArray emptySlots(FLASH_DESCRIPTOR_RESILIENT_REGION_SIZE - FLASH_DESCRIPTOR_SIZE, '\xFF');
    const UByteArray rest = image.mid(FLASH_DESCRIPTOR_RESILIENT_REGION_SIZE);
    for (UINT32 slot = 0; slot < FlashDescriptorSlots; slot++) {
        if (descriptors[slot].isEmpty())
            continue;
        const UByteArray withOne = descriptors[slot] + emptySlots + rest;
        TreeModel scratchModel;
        ParserContext scratchParser(&scratchModel);
        IntelDescriptor descriptor;
        IntelRegionMap map;
        ItemInfo info;
        if (readIntelDescriptor(scratchParser, withOne, descriptor) == U_SUCCESS
            && readRegionMap(scratchParser, withOne, descriptor, map) == U_SUCCESS
            && addIntelDescriptorInfo(scratchParser, withOne, descriptor, map.regions, map.descriptorRegionSize,
                                      localOffset, UModelIndex(), info)
                == U_SUCCESS)
            infos[slot] = info;
    }
    return infos;
}

USTATUS parseIntelImage(ParserContext & context, const UByteArray & intelImage, const UINT32 localOffset,
                        const UModelIndex & parent, UModelIndex & index)
{
    IntelDescriptor descriptor;
    USTATUS result = readIntelDescriptor(context, intelImage, descriptor);
    if (result)
        return result;

    // The image item is added only once its region map is usable. Without it, the messages about the regions go
    // with the failure to the item index holds on entry, usually none
    IntelRegionMap map;
    result = readRegionMap(context, intelImage, descriptor, map);
    if (result) {
        addRegionMessages(context, map, index);
        return result;
    }
    const std::vector<IntelRegion> & regions = map.regions;

    ItemInfo imageInfo;
    addIntelDescriptorCounts(imageInfo, descriptor, map.me.data, localOffset);
    context.imageState.imageBase = context.model->base(parent) + localOffset;
    if (map.flashEnd > (UINT64)intelImage.size())
        context.imageState.cutFlashEnd = context.imageState.imageBase + map.flashEnd;
    index = context.model->addItem(localOffset, Types::Image, Subtypes::IntelImage, UString("Intel image"),
                                   UString(), imageInfo.lines(), UByteArray(), intelImage, UByteArray(), parent);
    addRegionMessages(context, map, index);
    // Only the Gigabyte layout can leave the BIOS region no bytes, when the ME region ends at the end of the image
    if (map.biosRegionEmpty)
        context.msgWarning(
            IntelImageMessages::GigabyteBiosRegionEmpty,
            UString("BIOS region is empty, as the Gigabyte-specific descriptor puts it after the ME region, "
                    "which ends at the end of the image"),
            index);

    ItemInfo descriptorInfo;
    result = addIntelDescriptorInfo(context, intelImage, descriptor, regions, map.descriptorRegionSize,
                                    localOffset, index, descriptorInfo);
    if (result)
        return result;
    const UByteArray body = intelImage.left(map.descriptorRegionSize);
    UModelIndex regionIndex =
        context.model->addItem(0, Types::Region, Subtypes::DescriptorRegion, UString("Descriptor region"),
                               UString(), descriptorInfo.lines(), UByteArray(), body, UByteArray(), index);
    if (map.resilientLayout)
        addResilientDescriptorParts(context, body, localOffset, infosOfOtherDescriptors(intelImage, localOffset),
                                    regionIndex);

    // The first failure is the image's result, and the other regions are parsed all the same
    USTATUS parseResult = U_SUCCESS;
    for (size_t i = 0; i < regions.size(); i++) {
        result = addRegion(context, intelImage, regions[i], index, regionIndex);
        if (regions[i].missing != 0) {
            ItemInfo missing;
            missing.size("Missing at the end", regions[i].missing);
            context.model->addInfoLine(regionIndex, missing.lines());
        }
        if (!parseResult && result)
            parseResult = result;
    }
    return parseResult;
}
