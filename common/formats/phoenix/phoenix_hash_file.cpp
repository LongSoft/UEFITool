/* phoenix_hash_file.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Phoenix's file with the hashes of protected ranges, and the check of those hashes.
 */

#include "phoenix_hash_file.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <utility>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../protectedranges.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "phoenix_flash_map.h"

// Real images hold up to four flash maps, so no more of them than this are read: a crafted image could hold
// millions, each of up to 65535 entries
#define MAX_FLASH_MAPS 16

extern const UByteArray PHOENIX_HASH_FILE_GUID // 389CC6F2-1EA8-467B-AB8A-78E769AE2A15
    ("\xF2\xC6\x9C\x38\xA8\x1E\x7B\x46\xAB\x8A\x78\xE7\x69\xAE\x2A\x15", 16);

// Files can have more room than their table needs, filled with zeros. Behind a table whose file has a short size,
// zeros are such room when only free space follows them
static UINT32 unusedRoom(const ByteReader & reader, const UINT64 tableEnd)
{
    UINT64 end = tableEnd;
    UINT8 byte = 0;
    while (reader.read(end, byte) && byte == 0)
        end += 1;
    const UINT64 rest = reader.size() - end;
    if (rest == 0 || !isFilledWith(reader, end, (UINT32)rest, ERASED_BYTE))
        return 0;
    return (UINT32)(end - tableEnd);
}

// A right size is never taken for a short one: no number of entries makes the tables of the two layouts differ by
// the header of a file
UINT32 phoenixHashFileShortBy(const UByteArray & volumeBody, const UINT32 fileOffset, const UINT32 fileSize)
{
    const ByteReader reader(volumeBody);
    const UINT32 fileHeaderSize = sizeof(EFI_FFS_FILE_HEADER);
    PHOENIX_HASH_FILE_HEADER header;
    if (volumeBody.mid(fileOffset, sizeof(EFI_GUID)) != PHOENIX_HASH_FILE_GUID
        || !reader.read((UINT64)fileOffset + fileHeaderSize, header)
        || header.Signature != PHOENIX_HASH_FILE_SIGNATURE
        || header.EntryCount == 0)
        return 0;
    const UINT64 count = header.EntryCount;
    if (fileSize != sizeof(header) + count * sizeof(PHOENIX_HASH_FILE_ENTRY_SHA256)
        && fileSize != sizeof(header) + count * sizeof(PHOENIX_HASH_FILE_ENTRY_SHA384))
        return 0;
    const UINT64 wholeSize = (UINT64)fileSize + fileHeaderSize;
    if (!reader.fits(fileOffset, wholeSize))
        return 0;
    return fileHeaderSize + unusedRoom(reader, fileOffset + wholeSize);
}

struct HashEntry {
    UByteArray hash;
    UINT32 hashOffset; // In the table
    UINT32 offset;
    UINT32 size;
};

// Reads the entries as ones of the given structure. Only with the right one are some of them used, and do the
// ranges of all those lie in an image of the given size
template <typename Entry>
static bool readEntries(const ByteReader & reader, const UINT32 count, const UINT64 imageSize,
                        std::vector<HashEntry> & found)
{
    std::vector<Entry> entries;
    if (!reader.readArray(sizeof(PHOENIX_HASH_FILE_HEADER), count, entries))
        return false;
    bool hasUsed = false;
    for (size_t i = 0; i < entries.size(); i++) {
        HashEntry entry;
        entry.hashOffset = (UINT32)(sizeof(PHOENIX_HASH_FILE_HEADER) + i * sizeof(Entry) + offsetof(Entry, Hash));
        entry.hash = UByteArray(reinterpret_cast<const char*>(entries[i].Hash), sizeof(entries[i].Hash));
        entry.offset = entries[i].Offset;
        entry.size = entries[i].Size;
        found.push_back(entry);
        if (!isUsedRange(entry.offset, entry.size))
            continue;
        if ((UINT64)entry.offset + entry.size > imageSize)
            return false;
        hasUsed = true;
    }
    return hasUsed;
}

