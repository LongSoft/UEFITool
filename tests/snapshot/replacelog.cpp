/* replacelog.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Items of an image replaced, and what that changes.
 */

#include "replacelog.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "../../common/bytereader.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/records.h"
#include "../../common/types.h"

typedef std::map<std::pair<UINT8, UINT8>, std::vector<UModelIndex>> ItemsByKind;

// More ranges than this are a fault anyway, as an image has fewer kinds of items and fields over them
static const size_t MAX_RANGES = 5000;

static bool isSplitRest(const TreeModel & model, const UModelIndex & index)
{
    SPLIT_ITEM_REST_RECORD restRecord = { };
    return model.record(index, restRecord);
}

// The items with bytes of their own in the image: those without items in them, whose body can change, and the
// files, sections and volumes, which have fields to calculate
static void collectItems(const TreeModel & model, const UModelIndex & index, ItemsByKind & leaves,
                         ItemsByKind & withFields)
{
    const UINT8 type = model.type(index);
    const std::pair<UINT8, UINT8> kind(type, model.subtype(index));
    if (model.inImage(index)) {
        if (model.rowCount(index) == 0 && model.bodySize(index) > 0 && !isSplitRest(model, index))
            leaves[kind].push_back(index);
        if (type == Types::File || type == Types::Section || type == Types::Volume)
            withFields[kind].push_back(index);
    }
    for (int i = 0; i < model.rowCount(index); i++)
        collectItems(model, model.index(i, 0, index), leaves, withFields);
}

// The place in the image of the last byte in the body of an item
static UINT32 lastBodyByte(const TreeModel & model, const UModelIndex & index)
{
    UINT32 offset = model.headerSize(index) + model.bodySize(index) - 1;
    const std::vector<std::pair<UINT32, UINT32>> places = model.imageRanges(index);
    size_t i = 0;
    while (i + 1 < places.size() && offset >= places[i].second) {
        offset -= places[i].second;
        i++;
    }
    return places[i].first + offset;
}

static void dumpDifferences(std::ostream & out, const UByteArray & before, const UByteArray & after)
{
    if (before.size() != after.size()) {
        out << "size " << hex((UINT64)after.size()) << ", was " << hex((UINT64)before.size()) << '\n';
        return;
    }
    const UINT32 size = (UINT32)before.size();
    size_t count = 0;
    for (UINT32 i = 0; i < size; i++) {
        const UINT32 start = i;
        while (i < size && before.constData()[i] != after.constData()[i])
            i++;
        if (i == start)
            continue;
        count++;
        if (count <= MAX_RANGES)
            out << hex(start) << '+' << hex(i - start) << '\n';
    }
    if (count > MAX_RANGES)
        out << count - MAX_RANGES << " more ranges\n";
}

static void dumpError(std::ostream & out, const char* step, const ReplaceResult & result)
{
    if (result.error != ReplaceErrors::None)
        out << step << " error " << (unsigned)result.error << " at [" << path(result.index) << "]\n";
}

static std::string effectKindName(const UINT8 kind)
{
    switch (kind) {
        case BuildEffectKinds::BreaksHash:   return "breaks-hash";
        case BuildEffectKinds::MayBreakHash: return "may-break-hash";
        case BuildEffectKinds::RecoveryPath: return "recovery-path";
        case BuildEffectKinds::NewMessage:   return "new-message";
        case BuildEffectKinds::OtherTree:    return "other-tree";
    }
    return std::to_string((unsigned)kind);
}

static void dumpEffects(std::ostream & out, const ParsedImage & image, const ParsedImage & changed)
{
    const std::vector<BuildEffect> effects = effectsOf(image, changed);
    for (size_t i = 0; i < effects.size(); i++)
        out
            << effectKindName(effects[i].kind)
            << " ["
            << path(effects[i].index)
            << "] "
            << esc(str(effects[i].text))
            << '\n';
}

