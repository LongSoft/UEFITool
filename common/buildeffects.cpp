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
#include <cstring>
#include <map>
#include <set>
#include <utility>

#include "bytereader.h"
#include "formats/uefi/uefi_file.h"
#include "iteminfo.h"
#include "protectedranges.h"
#include "records.h"
#include "renewedhashes.h"
#include "resolver.h"
#include "types.h"
#include "utility.h"

namespace {

// A hash or signature with the item that holds it
struct HashFacts {
    UModelIndex holder;
    UINT32 group;
    UINT8 mechanism;
    UINT16 algorithm;
    UINT8 result;
    bool namesNoRange;
    ByteRanges covered;
    ByteRanges own; // The bytes of a signature itself
};

// What tells a hash from the others in either image: the place of its item, what it is, and the bytes it covers,
// or the name of what it covers as a whole. The content alone is for a hash whose item moved
typedef std::pair<std::pair<UINT8, UINT16>, std::pair<std::string, ByteRanges>> HashContent;
typedef std::pair<std::pair<UINT32, bool>, HashContent> HashIdentity;
typedef std::map<HashIdentity, std::vector<HashFacts>> HashesByIdentity;

// An address in an image, and where it leads
struct ReferenceFacts {
    UModelIndex source;
    ReferenceTarget target;
};

// The references of an image by their value, encoding and purpose
typedef std::pair<UINT64, std::pair<UINT8, UINT8>> ReferenceIdentity;
typedef std::map<ReferenceIdentity, std::vector<ReferenceFacts>> References;

// A message by its number and the place of its item, as the text can quote values that changed
typedef std::pair<UINT32, std::pair<bool, UINT32>> MessagePlace;

// The same by what the item is, for one that moved
typedef std::pair<UINT32, std::pair<std::pair<UINT8, UINT8>, UString>> MessageItem;

// A checksum that is wrong, with the item that has it
struct WrongChecksum {
    UModelIndex index;
    InfoLine line;
};

// The same by what its item is and by what it says
typedef std::pair<std::pair<std::pair<UINT8, UINT8>, UString>, std::pair<UString, UString>> ChecksumContent;
typedef std::pair<std::pair<UINT32, bool>, ChecksumContent> ChecksumIdentity;

// How a wrong checksum now is taken for one from before, in the order they are tried
namespace ChecksumMatches {
enum : UINT8 {
    Unchanged, // At the same place, with the same values
    Moved,     // At an item of the same kind, with the same values
    AtPlace,   // At the same place, with other values
    SameKind,  // At an item of the same kind
    Count
};
}

// How a message now is taken for one from before, in the order they are tried
namespace MessageMatches {
enum : UINT8 {
    Unchanged, // At the same place, which no byte of the change is in
    Moved,     // At an item of the same kind with the same bytes
    AtPlace,   // At the same place, where the item changed
    SameKind,  // At an item of the same kind
    Count
};
}

// Compares an image with the one a change made of it
class EffectFinder {
public:
    EffectFinder(const ParsedImage & imageBefore, const ParsedImage & imageAfter,
                 const std::vector<ItemPair> & newItems);
    std::vector<BuildEffect> find();

private:
    const ParsedImage & before;
    const ParsedImage & after;
    ByteRanges changes;                       // In order
    std::map<const void*, size_t> oldNumbers; // Of the items with new data, by item, counted from 1
    std::map<const void*, size_t> newNumbers;
    std::set<const void*> emptiedFiles;
    std::vector<BuildEffect> effects;
    std::map<UINT32, UModelIndex> storedHashes; // The items that hold the hashes of the old image, by group
    std::vector<UModelIndex> newHashHolders;    // Those with hashes that follow a change
    std::vector<RenewableHash> sharedHashes;    // Those of the old image that stand for several volumes
    std::vector<RenewableHash> growingHashes;   // Those whose range goes with the files of a volume
    // Of pairs of paddings, how many bytes at their ends are the same
    std::map<std::pair<const void*, const void*>, UINT32> sameEnds;