static void keepEntries(ParserContext & context, const UModelIndex & file, const std::vector<HashEntry> & entries,
                        const UINT16 algorithm)
{
    const char* algorithmName = algorithm == TCG_HASH_ALGORITHM_ID_SHA256 ? "SHA-256" : "SHA-384";
    ItemInfo algorithmInfo;
    algorithmInfo.text("Hash algorithm", UString(algorithmName));
    ItemInfo info;
    for (size_t i = 0; i < entries.size(); i++) {
        const HashEntry & entry = entries[i];
        info.text("Relative offset", usprintf("%08Xh Size: %Xh", entry.offset, entry.size));
        info.text("Hash", hexBytes(std::string(entry.hash.constData(), entry.hash.size())));
        if (!isUsedRange(entry.offset, entry.size))
            continue;
        PROTECTED_RANGE range = { };
        range.Offset = entry.offset;
        range.Size = entry.size;
        range.AlgorithmId = algorithm;
        range.Hash = entry.hash;
        range.Type = PROTECTED_RANGE_VENDOR_HASH_PHOENIX;
        range.Source = file;
        range.HashOffset = context.model->headerSize(file) + entry.hashOffset;
        context.protectedRanges.push_back(range);
    }
    context.securityInfo += usprintf("Phoenix hash file found at base %08Xh\n", context.model->base(file));
    context.securityInfo += algorithmInfo.toString();
    context.securityInfo += UString("Protected ranges:\n") + info.toString();
}

USTATUS parsePhoenixHashFile(ParserContext & context, const UModelIndex & file)
{
    if (!file.isValid())
        return U_INVALID_PARAMETER;
    context.model->setText(file, UString("Phoenix protected ranges hash file"));

    const UByteArray data = context.model->body(file);
    const ByteReader reader(data);
    PHOENIX_HASH_FILE_HEADER header;
    if (!reader.read(0, header)
        || !reader.fits(sizeof(header), (UINT64)header.EntryCount * sizeof(PHOENIX_HASH_FILE_ENTRY_SHA256))) {
        context.msgError(PhoenixMessages::HashFileUnknown,
                         UString("Unknown or corrupted Phoenix protected ranges hash file"), file);
        return U_SUCCESS;
    }
    if (header.Signature != PHOENIX_HASH_FILE_SIGNATURE || header.EntryCount == 0)
        return U_SUCCESS;

    const UINT64 imageSize = context.openedImage.size();
    std::vector<HashEntry> sha256Entries;
    std::vector<HashEntry> sha384Entries;
    const bool fitsSha256 =
        readEntries<PHOENIX_HASH_FILE_ENTRY_SHA256>(reader, header.EntryCount, imageSize, sha256Entries);
    const bool fitsSha384 =
        readEntries<PHOENIX_HASH_FILE_ENTRY_SHA384>(reader, header.EntryCount, imageSize, sha384Entries);
    if (fitsSha256 == fitsSha384) {
        const char* layouts = fitsSha256 ? "both the SHA-256 and" : "neither the SHA-256 nor";
        context.msgWarning(PhoenixMessages::HashFileLayoutUnclear,
                           usprintf("Phoenix protected ranges hash file entries fit %s the SHA-384 layout, "
                                    "no hash is checked",
                                    layouts),
                           file);
        return U_SUCCESS;
    }
    if (fitsSha256)
        keepEntries(context, file, sha256Entries, TCG_HASH_ALGORITHM_ID_SHA256);
    else
        keepEntries(context, file, sha384Entries, TCG_HASH_ALGORITHM_ID_SHA384);
    return U_SUCCESS;
}

// The end of the last area of a flash map. Returns false if the data at the offset only starts like a map
static bool readFlashMapEnd(const ByteReader & reader, const UINT64 offset, UINT64 & end)
{
    PHOENIX_FLASH_MAP_HEADER header;
    std::vector<PHOENIX_FLASH_MAP_ENTRY> entries;
    if (!reader.read(offset, header)
        || header.NumEntries == 0
        || !reader.readArray(offset + sizeof(header), header.NumEntries, entries))
        return false;
    end = 0;
    for (size_t i = 0; i < entries.size(); i++)
        end = std::max(end, (UINT64)entries[i].Offset + entries[i].Size);
    return true;
}

// The size of the flash image the maps in the data give, 0 without any. Returns false if they disagree, or if
// there are more of them than real images hold
static bool readFlashSize(const UByteArray & data, UINT64 & size)
{
    const ByteReader reader(data);
    const UByteArray & signature = PHOENIX_FLASH_MAP_SIGNATURE;
    UINT32 maps = 0;
    size = 0;
    for (int found = data.indexOf(signature); found >= 0; found = data.indexOf(signature, found + 1)) {
        UINT64 end = 0;
        if (!readFlashMapEnd(reader, found, end))
            continue;
        maps++;
        if (maps > MAX_FLASH_MAPS)
            return false;
        if (end == 0 || end > (UINT64)data.size())
            continue;
        if (size != 0 && size != end)
            return false;
        size = end;
    }
    return true;
}