// The item with the same rows in another tree, if it has the same kind, place and sizes there
static UModelIndex sameItem(const TreeModel & model, const UModelIndex & index, const TreeModel & other)
{
    if (!index.isValid())
        return UModelIndex();
    const UModelIndex parent = model.parent(index);
    UModelIndex otherParent;
    if (parent.isValid()) {
        otherParent = sameItem(model, parent, other);
        if (!otherParent.isValid())
            return UModelIndex();
    }
    if (index.row() >= other.rowCount(otherParent))
        return UModelIndex();
    const UModelIndex found = other.index(index.row(), 0, otherParent);
    const bool hasSameSizes = other.headerSize(found) == model.headerSize(index)
        && other.bodySize(found) == model.bodySize(index)
        && other.tailSize(found) == model.tailSize(index);
    const bool hasSamePlace = other.offset(found) == model.offset(index);
    if (other.type(found) != model.type(index) || !hasSamePlace || !hasSameSizes)
        return UModelIndex();
    return found;
}

// A hash or signature with the bytes it covers
struct HashFacts {
    UINT8 mechanism;
    UINT8 result;
    std::vector<std::pair<UINT32, UINT32>> ranges;
};

// The hashes of an item, in the order of their groups
static std::vector<HashFacts> hashesOf(const TreeModel & model, const UModelIndex & index)
{
    std::map<UINT32, HashFacts> groups;
    const std::vector<ItemRecord> records = model.records(index, RecordKinds::Integrity);
    for (size_t i = 0; i < records.size(); i++) {
        INTEGRITY_RECORD integrityRecord = { };
        if (!ByteReader(records[i].data).read(0, integrityRecord))
            continue;
        HashFacts & hash = groups[integrityRecord.group];
        hash.mechanism = integrityRecord.mechanism;
        hash.result = integrityRecord.result;
        const UINT32 offset = integrityRecord.offset;
        hash.ranges.push_back(std::make_pair(offset, (UINT32)integrityRecord.size));
    }
    std::vector<HashFacts> hashes;
    for (std::map<UINT32, HashFacts>::const_iterator it = groups.begin(); it != groups.end(); ++it)
        hashes.push_back(it->second);
    return hashes;
}

// What became of a hash that was valid, nothing for one that still is. A signature can be right for either of two
// copies of the same bytes. When one of them changes, it covers the other
static std::string changeOf(const HashFacts & hash, const std::vector<HashFacts> & hashesNow, const size_t number)
{
    if (number >= hashesNow.size() || hashesNow[number].mechanism != hash.mechanism)
        return "gone";
    if (hashesNow[number].result != IntegrityResults::Valid)
        return integrityResultName(hashesNow[number].result);
    return hashesNow[number].ranges == hash.ranges ? "" : "moved";
}

// Every hash that was valid and isn't now, by what the parser says about both images. One whose item isn't found
// again, or has other hashes now, is gone
static void dumpBrokenHashes(std::ostream & out, const TreeModel & model, const UModelIndex & index,
                             const TreeModel & changedModel)
{
    const std::vector<HashFacts> hashes = hashesOf(model, index);
    std::vector<HashFacts> hashesNow;
    if (!hashes.empty()) {
        const UModelIndex changedItem = sameItem(model, index, changedModel);
        if (changedItem.isValid())
            hashesNow = hashesOf(changedModel, changedItem);
    }
    for (size_t i = 0; i < hashes.size(); i++) {
        if (hashes[i].result != IntegrityResults::Valid)
            continue;
        const std::string change = changeOf(hashes[i], hashesNow, i);
        if (!change.empty())
            out
                << '['
                << path(index)
                << "] "
                << integrityMechanismName(hashes[i].mechanism)
                << ": "
                << change
                << '\n';
    }
    for (int i = 0; i < model.rowCount(index); i++)
        dumpBrokenHashes(out, model, model.index(i, 0, index), changedModel);
}

static bool isInside(const TreeModel & model, const UModelIndex & index, const std::vector<UModelIndex> & items)
{
    for (UModelIndex holder = model.parent(index); holder.isValid(); holder = model.parent(holder)) {
        if (std::find(items.begin(), items.end(), holder) != items.end())
            return true;
    }
    return false;
}

