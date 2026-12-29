/* intel_pfr_update.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the pages that an update capsule of Intel's platform firmware resilience (PFR) writes to the flash.
 */

#include "intel_pfr_update.h"

#include <bitset>
#include <cstring>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_build_path.h"
#include "intel_pfr.h"

static const UINT32 PAGES_PER_BYTE = 8;

static UINT32 countPages(const UByteArray & map)
{
    UINT32 count = 0;
    for (int i = 0; i < (int)map.size(); i++)
        count += (UINT32)std::bitset<PAGES_PER_BYTE>((UINT8)map.at(i)).count();
    return count;
}

UINT32 pfrUpdatePagesSize(RawAreaSearch & search, const UINT32 offset)
{
    PFR_UPDATE_HEADER header;
    if (!search.reader.read(offset, header) || header.Signature != PFR_UPDATE_SIGNATURE)
        return 0;
    if (header.PageSize != PFR_UPDATE_PAGE_SIZE || header.PatternSize != 1 || header.Pattern != ERASED_BYTE)
        return 0;
    if (header.PageCount == 0 || header.PageCount > MAX_PFR_UPDATE_PAGES || header.PageCount % PAGES_PER_BYTE != 0)
        return 0;
    const UByteArray reserved(reinterpret_cast<const char*>(header.Reserved), sizeof(header.Reserved));
    const UINT32 mapSize = header.PageCount / PAGES_PER_BYTE;
    const UINT32 frontSize = (UINT32)sizeof(header) + 2 * mapSize;
    if (!isUniformByte(reserved, 0) || !search.reader.fits(offset, (UINT64)frontSize + header.DataSize))
        return 0;

    // Only a page that is changed can be stored
    const UByteArray changed = search.data.mid(offset + sizeof(header), mapSize);
    const UByteArray stored = search.data.mid(offset + sizeof(header) + mapSize, mapSize);
    for (UINT32 i = 0; i < mapSize; i++) {
        if ((stored.at(i) & ~changed.at(i)) != 0)
            return 0;
    }
    if (countPages(stored) * PFR_UPDATE_PAGE_SIZE != header.DataSize)
        return 0;
    return frontSize + header.DataSize;
}

static bool mapHasPage(const UByteArray & map, const UINT32 page)
{
    const UINT32 highestBit = 0x80;
    return ((UINT8)map.at(page / PAGES_PER_BYTE) & (highestBit >> page % PAGES_PER_BYTE)) != 0;
}

bool pfrUpdateHasRange(const UByteArray & pagesHeader, const UINT32 start, const UINT32 end)
{
    PFR_UPDATE_HEADER header;
    if (start >= end || !ByteReader(pagesHeader).read(0, header))
        return false;
    const UByteArray changed = pagesHeader.mid(sizeof(header), header.PageCount / PAGES_PER_BYTE);
    const UINT32 pageCount = (UINT32)changed.size() * PAGES_PER_BYTE;
    const UINT32 lastPage = (end - 1) / PFR_UPDATE_PAGE_SIZE;
    if (lastPage >= pageCount)
        return false;
    // A manifest can have many ranges, so eight changed pages are passed at once
    const UINT8 allPages = 0xFF;
    UINT32 page = start / PFR_UPDATE_PAGE_SIZE;
    while (page <= lastPage) {
        const bool passesByte = page % PAGES_PER_BYTE == 0 && (UINT8)changed.at(page / PAGES_PER_BYTE) == allPages;
        if (!passesByte && !mapHasPage(changed, page))
            return false;
        page += passesByte ? PAGES_PER_BYTE : 1;
    }
    return true;
}

// The flash that an update writes. The pages it leaves alone are blank here, as it doesn't say what they hold
struct UpdatedFlash {
    UByteArray data;
    std::vector<UINT32>
        missingBefore; // The number of pages left alone in front of each page, and of all at the end

