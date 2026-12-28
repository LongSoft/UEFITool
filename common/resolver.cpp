/* resolver.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "resolver.h"

#include "formats/amd/amd_image.h"
#include "formats/amd/amd_psp_directory.h"
#include "formats/ami/ami_nvar.h"
#include "types.h"

// The item at an address, or as far in front of it as a copy lies in front of its original
static bool resolveAddressInCopy(const TreeModel* model, const UModelIndex & from, const UINT64 address,
                                 const UINT32 copyDistance, ReferenceTarget & target)
{
    // The nearest mapping above counts, and decompressed data on the way has no address to map
    for (UModelIndex index = from; index.isValid(); index = index.parent()) {
        if (!model->inImage(index))
            return false;
        ADDRESS_MAPPING_RECORD mappingRecord = { };
        if (!model->record(index, mappingRecord))
            continue;
        if (address < mappingRecord.addressDiff || address >= 0x100000000ULL)
            return false;
        const UINT64 base = (UINT64)model->base(index) + (address - mappingRecord.addressDiff);
        if (base > UINT32_MAX)
            return false;
        UINT32 offset = 0;
        const UModelIndex item = model->findByBase((UINT32)base - copyDistance, index, &offset);
        if (!item.isValid() || item == index)
            return false;
        target.item = item;
        target.offset = offset;
        return true;
    }
    return false;
}

bool resolvePhysicalAddress(const TreeModel* model, const UModelIndex & from, const UINT64 address,
                            ReferenceTarget & target)
{
    return resolveAddressInCopy(model, from, address, 0, target);
}

// The offset in an AMD image of an address below 4 GB, or of an offset in the flash, which stays as it is. The
// last 16 MB below 4 GB are the end of the flash
static UINT32 amdImageOffset(const UINT32 address, const UINT32 imageSize)
{
    if (address < imageSize)
        return address;
    UINT32 flashSize = amdFlashSize(imageSize);
    if (flashSize <= AMD_FLASH_WINDOW_SIZE || address < AMD_FLASH_MAPPING_BASE)
        return (UINT32)amdPhysicalOffset(address, amdRomSize(flashSize));
    // The size of a flash is a power of two, and the bytes behind it are something else
    flashSize = flashSize < AMD_LARGE_ROM_SIZE_MAX ? AMD_ROM_SIZE_MAX : AMD_LARGE_ROM_SIZE_MAX;
    return flashSize - AMD_FLASH_WINDOW_SIZE + (address - AMD_FLASH_MAPPING_BASE);
}

bool resolveAmdPhysicalAddress(const TreeModel* model, const UModelIndex & from, const UINT64 address,
                               ReferenceTarget & target)
{
    for (UModelIndex index = from; index.isValid(); index = index.parent()) {
        if (!model->inImage(index))
            return false;
        if (model->type(index) != Types::Image || model->subtype(index) != Subtypes::AmdImage)
            continue;
        const UINT32 size = model->fullSize(index);
        const bool inWindow = (address >> 32) == (AMD_FLASH_WINDOW_BASE >> 32);
        UINT64 offset = 0;
        if (inWindow)
            offset = address - AMD_FLASH_WINDOW_BASE;
        else if (address > UINT32_MAX)
            return false;
        else
            offset = amdImageOffset((UINT32)address, size);
        if (offset >= size)
            return false;
        const UINT32 base = model->base(index) + (UINT32)offset;
        const UModelIndex item = model->findByBase(base, index);
        if (!item.isValid() || item == index)
            return false;
        target.item = item;
        target.offset = base - model->base(item);
        return true;
    }
    return false;
}

bool resolveBiosRegionAddress(const TreeModel* model, const UModelIndex & from, const UINT64 address,
                              ReferenceTarget & target)
{
    for (UModelIndex index = from; index.isValid(); index = index.parent()) {
        if (!model->inImage(index))
            return false;
        if (model->type(index) != Types::Region || model->subtype(index) != Subtypes::BiosRegion)
            continue;
        const UINT64 size = model->fullSize(index);
        if (address < 0x100000000ULL - size || address >= 0x100000000ULL)
            return false;
        const UINT32 base = (UINT32)(model->base(index) + size - (0x100000000ULL - address));
        const UModelIndex item = model->findByBase(base, index);
        if (!item.isValid() || item == index)
            return false;
        target.item = item;
        target.offset = base - model->base(item);
        return true;
    }
    return false;
}

// The address of a byte of an item, through the same mapping as above
static bool physicalAddress(const TreeModel* model, const UModelIndex & item, const UINT32 offset,
                            UINT64 & address)
{
    for (UModelIndex index = item; index.isValid(); index = index.parent()) {
        if (!model->inImage(index))
            return false;
        ADDRESS_MAPPING_RECORD mappingRecord = { };
        if (!model->record(index, mappingRecord))
            continue;
        address = mappingRecord.addressDiff + (model->base(item) - model->base(index)) + offset;
        return address < 0x100000000ULL;
    }
    return false;
}

// The segment of the last 64 KB below 4 GB, which the processor starts in
static const UINT64 TOP_SEGMENT_BASE = 0xFFFF0000ULL;
// Startup pages are 4 KB pages in the last megabyte below 4 GB, counted from its start
static const UINT64 STARTUP_PAGES_BASE = 0xFFF00000ULL;
static const UINT64 STARTUP_PAGE_SIZE = 0x1000;

// The processor starts in the last 64 KB below 4 GB in 16-bit mode, so a jump there wraps around at their end
static bool resolveRelativeJump(const TreeModel* model, const UModelIndex & source,
                                const REFERENCE_RECORD & reference, ReferenceTarget & target)
{
    UINT64 address = 0;
    if (!physicalAddress(model, source, reference.field, address))
        return false;
    const UINT64 distance = reference.width == 1 ? (UINT64)(INT64)(INT8)reference.value : reference.value;
    address = TOP_SEGMENT_BASE | ((address + reference.width + distance) & UINT16_MAX);
    return resolvePhysicalAddress(model, source, address, target);
}

UINT64 swappedAddress(const UINT64 address, const UINT32 blockSize)
{
    const UINT64 limit = 0x100000000ULL;
    if (address >= limit || address < limit - 2 * (UINT64)blockSize)
        return address;
    if (address >= limit - blockSize)
        return address - blockSize;
    return address + blockSize;
}

UINT64 valueForMoved(const REFERENCE_RECORD & reference, const UINT32 distance)
{
    const UINT64 place = swappedAddress(reference.value, reference.swapSize);
    return swappedAddress((UINT32)(place + distance), reference.swapSize);
}

// The offset counts from the start of the list that the source is an entry of
static bool resolveListOffset(const TreeModel* model, const UModelIndex & source, const UINT64 offset,
                              ReferenceTarget & target)
{
    const UModelIndex list = model->parent(source);
    const UModelIndex around = model->parent(list);
    if (!around.isValid() || !model->inImage(list) || offset > UINT32_MAX)
        return false;
    const UINT64 base = model->base(list) + offset;
    if (base > UINT32_MAX)
        return false;
    const UModelIndex item = model->findByBase((UINT32)base, around);
    if (!item.isValid() || item == around)
        return false;
    target.item = item;
    target.offset = (UINT32)base - model->base(item);
    return true;
}

// A component can have several volumes, one behind the other, and offsets that count from the first one. In packed
// data the items have offsets too, though no address
static bool resolveVolumeOffset(const TreeModel* model, const UModelIndex & source, const UINT64 offset,
                                ReferenceTarget & target)
{
    const UModelIndex volume = model->findParentOfType(source, Types::Volume);
    const UModelIndex around = model->parent(volume);
    if (!around.isValid() || offset > UINT32_MAX)
        return false;
    UModelIndex item = around;
    UINT64 place = model->offset(volume) + offset;
    for (int i = 0; i < model->rowCount(item); i++) {
        const UModelIndex child = model->index(i, 0, item);
        const UINT64 start = model->offset(child);
        if (place < start || place - start >= model->fullSize(child))
            continue;
        item = child;
        place -= start;
        if (model->holdsUnpackedData(child))
            break;
        i = -1; // On with the items in this one
    }
    if (item == around)
        return false;
    target.item = item;
    target.offset = (UINT32)place;
    return true;
}

// Only an image that begins with the flash descriptor is known to hold the flash from its start
static bool resolveFlashOffset(const TreeModel* model, const UModelIndex & source, const UINT64 offset,
                               ReferenceTarget & target)
{
    for (UModelIndex index = source; index.isValid(); index = index.parent()) {
        if (model->type(index) != Types::Image || model->subtype(index) != Subtypes::IntelImage)
            continue;
        if (!model->inImage(index) || offset >= model->fullSize(index))
            return false;
        const UINT32 base = model->base(index) + (UINT32)offset;
        const UModelIndex item = model->findByBase(base, index);
        if (!item.isValid() || item == index)
            return false;
        target.item = item;
        target.offset = base - model->base(item);
        return true;
    }
    return false;
}

bool resolveReference(const TreeModel* model, const UModelIndex & source, const REFERENCE_RECORD & reference,
                      ReferenceTarget & target)
{
    switch (reference.encoding) {
        case ReferenceEncodings::PhysicalAddress:
        case ReferenceEncodings::SwappedPhysicalAddress:
            return resolveAddressInCopy(model, source, swappedAddress(reference.value, reference.swapSize),
                                        reference.copyDistance, target);
        case ReferenceEncodings::AmdPhysicalAddress:
            return resolveAmdPhysicalAddress(model, source, reference.value, target);
        case ReferenceEncodings::BiosRegionAddress:
            return resolveBiosRegionAddress(model, source, reference.value, target);
        case ReferenceEncodings::RelativeJump: return resolveRelativeJump(model, source, reference, target);
        case ReferenceEncodings::ListOffset:   return resolveListOffset(model, source, reference.value, target);
        case ReferenceEncodings::FlashOffset:  return resolveFlashOffset(model, source, reference.value, target);
        case ReferenceEncodings::VolumeOffset: return resolveVolumeOffset(model, source, reference.value, target);
        case ReferenceEncodings::ListEndOffset:
            return reference.value <= UINT32_MAX
                && resolveListOffset(model, source, model->fullSize(model->parent(source)) + reference.value,
                                     target);
        case ReferenceEncodings::StartupPage:
            return reference.value > 0
                && reference.value <= UINT8_MAX
                && resolvePhysicalAddress(model, source, STARTUP_PAGES_BASE + reference.value * STARTUP_PAGE_SIZE,
                                          target);
        default: return false;
    }
}

static const char* referencePurposeName(const UINT8 purpose)
{
    switch (purpose) {
        case ReferencePurposes::ResetVector:       return "Reset vector: ";
        case ReferencePurposes::FitPointer:        return "FIT pointer: ";
        case ReferencePurposes::PeiCoreEntryPoint: return "PEI core entry point: ";
        case ReferencePurposes::BootVolume:        return "Boot volume: ";
        case ReferencePurposes::ApStartupCode:     return "AP startup code: ";
        case ReferencePurposes::MasterHeader:      return "Master header: ";
    }
    return "";
}

static ReferencedItem namedItem(const TreeModel* model, const UModelIndex & item, const UINT8 purpose)
{
    ReferencedItem referenced;
    referenced.item = item;
    referenced.text = UString(referencePurposeName(purpose)) + model->name(item);
    const UModelIndex file = model->findParentOfType(item, Types::File);
    if (file.isValid() && !model->text(file).isEmpty())
        referenced.text += UString(" in ") + model->text(file);
    return referenced;
}

// Every link names the distance to the next entry of its chain, which is always further down in the store
static UModelIndex lastNvarEntry(const TreeModel* model, const UModelIndex & link)
{
    NVAR_ENTRY_RECORD entryRecord;
    if (model->type(link) != Types::NvarEntry
        || model->subtype(link) != Subtypes::LinkNvarEntry
        || !model->record(link, entryRecord))
        return UModelIndex();
    const UModelIndex store = model->parent(link);
    UINT64 nextOffset = (UINT64)model->offset(link) + entryRecord.next;
    for (int i = link.row() + 1; i < model->rowCount(store); i++) {
        const UModelIndex entry = model->index(i, 0, store);
        if (model->offset(entry) != nextOffset || !model->record(entry, entryRecord))
            continue;
        if (entryRecord.next == NVRAM_NVAR_NO_NEXT_ENTRY)
            return entry;
        nextOffset += entryRecord.next;
    }
    return UModelIndex();
}

std::vector<ReferencedItem> referencedItems(const TreeModel* model, const UModelIndex & source)
{
    std::vector<ReferencedItem> items;
    if (!source.isValid())
        return items;
    const UModelIndex lastEntry = lastNvarEntry(model, source);
    if (lastEntry.isValid())
        items.push_back(namedItem(model, lastEntry, ReferencePurposes::Unnamed));
    const std::vector<ItemRecord> references = model->records(source, RecordKinds::Reference);
    for (size_t i = 0; i < references.size(); i++) {
        REFERENCE_RECORD referenceRecord;
        ReferenceTarget target;
        if (ByteReader(references[i].data).read(0, referenceRecord)
            && resolveReference(model, source, referenceRecord, target))
            items.push_back(namedItem(model, target.item, referenceRecord.purpose));
    }
    return items;
}
