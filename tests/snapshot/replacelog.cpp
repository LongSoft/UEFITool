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
#include "../../common/compression/packing.h"
#include "../../common/formats/coreboot/coreboot_cbfs.h"
#include "../../common/formats/phoenix/phoenix_volume.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/packedstream.h"
#include "../../common/records.h"
#include "../../common/types.h"

typedef std::map<std::pair<UINT8, UINT8>, std::vector<UModelIndex>> ItemsByKind;
typedef std::map<UINT8, std::vector<UModelIndex>> ItemsByCompression;

// More ranges than this are a fault anyway, as an image has fewer kinds of items and fields over them. Only
// packed data has more, which differs all over after a change
static const size_t MAX_RANGES = 5000;

static bool isSplitRest(const TreeModel & model, const UModelIndex & index)
{
    SPLIT_ITEM_REST_RECORD restRecord = { };
    return model.record(index, restRecord);
}

// Whether an item has bytes of its own that a change can be tried on: no items in it, and not the free space of a
// volume with files, which the builder turns changes of down, as it lays that space out anew
static bool isLeafToChange(const TreeModel & model, const UModelIndex & index)
{
    if (model.rowCount(index) > 0 || model.bodySize(index) == 0)
        return false;
    if (model.type(index) != Types::FreeSpace)
        return true;
    const UModelIndex holder = model.parent(index);
    VOLUME_RECORD volumeRecord = { };
    return model.type(holder) != Types::Volume
        || !model.record(holder, volumeRecord)
        || volumeRecord.ffsVersion == 0;
}

// Whether the item is a gap between files of older Phoenix firmware, which are only found if it is empty
static bool isPhoenixGap(const TreeModel & model, const UModelIndex & index)
{
    const UModelIndex holder = model.parent(index);
    return model.type(index) == Types::Padding
        && model.type(holder) == Types::Volume
        && model.subtype(holder) == Subtypes::PhoenixVolume;
}

// The items with bytes of their own in the image: those without items in them, whose body can change, and the
// files, sections and volumes, which have fields to calculate
static void collectItems(const TreeModel & model, const UModelIndex & index, ItemsByKind & leaves,
                         ItemsByKind & withFields)
{
    if (model.action(index) == Actions::Remove)
        return;
    const UINT8 type = model.type(index);
    const std::pair<UINT8, UINT8> kind(type, model.subtype(index));
    if (model.inImage(index)) {
        if (isLeafToChange(model, index) && !isSplitRest(model, index) && !isPhoenixGap(model, index))
            leaves[kind].push_back(index);
        if (type == Types::File || type == Types::Section || type == Types::Volume)
            withFields[kind].push_back(index);
    }
    for (int i = 0; i < model.rowCount(index); i++)
        collectItems(model, model.index(i, 0, index), leaves, withFields);
}

// The item whose unpacked data the item lies in, invalid for one in the image
static UModelIndex packedItemAround(const TreeModel & model, const UModelIndex & index)
{
    if (model.inImage(index))
        return UModelIndex();
    UModelIndex holder = model.parent(index);
    while (holder.isValid() && !model.holdsUnpackedData(holder))
        holder = model.parent(holder);
    return holder;
}

// The items without items in them that lie in packed data, by its compression
static void collectPackedItems(const TreeModel & model, const UModelIndex & index, const UINT8 compression,
                               ItemsByCompression & items)
{
    if (model.action(index) == Actions::Remove)
        return;
    UINT8 compressionBelow = compression;
    if (model.holdsUnpackedData(index))
        compressionBelow = packedStreamOf(&model, index).algorithm;
    if (canPack(compression) && isLeafToChange(model, index))
        items[compression].push_back(index);
    for (int i = 0; i < model.rowCount(index); i++)
        collectPackedItems(model, model.index(i, 0, index), compressionBelow, items);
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

static void dumpDifferences(std::ostream & out, const UByteArray & before, const UByteArray & after,
                            const size_t maxRanges = MAX_RANGES)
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
        if (count <= maxRanges)
            out << hex(start) << '+' << hex(i - start) << '\n';
    }
    if (count > maxRanges)
        out << count - maxRanges << " more ranges\n";
}

static void dumpError(std::ostream & out, const char* step, const ReplaceResult & result)
{
    if (result.error != ReplaceErrors::None)
        out << step << " error " << (unsigned)result.error << " at [" << path(result.index) << "]\n";
}

