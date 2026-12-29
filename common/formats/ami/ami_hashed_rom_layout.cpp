/* ami_hashed_rom_layout.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The areas of an image with the hash of each, which newer Aptio firmware signs.
 */

#include "ami_hashed_rom_layout.h"

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "ami_capsule_header.h"
#include "ami_rom_layout.h"

struct HashedRomLayout {
    AMI_HASHED_ROM_LAYOUT_HEADER header;
    std::vector<AMI_ROM_AREA> areas;
    UINT16 algorithm; // The TCG ID
};

static UINT16 algorithmOf(const AMI_HASHED_ROM_LAYOUT_HEADER & header)
{
    if (header.HashAlgorithm == AMI_HASHED_ROM_LAYOUT_SHA256 && header.HashSize == SHA256_HASH_SIZE)
        return TCG_HASH_ALGORITHM_ID_SHA256;
    if (header.HashAlgorithm == AMI_HASHED_ROM_LAYOUT_SHA384 && header.HashSize == SHA384_HASH_SIZE)
        return TCG_HASH_ALGORITHM_ID_SHA384;
    return TCG_HASH_ALGORITHM_ID_NULL;
}

static bool readLayout(const UByteArray & data, HashedRomLayout & layout)
{
    const ByteReader reader(data);
    AMI_HASHED_ROM_LAYOUT_HEADER & header = layout.header;
    if (!reader.read(0, header)
        || header.Signature != AMI_HASHED_ROM_LAYOUT_SIGNATURE
        || header.Version != AMI_HASHED_ROM_LAYOUT_VERSION)
        return false;
    layout.algorithm = algorithmOf(header);
    const UINT64 hashOffset = sizeof(header) + (UINT64)header.EntryCount * sizeof(AMI_ROM_AREA);
    const UINT64 totalSize = hashOffset + (UINT64)header.EntryCount * header.HashSize;
    const bool isKnown = header.HeaderSize == sizeof(header)
        && header.EntrySize == sizeof(AMI_ROM_AREA)
        && layout.algorithm != TCG_HASH_ALGORITHM_ID_NULL;
    if (!isKnown || header.HashOffset != hashOffset || header.TotalSize != totalSize)
        return false;
    return reader.fits(0, totalSize) && reader.readArray(sizeof(header), header.EntryCount, layout.areas);
}

UINT32 amiHashedRomLayoutSize(const UByteArray & data)
{
    HashedRomLayout layout;
    return readLayout(data, layout) ? (UINT32)layout.header.TotalSize : 0;
}

static UByteArray storedHash(const UByteArray & data, const HashedRomLayout & layout, const size_t i)
{
    const UINT32 size = layout.header.HashSize;
    return data.mid((int)(layout.header.HashOffset + (UINT32)i * size), (int)size);
}

// Layouts end with areas of the size 0 that have no hash
static UString areaName(const AMI_ROM_AREA & area)
{
    if (area.Size == 0)
        return UString("Empty area");
    return UString("Hashed area");
}

// All areas have one name, so the text tells them apart
static UString areaText(const AMI_ROM_AREA & area)
{
    return area.Size == 0 ? UString() : usprintf("Offset %Xh", area.Offset);
}

USTATUS parseAmiHashedRomLayout(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    HashedRomLayout layout;
    if (!readLayout(data, layout))
        return U_INVALID_STORE;

    const AMI_HASHED_ROM_LAYOUT_HEADER & header = layout.header;
    ItemInfo info;
    info.number("Version", header.Version);
    info.text("Build time",
              dateText(header.Year, header.Month, header.Day)
                  + usprintf(" %02u:%02u:%02u", header.Hour, header.Minute, header.Second));
    info.number("Entry count", header.EntryCount);
    info.text("Hash algorithm", hashTypeToUString(layout.algorithm));
    const UINT32 offset = model->headerSize(index);
    const UINT32 headerSize = sizeof(header);
    const UINT32 entrySize = sizeof(AMI_ROM_AREA);
    const UINT32 entriesSize = (UINT32)layout.areas.size() * entrySize;
    const UINT32 totalSize = header.TotalSize;
    // The hashes of all areas follow the last area, so they are the tail of the layout
    const UModelIndex layoutIndex =
        model->addItem(offset, Types::AmiHashedRomLayout, 0, UString("AMI hashed ROM layout"), UString(),
                       info.lines(), data.left((int)headerSize), data.mid((int)headerSize, (int)entriesSize),
                       data.mid((int)header.HashOffset, (int)(totalSize - header.HashOffset)), index);
    const bool hasRoom = context.hasRoomForItems(layout.areas.size(), layoutIndex);
    for (size_t i = 0; i < layout.areas.size() && hasRoom; i++) {
        const AMI_ROM_AREA & area = layout.areas[i];
        const UINT32 areaOffset = headerSize + (UINT32)i * entrySize;
        ItemInfo areaInfo;
        addAmiRomAreaFields(area, areaInfo);
        model->addItem(areaOffset, Types::AmiHashedRomLayoutEntry, amiRomAreaSubtype(area.Type), areaName(area),
                       areaText(area), areaInfo.lines(), data.mid((int)areaOffset, (int)entrySize), UByteArray(),
                       UByteArray(), layoutIndex);
    }
    if ((UINT32)data.size() > totalSize)
        addPadding(model, offset + totalSize, data.mid((int)totalSize), index);
    if (hasRoom && model->inImage(layoutIndex))
        context.verifyLater(ItemLists::AmiHashedRomLayouts, layoutIndex);
    return U_SUCCESS;
}