    UINT32 missingBytesBefore(const UINT32 offset) const
    {
        const UINT32 page = offset / PFR_UPDATE_PAGE_SIZE;
        UINT32 bytes = missingBefore[page] * PFR_UPDATE_PAGE_SIZE;
        if (page + 1 < missingBefore.size() && missingBefore[page + 1] != missingBefore[page])
            bytes += offset % PFR_UPDATE_PAGE_SIZE;
        return bytes;
    }
};

static UpdatedFlash updatedFlash(const UByteArray & changed, const UByteArray & stored, const UByteArray & pages)
{
    const UINT32 pageCount = (UINT32)changed.size() * PAGES_PER_BYTE;
    UpdatedFlash flash;
    flash.data = UByteArray((int)(pageCount * PFR_UPDATE_PAGE_SIZE), (char)ERASED_BYTE);
    flash.missingBefore.push_back(0);
    UINT32 offset = 0;
    for (UINT32 i = 0; i < pageCount; i++) {
        if (mapHasPage(stored, i)) {
            memcpy(flash.data.data() + i * PFR_UPDATE_PAGE_SIZE, pages.constData() + offset, PFR_UPDATE_PAGE_SIZE);
            offset += PFR_UPDATE_PAGE_SIZE;
        }
        const UINT32 missing = mapHasPage(changed, i) ? 0 : 1;
        flash.missingBefore.push_back(flash.missingBefore.back() + missing);
    }
    return flash;
}

// How much of an item the update leaves out
enum MissingPart { NothingMissing, PartMissing, AllMissing };

// The part of an item in the flash image below the pages that is missing. An item in data that is packed once more
// counts as the one with the packed data
static MissingPart missingPart(const TreeModel* model, const UpdatedFlash & flash, const UModelIndex & pages,
                               const UModelIndex & item, UINT32 & missingSize)
{
    UModelIndex counted = item;
    UINT32 offset = 0;
    for (UModelIndex current = item; current.isValid() && current != pages; current = current.parent()) {
        if (current != item && model->holdsUnpackedData(current)) {
            counted = current;
            offset = 0;
        }
        offset += model->offset(current);
    }
    offset -= model->headerSize(pages);
    const UINT32 size = model->fullSize(counted);
    missingSize = flash.missingBytesBefore(offset + size) - flash.missingBytesBefore(offset);
    if (missingSize == 0)
        return NothingMissing;
    return missingSize == size ? AllMissing : PartMissing;
}

// Images and regions go on around what is missing in them. In any other item, what follows the missing part can't
// be told from damaged data
static bool isLayoutItem(const UINT8 type)
{
    return type == Types::Image || type == Types::Region;
}

static void markMissingParts(TreeModel* model, const UpdatedFlash & flash, const UModelIndex & pages,
                             const UModelIndex & parent)
{
    for (int i = 0; i < model->rowCount(parent); i++) {
        const UModelIndex item = model->index(i, 0, parent);
        UINT32 missingSize = 0;
        const MissingPart part = missingPart(model, flash, pages, item, missingSize);
        if (part == NothingMissing)
            continue;
        ItemInfo info;
        info.size("Not in the update", missingSize);
        if (!isLayoutItem(model->type(item)) || part == AllMissing)
            model->setInfo(item, withoutWrongResults(model->info(item)));
        model->addInfoLine(item, info.lines());
        if (part == AllMissing && model->text(item).isEmpty())
            model->setText(item, UString("Not in the update"));
        if (!model->holdsUnpackedData(item))
            markMissingParts(model, flash, pages, item);
    }
}