static std::string effectKindName(const UINT8 kind)
{
    switch (kind) {
        case BuildEffectKinds::BreaksHash:    return "breaks-hash";
        case BuildEffectKinds::MayBreakHash:  return "may-break-hash";
        case BuildEffectKinds::RecoveryPath:  return "recovery-path";
        case BuildEffectKinds::NewMessage:    return "new-message";
        case BuildEffectKinds::OtherTree:     return "other-tree";
        case BuildEffectKinds::OtherTarget:   return "other-target";
        case BuildEffectKinds::WrongChecksum: return "wrong-checksum";
    }
    return std::to_string((unsigned)kind);
}

static void dumpEffects(std::ostream & out, const ParsedImage & image, const ParsedImage & changed)
{
    const std::vector<BuildEffect> effects = effectsOf(image, changed);
    for (size_t i = 0; i < effects.size(); i++) {
        out << effectKindName(effects[i].kind) << " [" << path(effects[i].index) << "] ";
        if (effects[i].group != 0)
            out << "group=" << effects[i].group << ' ';
        out << esc(str(effects[i].text)) << '\n';
    }
}

// A compressed BIOS binary in another tree, which can have another size there, and so can what is around it
static UModelIndex sameBinary(const TreeModel & model, const UModelIndex & index, const TreeModel & other)
{
    const UModelIndex found = other.findByBase(model.base(index));
    if (!model.inImage(index) || !isCompressedBios(&other, found) || other.base(found) != model.base(index))
        return UModelIndex();
    return found;
}

static UModelIndex sameItem(const TreeModel & model, const UModelIndex & index, const TreeModel & other);

// A file of a CBFS in another tree, which can have another size and another place there, also in another part of
// the CBFS. Its name tells it then
static UModelIndex sameCbfsFile(const TreeModel & model, const UModelIndex & index, const TreeModel & other)
{
    const UModelIndex system = sameItem(model, model.parent(index), other);
    if (!system.isValid())
        return UModelIndex();
    std::vector<UModelIndex> parts = cbfsPartsOf(&other, system);
    parts.insert(parts.begin(), system);
    UModelIndex byName;
    for (size_t i = 0; i < parts.size(); i++) {
        for (int k = 0; k < other.rowCount(parts[i]); k++) {
            const UModelIndex found = other.index(k, 0, parts[i]);
            if (other.subtype(found) != model.subtype(index) || other.text(found) != model.text(index))
                continue;
            if (other.base(found) == model.base(index))
                return found;
            if (!byName.isValid() && !model.text(index).isEmpty())
                byName = found;
        }
    }
    return byName;
}

// The item with the same rows in another tree, if it has the same kind, place and sizes there, but for a
// compressed BIOS binary and the files of a CBFS with their segments
static UModelIndex sameItem(const TreeModel & model, const UModelIndex & index, const TreeModel & other)
{
    if (!index.isValid())
        return UModelIndex();
    if (isCompressedBios(&model, index))
        return sameBinary(model, index, other);
    if (model.type(index) == Types::CbfsFile && model.inImage(index))
        return sameCbfsFile(model, index, other);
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
    if (model.type(index) == Types::CbfsPayloadSegment && other.type(found) == Types::CbfsPayloadSegment)
        return found;
    if (other.type(found) != model.type(index) || !hasSamePlace || !hasSameSizes)
        return UModelIndex();
    return found;
}

// The items of the changed image whose hashes and checksums are compared with those before the change: the ones
// with hashes, with a wrong checksum, and the volumes, whose CRC32 the parser only knows when it is right
static void dumpCheckedItems(std::ostream & out, const TreeModel & model, const UModelIndex & index)
{
    const bool isChecked = model.type(index) == Types::Volume
        || !model.records(index, RecordKinds::Integrity).empty()
        || str(model.info(index)).find("invalid") != std::string::npos;
    if (isChecked)
        dumpItem(out, model, index);
    for (int i = 0; i < model.rowCount(index); i++)
        dumpCheckedItems(out, model, model.index(i, 0, index));
}