// Whether an item can hold a whole flash image: an image, a BIOS region, or the raw file of a capsule
static bool canHoldFlash(const TreeModel* model, const UModelIndex & index)
{
    const UINT8 type = model->type(index);
    const UINT8 subtype = model->subtype(index);
    const bool isBiosRegion = type == Types::Region && subtype == Subtypes::BiosRegion;
    const bool isRawFile = type == Types::File && subtype == EFI_FV_FILETYPE_RAW;
    return type == Types::Image || isBiosRegion || isRawFile;
}

// Returns false if none of the item's children is a volume
static bool findFirstVolume(const TreeModel* model, const UModelIndex & holder, UINT64 & start)
{
    for (int row = 0; row < model->rowCount(holder); row++) {
        const UModelIndex child = model->index(row, 0, holder);
        if (model->type(child) != Types::Volume)
            continue;
        start = model->base(child);
        return true;
    }
    return false;
}

// The flash image ends with the last volume top file of the item that holds it, as other data can follow it, or
// else with the item
static UINT64 endOfFlash(const TreeModel* model, const UModelIndex & holder)
{
    const UModelIndex vtf = lastVtfBelow(model, holder);
    if (vtf.isValid())
        return (UINT64)model->base(vtf) + model->fullSize(vtf);
    return (UINT64)model->base(holder) + model->headerSize(holder) + model->body(holder).size();
}

// The start of the flash image can be cut off, and then lies before the item, which makes the base negative.
// Without a flash map, or with some that disagree on the size, it starts with the first volume of the innermost
// item that can hold it
static bool findFlash(const TreeModel* model, const UModelIndex & hashFile, UINT64 & start, UINT64 & end)
{
    UModelIndex innermost;
    for (UModelIndex holder = model->parent(hashFile); holder.isValid(); holder = model->parent(holder)) {
        if (!canHoldFlash(model, holder))
            continue;
        if (model->compressed(holder))
            return false;
        if (!innermost.isValid())
            innermost = holder;
        UINT64 size = 0;
        const bool isSizeClear = readFlashSize(model->body(holder), size);
        if (isSizeClear && size == 0)
            continue;
        end = endOfFlash(model, holder);
        if (!isSizeClear)
            return findFirstVolume(model, holder, start);
        start = end - size;
        return true;
    }
    if (!innermost.isValid())
        return false;
    end = endOfFlash(model, innermost);
    return findFirstVolume(model, innermost, start);
}

// Adds the starts of the flash image that a flash map gives when one of its entries is the volume
static void addStartsByVolume(const TreeModel* model, const ByteReader & reader, const UINT64 mapOffset,
                              const UModelIndex & volume, std::set<UINT32> & starts)
{
    PHOENIX_FLASH_MAP_HEADER header;
    std::vector<PHOENIX_FLASH_MAP_ENTRY> entries;
    if (!reader.read(mapOffset, header)
        || !reader.readArray(mapOffset + sizeof(header), header.NumEntries, entries))
        return;
    for (size_t i = 0; i < entries.size(); i++)
        if (entries[i].Size == model->fullSize(volume))
            starts.insert(model->base(volume) - entries[i].Offset);
}

// A chip can hold the areas of the flash in another order than the flash map. The place of the volume with the
// hash file then tells where the other areas of its part begin
static std::set<UINT32> startsByVolume(const TreeModel* model, const UModelIndex & hashFile)
{
    std::set<UINT32> starts;
    const UModelIndex volume = model->findParentOfType(hashFile, Types::Volume);
    if (!volume.isValid())
        return starts;
    const UByteArray & signature = PHOENIX_FLASH_MAP_SIGNATURE;
    for (UModelIndex holder = model->parent(volume); holder.isValid(); holder = model->parent(holder)) {
        if (!canHoldFlash(model, holder))
            continue;
        const UByteArray data = model->body(holder);
        const ByteReader reader(data);
        int found = data.indexOf(signature);
        for (UINT32 maps = 0; found >= 0 && maps < MAX_FLASH_MAPS; maps++) {
            addStartsByVolume(model, reader, found, volume, starts);
            found = data.indexOf(signature, found + 1);
        }
        if (!starts.empty())
            break;
    }
    return starts;
}