    void findChanges();
    const std::pair<UINT64, UINT64>* changeIn(const UINT64 start, const UINT64 end) const;
    bool firstChangedByte(const ByteRanges & ranges, UINT64 & place) const;
    bool firstChangedByteOf(const UModelIndex & index, UINT64 & place) const;
    void addEffect(const UINT8 kind, const UModelIndex & index, const UString & text, const UINT32 group = 0,
                   const UINT32 message = 0);
    bool hasSameChange(const ByteRanges & left, const ByteRanges & right) const;
    UString otherVolumeOf(const HashFacts & hash) const;
    bool findHashOverChange(const HashFacts & hash);
    void findDroppedHashes(const UModelIndex & index);
    void compareHash(const HashFacts & hash, const HashFacts* hashNow);
    HashFacts withNewRange(const HashFacts & hash) const;
    std::vector<bool> findRightHashes(const std::vector<HashFacts> & oldHashes,
                                      const std::vector<HashFacts> & newHashes) const;
    void compareHashes();
    void compareRoots();
    bool isAtNewHash(const UINT64 place) const;
    bool hasOnlyNewHashes(const UModelIndex & index) const;
    void compareRecoveryPaths(const UModelIndex & index);
    bool isUnchanged(const UModelIndex & oldItem, const UModelIndex & newItem) const;
    bool hasSameBytes(const UModelIndex & oldItem, const UModelIndex & newItem) const;
    bool takeMessage(const Message & message, const UINT8 match, const std::vector<size_t> & candidates,
                     std::vector<bool> & isTaken) const;
    void compareMessages();
    void compareItems(const UModelIndex & oldParent, const UModelIndex & newParent);
    bool isSameDataInPadding(const ReferenceTarget & oldTarget, const ReferenceTarget & newTarget);
    void compareReferences();
    void compareChecksums();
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

static MessageItem itemOf(const TreeModel & model, const Message & message)
{
    const std::pair<UINT8, UINT8> kind(model.type(message.index), model.subtype(message.index));
    return std::make_pair(message.number, std::make_pair(kind, model.name(message.index)));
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

EffectFinder::EffectFinder(const ParsedImage & imageBefore, const ParsedImage & imageAfter,
                           const std::vector<ItemPair> & newItems)
    : before(imageBefore),
      after(imageAfter)
{
    for (size_t i = 0; i < newItems.size(); i++) {
        if (!newItems[i].after.isValid()) {
            emptiedFiles.insert(newItems[i].before.internalPointer());
            continue;
        }
        size_t number = i + 1;
        if (newItems[i].before.isValid()) {
            // The new data for one item can be several
            size_t & oldNumber = oldNumbers[newItems[i].before.internalPointer()];
            if (oldNumber == 0)
                oldNumber = number;
            number = oldNumber;
        }
        newNumbers[newItems[i].after.internalPointer()] = number;
    }
}

void EffectFinder::addEffect(const UINT8 kind, const UModelIndex & index, const UString & text, const UINT32 group,
                             const UINT32 message)
{
    const BuildEffect effect = { kind, index, group, message, text };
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

// The first changed byte of the first of the ranges with a change, so a change that begins in front of it counts
// from its start
bool EffectFinder::firstChangedByte(const ByteRanges & ranges, UINT64 & place) const
{
    for (size_t i = 0; i < ranges.size(); i++) {
        const std::pair<UINT64, UINT64>* const change = changeIn(ranges[i].first, ranges[i].second);
        if (!change)
            continue;
        place = std::max(change->first, ranges[i].first);
        return true;
    }
    return false;
}

// Unpacked data has no bytes in the image
bool EffectFinder::firstChangedByteOf(const UModelIndex & index, UINT64 & place) const
{
    if (!before.model.inImage(index))
        return false;
    const std::vector<std::pair<UINT32, UINT32>> places = before.model.imageRanges(index);
    ByteRanges ranges;
    for (size_t i = 0; i < places.size(); i++)
        ranges.push_back(std::make_pair((UINT64)places[i].first, (UINT64)places[i].first + places[i].second));
    return firstChangedByte(ranges, place);
}

// Adds the hashes and signatures of an item and of those in it, in the order of the tree
static void collectHashes(const TreeModel & model, const UModelIndex & index, std::vector<HashFacts> & hashes)
{
    std::map<UINT32, HashFacts> groups;
    const std::vector<ItemRecord> records = model.records(index, RecordKinds::Integrity);
    for (size_t i = 0; i < records.size(); i++) {
        INTEGRITY_RECORD integrityRecord = { };
        if (!ByteReader(records[i].data).read(0, integrityRecord))
            continue;
        HashFacts & hash = groups[integrityRecord.group];
        hash.holder = index;
        hash.group = integrityRecord.group;
        hash.mechanism = integrityRecord.mechanism;
        hash.algorithm = integrityRecord.algorithm;
        hash.result = integrityRecord.result;
        hash.namesNoRange = hash.namesNoRange || integrityRecord.size == 0;
        const UINT64 start = integrityRecord.offset;
        hash.covered.push_back(std::make_pair(start, start + integrityRecord.size));
    }
    const std::vector<ItemRecord> blocks = model.records(index, RecordKinds::SignatureBlock);
    for (size_t i = 0; i < blocks.size(); i++) {
        SIGNATURE_BLOCK_RECORD blockRecord = { };
        if (!ByteReader(blocks[i].data).read(0, blockRecord))
            continue;
        const std::map<UINT32, HashFacts>::iterator hash = groups.find(blockRecord.group);
        const UINT64 start = blockRecord.offset;
        if (hash != groups.end())
            hash->second.own.push_back(std::make_pair(start, start + blockRecord.size));
    }
    for (std::map<UINT32, HashFacts>::const_iterator it = groups.begin(); it != groups.end(); ++it)
        hashes.push_back(it->second);
    for (int i = 0; i < model.rowCount(index); i++)
        collectHashes(model, model.index(i, 0, index), hashes);
}

// How much is known for a hash, the most for one that is right
static int rankOf(const HashFacts & hash)
{
    switch (hash.result) {
        case IntegrityResults::Valid:       return 2;
        case IntegrityResults::NotVerified: return 1;
        default:                            return 0;
    }
}

static bool isBetterKnown(const HashFacts & left, const HashFacts & right)
{
    return rankOf(left) > rankOf(right);
}

// The hash of a file of a CBFS is told by the name of the file, as it covers all data of it, however long they
// are. The one over the headers of the files covers all of them, wherever they are
static HashIdentity identityOf(const TreeModel & model, const HashFacts & hash)
{
    const std::pair<UINT32, bool> place(model.base(hash.holder), model.inImage(hash.holder));
    const std::pair<UINT8, UINT16> kind(hash.mechanism, hash.algorithm);
    std::pair<std::string, ByteRanges> covered(std::string(), hash.covered);
    if (hash.mechanism == IntegrityMechanisms::CbfsFileHash)
        covered = std::make_pair(uToUtf8(model.text(hash.holder)), ByteRanges());
    if (hash.mechanism == IntegrityMechanisms::CbfsHeadersHash)
        covered.second.clear();
    return std::make_pair(place, std::make_pair(kind, covered));
}

// The items that hold the hashes the parser knows the places of, by group. The records of what a hash covers can
// be on another item, such as the table around an entry
static void collectStoredHashes(const TreeModel & model, const UModelIndex & index,
                                std::map<UINT32, UModelIndex> & holders)
{
    const std::vector<ItemRecord> records = model.records(index, RecordKinds::StoredHash);
    for (size_t i = 0; i < records.size(); i++) {
        STORED_HASH_RECORD hashRecord = { };
        if (ByteReader(records[i].data).read(0, hashRecord))
            holders[hashRecord.group] = index;
    }
    for (int i = 0; i < model.rowCount(index); i++)
        collectStoredHashes(model, model.index(i, 0, index), holders);
}

// The hashes of one identity go from the best known to the wrong ones, to pair them with those of the other image
static HashesByIdentity byIdentity(const TreeModel & model, const std::vector<HashFacts> & hashes)
{
    HashesByIdentity found;
    for (size_t i = 0; i < hashes.size(); i++)
        found[identityOf(model, hashes[i])].push_back(hashes[i]);
    for (HashesByIdentity::iterator it = found.begin(); it != found.end(); ++it)
        std::stable_sort(it->second.begin(), it->second.end(), isBetterKnown);
    return found;
}

// Whether two places with the same bytes in the old image have the same ones in the new image
bool EffectFinder::hasSameChange(const ByteRanges & left, const ByteRanges & right) const
{
    for (size_t i = 0; i < left.size() && i < right.size(); i++) {
        const int size = (int)(left[i].second - left[i].first);
        if (after.bytes.mid((int)left[i].first, size) != after.bytes.mid((int)right[i].first, size))
            return false;
    }
    return left.size() == right.size();
}

// A hash that stands for several identical volumes follows a change to all of them, so the text names one that
// doesn't have it. Under a signature the hash can't follow at all, and the same change there wouldn't help
UString EffectFinder::otherVolumeOf(const HashFacts & hash) const
{
    for (size_t i = 0; i < sharedHashes.size(); i++) {
        const std::vector<ByteRanges> & volumes = sharedHashes[i].covered;
        if (sharedHashes[i].mechanism != hash.mechanism
            || std::find(volumes.begin(), volumes.end(), hash.covered) == volumes.end())
            continue;
        for (size_t k = 0; k < volumes.size(); k++) {
            if (!hasSameChange(hash.covered, volumes[k]))
                return usprintf(". It stands for the volume at %llXh too, which doesn't have this change",
                                (unsigned long long)volumes[k][0].first);
        }
    }
    return UString();
}

// Returns whether the change alone tells what becomes of a hash, and adds the effect then. The bytes of a
// signature can have room next to it, so the parser tells whether a change to them breaks it, unless it can't
// verify it
bool EffectFinder::findHashOverChange(const HashFacts & hash)
{
    UINT64 place = 0;
    UINT64 ownPlace = 0;
    const bool isCoveredChanged = firstChangedByte(hash.covered, place);
    const bool isOwnChanged = firstChangedByte(hash.own, ownPlace);
    const UString name = integrityMechanismToUString(hash.mechanism);
    UINT8 kind = BuildEffectKinds::MayBreakHash;
    UString text;
    if (isCoveredChanged) {
        text = usprintf(" covers the change at %llXh", (unsigned long long)place) + otherVolumeOf(hash);
        if (hash.result == IntegrityResults::Valid)
            kind = BuildEffectKinds::BreaksHash;
    }
    else if (hash.namesNoRange && !changes.empty())
        text = UString(" doesn't say what it covers");
    else if (isOwnChanged && hash.result == IntegrityResults::NotVerified)
        text = usprintf(" itself changed at %llXh", (unsigned long long)ownPlace);
    else
        return false;
    // One that was wrong already can't break
    if (hash.result != IntegrityResults::Invalid)
        addEffect(kind, hash.holder, name + text, hash.group);
    return true;
}

void EffectFinder::findDroppedHashes(const UModelIndex & index)
{
    if (hasDroppedRecords(&before.model, index))
        addEffect(BuildEffectKinds::MayBreakHash, index,
                  UString("Hashes left out of the list, as there are too many, can cover the change"));
    for (int i = 0; i < before.model.rowCount(index); i++)
        findDroppedHashes(before.model.index(i, 0, index));
}

// What the parser says about a hash after the change, if it finds it at all
void EffectFinder::compareHash(const HashFacts & hash, const HashFacts* const hashNow)
{
    const bool wasRight = hash.result == IntegrityResults::Valid;
    const UString name = integrityMechanismToUString(hash.mechanism);
    if (hash.result == IntegrityResults::Invalid || (hashNow && rankOf(*hashNow) >= rankOf(hash)))
        return;
    if (hashNow && hashNow->result == IntegrityResults::NotVerified) {
        addEffect(BuildEffectKinds::MayBreakHash, hash.holder, name + UString(" can't be verified any more"),
                  hash.group);
        return;
    }
    UINT8 kind = BuildEffectKinds::BreaksHash;
    if (!wasRight)
        kind = BuildEffectKinds::MayBreakHash;
    UString text(" isn't found any more");
    if (hashNow)
        text = UString(" is wrong now");
    addEffect(kind, hash.holder, name + text, hash.group);
}

// The hash with the range that it has to have in the new image
HashFacts EffectFinder::withNewRange(const HashFacts & hash) const
{
    HashFacts expected = hash;
    for (size_t i = 0; i < growingHashes.size(); i++) {
        if (growingHashes[i].mechanism == hash.mechanism && growingHashes[i].covered[0] == hash.covered)
            expected.covered = coveredIn(growingHashes[i], after.bytes)[0];
    }
    return expected;
}

// Which of the stored hashes are as right as before, each with one of the new image. Those that stayed at their
// place go first, and a hash whose item moved gets one of the others. A signature isn't among them: that it is
// right again says nothing about whose it is
std::vector<bool> EffectFinder::findRightHashes(const std::vector<HashFacts> & oldHashes,
                                                const std::vector<HashFacts> & newHashes) const
{
    std::map<HashIdentity, UINT32> rightAtPlace;
    std::map<HashContent, UINT32> rightAnywhere;
    for (size_t i = 0; i < newHashes.size(); i++) {
        if (newHashes[i].result != IntegrityResults::Valid)
            continue;
        const HashIdentity identity = identityOf(after.model, newHashes[i]);
        rightAtPlace[identity]++;
        rightAnywhere[identity.second]++;
    }
    std::vector<bool> isRight(oldHashes.size(), false);
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < oldHashes.size(); i++) {
            const HashFacts & hash = oldHashes[i];
            const bool wasRight = hash.result == IntegrityResults::Valid && storedHashes.count(hash.group) > 0;
            if (!wasRight || isRight[i])
                continue;
            const HashIdentity identity = identityOf(before.model, withNewRange(hash));
            UINT32 & others = rightAnywhere[identity.second];
            UINT32 & same = rightAtPlace[identity];
            if (others == 0 || (pass == 0 && same == 0))
                continue;
            others--;
            if (pass == 0)
                same--;
            isRight[i] = true;
        }
    }
    return isRight;
}

// A hash also breaks when its stored value changes, and only the parser knows where that lies. Some formats have
// no record of a hash that is wrong, so one that is gone is broken too. Those over a change are told as that
void EffectFinder::compareHashes()
{
    std::vector<HashFacts> oldHashes;
    std::vector<HashFacts> newHashes;
    collectHashes(before.model, before.model.index(0, 0), oldHashes);
    collectHashes(after.model, after.model.index(0, 0), newHashes);
    const std::vector<RenewableHash> renewable = renewableHashes(&before.model);
    for (size_t i = 0; i < renewable.size(); i++) {
        if (renewable[i].covered.size() > 1)
            sharedHashes.push_back(renewable[i]);
        if (renewable[i].endsBehindFiles)
            growingHashes.push_back(renewable[i]);
    }
    collectStoredHashes(before.model, before.model.index(0, 0), storedHashes);
    std::vector<HashFacts> hashes;
    const std::vector<bool> isRight = findRightHashes(oldHashes, newHashes);
    for (size_t i = 0; i < oldHashes.size(); i++) {
        // It went away with all that it covers
        const bool isGone = oldHashes[i].mechanism == IntegrityMechanisms::CbfsFileHash
            && emptiedFiles.count(oldHashes[i].holder.internalPointer()) > 0;
        if (isGone)
            continue;
        UINT64 place = 0;
        // New headers of files in a CBFS can lie where this hash covered nothing before
        const bool hasNewRanges = oldHashes[i].mechanism == IntegrityMechanisms::CbfsHeadersHash;
        if (isRight[i] && (hasNewRanges || firstChangedByte(oldHashes[i].covered, place)))
            newHashHolders.push_back(storedHashes[oldHashes[i].group]);
        if (!isRight[i] && !findHashOverChange(oldHashes[i]))
            hashes.push_back(oldHashes[i]);
    }
    const HashesByIdentity known = byIdentity(before.model, hashes);
    const HashesByIdentity found = byIdentity(after.model, newHashes);
    for (HashesByIdentity::const_iterator it = known.begin(); it != known.end(); ++it) {
        const HashesByIdentity::const_iterator same = found.find(it->first);
        for (size_t i = 0; i < it->second.size(); i++) {
            const HashFacts* hashNow = NULL;
            if (same != found.end() && i < same->second.size())
                hashNow = &same->second[i];
            compareHash(it->second[i], hashNow);
        }
    }
}

// The root certificates of an image, by the place of the item with the signature and by the signer
typedef std::pair<UINT32, UINT8> RootPlace;
struct RootCertificate {
    UModelIndex holder;
    std::string content; // The record with the hash
};

static void collectRoots(const TreeModel & model, const UModelIndex & index,
                         std::map<RootPlace, RootCertificate> & roots)
{
    const std::vector<ItemRecord> records = model.records(index, RecordKinds::RootCertificate);
    for (size_t i = 0; i < records.size(); i++) {
        ROOT_CERTIFICATE_RECORD rootRecord = { };
        if (!ByteReader(records[i].data).read(0, rootRecord))
            continue;
        const UByteArray & data = records[i].data;
        const RootCertificate root = { index, std::string(data.constData(), (size_t)data.size()) };
        roots[RootPlace(model.base(index), rootRecord.signer)] = root;
    }
    for (int i = 0; i < model.rowCount(index); i++)
        collectRoots(model, model.index(i, 0, index), roots);
}

// Nothing in an image vouches for a root certificate, so with another one all signatures can still be right. One
// that isn't there any more has lost its signature too, which the hashes tell
void EffectFinder::compareRoots()
{
    std::map<RootPlace, RootCertificate> oldRoots;
    std::map<RootPlace, RootCertificate> newRoots;
    collectRoots(before.model, before.model.index(0, 0), oldRoots);
    collectRoots(after.model, after.model.index(0, 0), newRoots);
    for (std::map<RootPlace, RootCertificate>::const_iterator it = oldRoots.begin(); it != oldRoots.end(); ++it) {
        const std::map<RootPlace, RootCertificate>::const_iterator now = newRoots.find(it->first);
        if (now != newRoots.end() && now->second.content != it->second.content)
            addEffect(BuildEffectKinds::MayBreakHash, it->second.holder,
                      UString("The root certificate is another one now. Devices with the hash of the old one in "
                              "their fuses refuse the image"));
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

// Whether a place lies in an item with a new hash, or in the header of its file, whose checksum follows. An item
// with new data has changes of its own
bool EffectFinder::isAtNewHash(const UINT64 place) const
{
    const UModelIndex item = before.model.findByBase((UINT32)place);
    for (size_t i = 0; i < newHashHolders.size(); i++) {
        UModelIndex holder = newHashHolders[i];
        while (holder.isValid() && holder != item && before.model.type(holder) != Types::File)
            holder = before.model.parent(holder);
        if (holder.isValid() && holder == item && oldNumbers.count(item.internalPointer()) == 0)
            return true;
    }
    return false;
}

bool EffectFinder::hasOnlyNewHashes(const UModelIndex & index) const
{
    if (newHashHolders.empty())
        return false;
    const std::vector<std::pair<UINT32, UINT32>> places = before.model.imageRanges(index);
    for (size_t i = 0; i < places.size(); i++) {
        UINT64 start = places[i].first;
        const UINT64 end = start + places[i].second;
        const std::pair<UINT64, UINT64>* change = changeIn(start, end);
        while (change) {
            if (!isAtNewHash(std::max(start, change->first)))
                return false;
            start = change->second;
            change = changeIn(start, end);
        }
    }
    return true;
}

void EffectFinder::compareRecoveryPaths(const UModelIndex & index)
{
    const std::vector<ItemRecord> records = before.model.records(index, RecordKinds::RecoveryPath);
    UINT64 place = 0;
    const bool isChanged = !records.empty() && firstChangedByteOf(index, place);
    for (size_t i = 0; isChanged && i < records.size(); i++) {
        RECOVERY_PATH_RECORD pathRecord = { };
        if (!ByteReader(records[i].data).read(0, pathRecord))
            continue;
        UString text = usprintf("%s on the recovery path changed at %llXh", recoveryPathName(pathRecord.reason),
                                (unsigned long long)place);
        if (hasOnlyNewHashes(index))
            text += UString(", as a hash in it was calculated anew");
        addEffect(BuildEffectKinds::RecoveryPath, index, text);
    }
    for (int i = 0; i < before.model.rowCount(index); i++)
        compareRecoveryPaths(before.model.index(i, 0, index));
}

// Whether the item of an old message is still there: of the same kind, and its place in the image has no change
bool EffectFinder::isUnchanged(const UModelIndex & oldItem, const UModelIndex & newItem) const
{
    UModelIndex holder = oldItem;
    while (holder.isValid() && !before.model.inImage(holder))
        holder = before.model.parent(holder);
    const UINT64 start = before.model.base(holder);
    const UINT64 size =
        (UINT64)before.model.headerSize(holder) + before.model.bodySize(holder) + before.model.tailSize(holder);
    return isSameKind(before.model, oldItem, after.model, newItem) && changeIn(start, start + size) == NULL;
}

// Whether an item has the same bytes as one from before, wherever it is now
bool EffectFinder::hasSameBytes(const UModelIndex & oldItem, const UModelIndex & newItem) const
{
    if (!isSameKind(before.model, oldItem, after.model, newItem))
        return false;
    const bool isInImages = before.model.inImage(oldItem) && after.model.inImage(newItem);
    if (!isInImages) {
        return before.model.header(oldItem) == after.model.header(newItem)
            && before.model.body(oldItem) == after.model.body(newItem)
            && before.model.tail(oldItem) == after.model.tail(newItem);
    }
    const UINT64 size =
        (UINT64)before.model.headerSize(oldItem) + before.model.bodySize(oldItem) + before.model.tailSize(oldItem);
    const UINT64 oldStart = before.model.base(oldItem);
    const UINT64 newStart = after.model.base(newItem);
    const bool fits =
        oldStart + size <= (UINT64)before.bytes.size() && newStart + size <= (UINT64)after.bytes.size();
    return fits
        && memcmp(before.bytes.constData() + oldStart, after.bytes.constData() + newStart, (size_t)size) == 0;
}

// The number of the change that an item, or one around it, has its data from. 0 if it is from none
static size_t changeNumber(const TreeModel & model, const std::map<const void*, size_t> & numbers,
                           const UModelIndex & index)
{
    for (UModelIndex item = index; item.isValid() && !numbers.empty(); item = model.parent(item)) {
        const std::map<const void*, size_t>::const_iterator found = numbers.find(item.internalPointer());
        if (found != numbers.end())
            return found->second;
    }
    return 0;
}

// Takes the first message from before that is still left and that a message now is, by one way of matching them
bool EffectFinder::takeMessage(const Message & message, const UINT8 match, const std::vector<size_t> & candidates,
                               std::vector<bool> & isTaken) const
{
    const size_t number = changeNumber(after.model, newNumbers, message.index);
    for (size_t i = 0; i < candidates.size(); i++) {
        const UModelIndex & oldItem = before.messages[candidates[i]].index;
        if (isTaken[candidates[i]] || changeNumber(before.model, oldNumbers, oldItem) != number)
            continue;
        bool isMatch = true;
        if (match == MessageMatches::Unchanged)
            isMatch = isUnchanged(oldItem, message.index);
        else if (match == MessageMatches::Moved)
            isMatch = hasSameBytes(oldItem, message.index);
        if (isMatch) {
            isTaken[candidates[i]] = true;
            return true;
        }
    }
    return false;
}

// An item can have several messages of one number, and more than one item can have the same name. The items that
// are as they were come first, then those that moved, so that a copy that takes the place of an item that moved
// doesn't take its messages too
void EffectFinder::compareMessages()
{
    std::map<MessagePlace, std::vector<size_t>> byPlace;
    std::map<MessageItem, std::vector<size_t>> byItem;
    for (size_t i = 0; i < before.messages.size(); i++) {
        byPlace[placeOf(before.model, before.messages[i])].push_back(i);
        byItem[itemOf(before.model, before.messages[i])].push_back(i);
    }
    std::vector<bool> isTaken(before.messages.size(), false);
    std::vector<size_t> left;
    for (size_t i = 0; i < after.messages.size(); i++) {
        if (after.messages[i].level != MessageLevels::Info)
            left.push_back(i);
    }
    const std::vector<size_t> none;
    for (UINT8 match = 0; match < MessageMatches::Count; match++) {
        const bool isByPlace = match == MessageMatches::Unchanged || match == MessageMatches::AtPlace;
        std::vector<size_t> unmatched;
        for (size_t i = 0; i < left.size(); i++) {
            const Message & message = after.messages[left[i]];
            const std::vector<size_t>* candidates = &none;
            const std::map<MessagePlace, std::vector<size_t>>::const_iterator place =
                byPlace.find(placeOf(after.model, message));
            const std::map<MessageItem, std::vector<size_t>>::const_iterator item =
                byItem.find(itemOf(after.model, message));
            if (isByPlace && place != byPlace.end())
                candidates = &place->second;
            else if (!isByPlace && item != byItem.end())
                candidates = &item->second;
            if (!takeMessage(message, match, *candidates, isTaken))
                unmatched.push_back(left[i]);
        }
        left.swap(unmatched);
    }
    for (size_t i = 0; i < left.size(); i++) {
        const Message & message = after.messages[left[i]];
        // Items can have come in front of its item since the parser added it
        addEffect(BuildEffectKinds::NewMessage, after.model.updatedIndex(&message.index),
                  messageToUString(&after.model, message), 0, message.number);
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

static void collectReferences(const TreeModel & model, const UModelIndex & index, References & references)
{
    const std::vector<ItemRecord> records = model.records(index, RecordKinds::Reference);
    for (size_t i = 0; i < records.size(); i++) {
        REFERENCE_RECORD reference = { };
        ReferenceFacts facts = { index, ReferenceTarget() };
        if (!ByteReader(records[i].data).read(0, reference)
            || !resolveReference(&model, index, reference, facts.target))
            continue;
        const ReferenceIdentity identity(reference.value, std::make_pair(reference.encoding, reference.purpose));
        references[identity].push_back(facts);
    }
    for (int i = 0; i < model.rowCount(index); i++)
        collectReferences(model, model.index(i, 0, index), references);
}

static UString targetToUString(const TreeModel & model, const ReferenceTarget & target)
{
    const UString name = UString("\"") + model.name(target.item) + UString("\"");
    if (target.offset == 0)
        return UString("to ") + name;
    return UString("into ") + name + usprintf(" at %Xh", target.offset);
}

// Whether two items are the same kind of empty place, such as the free space of a volume, or a padding or pad file
// of one byte for microcode updates that are added later
static bool areEmptyPlaces(const TreeModel & oldModel, const UModelIndex & oldItem, const TreeModel & newModel,
                           const UModelIndex & newItem)
{
    const UINT8 type = oldModel.type(oldItem);
    const UINT8 subtype = oldModel.subtype(oldItem);
    if (type != newModel.type(newItem) || subtype != newModel.subtype(newItem))
        return false;
    if (type == Types::File && subtype == EFI_FV_FILETYPE_PAD)
        return isEmptyPlace(oldModel.body(oldItem)) && isEmptyPlace(newModel.body(newItem));
    return type == Types::FreeSpace
        || (type == Types::Padding && (subtype == Subtypes::OnePadding || subtype == Subtypes::ZeroPadding));
}

static UINT32 sizeOfSameEnd(const UByteArray & first, const UByteArray & second)
{
    const int limit = std::min(first.size(), second.size());
    int size = 0;
    while (size < limit && first.at(first.size() - 1 - size) == second.at(second.size() - 1 - size))
        size++;
    return (UINT32)size;
}

// Whether an address leads to the same bytes of unknown data, which are one item with the room in front of them.
// That room can get another size, and then the address leads to another offset in the item. Any number of
// addresses can lead into the same padding, so its bytes are only compared once
bool EffectFinder::isSameDataInPadding(const ReferenceTarget & oldTarget, const ReferenceTarget & newTarget)
{
    if (before.model.type(oldTarget.item) != Types::Padding || after.model.type(newTarget.item) != Types::Padding)
        return false;
    const UINT32 rest = before.model.fullSize(oldTarget.item) - oldTarget.offset;
    if (rest != after.model.fullSize(newTarget.item) - newTarget.offset)
        return false;
    const std::pair<const void*, const void*> items(oldTarget.item.internalPointer(),
                                                    newTarget.item.internalPointer());
    if (sameEnds.count(items) == 0)
        sameEnds[items] = sizeOfSameEnd(before.model.full(oldTarget.item), after.model.full(newTarget.item));
    return rest <= sameEnds[items];
}

// An address that nobody changed has to lead to what it led to. The parser itself only notices some of those that
// don't
void EffectFinder::compareReferences()
{
    References oldReferences;
    References newReferences;
    collectReferences(before.model, before.model.index(0, 0), oldReferences);
    collectReferences(after.model, after.model.index(0, 0), newReferences);
    for (References::const_iterator it = oldReferences.begin(); it != oldReferences.end(); ++it) {
        const std::vector<ReferenceFacts> & now = newReferences[it->first];
        for (size_t i = 0; i < std::min(it->second.size(), now.size()); i++) {
            const ReferenceTarget & oldTarget = it->second[i].target;
            const ReferenceTarget & newTarget = now[i].target;
            if (oldTarget.offset == newTarget.offset
                && before.model.type(oldTarget.item) == after.model.type(newTarget.item)
                && before.model.subtype(oldTarget.item) == after.model.subtype(newTarget.item)
                && before.model.name(oldTarget.item) == after.model.name(newTarget.item))
                continue;
            // An empty place holds nothing an address could lead to, wherever it starts
            if (areEmptyPlaces(before.model, oldTarget.item, after.model, newTarget.item)
                || isSameDataInPadding(oldTarget, newTarget))
                continue;
            addEffect(BuildEffectKinds::OtherTarget, it->second[i].source,
                      usprintf("Address %llXh led ", (unsigned long long)it->first.first)
                          + targetToUString(before.model, oldTarget)
                          + UString(", and leads ")
                          + targetToUString(after.model, newTarget)
                          + UString(" now"));
        }
    }
}

static void collectWrongChecksums(const TreeModel & model, const UModelIndex & index,
                                  std::vector<WrongChecksum> & checksums)
{
    const std::vector<InfoLine> lines = wrongChecksums(model.info(index));
    for (size_t i = 0; i < lines.size(); i++) {
        const WrongChecksum checksum = { index, lines[i] };
        checksums.push_back(checksum);
    }
    for (int i = 0; i < model.rowCount(index); i++)
        collectWrongChecksums(model, model.index(i, 0, index), checksums);
}

// Has only what such a match compares
static ChecksumIdentity identityOf(const TreeModel & model, const WrongChecksum & checksum, const UINT8 match)
{
    const UModelIndex & index = checksum.index;
    UString value;
    if (match == ChecksumMatches::Unchanged || match == ChecksumMatches::Moved)
        value = checksum.line.value;
    std::pair<UINT32, bool> place;
    if (match == ChecksumMatches::Unchanged || match == ChecksumMatches::AtPlace)
        place = std::make_pair(model.base(index), model.inImage(index));
    return std::make_pair(
        place,
        std::make_pair(std::make_pair(std::make_pair(model.type(index), model.subtype(index)), model.name(index)),
                       std::make_pair(checksum.line.label, value)));
}

// Leaves out those checksums that were wrong before, each for one of them
static void leaveOutKnown(const ParsedImage & before, const ParsedImage & after, const UINT8 match,
                          std::vector<WrongChecksum> & oldOnes, std::vector<WrongChecksum> & newOnes)
{
    std::map<ChecksumIdentity, std::vector<size_t>> known;
    for (size_t i = oldOnes.size(); i > 0; i--)
        known[identityOf(before.model, oldOnes[i - 1], match)].push_back(i - 1);
    std::vector<bool> isTaken(oldOnes.size(), false);
    std::vector<WrongChecksum> oldLeft;
    std::vector<WrongChecksum> newLeft;
    for (size_t i = 0; i < newOnes.size(); i++) {
        std::vector<size_t> & same = known[identityOf(after.model, newOnes[i], match)];
        if (same.empty()) {
            newLeft.push_back(newOnes[i]);
            continue;
        }
        isTaken[same.back()] = true;
        same.pop_back();
    }
    for (size_t i = 0; i < oldOnes.size(); i++) {
        if (!isTaken[i])
            oldLeft.push_back(oldOnes[i]);
    }
    oldOnes.swap(oldLeft);
    newOnes.swap(newLeft);
}

// Those that say the same as before come first, so that one that is wrong with other values now isn't taken for
// the one of another item. Where the parser has a message too, that is enough
void EffectFinder::compareChecksums()
{
    std::vector<WrongChecksum> oldOnes;
    std::vector<WrongChecksum> newOnes;
    collectWrongChecksums(before.model, before.model.index(0, 0), oldOnes);
    collectWrongChecksums(after.model, after.model.index(0, 0), newOnes);
    for (UINT8 match = 0; match < ChecksumMatches::Count; match++)
        leaveOutKnown(before, after, match, oldOnes, newOnes);
    std::set<const void*> withMessages;
    for (size_t i = 0; i < effects.size(); i++) {
        if (effects[i].kind == BuildEffectKinds::NewMessage)
            withMessages.insert(effects[i].index.internalPointer());
    }
    for (size_t i = 0; i < newOnes.size(); i++) {
        const UModelIndex & index = newOnes[i].index;
        if (withMessages.count(index.internalPointer()) > 0)
            continue;
        addEffect(BuildEffectKinds::WrongChecksum, index,
                  newOnes[i].line.label
                      + UString(" of \"")
                      + after.model.name(index)
                      + UString("\": ")
                      + newOnes[i].line.value);
    }
}

std::vector<BuildEffect> EffectFinder::find()
{
    const UModelIndex root = before.model.index(0, 0);
    findChanges();
    compareHashes();
    compareRoots();
    if (!changes.empty())
        findDroppedHashes(root);
    compareRecoveryPaths(root);
    compareMessages();
    compareItems(UModelIndex(), UModelIndex());
    compareReferences();
    compareChecksums();
    return effects;
}

std::vector<BuildEffect> effectsOf(const ParsedImage & before, const ParsedImage & after,
                                   const std::vector<ItemPair> & newItems)
{
    return EffectFinder(before, after, newItems).find();
}