// Puts the bytes back into the items as the parser finds them now. Where one of them became something else, the
// nearest item around it that is still the same gets its old body
static void dumpBack(std::ostream & out, const ParsedImage & image, const ParsedImage & changed,
                     const std::vector<ItemReplacement> & changes)
{
    std::vector<UModelIndex> items;
    for (size_t i = 0; i < changes.size(); i++) {
        const UINT32 place = lastBodyByte(image.model, changes[i].index);
        UModelIndex item = changes[i].index;
        for (; item.isValid(); item = image.model.parent(item)) {
            const UINT32 start = image.model.base(item) + image.model.headerSize(item);
            const bool holdsPlace = place >= start && place - start < image.model.bodySize(item);
            if (holdsPlace && sameItem(image.model, item, changed.model).isValid())
                break;
        }
        if (item.isValid() && std::find(items.begin(), items.end(), item) == items.end())
            items.push_back(item);
    }
    std::vector<ItemReplacement> backwards;
    for (size_t i = 0; i < items.size(); i++) {
        if (isInside(image.model, items[i], items))
            continue;
        const ItemReplacement change = { sameItem(image.model, items[i], changed.model),
                                         image.model.body(items[i]), true };
        backwards.push_back(change);
        out << '[' << path(items[i]) << "] put back\n";
    }
    FfsBuilder builder(&changed.model);
    UByteArray built;
    const ReplaceResult result = builder.replace(changed.model.index(0, 0), backwards, built);
    dumpError(out, "back", result);
    if (result.error == ReplaceErrors::None)
        dumpDifferences(out, image.bytes, built);
}

// The places of the checksums in the bytes of a file, section or volume. The parser's sizes tell them, and not the
// code of the builder
static std::vector<std::pair<UINT32, UINT32>> checksumsOf(const TreeModel & model, const UModelIndex & index)
{
    std::vector<std::pair<UINT32, UINT32>> places;
    const UByteArray header = model.header(index);
    if (model.type(index) == Types::Volume) {
        EFI_FIRMWARE_VOLUME_HEADER volumeHeader = { };
        if (ByteReader(header).read(0, volumeHeader) && volumeHeader.FvLength <= model.fullSize(index))
            places.push_back(std::make_pair((UINT32)offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), 2U));
    }
    if (model.type(index) == Types::File) {
        VOLUME_RECORD volumeRecord = { };
        // An empty file has no data to sum
        UINT32 width = 1;
        if (model.bodySize(index) > 0)
            width = 2;
        if (model.record(model.findParentOfType(index, Types::Volume), volumeRecord)
            && volumeRecord.ffsVersion != 0)
            places.push_back(std::make_pair((UINT32)offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck), width));
    }
    // The CRC32 stands right behind the fields that every GUIDed section has
    const int guid = header.indexOf(EFI_GUIDED_SECTION_CRC32);
    if (model.type(index) == Types::Section && guid >= 0) {
        const UINT32 crc = (UINT32)guid + (UINT32)sizeof(EFI_GUID_DEFINED_SECTION);
        if (crc + sizeof(UINT32) <= model.headerSize(index))
            places.push_back(std::make_pair(crc, (UINT32)sizeof(UINT32)));
    }
    return places;
}

// An item replaced by its own bytes gets its fields calculated, with the sizes read from these bytes. Its
// checksums are blank in them, so the builder has to come to the same values as the vendor did
static void dumpOwnBytes(std::ostream & out, const ParsedImage & image, const ItemsByKind & items)
{
    for (ItemsByKind::const_iterator it = items.begin(); it != items.end(); ++it) {
        const UModelIndex index = it->second[it->second.size() / 2];
        ItemReplacement change = { index, image.model.full(index), false };
        const std::vector<std::pair<UINT32, UINT32>> checksums = checksumsOf(image.model, index);
        for (size_t i = 0; i < checksums.size(); i++)
            std::fill_n(change.bytes.data() + checksums[i].first, checksums[i].second, '\0');
        FfsBuilder builder(&image.model);
        UByteArray built;
        const ReplaceResult result =
            builder.replace(image.model.index(0, 0), std::vector<ItemReplacement>(1, change), built);
        out << '[' << path(index) << "] own bytes\n";
        dumpError(out, "own", result);
        if (result.error == ReplaceErrors::None)
            dumpDifferences(out, image.bytes, built);
    }
}