// Whether a volume of its size lies at the place of the range, with the start of the flash image given
static bool isWholeVolume(const std::map<UINT32, UINT32> & volumeSizes, const PROTECTED_RANGE & range,
                          const UINT32 start)
{
    const std::map<UINT32, UINT32>::const_iterator found = volumeSizes.find(range.Offset + start);
    return found != volumeSizes.end() && found->second == range.Size;
}

// Moves the ranges when none of them is a whole volume where they are, and only one of the other starts makes
// whole volumes of all of them. Their hashes have no say in that, as a changed volume with an intact copy would
// look fine
static void moveToStartByVolume(const ParserContext & context, const std::vector<PROTECTED_RANGE> & ranges,
                                std::vector<PROTECTED_RANGE> & placed)
{
    std::map<UINT32, UINT32> volumeSizes;
    const std::vector<UModelIndex> volumes = outermostVolumes(context.model);
    for (size_t i = 0; i < volumes.size(); i++)
        volumeSizes[context.model->base(volumes[i])] = context.model->fullSize(volumes[i]);
    for (size_t i = 0; i < placed.size(); i++)
        if (isWholeVolume(volumeSizes, placed[i], 0))
            return;

    const std::set<UINT32> starts = startsByVolume(context.model, ranges[0].Source);
    std::vector<UINT32> fitting;
    for (std::set<UINT32>::const_iterator start = starts.begin(); start != starts.end(); ++start) {
        bool areVolumes = true;
        for (size_t i = 0; i < ranges.size() && areVolumes; i++)
            areVolumes = isWholeVolume(volumeSizes, ranges[i], *start);
        if (areVolumes)
            fitting.push_back(*start);
    }
    if (fitting.size() != 1)
        return;
    placed = ranges;
    for (size_t i = 0; i < placed.size(); i++)
        placed[i].Offset += fitting[0];
}

// Some files list a range twice, the second time with the hash of as many blank bytes, made before the data was
// there. Where the first entry proves the range, the second one says nothing about it and counts for nothing
void verifyPhoenixHashFile(ParserContext & context, const UModelIndex & root,
                           const std::vector<PROTECTED_RANGE> & ranges)
{
    UINT64 flashStart = context.imageState.protectedRegionsBase;
    UINT64 flashEnd = 0;
    const bool isFlashKnown = findFlash(context.model, ranges[0].Source, flashStart, flashEnd);
    const UINT32 base = (UINT32)flashStart;
    std::vector<PROTECTED_RANGE> placed = ranges;
    for (size_t i = 0; i < placed.size(); i++) {
        // A range that starts before the image wraps to an offset far behind its end, so it is outside too
        placed[i].Offset += base;
        if (isFlashKnown)
            moveToOwnCopy(context, flashEnd, placed[i]);
    }
    moveToStartByVolume(context, ranges, placed);

    std::set<std::pair<UINT32, UINT32>> validRanges;
    for (size_t i = 0; i < placed.size(); i++) {
        const PROTECTED_RANGE & range = placed[i];
        if (!isRangeInImage(context, root, range, "Phoenix")) {
            keepPartInImage(context, range, IntegrityMechanisms::Phoenix);
            continue;
        }
        const std::pair<UINT32, UINT32> place(range.Offset, range.Size);
        const UINT8 result = verifyRange(context, range);
        if (result == IntegrityResults::Valid)
            validRanges.insert(place);
        const bool isInvalid = result == IntegrityResults::Invalid;
        bool hasBlankHash = false;
        if (isInvalid && mayHashRange(context, range.Source, range.Size)) {
            const UByteArray blank((int)range.Size, (char)ERASED_BYTE);
            hasBlankHash = hashOf(range.AlgorithmId, blank) == range.Hash;
        }
        if (hasBlankHash && validRanges.count(place) > 0)
            continue;
        if (isInvalid) {
            UString text = rangeMismatchText("Phoenix", range);
            if (hasBlankHash)
                text = rangeText("Phoenix", range)
                    + UString(" isn't empty, but its hash is the one of an empty range");
            context.msgError(ProtectedRangeMessages::PhoenixHashInvalid, text,
                             context.model->findByBase(range.Offset));
        }
        keepRangeResult(context, range, IntegrityMechanisms::Phoenix, result);
    }
}