// The image whose areas the layout lists
struct LayoutImage {
    UByteArray data;
    UINT32 base;    // In the opened image
    bool isCertain; // Not only the start of a larger file
};

static LayoutImage imageOf(const TreeModel* model, const UModelIndex & layout)
{
    LayoutImage image = { UByteArray(), 0, false };
    const UByteArray headerData = model->header(layout.parent());
    APTIO_CAPSULE_HEADER header;
    if (!ByteReader(headerData).read(0, header))
        return image;
    UModelIndex item;
    image.data = aptioHeaderImage(model, layout, header, item);
    if (item.isValid()) {
        image.base = model->base(item);
        image.isCertain = (UINT32)image.data.size() == model->fullSize(item);
    }
    return image;
}

// The firmware compares only some of the signed areas with their hashes: those that are measured, and those that
// it makes known to one of its phases. It leaves out vital ones of the early PEI phase that aren't measured. Some
// firmware leaves out more
static bool isCheckedArea(const UINT32 attributes)
{
    const UINT32 phases = AMI_ROM_AREA_EARLY_PEI
        | AMI_ROM_AREA_PEI_MEMORY
        | AMI_ROM_AREA_DXE_IPL
        | AMI_ROM_AREA_BDS
        | AMI_ROM_AREA_PEI_COPIED
        | AMI_ROM_AREA_EARLY_DXE;
    const UINT32 vitalEarly = AMI_ROM_AREA_EARLY_PEI | AMI_ROM_AREA_VITAL;
    if ((attributes & AMI_ROM_AREA_MEASURED) != 0)
        return true;
    return (attributes & phases) != 0 && (attributes & vitalEarly) != vitalEarly;
}

static void reportChangedArea(ParserContext & context, const UModelIndex & item, const UINT32 base,
                              const UINT32 attributes)
{
    const UString text = usprintf("Area at %Xh doesn't match its hash in the AMI hashed ROM layout", base);
    if (isCheckedArea(attributes))
        context.msgWarning(AmiMessages::HashedAreaChanged, text, item);
    else
        context.msgInfo(AmiMessages::UncheckedAreaChanged, text + UString(", but the firmware doesn't check it"),
                        item);
}

// Areas without the mark of signed ones hold what changes after the build: variables, and the copy of the layout.
// Their hash fits only in an image that was never used
static ItemInfo verifyArea(ParserContext & context, const UModelIndex & layout, const UModelIndex & item,
                           const AMI_ROM_AREA & area, const UINT16 algorithm, const UByteArray & stored,
                           const LayoutImage & image)
{
    const char* const label = "Hash";
    ItemInfo info;
    if (area.Size == 0) {
        info.text(label, UString("not set"));
        return info;
    }
    if (!ByteReader(image.data).fits(area.Offset, area.Size)) {
        info.notVerified(label, "the image doesn't hold the area");
        return info;
    }
    if (!context.takeHashingBudget(area.Size)) {
        context.imageState.romLayoutsNotHashed.push_back(layout.parent());
        info.notVerified(label, "there is too much to hash");
        return info;
    }
    const bool valid = hashOf(algorithm, image.data.mid((int)area.Offset, (int)area.Size)) == stored;
    if (!valid && !image.isCertain) {
        info.notVerified(label, "the image it belongs to isn't certain");
        return info;
    }
    if (!valid && (area.Attributes & AMI_ROM_AREA_SIGNED) == 0) {
        info.notVerified(label, "the area may change after the build");
        return info;
    }
    const UINT32 base = image.base + area.Offset;
    info.result(label, valid);
    if (!valid)
        reportChangedArea(context, item, base, area.Attributes);
    context.integrityGroups++;
    context.addIntegrity(layout, IntegrityMechanisms::AmiHashedRomLayout, algorithm, integrityResultOf(valid),
                         context.integrityGroups, base, area.Size);
    return info;
}

