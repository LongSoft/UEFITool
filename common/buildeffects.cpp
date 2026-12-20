/* buildeffects.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "buildeffects.h"

#include <algorithm>
#include <map>
#include <utility>

#include "bytereader.h"
#include "protectedranges.h"
#include "records.h"
#include "types.h"

namespace {

// What one hash or signature covers, and its own bytes
struct HashFacts {
    UINT8 mechanism;
    UINT8 result;
    bool namesNoRange;
    ByteRanges ranges;
};

// A message by its number and the place of its item, as the text can quote values that changed
typedef std::pair<UINT32, std::pair<bool, UINT32>> MessagePlace;

// Compares an image with the one a change made of it
class EffectFinder {
public:
    EffectFinder(const ParsedImage & imageBefore, const ParsedImage & imageAfter);
    std::vector<BuildEffect> find();

private:
    const ParsedImage & before;
    const ParsedImage & after;
    ByteRanges changes; // In order
    std::vector<BuildEffect> effects;

    void findChanges();
    const std::pair<UINT64, UINT64>* changeIn(const UINT64 start, const UINT64 end) const;
    const std::pair<UINT64, UINT64>* changeIn(const ByteRanges & ranges) const;
    const std::pair<UINT64, UINT64>* changeInItem(const UModelIndex & index) const;
    void addEffect(const UINT8 kind, const UModelIndex & index, const UString & text);
    void findHashesOverChanges(const UModelIndex & index);
    void compareHashes(const UModelIndex & oldItem, const UModelIndex & newItem);
    void compareRecoveryPaths(const UModelIndex & index);
    void compareMessages();
    void compareItems(const UModelIndex & oldParent, const UModelIndex & newParent);
};

} // namespace

static MessagePlace placeOf(const TreeModel & model, const Message & message)
{
    const bool isInImage = model.inImage(message.index);
    UModelIndex holder = message.index;
    while (holder.isValid() && !model.inImage(holder))
        holder = model.parent(holder);
    return std::make_pair(message.number, std::make_pair(isInImage, model.base(holder)));
}

static bool isSameKind(const TreeModel & oldModel, const UModelIndex & oldItem, const TreeModel & newModel,
                       const UModelIndex & newItem)
{
    const bool hasSameSizes = oldModel.headerSize(oldItem) == newModel.headerSize(newItem)
        && oldModel.bodySize(oldItem) == newModel.bodySize(newItem)
        && oldModel.tailSize(oldItem) == newModel.tailSize(newItem);
    return hasSameSizes
        && oldModel.type(oldItem) == newModel.type(newItem)
        && oldModel.subtype(oldItem) == newModel.subtype(newItem);
}

EffectFinder::EffectFinder(const ParsedImage & imageBefore, const ParsedImage & imageAfter)
    : before(imageBefore),
      after(imageAfter)
{ }

void EffectFinder::addEffect(const UINT8 kind, const UModelIndex & index, const UString & text)
{
    const BuildEffect effect = { kind, index, text };
    effects.push_back(effect);
}

// Bytes that only one of the images has are changes as well
void EffectFinder::findChanges()
{
    const UINT32 common = (UINT32)std::min(before.bytes.size(), after.bytes.size());
    const UINT32 all = (UINT32)std::max(before.bytes.size(), after.bytes.size());
    const char* const oldBytes = before.bytes.constData();
    const char* const newBytes = after.bytes.constData();
    UINT32 offset = 0;
    while (offset < common) {
        const UINT32 start =
            (UINT32)(std::mismatch(oldBytes + offset, oldBytes + common, newBytes + offset).first - oldBytes);
        offset = start;
        while (offset < common && oldBytes[offset] != newBytes[offset])
            offset++;
        if (offset > start)
            changes.push_back(std::make_pair((UINT64)start, (UINT64)offset));
    }
    if (common < all)
        changes.push_back(std::make_pair((UINT64)common, (UINT64)all));
}

// The first change to the bytes from start to end, NULL without one
const std::pair<UINT64, UINT64>* EffectFinder::changeIn(const UINT64 start, const UINT64 end) const
{
    const ByteRanges::const_iterator found = std::upper_bound(
        changes.begin(), changes.end(), start,
        [](const UINT64 place, const std::pair<UINT64, UINT64> & change) { return place < change.second; });
    return found == changes.end() || found->first >= end ? NULL : &*found;
}

const std::pair<UINT64, UINT64>* EffectFinder::changeIn(const ByteRanges & ranges) const
{
    for (size_t i = 0; i < ranges.size(); i++) {
        const std::pair<UINT64, UINT64>* const change = changeIn(ranges[i].first, ranges[i].second);
        if (change)
            return change;
    }
    return NULL;
}

// Unpacked data has no bytes in the image
const std::pair<UINT64, UINT64>* EffectFinder::changeInItem(const UModelIndex & index) const
{
    if (!before.model.inImage(index))
        return NULL;
    const std::vector<std::pair<UINT32, UINT32>> places = before.model.imageRanges(index);
    ByteRanges ranges;
    for (size_t i = 0; i < places.size(); i++)
        ranges.push_back(std::make_pair((UINT64)places[i].first, (UINT64)places[i].first + places[i].second));
    return changeIn(ranges);
}

// The hashes and signatures of an item by their groups. The bytes of a signature itself belong to what it covers,
// as a change to them breaks it all the same
static std::map<UINT32, HashFacts> hashesOf(const TreeModel & model, const UModelIndex & index)
{
    std::map<UINT32, HashFacts> hashes;
    const std::vector<ItemRecord> records = model.records(index, RecordKinds::Integrity);
    for (size_t i = 0; i < records.size(); i++) {
        INTEGRITY_RECORD integrityRecord = { };
        if (!ByteReader(records[i].data).read(0, integrityRecord))
            continue;
        HashFacts & hash = hashes[integrityRecord.group];
        hash.mechanism = integrityRecord.mechanism;
        hash.result = integrityRecord.result;
        hash.namesNoRange = hash.namesNoRange || integrityRecord.size == 0;
        const UINT64 start = integrityRecord.offset;
        hash.ranges.push_back(std::make_pair(start, start + integrityRecord.size));
    }
    const std::vector<ItemRecord> blocks = model.records(index, RecordKinds::SignatureBlock);
    for (size_t i = 0; i < blocks.size(); i++) {
        SIGNATURE_BLOCK_RECORD blockRecord = { };
        if (!ByteReader(blocks[i].data).read(0, blockRecord))
            continue;
        const std::map<UINT32, HashFacts>::iterator hash = hashes.find(blockRecord.group);
        const UINT64 start = blockRecord.offset;
        if (hash != hashes.end())
            hash->second.ranges.push_back(std::make_pair(start, start + blockRecord.size));
    }
    return hashes;
}

void EffectFinder::findHashesOverChanges(const UModelIndex & index)
{
    const std::map<UINT32, HashFacts> hashes = hashesOf(before.model, index);
    for (std::map<UINT32, HashFacts>::const_iterator it = hashes.begin(); it != hashes.end(); ++it) {
        const HashFacts & hash = it->second;
        // One that was wrong already can't break
        if (hash.result == IntegrityResults::Invalid)
            continue;
        const UString name = integrityMechanismToUString(hash.mechanism);
        if (const std::pair<UINT64, UINT64>* const change = changeIn(hash.ranges)) {
            UINT8 kind = BuildEffectKinds::BreaksHash;
            if (hash.result != IntegrityResults::Valid)
                kind = BuildEffectKinds::MayBreakHash;
            addEffect(kind, index,
                      name + usprintf(" covers the change at %llXh", (unsigned long long)change->first));
        }
        else if (hash.namesNoRange) {
            addEffect(BuildEffectKinds::MayBreakHash, index, name + UString(" doesn't say what it covers"));
        }
    }
    for (int i = 0; i < before.model.rowCount(index); i++)
        findHashesOverChanges(before.model.index(i, 0, index));
}

// A hash also breaks when its stored value changes, and only the parser knows where that lies. So this compares
// what it says about the hashes of both items. Those over a change are known already
void EffectFinder::compareHashes(const UModelIndex & oldItem, const UModelIndex & newItem)
{
    const std::map<UINT32, HashFacts> oldHashes = hashesOf(before.model, oldItem);
    const std::map<UINT32, HashFacts> newHashes = hashesOf(after.model, newItem);
    if (oldHashes.size() != newHashes.size())
        return;
    std::map<UINT32, HashFacts>::const_iterator next = newHashes.begin();
    for (std::map<UINT32, HashFacts>::const_iterator it = oldHashes.begin(); it != oldHashes.end(); ++it) {
        const HashFacts & hash = it->second;
        const HashFacts & hashNow = next->second;
        ++next;
        if (hash.mechanism == hashNow.mechanism
            && hash.result == IntegrityResults::Valid
            && hashNow.result == IntegrityResults::Invalid
            && !changeIn(hash.ranges))
            addEffect(BuildEffectKinds::BreaksHash, oldItem,
                      integrityMechanismToUString(hash.mechanism) + UString(" isn't right any more"));
    }
}

static const char* recoveryPathName(const UINT8 reason)
{
    switch (reason) {
        case RecoveryPathReasons::Descriptor:          return "Flash descriptor";
        case RecoveryPathReasons::MeRegion:            return "ME region";
        case RecoveryPathReasons::ResetVectorVolume:   return "Volume with the reset vector";
        case RecoveryPathReasons::Fit:                 return "FIT";
        case RecoveryPathReasons::Acm:                 return "ACM";
        case RecoveryPathReasons::AmdEmbeddedFirmware: return "AMD embedded firmware structure";
        case RecoveryPathReasons::AmdDirectory:        return "AMD directory";
        case RecoveryPathReasons::BootBlock:           return "Boot block";
        default:                                       return "Item";
    }
}

void EffectFinder::compareRecoveryPaths(const UModelIndex & index)
{
    const std::vector<ItemRecord> records = before.model.records(index, RecordKinds::RecoveryPath);
    const std::pair<UINT64, UINT64>* change = NULL;
    if (!records.empty())
        change = changeInItem(index);
    for (size_t i = 0; change && i < records.size(); i++) {
        RECOVERY_PATH_RECORD pathRecord = { };
        if (ByteReader(records[i].data).read(0, pathRecord))
            addEffect(BuildEffectKinds::RecoveryPath, index,
                      usprintf("%s on the recovery path changed at %llXh", recoveryPathName(pathRecord.reason),
                               (unsigned long long)change->first));
    }
    for (int i = 0; i < before.model.rowCount(index); i++)
        compareRecoveryPaths(before.model.index(i, 0, index));
}

// An item can have several messages of one number
void EffectFinder::compareMessages()
{
    std::map<MessagePlace, size_t> known;
    for (size_t i = 0; i < before.messages.size(); i++)
        known[placeOf(before.model, before.messages[i])] += 1;
    for (size_t i = 0; i < after.messages.size(); i++) {
        const Message & message = after.messages[i];
        size_t & left = known[placeOf(after.model, message)];
        if (left > 0)
            left -= 1;
        else if (message.level != MessageLevels::Info)
            addEffect(BuildEffectKinds::NewMessage, message.index, messageToUString(&after.model, message));
    }
}

// Goes through the items of both parents in the order of their offsets. All that differs in one parent is one
// effect, as a single wrong size can make hundreds of items disappear
void EffectFinder::compareItems(const UModelIndex & oldParent, const UModelIndex & newParent)
{
    UModelIndex firstItem;
    UINT32 count = 0;
    int oldRow = 0;
    int newRow = 0;
    while (oldRow < before.model.rowCount(oldParent) || newRow < after.model.rowCount(newParent)) {
        const UModelIndex oldItem = before.model.index(oldRow, 0, oldParent);
        const UModelIndex newItem = after.model.index(newRow, 0, newParent);
        // Behind the last item of one parent, all that is left is in the other
        const UINT64 oldOffset = oldItem.isValid() ? before.model.offset(oldItem) : UINT64_MAX;
        const UINT64 newOffset = newItem.isValid() ? after.model.offset(newItem) : UINT64_MAX;
        if (oldOffset <= newOffset)
            oldRow++;
        if (newOffset <= oldOffset)
            newRow++;
        if (oldOffset == newOffset && isSameKind(before.model, oldItem, after.model, newItem)) {
            compareHashes(oldItem, newItem);
            compareItems(oldItem, newItem);
            continue;
        }
        if (!firstItem.isValid() && oldOffset <= newOffset)
            firstItem = oldItem;
        count++;
    }
    if (count == 0)
        return;
    UString text("1 item differs");
    if (count > 1)
        text = usprintf("%u items differ", count);
    if (!firstItem.isValid())
        firstItem = oldParent;
    addEffect(BuildEffectKinds::OtherTree, firstItem, text);
}

std::vector<BuildEffect> EffectFinder::find()
{
    const UModelIndex root = before.model.index(0, 0);
    findChanges();
    findHashesOverChanges(root);
    compareRecoveryPaths(root);
    compareMessages();
    compareItems(UModelIndex(), UModelIndex());
    return effects;
}

std::vector<BuildEffect> effectsOf(const ParsedImage & before, const ParsedImage & after)
{
    return EffectFinder(before, after).find();
}
