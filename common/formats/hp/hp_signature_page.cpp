/* hp_signature_page.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's signature pages, called through the table of formats.
 */

#include "hp_signature_page.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../protectedranges.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../intel/intel_flash_descriptor.h"
#include "hp_boot_block.h"
#include "hp_rom_layout.h"

extern const UByteArray HP_BOOT_BLOCK_HEADER_FILE_GUID // EDDACC60-5B2E-4812-A15B-C334A0B83E33
    ("\x60\xCC\xDA\xED\x2E\x5B\x12\x48\xA1\x5B\xC3\x34\xA0\xB8\x3E\x33", 16);

// The second signature of the page that starts at the offset. Returns false if it has none
static bool readSecondSignature(const ByteReader & reader, const UINT64 offset, HP_SIGNATURE_PAGE_SECOND & second)
{
    return reader.read(offset + sizeof(HP_SIGNATURE_PAGE_HEADER), second)
        && hasHpMarker(second.Marker, HP_SIGNATURE_PAGE_SECOND_MARKER)
        && second.Zero == 0
        && hasHpMarker(second.End, HP_SIGNATURE_PAGE_END);
}

UINT32 hpSignaturePageSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    HP_SIGNATURE_PAGE_HEADER header;
    if (!reader.read(offset, header) || !hasHpMarker(header.Marker, HP_SIGNATURE_PAGE_MARKER) || header.Zero != 0)
        return 0;
    UINT32 size = sizeof(header);
    HP_SIGNATURE_PAGE_SECOND second;
    if (readSecondSignature(reader, offset, second))
        size += sizeof(second);
    if (!isFilledWith(reader, (UINT64)offset + size, HP_SIGNATURE_PAGE_SIZE - size, ERASED_BYTE))
        return 0;
    return HP_SIGNATURE_PAGE_SIZE;
}

USTATUS parseHpSignaturePage(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    HP_SIGNATURE_PAGE_SECOND second;
    const UINT32 signatureCount = readSecondSignature(ByteReader(data), 0, second) ? 2 : 1;
    ItemInfo info;
    info.number("Signatures", signatureCount);
    const UModelIndex index =
        context.model->addItem(localOffset, Types::HpSignaturePage, 0, UString("HP $FVMNSIG page"), UString(),
                               info.toString(), UByteArray(), data, UByteArray(), parent);
    if (context.model->inImage(index))
        context.verifyLater(ItemLists::HpSignaturePages, index);
    return U_SUCCESS;
}

struct FlashVolume {
    UModelIndex index;
    UByteArray hash;
};

static std::vector<FlashVolume> hashFlashVolumes(const ParserContext & context, const UModelIndex & root)
{
    const TreeModel* model = context.model;
    const std::vector<UModelIndex> indexes = hpFlashVolumes(model, root);
    std::vector<FlashVolume> volumes;
    for (size_t i = 0; i < indexes.size(); i++) {
        const UByteArray data = context.openedImage.mid(model->base(indexes[i]), model->fullSize(indexes[i]));
        const FlashVolume volume = { indexes[i], hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data) };
        volumes.push_back(volume);
    }
    return volumes;
}

// Looks for the volume that the first signature is the one of, as the page doesn't tell
static ItemInfo verifyFirstSignature(ParserContext & context, const UModelIndex & root, const UModelIndex & item,
                                     const UByteArray & hash, std::vector<FlashVolume> & volumes)
{
    const TreeModel* model = context.model;
    const char* label = "Signature 1";
    ItemInfo info;
    if (hash.isEmpty()) {
        info.notVerified(label, "the image doesn't hold the key");
        return info;
    }
    if (volumes.empty())
        volumes = hashFlashVolumes(context, root);
    for (size_t i = 0; i < volumes.size(); i++) {
        if (volumes[i].hash != hash)
            continue;
        const UINT32 offset = model->base(volumes[i].index);
        const UINT32 size = model->fullSize(volumes[i].index);
        info.result(label, true);
        info.text("Signed volume", usprintf("base %Xh, size %Xh (%u)", offset, size, size));
        addHpSignedRange(context, item, offset, size, true);
        return info;
    }
    info.text(label, UString("invalid, no volume has the signed hash"));
    context.addUnplacedHash(item, IntegrityMechanisms::HpSignature, TCG_HASH_ALGORITHM_ID_SHA256,
                            IntegrityResults::Invalid);
    context.msgError(HpMessages::SignaturePageHashUnknown,
                     UString("No volume has the hash that the HP $FVMNSIG page signs"), item);
    return info;
}

// The largest power of two that isn't larger than the image, as an image can have something behind the flash
static UINT32 flashSizeOf(const UByteArray & image)
{
    UINT32 size = 1;
    while (size <= (UINT32)image.size() / 2)
        size *= 2;
    return size;
}

typedef std::vector<HP_ROM_LAYOUT_ENTRY> LayoutEntries;

// The first entry of a type that has a size, or NULL
static const HP_ROM_LAYOUT_ENTRY* entryOfType(const LayoutEntries & entries, const UINT32 type)
{
    for (size_t i = 0; i < entries.size(); i++) {
        if (entries[i].Type == type && entries[i].Size != 0)
            return &entries[i];
    }
    return NULL;
}