// A wrong tail has only a message
static void dumpWrongTails(std::ostream & out, const std::vector<Message> & messages)
{
    for (size_t i = 0; i < messages.size(); i++) {
        if (messages[i].number == FileMessages::TailInvalid)
            out << messageLine(messages[i]) << '\n';
    }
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
        if (ByteReader(header).read(0, volumeHeader))
            places.push_back(std::make_pair((UINT32)offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), 2U));
    }
    if (isPhoenixFile(&model, index)) {
        // A pad file has none of its data
        places.push_back(std::make_pair((UINT32)offsetof(PHOENIX_FILE_HEADER, HeaderChecksum), 1U));
        if (model.subtype(index) != EFI_FV_FILETYPE_PAD)
            places.push_back(std::make_pair((UINT32)offsetof(PHOENIX_FILE_HEADER, DataChecksum), 1U));
    }
    else if (model.type(index) == Types::File) {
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

static ItemReplacement withLastByteInverted(const TreeModel & model, const UModelIndex & index)
{
    ItemReplacement change = { index, model.body(index), true };
    change.bytes[change.bytes.size() - 1] = (char)~change.bytes.at(change.bytes.size() - 1);
    return change;
}

// What a build changed, or what it decided on the way
static void dumpBuildLog(std::ostream & out, const FfsBuilder & builder, const bool isAboutDecisions)
{
    const std::vector<BuildLogEntry> log = builder.log();
    for (size_t i = 0; i < log.size(); i++) {
        if (isDecision(log[i].result) == isAboutDecisions)
            out << buildLogLine(log[i]);
    }
}

// Finds packed data that got more bytes with a change. It had no room for them before items could get another
// size, and this check is about changes of the same size, so such changes are left out as they were then
static bool findGrownPackedData(const TreeModel & model, const FfsBuilder & builder, ReplaceResult & result)
{
    const std::vector<BuildLogEntry> log = builder.log();
    for (size_t i = 0; i < log.size(); i++) {
        const UINT32 oldSize = model.fullSize(log[i].index);
        if (log[i].result != BuildResults::Packed || log[i].packedSize <= oldSize)
            continue;
        result.error = ReplaceErrors::NoRoom;
        result.index = log[i].index;
        result.missing = log[i].packedSize - oldSize;
        return true;
    }
    return false;
}

// Builds the image with the changes. Those that make packed data too long for its place are left out and listed
static ReplaceResult buildWhatFits(std::ostream & out, FfsBuilder & builder, const TreeModel & model,
                                   std::vector<ItemReplacement> & changes, UByteArray & built)
{
    for (;;) {
        ReplaceResult result = builder.replace(model.index(0, 0), changes, built);
        if (result.error == ReplaceErrors::None)
            (void)findGrownPackedData(model, builder, result);
        // A file of older Phoenix firmware lacks the room when packed data in it takes more
        const bool hasOtherSize = result.error == ReplaceErrors::OtherSize && isPhoenixFile(&model, result.index);
        if (result.error != ReplaceErrors::NoRoom && result.error != ReplaceErrors::NotPackable && !hasOtherSize)
            return result;
        std::vector<ItemReplacement> others;
        for (size_t i = 0; i < changes.size(); i++) {
            if (!isInside(model, changes[i].index, std::vector<UModelIndex>(1, result.index))) {
                others.push_back(changes[i]);
                continue;
            }
            out << '[' << path(changes[i].index) << "] ";
            if (result.error == ReplaceErrors::NotPackable)
                out << "can't be packed in [";
            else if (hasOtherSize)
                out << "gets another size in [";
            else
                out << "needs " << hex((UINT64)result.missing) << " more in [";
            out << path(result.index) << "]\n";
        }
        // An error about an item that holds no change would come again
        if (others.size() == changes.size())
            return result;
        changes = others;
    }
}

// The packed sections around the changes, those in other packed data included
static std::vector<UModelIndex> packedItemsAround(const TreeModel & model,
                                                  const std::vector<ItemReplacement> & changes)
{
    std::vector<UModelIndex> holders;
    for (size_t i = 0; i < changes.size(); i++) {
        UModelIndex holder = packedItemAround(model, changes[i].index);
        for (; holder.isValid(); holder = packedItemAround(model, holder)) {
            if (std::find(holders.begin(), holders.end(), holder) == holders.end())
                holders.push_back(holder);
        }
    }
    return holders;
}

// What changed in the data of each of the packed sections
static void dumpDataDifferences(std::ostream & out, const ParsedImage & image, const ParsedImage & changed,
                                const std::vector<UModelIndex> & holders)
{
    for (size_t i = 0; i < holders.size(); i++) {
        const UModelIndex found = sameItem(image.model, holders[i], changed.model);
        out << '[' << path(holders[i]) << "] data";
        if (!found.isValid()) {
            out << " gone\n";
            continue;
        }
        out << '\n';
        dumpDifferences(out, image.model.uncompressedData(holders[i]), changed.model.uncompressedData(found),
                        SIZE_MAX);
    }
}

// Changes a byte in the packed data of each compression that can be packed, all in one build. The packed bytes
// differ from the vendor's after any change, so the data is compared instead
static void dumpPackedReplacements(std::ostream & out, const ParsedImage & image, const ParseOptions & options)
{
    ItemsByCompression items;
    collectPackedItems(image.model, image.model.index(0, 0), COMPRESSION_ALGORITHM_NONE, items);
    std::vector<ItemReplacement> changes;
    for (ItemsByCompression::const_iterator it = items.begin(); it != items.end(); ++it)
        changes.push_back(withLastByteInverted(image.model, it->second[it->second.size() / 2]));

    out << "## packed too large\n";
    FfsBuilder builder(&image.model);
    UByteArray built;
    const ReplaceResult result = buildWhatFits(out, builder, image.model, changes, built);
    dumpError(out, "packed", result);
    out << "## packed decisions\n";
    dumpBuildLog(out, builder, true);
    if (changes.empty() || result.error != ReplaceErrors::None)
        return;
    out << "## packed replaced\n";
    for (size_t i = 0; i < changes.size(); i++)
        out
            << '['
            << path(changes[i].index)
            << "] last byte of the body, in the data of ["
            << path(packedItemAround(image.model, changes[i].index))
            << "]\n";
    out << "## packed build\n";
    dumpBuildLog(out, builder, false);
    out << "## packed changed\n";
    const std::vector<UModelIndex> holders = packedItemsAround(image.model, changes);
    dumpDifferences(out, image.bytes, built, SIZE_MAX);
    TreeModel changedModel;
    FfsParser changedParser(&changedModel);
    const USTATUS parseResult = parseImage(changedParser, options, built);
    const std::vector<Message> messages = changedParser.getMessages();
    const ParsedImage changed = { built, changedModel, messages };
    out << "## packed data\n";
    dumpDataDifferences(out, image, changed, holders);
    out << "## packed effects\n";
    dumpEffects(out, image, changed);
    out << "## packed items\n";
    dumpCheckedItems(out, changedModel, changedModel.index(0, 0));
    out << "## packed wrong tails\n";
    dumpWrongTails(out, messages);
    out << "## packed parsed\nparse=" << parseResult << '\n';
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
        changes.push_back(withLastByteInverted(image.model, index));
        out << '[' << path(index) << "] byte at " << hex(lastBodyByte(image.model, index)) << '\n';
    }

    FfsBuilder builder(&image.model);
    UByteArray built;
    const ReplaceResult result = builder.replace(root, changes, built);
    dumpError(out, "replace", result);
    out << "## build\n";
    dumpBuildLog(out, builder, false);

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
        out << "## items\n";
        dumpCheckedItems(out, changedModel, changedModel.index(0, 0));
        out << "## wrong tails\n";
        dumpWrongTails(out, messages);
        out << "## back\n";
        dumpBack(out, image, changed, changes);
        out << "## parsed\nparse=" << parseResult << '\n';
    }
    out << "## own\n";
    dumpOwnBytes(out, image, withFields);
    dumpPackedReplacements(out, image, options);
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