// The update holds a second flash image next to the one it lies in, so a context of its own keeps the addresses,
// keys and signed ranges of the two apart
static void parseUpdatedFlash(ParserContext & context, const UpdatedFlash & flash, const UModelIndex & pages)
{
    TreeModel* model = context.model;
    context.setUnpackedData(pages, flash.data, COMPRESSION_ALGORITHM_CHUNKS);
    ParserContext flashContext(model);
    flashContext.reset(flash.data);
    flashContext.hashingBudget = context.hashingBudget;
    flashContext.unpackedBlocks = context.unpackedBlocks;
    flashContext.unpackingBudget = context.unpackingBudget;
    flashContext.rowBudget = context.rowBudget;
    UModelIndex image;
    (void)parseImage(flashContext, flash.data, model->headerSize(pages), pages, image);
    nameBuiltModules(flashContext);
    context.hashingBudget = flashContext.hashingBudget;
    context.unpackedBlocks = flashContext.unpackedBlocks;
    context.unpackingBudget = flashContext.unpackingBudget;
    context.unpackingStopped = flashContext.unpackingStopped;
    context.rowBudget = flashContext.rowBudget;

    const std::vector<Message> messages = flashContext.getMessages();
    for (size_t i = 0; i < messages.size(); i++) {
        const UModelIndex & item = messages[i].index;
        UINT32 missingSize = 0;
        MissingPart part = NothingMissing;
        if (item.isValid())
            part = missingPart(model, flash, pages, item, missingSize);
        if (part == NothingMissing || (part == PartMissing && isLayoutItem(model->type(item))))
            context.addMessage(messages[i]);
    }
    markMissingParts(model, flash, pages, pages);
}

USTATUS parsePfrUpdatePages(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    PFR_UPDATE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    const UINT32 mapSize = header.PageCount / PAGES_PER_BYTE;
    const UINT32 frontSize = (UINT32)sizeof(header) + 2 * mapSize;
    const UINT32 flashSize = header.PageCount * PFR_UPDATE_PAGE_SIZE;
    const UByteArray changed = data.mid(sizeof(header), mapSize);
    const UByteArray stored = data.mid(sizeof(header) + mapSize, mapSize);
    const UINT32 changedCount = countPages(changed);
    const UINT32 storedCount = countPages(stored);

    // Get info
    ItemInfo info;
    info.number("Version", header.Version);
    info.size("Page size", header.PageSize);
    info.size("Flash size", flashSize);
    info.number("Pages written", storedCount);
    info.number("Pages erased", changedCount - storedCount);
    info.number("Pages left alone", header.PageCount - changedCount);

    // Add tree item
    const UByteArray pages = data.mid(frontSize);
    const UModelIndex index = context.model->addItem(
        localOffset, Types::PfrBlockEntry, Subtypes::UpdatePagesPfrBlockEntry, UString("Update pages"), UString(),
        info.toString(), data.left(frontSize), pages, UByteArray(), parent);
    const bool isChipsetFlash = context.model->type(parent) == Types::PfrBlock
        && context.model->subtype(parent) == Subtypes::UpdateCapsulePfrBlock;
    if (!isChipsetFlash || context.nestedTooDeep(index))
        return U_SUCCESS;
    // A few pages of a large flash would take the time and memory of all of it
    if (flashSize > (UINT64)context.openedImage.size() * MAX_HASHED_IMAGE_SIZES) {
        ItemInfo line;
        line.text("Flash image",
                  usprintf("not put together, it is more than %u times as large as the opened image",
                           (UINT32)MAX_HASHED_IMAGE_SIZES));
        context.model->addInfo(index, line.below());
        return U_SUCCESS;
    }
    if (context.mayUnpack(index, flashSize))
        parseUpdatedFlash(context, updatedFlash(changed, stored, pages), index);
    return U_SUCCESS;
}

// The manifests in front each start at a page, and the pages follow the last one at once
bool pfrUpdateHasPages(ParserContext & context, const UByteArray & content)
{
    RawAreaSearch search(context, content);
    UINT64 offset = 0;
    while (offset < (UINT64)content.size()) {
        const UINT32 blockSize = pfrBlockSize(search, (UINT32)offset);
        if (blockSize == 0)
            return pfrUpdatePagesSize(search, (UINT32)offset) != 0;
        offset += blockSize;
        if (offset < (UINT64)content.size() && pfrUpdatePagesSize(search, (UINT32)offset) != 0)
            return true;
        offset = (offset + PFR_BLOCK_ALIGNMENT - 1) / PFR_BLOCK_ALIGNMENT * PFR_BLOCK_ALIGNMENT;
    }
    return false;
}
