/* renewedhashes.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "renewedhashes.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

#include "bytereader.h"
#include "formats/ami/ami_hash_file.h"
#include "formats/coreboot/coreboot_cbfs.h"
#include "formats/intel/intel_flash_descriptor.h"
#include "records.h"
#include "types.h"
#include "utility.h"

// What the records of one hash or signature say
struct RecordGroup {
    UINT8 mechanism;
    UINT8 result;
    ByteRanges covered;
    ByteRanges own; // The bytes of a signature, which can't change either
};

struct FoundHashes {
    std::map<UINT32, RecordGroup> groups;
    std::vector<std::pair<UModelIndex, STORED_HASH_RECORD>> stored;
    std::set<UINT64> biosEnds; // Of all copies of the BIOS or of its boot block
    bool isComplete;
};

// The hashes of one item for the same bytes, which are made anew together or not at all
struct StoredEntry {
    std::vector<RenewableHash> hashes;
    std::set<UINT32> groups; // One for each volume the entry stands for
    ByteRanges places;       // Of the hashes in the image, and the same ones in copies of their volume
};

// Counts how many ranges have some of the bytes in a place
class CoverCounter {
public:
    void add(const ByteRanges & ranges)
    {
        for (size_t i = 0; i < ranges.size(); i++) {
            if (ranges[i].first >= ranges[i].second)
                continue;
            starts.push_back(ranges[i].first);
            ends.push_back(ranges[i].second);
        }
    }
    void sort()
    {
        std::sort(starts.begin(), starts.end());
        std::sort(ends.begin(), ends.end());
    }
    // All that start in front of its end, but for those that end in front of it
    size_t countOver(const std::pair<UINT64, UINT64> & place) const
    {
        const size_t begun = std::lower_bound(starts.begin(), starts.end(), place.second) - starts.begin();
        const size_t ended = std::upper_bound(ends.begin(), ends.end(), place.first) - ends.begin();
        return begun - ended;
    }

private:
    std::vector<UINT64> starts;
    std::vector<UINT64> ends;
};

static void collectRecords(const TreeModel* model, const UModelIndex & index, FoundHashes & found)
{
    const std::vector<ItemRecord> records = model->records(index);
    for (size_t i = 0; i < records.size(); i++) {
        const ByteReader reader(records[i].data);
        INTEGRITY_RECORD integrityRecord = { };
        SIGNATURE_BLOCK_RECORD blockRecord = { };
        STORED_HASH_RECORD hashRecord = { };
        if (records[i].kind == RecordKinds::Integrity && reader.read(0, integrityRecord)) {
            RecordGroup & group = found.groups[integrityRecord.group];
            group.mechanism = integrityRecord.mechanism;
            group.result = integrityRecord.result;
            const UINT64 start = integrityRecord.offset;
            group.covered.push_back(std::make_pair(start, start + integrityRecord.size));
        }
        else if (records[i].kind == RecordKinds::SignatureBlock && reader.read(0, blockRecord)) {
            const UINT64 start = blockRecord.offset;
            found.groups[blockRecord.group].own.push_back(std::make_pair(start, start + blockRecord.size));
        }
        else if (records[i].kind == RecordKinds::StoredHash && reader.read(0, hashRecord))
            found.stored.push_back(std::make_pair(index, hashRecord));
    }
    if (hasDroppedRecords(model, index))
        found.isComplete = false;
    if (isVolumeTopFile(model, index) && model->inImage(index))
        found.biosEnds.insert((UINT64)model->base(index) + model->fullSize(index));
    for (int i = 0; i < model->rowCount(index); i++)
        collectRecords(model, model->index(i, 0, index), found);
}

// Adds the same places in the copies of the volume around an item. Firmware checks a copy as the volume itself
// before it runs it, so a hash in one of them can't change where a signature covers the other one
static void addPlacesInCopies(const TreeModel* model, const UModelIndex & holder, ByteRanges & places)
{
    const size_t count = places.size();
    for (UModelIndex volume = holder; volume.isValid(); volume = model->parent(volume)) {
        const UINT64 start = model->base(volume);
        const UINT64 end = start + model->fullSize(volume);
        const std::vector<ItemRecord> copies = model->records(volume, RecordKinds::VolumeCopy);
        for (size_t i = 0; i < copies.size(); i++) {
            VOLUME_COPY_RECORD copyRecord = { };
            if (!ByteReader(copies[i].data).read(0, copyRecord))
                continue;
            for (size_t k = 0; k < count; k++) {
                const std::pair<UINT64, UINT64> place = places[k];
                if (place.first >= start && place.second <= end)
                    places.push_back(std::make_pair(place.first - start + copyRecord.base,
                                                    place.second - start + copyRecord.base));
            }
        }
    }
}

// Adds the same places in the other copies of the boot block. The chipset or the firmware can put one in the place
// of another, and then what covers a place there covers it in both. A copy goes back from its end as far as the
// next one ends from there
static void addPlacesInBootBlocks(const std::set<UINT64> & biosEnds, ByteRanges & places)
{
    const size_t count = places.size();
    for (size_t i = 0; i < count; i++) {
        const std::pair<UINT64, UINT64> place = places[i];
        const std::set<UINT64>::const_iterator own = biosEnds.lower_bound(place.second);
        if (own == biosEnds.end())
            continue;
        const UINT64 toEnd = *own - place.first;
        for (std::set<UINT64>::const_iterator other = biosEnds.begin(); other != biosEnds.end(); ++other) {
            const UINT64 apart = std::max(*own, *other) - std::min(*own, *other);
            if (toEnd <= apart && toEnd <= *other)
                places.push_back(std::make_pair(*other - toEnd, *other - toEnd + place.second - place.first));
        }
    }
}

// The hash of each place, with all the groups it has a record for
typedef std::map<std::pair<const void*, UINT32>, std::vector<size_t>> PlacesOfHashes;

// Finds out whether a hash of AMI's goes over a volume up to where the tool ends it, and where that volume begins.
// The range can begin behind the first files. Others keep the range they have
static void findVolumeEndedByAmi(const TreeModel* model, RenewableHash & hash)
{
    const UModelIndex root = model->index(0, 0);
    if (hash.mechanism != IntegrityMechanisms::AmiV2 || hash.covered[0].size() != 1 || model->headerSize(root) > 0)
        return;
    const std::pair<UINT64, UINT64> & range = hash.covered[0][0];
    UModelIndex volume = model->findByBase((UINT32)range.first);
    if (volume.isValid() && model->type(volume) != Types::Volume)
        volume = model->findParentOfType(volume, Types::Volume);
    if (!volume.isValid() || !model->inImage(volume))
        return;
    hash.volumeStart = model->base(volume);
    hash.endsBehindFiles = endOfAmiHashedVolume(model->body(root), hash.volumeStart) == range.second;
}

// The entries whose hashes are all right and lie in the image. One in packed data would need its file packed again
static std::vector<StoredEntry> rightEntries(const TreeModel* model, const FoundHashes & found)
{
    PlacesOfHashes byPlace;
    std::vector<std::pair<const void*, UINT32>> order;
    for (size_t i = 0; i < found.stored.size(); i++) {
        const std::pair<const void*, UINT32> place(found.stored[i].first.internalPointer(),
                                                   found.stored[i].second.offset);
        if (byPlace[place].empty())
            order.push_back(place);
        byPlace[place].push_back(i);
    }
    std::vector<StoredEntry> entries;
    std::map<std::pair<const void*, std::set<UINT32>>, size_t> known;
    for (size_t i = 0; i < order.size(); i++) {
        const std::vector<size_t> & records = byPlace[order[i]];
        const UModelIndex & holder = found.stored[records[0]].first;
        const STORED_HASH_RECORD & first = found.stored[records[0]].second;
        RenewableHash hash = {
            holder, first.offset,          first.algorithm, first.form, 0, std::vector<ByteRanges>(), 0, false,
            0,      HASHED_REGION_RECORD()
        };
        std::set<UINT32> groups;
        bool isRight = model->inImage(holder);
        for (size_t k = 0; k < records.size(); k++) {
            const UINT32 number = found.stored[records[k]].second.group;
            const std::map<UINT32, RecordGroup>::const_iterator group = found.groups.find(number);
            if (group == found.groups.end() || group->second.result != IntegrityResults::Valid) {
                isRight = false;
                break;
            }
            hash.mechanism = group->second.mechanism;
            hash.covered.push_back(group->second.covered);
            groups.insert(number);
        }
        if (isRight && hash.form == StoredHashForms::CbfsHeaders)
            isRight = findCbfsWithHeaders(model, hash.covered[0], hash.cbfsStart);
        if (isRight && hash.form == StoredHashForms::ErasedGaps)
            isRight = model->record(holder, hash.region);
        if (!isRight)
            continue;
        findVolumeEndedByAmi(model, hash);
        const std::pair<const void*, std::set<UINT32>> key(order[i].first, groups);
        if (known.count(key) == 0) {
            known[key] = entries.size();
            entries.push_back(StoredEntry());
            entries.back().groups = groups;
        }
        StoredEntry & entry = entries[known[key]];
        entry.hashes.push_back(hash);
        UINT32 size = (UINT32)hashOf(hash.algorithm, UByteArray()).size();
        if (hash.endsBehindFiles)
            size = sizeof(AMI_HASH_FILE_RANGE);
        ByteRanges places = placesOf(model, holder, hash.offset, size);
        addPlacesInCopies(model, holder, places);
        addPlacesInBootBlocks(found.biosEnds, places);
        entry.places.insert(entry.places.end(), places.begin(), places.end());
    }
    return entries;
}

// Whether nothing but the entry itself has some of its bytes
static bool isFree(const StoredEntry & entry, const CoverCounter & covers, const CoverCounter & own)
{
    for (size_t i = 0; i < entry.places.size(); i++) {
        if (covers.countOver(entry.places[i]) != own.countOver(entry.places[i]))
            return false;
    }
    return true;
}

static void addGroup(const RecordGroup & group, CoverCounter & counter)
{
    counter.add(group.covered);
    counter.add(group.own);
}

// A flash descriptor lies under its hash as a whole, so what covers all of it breaks with any change to it. Such a
// signature has nothing left to lose, and the descriptor still needs its hash. Adds these to what doesn't keep one
static void addCoversOfDescriptor(const std::map<UINT32, RecordGroup> & groups, const StoredEntry & entry,
                                  CoverCounter & counter)
{
    const std::pair<UINT64, UINT64> & descriptor = entry.hashes[0].covered[0][0];
    for (std::map<UINT32, RecordGroup>::const_iterator it = groups.begin(); it != groups.end(); ++it) {
        if (it->second.result == IntegrityResults::Invalid || entry.groups.count(it->first) > 0)
            continue;
        const ByteRanges covered = joined(it->second.covered);
        for (size_t i = 0; i < covered.size(); i++) {
            if (covered[i].first <= descriptor.first && covered[i].second >= descriptor.second)
                addGroup(it->second, counter);
        }
    }
}

// The hash of a segment lies in a table that is signed. A device without a root's hash in its fuses can start with
// a broken signature, and a wrong hash is of no use anywhere. So the signatures of the table don't keep the hash,
// and neither do those that cover the whole segment, as they break with any change to it
static void addSignaturesOfSegment(const std::map<UINT32, RecordGroup> & groups, const StoredEntry & entry,
                                   CoverCounter & counter)
{
    const std::pair<UINT64, UINT64> & segment = entry.hashes[0].covered[0][0];
    for (std::map<UINT32, RecordGroup>::const_iterator it = groups.begin(); it != groups.end(); ++it) {
        if (it->second.result == IntegrityResults::Invalid || !isSignatureMechanism(it->second.mechanism))
            continue;
        const ByteRanges covered = joined(it->second.covered);
        bool isWhole = it->second.mechanism == IntegrityMechanisms::QualcommSignature;
        for (size_t i = 0; i < covered.size(); i++)
            isWhole = isWhole || (covered[i].first <= segment.first && covered[i].second >= segment.second);
        if (isWhole)
            addGroup(it->second, counter);
    }
}

// Goes from the outermost hashes inwards: once those over a hash can be made anew, so can it. What is left in the
// end lies under something else, or in a circle of hashes that cover each other
std::vector<RenewableHash> renewableHashes(const TreeModel* model)
{
    std::vector<RenewableHash> result;
    FoundHashes found;
    found.isComplete = true;
    collectRecords(model, model->index(0, 0), found);
    if (!found.isComplete || found.biosEnds.size() > MAX_BIOS_COPIES)
        return result;
    std::vector<StoredEntry> left = rightEntries(model, found);
    std::vector<std::vector<RenewableHash>> levels;
    while (!left.empty() && levels.size() < MAX_HASH_LEVELS) {
        CoverCounter covers;
        for (std::map<UINT32, RecordGroup>::const_iterator it = found.groups.begin(); it != found.groups.end();
             ++it) {
            if (it->second.result != IntegrityResults::Invalid)
                addGroup(it->second, covers);
        }
        covers.sort();
        std::vector<RenewableHash> level;
        std::vector<StoredEntry> others;
        std::set<UINT32> settled;
        for (size_t i = 0; i < left.size(); i++) {
            CoverCounter own;
            for (std::set<UINT32>::const_iterator it = left[i].groups.begin(); it != left[i].groups.end(); ++it)
                addGroup(found.groups[*it], own);
            if (left[i].hashes[0].form == StoredHashForms::FlashDescriptor)
                addCoversOfDescriptor(found.groups, left[i], own);
            if (left[i].hashes[0].mechanism == IntegrityMechanisms::QualcommSegmentHash)
                addSignaturesOfSegment(found.groups, left[i], own);
            own.sort();
            if (!isFree(left[i], covers, own)) {
                others.push_back(left[i]);
                continue;
            }
            level.insert(level.end(), left[i].hashes.begin(), left[i].hashes.end());
            settled.insert(left[i].groups.begin(), left[i].groups.end());
        }
        if (level.empty())
            break;
        levels.push_back(level);
        for (std::set<UINT32>::const_iterator it = settled.begin(); it != settled.end(); ++it)
            found.groups.erase(*it);
        left.swap(others);
    }
    for (size_t i = levels.size(); i > 0; i--)
        result.insert(result.end(), levels[i - 1].begin(), levels[i - 1].end());
    return result;
}

// The bytes of the ranges one after the other. Returns false if one of them lies outside
static bool readRanges(const UByteArray & image, const ByteRanges & ranges, UByteArray & data)
{
    data.clear();
    for (size_t i = 0; i < ranges.size(); i++) {
        if (ranges[i].second > (UINT64)image.size())
            return false;
        data += image.mid((int)ranges[i].first, (int)(ranges[i].second - ranges[i].first));
    }
    return true;
}

std::vector<ByteRanges> coveredIn(const RenewableHash & hash, const UByteArray & image)
{
    if (hash.form == StoredHashForms::CbfsHeaders)
        return std::vector<ByteRanges>(1, cbfsHeaderRanges(image, hash.cbfsStart));
    std::vector<ByteRanges> covered = hash.covered;
    if (hash.endsBehindFiles) {
        const UINT64 end = endOfAmiHashedVolume(image, hash.volumeStart);
        covered[0][0].second = std::max(covered[0][0].second, end);
    }
    return covered;
}

UByteArray hashOver(const RenewableHash & hash, const UByteArray & image)
{
    const std::vector<ByteRanges> covered = coveredIn(hash, image);
    UByteArray data;
    if (covered.empty() || !readRanges(image, covered[0], data))
        return UByteArray();
    for (size_t i = 1; i < covered.size(); i++) {
        UByteArray other;
        if (!readRanges(image, covered[i], other) || other != data)
            return UByteArray();
    }
    if (hash.form == StoredHashForms::FlashDescriptor)
        return calculateDescriptorHash(data);
    if (hash.form == StoredHashForms::ErasedGaps)
        data = withErasedGaps(image, hash.region, covered[0]);
    return hashOf(hash.algorithm, data);
}