void dumpReplacements(std::ostream & out, const ParsedImage & image, const ParseOptions & options)
{
    const UModelIndex root = image.model.index(0, 0);
    ItemsByKind leaves;
    ItemsByKind withFields;
    collectItems(image.model, root, leaves, withFields);

    out << "# uefitool_snapshot replace log v1\n## replaced\n";
    std::vector<ItemReplacement> changes;
    for (ItemsByKind::const_iterator it = leaves.begin(); it != leaves.end(); ++it) {
        const UModelIndex index = it->second[it->second.size() / 2];
        ItemReplacement change = { index, image.model.body(index), true };
        change.bytes[change.bytes.size() - 1] = (char)~change.bytes.at(change.bytes.size() - 1);
        changes.push_back(change);
        out << '[' << path(index) << "] byte at " << hex(lastBodyByte(image.model, index)) << '\n';
    }

    FfsBuilder builder(&image.model);
    UByteArray built;
    const ReplaceResult result = builder.replace(root, changes, built);
    dumpError(out, "replace", result);
    out << "## build\n";
    const std::vector<BuildLogEntry> log = builder.log();
    for (size_t i = 0; i < log.size(); i++)
        out << buildLogLine(log[i]);

    if (result.error == ReplaceErrors::None) {
        out << "## changed\n";
        dumpDifferences(out, image.bytes, built);
        TreeModel changedModel;
        FfsParser changedParser(&changedModel);
        const USTATUS parseResult = parseImage(changedParser, options, built);
        const std::vector<Message> messages = changedParser.getMessages();
        const ParsedImage changed = { built, changedModel, messages };
        out << "## effects\n";
        dumpEffects(out, image, changed);
        out << "## hashes\n";
        dumpBrokenHashes(out, image.model, root, changedModel);
        out << "## back\n";
        dumpBack(out, image, changed, changes);
        out << "## parsed\nparse=" << parseResult << '\n';
    }
    out << "## own\n";
    dumpOwnBytes(out, image, withFields);
    out << "## result\ndone\n";
}

static UModelIndex itemAt(const TreeModel & model, const std::string & itemPath)
{
    std::istringstream rows(itemPath);
    std::string row;
    UModelIndex index;
    while (std::getline(rows, row, '.')) {
        const int number = std::atoi(row.c_str());
        if (number < 0 || number >= model.rowCount(index))
            return UModelIndex();
        index = model.index(number, 0, index);
    }
    return index;
}

bool replaceItem(std::ostream & out, const ParsedImage & image, const ParseOptions & options,
                 const std::string & itemPath, const UByteArray & bytes, const bool isBody, UByteArray & result)
{
    const ItemReplacement change = { itemAt(image.model, itemPath), bytes, isBody };
    FfsBuilder builder(&image.model);
    const ReplaceResult replaced =
        builder.replace(image.model.index(0, 0), std::vector<ItemReplacement>(1, change), result);
    dumpError(out, "replace", replaced);
    if (replaced.error != ReplaceErrors::None)
        return false;
    const std::vector<BuildLogEntry> log = builder.log();
    for (size_t i = 0; i < log.size(); i++)
        out << buildLogLine(log[i]);
    TreeModel changedModel;
    FfsParser changedParser(&changedModel);
    (void)parseImage(changedParser, options, result);
    const std::vector<Message> messages = changedParser.getMessages();
    const ParsedImage changed = { result, changedModel, messages };
    dumpEffects(out, image, changed);
    return true;
}