static void verifyLayout(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->full(index);
    HashedRomLayout layout;
    if (!readLayout(data, layout))
        return;
    const LayoutImage image = imageOf(model, index);
    context.securityInfo += usprintf("AMI hashed ROM layout found at base %Xh\n", model->base(index));
    for (size_t i = 0; i < layout.areas.size(); i++) {
        const AMI_ROM_AREA & area = layout.areas[i];
        const UModelIndex item = model->index((int)i, 0, index);
        const UByteArray stored = storedHash(data, layout, i);
        const ItemInfo result = verifyArea(context, index, item, area, layout.algorithm, stored, image);
        model->addInfoLine(item, result.toString());
        if (area.Size == 0)
            continue;
        ItemInfo info;
        info.hex("Area offset", area.Offset);
        info.size("Area size", area.Size);
        info.add(result);
        context.securityInfo += info.toString()
            + hashTypeToUString(layout.algorithm)
            + UString(" hash:")
            + hexBytes(byteString(stored), true)
            + UString("\n");
    }
    context.securityInfo += UString("\n");
}

void verifyAmiHashedRomLayouts(ParserContext & context)
{
    const std::vector<UModelIndex> & layouts = context.itemsToVerify[ItemLists::AmiHashedRomLayouts];
    for (size_t i = 0; i < layouts.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyLayout(context, layouts[i]);
    context.leaveUnverified(layouts, MAX_VERIFIED_ITEMS, "Hashes", "AMI hashed ROM layouts",
                            IntegrityMechanisms::AmiHashedRomLayout, TCG_HASH_ALGORITHM_ID_SHA256);
}

// The ranges of the image that a valid hash or signature of the item covers, by their start and end
static std::vector<std::pair<UINT64, UINT64>> validRanges(const TreeModel* model, const UModelIndex & index)
{
    std::vector<std::pair<UINT64, UINT64>> ranges;
    const std::vector<ItemRecord> records = model->records(index, RecordKinds::Integrity);
    for (size_t i = 0; i < records.size(); i++) {
        INTEGRITY_RECORD integrityRecord;
        if (!ByteReader(records[i].data).read(0, integrityRecord)
            || integrityRecord.result != IntegrityResults::Valid)
            continue;
        const UINT64 start = integrityRecord.offset;
        ranges.push_back(std::make_pair(start, start + integrityRecord.size));
    }
    return ranges;
}

UINT8 onlyHashedRomLayoutDiffers(const ParserContext & context, const UINT32 start, const UINT32 size)
{
    const TreeModel* model = context.model;
    const UINT64 end = (UINT64)start + size;
    const std::map<UINT8, std::vector<UModelIndex>>::const_iterator found =
        context.itemsToVerify.find(ItemLists::AmiHashedRomLayouts);
    if (found == context.itemsToVerify.end())
        return IntegrityResults::Invalid;
    const std::vector<UModelIndex> & layouts = found->second;
    const std::vector<UModelIndex> & notHashed = context.imageState.romLayoutsNotHashed;
    bool isNotHashed = false;
    for (size_t i = 0; i < layouts.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const UModelIndex copy = layouts[i].parent();
        const UINT64 copyStart = model->base(copy);
        const UINT64 copyEnd = copyStart + model->fullSize(copy);
        if (copyStart < start || copyEnd > end)
            continue;
        isNotHashed = isNotHashed || std::find(notHashed.begin(), notHashed.end(), copy) != notHashed.end();
        if (validRanges(model, copy).empty())
            continue;
        std::vector<std::pair<UINT64, UINT64>> ranges = validRanges(model, layouts[i]);
        ranges.push_back(std::make_pair(copyStart, copyEnd));
        std::sort(ranges.begin(), ranges.end());
        UINT64 proven = start;
        for (size_t j = 0; j < ranges.size() && ranges[j].first <= proven; j++)
            proven = std::max(proven, ranges[j].second);
        if (proven >= end)
            return IntegrityResults::Valid;
    }
    return isNotHashed ? IntegrityResults::NotVerified : IntegrityResults::Invalid;
}