// Looks for the ROM layout table that leads to the page. In an image whose flash lies elsewhere than its tables
// say, none does
static bool findLayout(const TreeModel* model, const UModelIndex & index, const UINT32 page,
                       const UINT32 flashSize, LayoutEntries & entries)
{
    if (model->type(index) == Types::HpRomLayout) {
        const UByteArray table = model->full(index);
        bool terminated = false;
        if (!readHpRomLayout(table, 0, (UINT32)table.size(), entries, terminated))
            return false;
        const HP_ROM_LAYOUT_ENTRY* const entry = entryOfType(entries, HP_ROM_LAYOUT_TYPE_SIGNATURE_PAGE);
        return entry != NULL && entry->Address % flashSize == page;
    }
    for (int i = 0; i < model->rowCount(index); i++) {
        if (findLayout(model, model->index(i, 0, index), page, flashSize, entries))
            return true;
    }
    return false;
}

// The first file with a GUID, in the image or unpacked, or none
static UModelIndex findFile(const TreeModel* model, const UModelIndex & index, const UByteArray & guid)
{
    if (model->type(index) == Types::File && model->header(index).left((int)guid.size()) == guid)
        return index;
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex found = findFile(model, model->index(i, 0, index), guid);
        if (found.isValid())
            return found;
    }
    return UModelIndex();
}

// What the second signature covers: the flash with these ranges, FFh everywhere else, and other bytes at the start
// of the boot block's backup
struct DeliveredFlash {
    HASHED_REGION_RECORD flash;
    ByteRanges ranges;
    UINT32 changedOffset;
    UByteArray changed; // Empty if the backup is as it was delivered
};

// The least a region has to hold for what is changed or left out in it
static UINT32 leastRegionSize(const UINT32 type, const bool isUsedBackup)
{
    if (type == HP_ROM_LAYOUT_TYPE_SIGNATURE_PAGE)
        return sizeof(HP_SIGNATURE_PAGE_HEADER)
            + offsetof(HP_SIGNATURE_PAGE_SECOND, Signature)
            + HP_SIGNATURE_SIZE;
    return isUsedBackup ? HP_BOOT_BLOCK_CHANGED_SIZE : 0;
}

// Returns why the bytes aren't known, or NULL
static const char* findDeliveredFlash(const ParserContext & context, const UModelIndex & root, const UINT32 page,
                                      DeliveredFlash & found)
{
    static const UINT32 types[] = { HP_ROM_LAYOUT_TYPE_MAIN_VOLUME,       HP_ROM_LAYOUT_TYPE_SIGNATURE_PAGE,
                                    HP_ROM_LAYOUT_TYPE_BOOT_BLOCK_BACKUP, HP_ROM_LAYOUT_TYPE_BOOT_BLOCK,
                                    HP_ROM_LAYOUT_TYPE_PSP_DATA,          HP_ROM_LAYOUT_TYPE_PD_FIRMWARE,
                                    HP_ROM_LAYOUT_TYPE_EC_FIRMWARE };
    const TreeModel* model = context.model;
    found.flash.size = flashSizeOf(context.openedImage);
    LayoutEntries entries;
    if (!findLayout(model, root, page, found.flash.size, entries))
        return "no ROM layout table leads to the page";
    // The EC firmware counts only in tables that have neither a second copy of it nor PD firmware
    const bool withoutFirmware = entryOfType(entries, HP_ROM_LAYOUT_TYPE_EC_FIRMWARE_2) != NULL
        || entryOfType(entries, HP_ROM_LAYOUT_TYPE_PD_FIRMWARE) != NULL;
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        const HP_ROM_LAYOUT_ENTRY* const entry = entryOfType(entries, types[i]);
        if (entry == NULL || (types[i] == HP_ROM_LAYOUT_TYPE_EC_FIRMWARE && withoutFirmware))
            continue;
        UINT64 start = entry->Address % found.flash.size;
        const UINT64 end = start + entry->Size;
        const UByteArray marker(HP_BOOT_BLOCK_MARKER2, (int)strlen(HP_BOOT_BLOCK_MARKER2));
        const bool isUsedBackup = types[i] == HP_ROM_LAYOUT_TYPE_BOOT_BLOCK_BACKUP
            && context.openedImage.mid((int)start, marker.size()) == marker;
        if (end > found.flash.size || entry->Size < leastRegionSize(types[i], isUsedBackup))
            return "the ROM layout table doesn't fit the image";
        if (types[i] == HP_ROM_LAYOUT_TYPE_SIGNATURE_PAGE) {
            const UINT64 signature =
                start + sizeof(HP_SIGNATURE_PAGE_HEADER) + offsetof(HP_SIGNATURE_PAGE_SECOND, Signature);
            found.ranges.push_back(std::make_pair(start, signature));
            start = signature + HP_SIGNATURE_SIZE;
        }
        if (isUsedBackup) {
            const UModelIndex file = findFile(model, root, HP_BOOT_BLOCK_HEADER_FILE_GUID);
            found.changedOffset = (UINT32)start;
            found.changed = model->body(model->index(0, 0, file)).left(HP_BOOT_BLOCK_CHANGED_SIZE);
            if (!file.isValid() || found.changed.size() != HP_BOOT_BLOCK_CHANGED_SIZE)
                return "the image doesn't hold the old header of the boot block's backup";
            start += HP_BOOT_BLOCK_CHANGED_SIZE;
        }
        if (start < end)
            found.ranges.push_back(std::make_pair(start, end));
    }
    // Of the descriptor, only this counts
    const UINT32 offset = offsetof(FLASH_DESCRIPTOR_HEADER, Signature);
    LE_UINT32 signature = 0;
    if (ByteReader(context.openedImage).read(offset, signature) && signature == FLASH_DESCRIPTOR_SIGNATURE)
        found.ranges.push_back(std::make_pair((UINT64)offset, (UINT64)offset + sizeof(signature)));
    return NULL;
}