int itemCommandArguments(const std::string & option)
{
    static const char* const withBytes[] = {
        "--replace-body", "--replace-item", "--insert-before", "--insert-behind", "--insert-into",
    };
    if (option == "--remove")
        return 1;
    for (size_t i = 0; i < sizeof(withBytes) / sizeof(withBytes[0]); i++) {
        if (option == withBytes[i])
            return 2;
    }
    return 0;
}

static void addChange(const TreeModel & model, const ItemCommand & command, ItemChanges & changes)
{
    const UModelIndex index = itemAt(model, command.itemPath);
    const ItemReplacement replacement = { index, command.bytes, command.option == "--replace-body" };
    ItemInsertion insertion = { index, InsertPlaces::Into, command.bytes };
    if (command.option == "--insert-before")
        insertion.place = InsertPlaces::Before;
    else if (command.option == "--insert-behind")
        insertion.place = InsertPlaces::Behind;
    if (command.option == "--remove")
        changes.removals.push_back(index);
    else if (command.option.find("--insert") == 0)
        changes.insertions.push_back(insertion);
    else
        changes.replacements.push_back(replacement);
}

bool changeItems(std::ostream & out, const ParsedImage & image, const ParseOptions & options,
                 const std::vector<ItemCommand> & commands, UByteArray & result)
{
    ItemChanges changes;
    for (size_t i = 0; i < commands.size(); i++)
        addChange(image.model, commands[i], changes);
    FfsBuilder builder(&image.model);
    const ReplaceResult replaced = builder.build(image.model.index(0, 0), changes, result);
    const std::vector<BuildLogEntry> log = builder.log();
    for (size_t i = 0; i < log.size(); i++)
        out << buildLogLine(log[i]);
    dumpError(out, "replace", replaced);
    if (replaced.error != ReplaceErrors::None)
        return false;
    TreeModel changedModel;
    FfsParser changedParser(&changedModel);
    (void)parseImage(changedParser, options, result);
    const std::vector<Message> messages = changedParser.getMessages();
    const ParsedImage changed = { result, changedModel, messages };
    dumpEffects(out, image, changed);
    return true;
}