static void verifySecondSignature(ParserContext & context, const UModelIndex & root, const UModelIndex & item,
                                  const UByteArray & hash, ItemInfo & info)
{
    const char* label = "Signature 2";
    const UINT32 page = context.model->base(item);
    DeliveredFlash delivered = { };
    const char* problem = findDeliveredFlash(context, root, page, delivered);
    if (problem == NULL && hash.isEmpty())
        problem = "the image doesn't hold the key";
    if (problem == NULL && !context.takeHashingBudget(delivered.flash.size))
        problem = "there is too much to hash";
    if (problem != NULL) {
        info.notVerified(label, problem);
        return;
    }
    UByteArray bytes = withErasedGaps(context.openedImage, delivered.flash, delivered.ranges);
    for (int i = 0; i < delivered.changed.size() && !bytes.isEmpty(); i++)
        bytes[(int)delivered.changedOffset + i] = delivered.changed.at(i);
    const bool valid = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, bytes) == hash;
    info.result(label, valid);
    addHpSignedRanges(context, item, TCG_HASH_ALGORITHM_ID_SHA256, integrityResultOf(valid), delivered.ranges);
    const UINT32 signature =
        page + sizeof(HP_SIGNATURE_PAGE_HEADER) + offsetof(HP_SIGNATURE_PAGE_SECOND, Signature);
    context.addSignatureBlock(item, signature, signature + HP_SIGNATURE_SIZE);
    std::sort(delivered.ranges.begin(), delivered.ranges.end());
    for (size_t i = 0; i < delivered.ranges.size(); i++) {
        const UINT32 start = (UINT32)delivered.ranges[i].first;
        const UINT32 size = (UINT32)(delivered.ranges[i].second - delivered.ranges[i].first);
        info.text("Signed range", usprintf("base %Xh, size %Xh (%u)", start, size, size));
    }
    if (!valid)
        context.msgError(HpMessages::SignaturePageSecondInvalid,
                         UString("Signature 2 of the HP $FVMNSIG page is invalid"), item);
}

static void verifyPage(ParserContext & context, const UModelIndex & root, const UModelIndex & item,
                       std::vector<FlashVolume> & volumes)
{
    const UByteArray bytes = context.model->body(item);
    const ByteReader reader(bytes);
    HP_SIGNATURE_PAGE_HEADER header;
    if (!reader.read(0, header))
        return;
    context.securityInfo += usprintf("HP $FVMNSIG page found at base %Xh\n", context.model->base(item));
    const std::string signature(reinterpret_cast<const char*>(header.Signature), sizeof(header.Signature));
    UString keyLine;
    const UByteArray hash = openHpSignature(context, signature, keyLine);
    context.securityInfo += keyLine;
    ItemInfo info = verifyFirstSignature(context, root, item, hash, volumes);
    context.securityInfo += UString("RSA signature 1:") + hexBytes(signature, true) + UString("\n");

    HP_SIGNATURE_PAGE_SECOND second;
    if (readSecondSignature(reader, 0, second)) {
        const std::string other(reinterpret_cast<const char*>(second.Signature), sizeof(second.Signature));
        UString otherKeyLine;
        verifySecondSignature(context, root, item, openHpSignature(context, other, otherKeyLine), info);
        context.securityInfo += UString("RSA signature 2:") + hexBytes(other, true) + UString("\n");
    }
    context.model->addInfoLine(item, info.toString());
    context.securityInfo += info.toString() + UString("\n");
}

// All volumes are hashed once for all pages
void verifyHpSignaturePages(ParserContext & context, const UModelIndex & root)
{
    const std::vector<UModelIndex> & pages = context.itemsToVerify[ItemLists::HpSignaturePages];
    std::vector<FlashVolume> volumes;
    for (size_t i = 0; i < pages.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyPage(context, root, pages[i], volumes);
    context.leaveUnverified(pages, MAX_VERIFIED_ITEMS, "Signature", "HP $FVMNSIG pages",
                            IntegrityMechanisms::HpSignature, TCG_HASH_ALGORITHM_ID_SHA256);
}
