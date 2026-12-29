/* protectedranges.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the checks of protected ranges share.
 */

#include "protectedranges.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "bytereader.h"
#include "formats/ami/ami_hash_file.h"
#include "formats/ami/ami_hashed_rom_layout.h"
#include "formats/ami/ami_nvar.h"
#include "formats/controllers/microchip_manifest.h"
#include "formats/hp/hp_hash_table.h"
#include "formats/hp/hp_range_table.h"
#include "formats/intel/intel_pfr.h"
#include "formats/phoenix/phoenix_hash_file.h"
#include "formats/uefi/uefi_file.h"
#include "iteminfo.h"
#include "messages.h"
#include "records.h"
#include "types.h"
#include "utility.h"

static const UINT64 ADDRESS_SPACE_SIZE = 0x100000000ULL; // Of the 32 bits that the flash ends below
static const size_t MAX_FLASH_COPIES = 4; // Looked at for each range, of which real images have two

bool isUsedRange(const UINT32 base, const UINT32 size)
{
    return base != UINT32_MAX && size != 0 && size != UINT32_MAX;
}

bool hasDroppedRecords(const TreeModel* model, const UModelIndex & index)
{
    const std::vector<ItemRecord> pins = model->records(index, RecordKinds::Pin);
    for (size_t i = 0; i < pins.size(); i++) {
        PIN_RECORD pinRecord = { };
        if (ByteReader(pins[i].data).read(0, pinRecord)
            && pinRecord.reason == PinReasons::NotUnderstood
            && pinRecord.detail == NotUnderstoodCauses::RecordsDropped)
            return true;
    }
    return false;
}

std::vector<PROTECTED_RANGE> rangesOfOneItem(const std::vector<PROTECTED_RANGE> & ranges, const size_t first)
{
    std::vector<PROTECTED_RANGE> found;
    for (size_t i = first; i < ranges.size(); i++) {
        if (ranges[i].Type != ranges[first].Type || ranges[i].Source != ranges[first].Source)
            break;
        found.push_back(ranges[i]);
    }
    return found;
}

// The item itself, or the one whose packed data it comes from
static UModelIndex uncompressedItem(const ParserContext & context, UModelIndex index)
{
    while (index.isValid() && context.model->compressed(index))
        index = context.model->parent(index);
    return index;
}

UINT64 rangeAddressDiff(const ParserContext & context, const PROTECTED_RANGE & range)
{
    const UModelIndex source = uncompressedItem(context, range.Source);
    if (!source.isValid())
        return context.imageState.addressDiff;
    return context.itemAddress(source) - context.model->base(source);
}

void placeRange(const ParserContext & context, PROTECTED_RANGE & range)
{
    range.Offset -= (UINT32)rangeAddressDiff(context, range);
}

// Where the copies of the BIOS behind an item end, the nearest one first, and the end of the flash last
static std::vector<UINT64> flashEndsBehind(const ParserContext & context, const UModelIndex & index,
                                           const UINT64 flashEnd)
{
    std::vector<UINT64> ends;
    const UModelIndex item = uncompressedItem(context, index);
    if (item.isValid()) {
        const std::set<UINT64> & known = context.imageState.vtfEnds;
        std::set<UINT64>::const_iterator it = known.upper_bound(context.model->base(item));
        for (; it != known.end() && *it < flashEnd && ends.size() < MAX_FLASH_COPIES; ++it)
            ends.push_back(*it);
    }
    ends.push_back(flashEnd);
    return ends;
}

void moveToOwnCopy(const ParserContext & context, const UINT64 flashEnd, PROTECTED_RANGE & range)
{
    if ((UINT64)range.Offset + range.Size > flashEnd)
        return;
    const UINT64 distance = flashEnd - range.Offset;
    const std::vector<UINT64> ends = flashEndsBehind(context, range.Source, flashEnd);
    for (size_t i = 0; i + 1 < ends.size(); i++) {
        if (distance <= ends[i + 1] - ends[i]) {
            range.Offset -= (UINT32)(flashEnd - ends[i]);
            return;
        }
    }
}

void placeRangeInCopy(const ParserContext & context, PROTECTED_RANGE & range)
{
    const UINT64 addressDiff = rangeAddressDiff(context, range);
    placeRange(context, range);
    if (addressDiff <= UINT32_MAX)
        moveToOwnCopy(context, ADDRESS_SPACE_SIZE - addressDiff, range);
}

// A range outside of the opened image can have an offset before its start, so its addresses are shown, if known
static UString outsideRangeText(const ParserContext & context, const PROTECTED_RANGE & range, const char* kind)
{
    const UINT64 addressDiff = rangeAddressDiff(context, range);
    if (addressDiff > UINT32_MAX)
        return rangeText(kind, range);
    const UINT32 address = range.Offset + (UINT32)addressDiff;
    return usprintf("%s protected range at addresses [%Xh:%" PRIX64 "h]", kind, address,
                    (UINT64)address + range.Size);
}

static bool liesInImage(const ParserContext & context, const PROTECTED_RANGE & range)
{
    return (UINT64)range.Offset + range.Size <= (UINT64)context.openedImage.size();
}

bool isRangeInImage(ParserContext & context, const UModelIndex & root, const PROTECTED_RANGE & range,
                    const char* kind)
{
    if (liesInImage(context, range))
        return true;
    context.msgWarning(ProtectedRangeMessages::OutsideImage,
                       outsideRangeText(context, range, kind)
                           + UString(" is outside of the opened image, its hash can't be verified"),
                       root);
    return false;
}

bool mayHashRange(ParserContext & context, const UModelIndex & source, const UINT64 size)
{
    if (context.takeHashingBudget(size))
        return true;
    if (!context.rangeHashingStopped)
        context.msgWarning(ProtectedRangeMessages::TooMuchToHash,
                           UString("Protected ranges are too much to hash, the rest isn't verified"), source);
    context.rangeHashingStopped = true;
    return false;
}

bool joinRanges(ParserContext & context, const std::vector<PROTECTED_RANGE> & ranges, const UINT32 hashes,
                UByteArray & joined)
{
    UINT64 size = 0;
    for (size_t i = 0; i < ranges.size(); i++)
        size += ranges[i].Size;
    joined.clear();
    if (ranges.empty())
        return true;
    // More than can be joined is more than any budget, so that takes the same warning
    const UINT64 hashed = size > MAX_JOINED_SIZE ? UINT64_MAX : size * hashes;
    if (!mayHashRange(context, ranges[0].Source, hashed))
        return false;
    for (size_t i = 0; i < ranges.size(); i++)
        joined += context.openedImage.mid(ranges[i].Offset, ranges[i].Size);
    return true;
}

bool hasUnknownAlgorithm(const PROTECTED_RANGE & range)
{
    return hashOf(range.AlgorithmId, UByteArray()).isEmpty();
}

UINT8 verifyRange(ParserContext & context, const PROTECTED_RANGE & range)
{
    if (hasUnknownAlgorithm(range) || !mayHashRange(context, range.Source, range.Size))
        return IntegrityResults::NotVerified;
    const UByteArray hash = hashOf(range.AlgorithmId, context.openedImage.mid(range.Offset, range.Size));
    return integrityResultOf(hash == range.Hash);
}

UString rangeText(const char* kind, const PROTECTED_RANGE & range)
{
    return usprintf("%s protected range [%Xh:%Xh]", kind, range.Offset, range.Offset + range.Size);
}

UString rangeMismatchText(const char* kind, const PROTECTED_RANGE & range)
{
    return rangeText(kind, range) + UString(" hash mismatch, opened image may refuse to boot");
}

void keepRangeResult(ParserContext & context, const PROTECTED_RANGE & range, const UINT8 mechanism,
                     const UINT8 result)
{
    context.integrityGroups++;
    context.addIntegrity(range.Source, mechanism, range.AlgorithmId, result, context.integrityGroups, range.Offset,
                         range.Size);
    if (range.HashOffset != 0)
        context.addStoredHash(range.Source, context.integrityGroups, range.AlgorithmId, range.HashOffset);
}

void keepPartInImage(ParserContext & context, const PROTECTED_RANGE & range, const UINT8 mechanism)
{
    const UINT64 imageSize = (UINT64)context.openedImage.size();
    UINT64 start = range.Offset;
    UINT64 end = start + range.Size;
    // The offset of a range that starts before the image is negative
    if (start >= imageSize && end > ADDRESS_SPACE_SIZE) {
        start = 0;
        end -= ADDRESS_SPACE_SIZE;
    }
    end = std::min(end, imageSize);
    if (start >= end)
        return;
    context.integrityGroups++;
    context.addIntegrity(range.Source, mechanism, range.AlgorithmId, IntegrityResults::NotVerified,
                         context.integrityGroups, (UINT32)start, (UINT32)(end - start));
}

void keepUnplacedHash(ParserContext & context, const PROTECTED_RANGE & range, const UINT8 mechanism)
{
    context.addUnplacedHash(range.Source, mechanism, range.AlgorithmId, IntegrityResults::NotVerified);
}

// The range is the outermost volume with the DXE core
static void verifyPostIbbRange(ParserContext & context, const UModelIndex & root, PROTECTED_RANGE range)
{
    const TreeModel* model = context.model;
    const UModelIndex & dxeCore = context.imageState.dxeCore;
    if (!dxeCore.isValid()) {
        context.msgWarning(
            ProtectedRangeMessages::PostIbbWithoutDxeCore,
            UString("Can't determine DXE volume offset, post-IBB protected range hash can't be verified"), root);
        keepUnplacedHash(context, range, IntegrityMechanisms::BootGuardPostIbb);
        return;
    }
    const UModelIndex volume = model->findLastParentOfType(dxeCore, Types::Volume);
    if (!volume.isValid()) {
        context.msgWarning(
            ProtectedRangeMessages::PostIbbWithoutDxeVolume,
            UString("Can't determine DXE volume offset, post-IBB protected range hash can't be verified"), root);
        keepUnplacedHash(context, range, IntegrityMechanisms::BootGuardPostIbb);
        return;
    }
    range.Offset = model->base(volume);
    range.Size = model->fullSize(volume);
    if (!isRangeInImage(context, root, range, "Post-IBB")) {
        keepPartInImage(context, range, IntegrityMechanisms::BootGuardPostIbb);
        return;
    }
    const UINT8 result = verifyRange(context, range);
    if (hasUnknownAlgorithm(range))
        context.msgWarning(ProtectedRangeMessages::PostIbbAlgorithmUnknown,
                           rangeText("Post-IBB", range)
                               + usprintf(" uses unknown hash algorithm %04Xh", range.AlgorithmId),
                           model->findByBase(range.Offset));
    if (result == IntegrityResults::Invalid)
        context.msgError(ProtectedRangeMessages::PostIbbHashInvalid, rangeMismatchText("Post-IBB", range),
                         model->findByBase(range.Offset));
    keepRangeResult(context, range, IntegrityMechanisms::BootGuardPostIbb, result);
}

static void verifyMicrosoftRange(ParserContext & context, const UModelIndex & root, PROTECTED_RANGE range)
{
    placeRange(context, range);
    if (!isRangeInImage(context, root, range, "Microsoft PMDA")) {
        keepPartInImage(context, range, IntegrityMechanisms::MicrosoftPmda);
        return;
    }
    const UINT8 result = verifyRange(context, range);
    if (hasUnknownAlgorithm(range))
        context.msgWarning(ProtectedRangeMessages::MicrosoftAlgorithmUnknown,
                           rangeText("Microsoft PMDA", range)
                               + usprintf(" uses unknown hash algorithm %04Xh", range.AlgorithmId),
                           context.model->findByBase(range.Offset));
    if (result == IntegrityResults::Invalid)
        context.msgError(ProtectedRangeMessages::MicrosoftHashInvalid, rangeMismatchText("Microsoft PMDA", range),
                         context.model->findByBase(range.Offset));
    keepRangeResult(context, range, IntegrityMechanisms::MicrosoftPmda, result);
}

// The range of the platform configuration data, once for each of its hashes
static void verifyBsisRange(ParserContext & context, const UModelIndex & root, PROTECTED_RANGE range)
{
    const char* const kind = "Boot Guard BSIS";
    placeRange(context, range);
    if (!isRangeInImage(context, root, range, kind)) {
        keepPartInImage(context, range, IntegrityMechanisms::BootGuardBsis);
        return;
    }
    const UINT8 result = verifyRange(context, range);
    if (hasUnknownAlgorithm(range))
        context.msgWarning(ProtectedRangeMessages::BsisAlgorithmUnknown,
                           rangeText(kind, range)
                               + usprintf(" uses unknown hash algorithm %04Xh", range.AlgorithmId),
                           context.model->findByBase(range.Offset));
    if (result == IntegrityResults::Invalid)
        context.msgError(ProtectedRangeMessages::BsisHashInvalid, rangeMismatchText(kind, range),
                         context.model->findByBase(range.Offset));
    keepRangeResult(context, range, IntegrityMechanisms::BootGuardBsis, result);
}

static void verifyInsydeRange(ParserContext & context, const UModelIndex & root, PROTECTED_RANGE range)
{
    placeRangeInCopy(context, range);
    if (!isRangeInImage(context, root, range, "Insyde")) {
        keepPartInImage(context, range, IntegrityMechanisms::Insyde);
        return;
    }
    const UINT8 result = verifyRange(context, range);
    if (result == IntegrityResults::Invalid)
        context.msgError(ProtectedRangeMessages::InsydeHashInvalid, rangeMismatchText("Insyde", range),
                         context.model->findByBase(range.Offset));
    keepRangeResult(context, range, IntegrityMechanisms::Insyde, result);
}

static UINT8 hashFileMechanism(const UINT8 type)
{
    switch (type) {
        case PROTECTED_RANGE_VENDOR_HASH_AMI_V1:  return IntegrityMechanisms::AmiV1;
        case PROTECTED_RANGE_VENDOR_HASH_AMI_V2:  return IntegrityMechanisms::AmiV2;
        case PROTECTED_RANGE_VENDOR_HASH_AMI_V3:  return IntegrityMechanisms::AmiV3;
        case PROTECTED_RANGE_VENDOR_HASH_PHOENIX: return IntegrityMechanisms::Phoenix;
    }
    return 0;
}

// Verifies the ranges of one item, all of one type. Those of the IBB were verified before
static void verifyRangesOfItem(ParserContext & context, const UModelIndex & root,
                               const std::vector<PROTECTED_RANGE> & ranges)
{
    const UINT8 mechanism = hashFileMechanism(ranges[0].Type);
    if (mechanism != 0 && !context.mayVerifyHashFile()) {
        for (size_t i = 0; i < ranges.size(); i++)
            keepUnplacedHash(context, ranges[i], mechanism);
        return;
    }
    switch (ranges[0].Type) {
        case PROTECTED_RANGE_VENDOR_HASH_AMI_V1:
        case PROTECTED_RANGE_VENDOR_HASH_AMI_V2:
        case PROTECTED_RANGE_VENDOR_HASH_AMI_V3:  verifyAmiHashFile(context, root, ranges); return;
        case PROTECTED_RANGE_VENDOR_HASH_PHOENIX: verifyPhoenixHashFile(context, root, ranges); return;
    }
    for (size_t i = 0; i < ranges.size(); i++) {
        switch (ranges[i].Type) {
            case PROTECTED_RANGE_INTEL_BOOT_GUARD_POST_IBB:  verifyPostIbbRange(context, root, ranges[i]); break;
            case PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA: verifyMicrosoftRange(context, root, ranges[i]); break;
            case PROTECTED_RANGE_VENDOR_HASH_INSYDE:         verifyInsydeRange(context, root, ranges[i]); break;
            case PROTECTED_RANGE_INTEL_BOOT_GUARD_BSIS:      verifyBsisRange(context, root, ranges[i]); break;
        }
    }
}

// Whether a range is one of the segments of an IBB set
static bool isIbbSegmentOf(const PROTECTED_RANGE & range, const UINT8 set)
{
    return range.Type == PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB && range.IbbSet == set;
}

// Records the result on the segments of a set, among the first ranges. They are one check, and a segment listed
// twice is hashed twice, but its bytes are covered once
static void recordIbbSet(ParserContext & context, const UINT8 ibbSet, const size_t rangeCount,
                         const UINT16 algorithm, const UINT8 result)
{
    const std::vector<PROTECTED_RANGE> & protectedRanges = context.protectedRanges;
    context.integrityGroups++;
    const UINT32 group = context.integrityGroups;
    std::set<std::pair<UINT32, UINT32>> covered;
    for (size_t i = 0; i < rangeCount; i++) {
        const std::pair<UINT32, UINT32> segment(protectedRanges[i].Offset, protectedRanges[i].Size);
        if (!isIbbSegmentOf(protectedRanges[i], ibbSet) || covered.count(segment) > 0)
            continue;
        covered.insert(segment);
        context.addIntegrity(protectedRanges[i].Source, IntegrityMechanisms::BootGuardIbb, algorithm, result,
                             group, segment.first, segment.second);
    }
}

// Places the IBB segments, and returns the sets they belong to. A segment outside the image leaves no set to
// verify, as each set is hashed as a whole; the segments in front of it are recorded as not verified
static std::vector<UINT8> placeIbbSegments(ParserContext & context, const UModelIndex & index)
{
    std::vector<PROTECTED_RANGE> & protectedRanges = context.protectedRanges;
    std::vector<UINT8> ibbSets;
    for (size_t i = 0; i < protectedRanges.size(); i++) {
        if (protectedRanges[i].Type != PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB)
            continue;
        placeRange(context, protectedRanges[i]);
        if (!isRangeInImage(context, index, protectedRanges[i], "IBB")) {
            for (size_t s = 0; s < ibbSets.size(); s++)
                recordIbbSet(context, ibbSets[s], i, TCG_HASH_ALGORITHM_ID_NULL, IntegrityResults::NotVerified);
            return std::vector<UINT8>();
        }
        if (std::find(ibbSets.begin(), ibbSets.end(), protectedRanges[i].IbbSet) == ibbSets.end())
            ibbSets.push_back(protectedRanges[i].IbbSet);
    }
    return ibbSets;
}

// Hashes the segments of one IBB set with each algorithm, compares the hashes the manifests hold, and adds the
// computed ones to the Security tab. A hash that differs makes the set invalid, one that matches valid; a set
// with hashes of unknown algorithms only is not verified, and its record names the first hash's algorithm
static void verifyIbbSet(ParserContext & context, const UModelIndex & index, const UINT8 ibbSet,
                         const bool oneOfSeveral)
{
    const std::vector<PROTECTED_RANGE> & protectedRanges = context.protectedRanges;
    const std::vector<PROTECTED_RANGE> & ibbHashes = context.ibbHashes;
    std::vector<PROTECTED_RANGE> segments;
    for (size_t i = 0; i < protectedRanges.size(); i++) {
        if (isIbbSegmentOf(protectedRanges[i], ibbSet))
            segments.push_back(protectedRanges[i]);
    }
    const UString set = oneOfSeveral ? usprintf(" of set %u", ibbSet) : UString();
    const UINT16 algorithms[] = { TCG_HASH_ALGORITHM_ID_SHA1, TCG_HASH_ALGORITHM_ID_SHA256,
                                  TCG_HASH_ALGORITHM_ID_SHA384, TCG_HASH_ALGORITHM_ID_SHA512,
                                  TCG_HASH_ALGORITHM_ID_SM3 };
    UINT8 result = IntegrityResults::NotVerified;
    UINT16 resultAlgorithm = TCG_HASH_ALGORITHM_ID_NULL;
    for (size_t i = 0; i < ibbHashes.size(); i++) {
        if (ibbHashes[i].IbbSet != ibbSet)
            continue;
        resultAlgorithm = ibbHashes[i].AlgorithmId;
        break;
    }

    const size_t algorithmCount = sizeof(algorithms) / sizeof(algorithms[0]);
    UByteArray ibbParts;
    if (!joinRanges(context, segments, (UINT32)algorithmCount, ibbParts)) {
        recordIbbSet(context, ibbSet, protectedRanges.size(), resultAlgorithm, result);
        return;
    }
    UString computedHashes;
    for (size_t a = 0; a < algorithmCount; a++) {
        const UByteArray computed = hashOf(algorithms[a], ibbParts);
        computedHashes += UString("Computed IBB hash")
            + set
            + " ("
            + hashTypeToUString(algorithms[a])
            + "): "
            + UString(computed.toHex().toUpper().constData())
            + "\n";

        // The ACM measures the IBB segments one after another, a hash that differs means a refused boot once
        // Boot Guard is enabled in the fuses
        for (size_t i = 0; i < ibbHashes.size(); i++) {
            if (ibbHashes[i].IbbSet != ibbSet || ibbHashes[i].AlgorithmId != algorithms[a])
                continue;
            const bool matches = ibbHashes[i].Hash == computed;
            if (!matches)
                context.msgError(ProtectedRangeMessages::IbbHashInvalid,
                                 UString("Boot Guard IBB ")
                                     + hashTypeToUString(algorithms[a])
                                     + UString(" hash")
                                     + set
                                     + UString(" mismatch, opened image may refuse to boot"),
                                 index);
            if (!matches && result != IntegrityResults::Invalid) {
                result = IntegrityResults::Invalid;
                resultAlgorithm = algorithms[a];
            }
            if (matches && result == IntegrityResults::NotVerified) {
                result = IntegrityResults::Valid;
                resultAlgorithm = algorithms[a];
            }
        }
    }
    context.securityInfo += computedHashes + "\n";
    recordIbbSet(context, ibbSet, protectedRanges.size(), resultAlgorithm, result);
}

void verifyVendorTables(ParserContext & context, const UModelIndex & index)
{
    verifyHpRangeTables(context);
    verifyHpHashTables(context);
    verifyAmiHashedRomLayouts(context);
    verifyPfrRootKeys(context, index);
    verifyControllerManifests(context, index);
}

USTATUS checkProtectedRanges(ParserContext & context, const UModelIndex & index)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    verifyVendorTables(context, index);
    const std::vector<UINT8> ibbSets = placeIbbSegments(context, index);
    for (size_t i = 0; i < ibbSets.size(); i++)
        verifyIbbSet(context, index, ibbSets[i], ibbSets.size() > 1);

    // Verify the other ranges. Those of one item go together, as they can have one hash for all of them
    const std::vector<PROTECTED_RANGE> & protectedRanges = context.protectedRanges;
    size_t verified = 0;
    while (verified < protectedRanges.size()) {
        const std::vector<PROTECTED_RANGE> ranges = rangesOfOneItem(protectedRanges, verified);
        verifyRangesOfItem(context, index, ranges);
        verified += ranges.size();
    }

    return U_SUCCESS;
}

// The mechanism of a range that is given by address, or 0
static UINT8 mechanismOf(const UINT8 type)
{
    switch (type) {
        case PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB:       return IntegrityMechanisms::BootGuardIbb;
        case PROTECTED_RANGE_INTEL_BOOT_GUARD_POST_IBB:  return IntegrityMechanisms::BootGuardPostIbb;
        case PROTECTED_RANGE_INTEL_BOOT_GUARD_BSIS:      return IntegrityMechanisms::BootGuardBsis;
        case PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA: return IntegrityMechanisms::MicrosoftPmda;
        case PROTECTED_RANGE_VENDOR_HASH_INSYDE:         return IntegrityMechanisms::Insyde;
    }
    return hashFileMechanism(type);
}

// Records ranges without a place as hashes that don't say what they cover, one for all segments of an IBB set. The
// hash of the OBB, which has no range, was recorded with its policy
static void keepUnplacedRanges(ParserContext & context, const std::vector<PROTECTED_RANGE> & ranges)
{
    std::set<std::pair<const void*, UINT8>> ibbSets;
    for (size_t i = 0; i < ranges.size(); i++) {
        const std::pair<const void*, UINT8> ibbSet(ranges[i].Source.internalPointer(), ranges[i].IbbSet);
        const UINT8 mechanism = mechanismOf(ranges[i].Type);
        if (mechanism == 0 || (mechanism == IntegrityMechanisms::BootGuardIbb && !ibbSets.insert(ibbSet).second))
            continue;
        keepUnplacedHash(context, ranges[i], mechanism);
    }
}

// Without an uncompressed volume top file, only the banks of an AMD image are mapped, and ranges given by address
// anywhere else can't be found. Those of Phoenix count from the start of their flash image, and the AMI v1 one is
// the DXE volume, so they need no addresses
void checkUnmappedProtectedRanges(ParserContext & context, const UModelIndex & index)
{
    std::vector<PROTECTED_RANGE> & protectedRanges = context.protectedRanges;
    std::vector<PROTECTED_RANGE> found;
    std::vector<PROTECTED_RANGE> others;
    for (size_t i = 0; i < protectedRanges.size(); i++) {
        const UINT8 type = protectedRanges[i].Type;
        if (type == PROTECTED_RANGE_VENDOR_HASH_PHOENIX
            || type == PROTECTED_RANGE_VENDOR_HASH_AMI_V1
            || rangeAddressDiff(context, protectedRanges[i]) < ADDRESS_SPACE_SIZE)
            found.push_back(protectedRanges[i]);
        else
            others.push_back(protectedRanges[i]);
    }
    keepUnplacedRanges(context, others);
    if (!others.empty())
        context.msgWarning(
            ProtectedRangeMessages::WithoutVolumeTopFile,
            usprintf("Protected ranges given by address (%u) can't be verified, as no volume top file maps the "
                     "image",
                     (UINT32)others.size()),
            index);
    protectedRanges.swap(found);
    checkProtectedRanges(context, index);
}

#define MAX_HASH_CHAIN 16 // Hashes of hashes, of which real images have a few

// The size of the smallest files in firmware that hold an executable, with their headers
#define SMALLEST_EXECUTABLE_FILE 0x8C

ByteRanges joined(ByteRanges ranges)
{
    std::sort(ranges.begin(), ranges.end());
    ByteRanges result;
    for (size_t i = 0; i < ranges.size(); i++) {
        if (!result.empty() && ranges[i].first <= result.back().second)
            result.back().second = std::max(result.back().second, ranges[i].second);
        else
            result.push_back(ranges[i]);
    }
    return result;
}

UByteArray withErasedGaps(const UByteArray & image, const HASHED_REGION_RECORD & region, const ByteRanges & ranges)
{
    const UINT64 regionEnd = (UINT64)region.offset + region.size;
    if (regionEnd > (UINT64)image.size())
        return UByteArray();
    std::string bytes(region.size, (char)ERASED_BYTE);
    for (size_t i = 0; i < ranges.size(); i++) {
        if (ranges[i].first < region.offset || ranges[i].first > ranges[i].second || ranges[i].second > regionEnd)
            return UByteArray();
        std::copy(image.constData() + ranges[i].first, image.constData() + ranges[i].second,
                  bytes.begin() + (size_t)(ranges[i].first - region.offset));
    }
    return UByteArray(bytes.data(), (int)bytes.size());
}

ByteRanges placesOf(const TreeModel* model, const UModelIndex & index, const UINT32 offset, const UINT32 size)
{
    ByteRanges fieldPlaces;
    if (!model->inImage(index))
        return fieldPlaces;
    const std::vector<std::pair<UINT32, UINT32>> places = model->imageRanges(index);
    UINT64 placeOffset = 0; // Of the place in the item
    for (size_t i = 0; i < places.size(); i++) {
        const UINT64 first = std::max((UINT64)offset, placeOffset);
        const UINT64 last = std::min((UINT64)offset + size, placeOffset + places[i].second);
        const UINT64 base = places[i].first;
        if (first < last)
            fieldPlaces.push_back(std::make_pair(base + first - placeOffset, base + last - placeOffset));
        placeOffset += places[i].second;
    }
    return fieldPlaces;
}

// What the others leave of the ranges, both of them joined
static ByteRanges without(const ByteRanges & ranges, const ByteRanges & others)
{
    ByteRanges result;
    size_t next = 0;
    for (size_t i = 0; i < ranges.size(); i++) {
        UINT64 start = ranges[i].first;
        const UINT64 end = ranges[i].second;
        while (next < others.size() && others[next].second <= start)
            next += 1;
        for (size_t j = next; j < others.size() && others[j].first < end; j++) {
            if (others[j].first > start)
                result.push_back(std::make_pair(start, others[j].first));
            start = others[j].second;
        }
        if (start < end)
            result.push_back(std::make_pair(start, end));
    }
    return result;
}

// How much of the places of an item the joined ranges cover, one of ItemCoverage
static UINT8 coverageOf(const std::vector<std::pair<UINT32, UINT32>> & places, const ByteRanges & ranges)
{
    bool some = false;
    bool all = true;
    for (size_t i = 0; i < places.size(); i++) {
        const UINT64 start = places[i].first;
        const UINT64 end = start + places[i].second;
        // The first range that ends behind the start is the only one that can hold the whole place
        const ByteRanges::const_iterator range = std::upper_bound(
            ranges.begin(), ranges.end(), start,
            [](const UINT64 value, const std::pair<UINT64, UINT64> & other) { return value < other.second; });
        const bool found = range != ranges.end() && range->first < end;
        some = some || found;
        all = all && found && range->first <= start && range->second >= end;
    }
    if (!some)
        return ItemCoverage::None;
    return all ? ItemCoverage::Full : ItemCoverage::Partial;
}

// Where the parts of something lie in the image, each with its offset and size
typedef std::vector<std::pair<UINT32, UINT32>> ImagePlaces;

// Bytes that a hash or signature covers
struct CoveredRange {
    std::pair<UINT64, UINT64> bytes;
    UINT8 mechanism;
    UINT8 result;
    bool isSigned;          // By the mechanism itself, or because the hash lies in signed bytes
    bool isTrusted;         // The hashes in these bytes are as good as this one
    bool isByHeaderCopy;    // By a copy of AMI's capsule header in the image
    ImagePlaces hashPlaces; // Of the hash if a record tells them, or else of the item that holds it
};

// The ranges of all integrity records, of those with the two results that are worse than valid, and of those that
// a signature protects. A check that can't be done says nothing about bytes a valid signature protects, so they
// aren't among those not verified
struct CoveredBytes {
    ByteRanges all;
    ByteRanges notVerified;
    ByteRanges invalid;
    ByteRanges isSigned;
};

// Where the bytes of an item lie in the image. Those of one in decompressed data are in the item that holds the
// compressed data
static ImagePlaces placesInImage(const TreeModel* model, const UModelIndex & index)
{
    UModelIndex holder = index;
    while (!model->inImage(holder))
        holder = model->parent(holder);
    return model->imageRanges(holder);
}

// The items whose signature nothing valid vouches for, each with the result of the hash of its key
typedef std::map<const void*, UINT8> KeyResults;

static void collectCoveredRanges(const TreeModel* model, const UModelIndex & index, const KeyResults & untrusted,
                                 std::vector<CoveredRange> & covered)
{
    const std::vector<ItemRecord> records = model->records(index, RecordKinds::Integrity);
    const std::vector<ItemRecord> blockRecords = model->records(index, RecordKinds::SignatureBlock);
    std::map<UINT32, ImagePlaces> blocks; // The bytes of each hash or signature itself, by group
    for (size_t i = 0; i < blockRecords.size(); i++) {
        SIGNATURE_BLOCK_RECORD block = { };
        if (ByteReader(blockRecords[i].data).read(0, block))
            blocks[block.group].push_back(std::make_pair((UINT32)block.offset, (UINT32)block.size));
    }
    const ImagePlaces itemPlaces = records.empty() ? ImagePlaces() : placesInImage(model, index);
    for (size_t i = 0; i < records.size(); i++) {
        INTEGRITY_RECORD record = { };
        if (!ByteReader(records[i].data).read(0, record))
            continue;
        ImagePlaces places(1, std::make_pair((UINT32)record.offset, (UINT32)record.size));
        CoveredRange range = { };
        range.mechanism = record.mechanism;
        range.result = record.result;
        range.isSigned = isSignatureMechanism(record.mechanism);
        const KeyResults::const_iterator keyResult = untrusted.find(index.internalPointer());
        const bool isKeyUntrusted = range.isSigned && keyResult != untrusted.end();
        if (isKeyUntrusted && keyResult->second == IntegrityResults::Invalid)
            range.result = IntegrityResults::Invalid;
        range.isTrusted = !isKeyUntrusted && range.result != IntegrityResults::Invalid;
        range.isByHeaderCopy = model->type(index) == Types::AptioCapsuleHeader;
        range.hashPlaces = itemPlaces;
        const std::map<UINT32, ImagePlaces>::iterator own = blocks.find(record.group);
        if (own != blocks.end()) {
            range.hashPlaces = own->second;
            // A signature can't cover its own bytes, but a change to them makes it invalid all the same
            places.insert(places.end(), own->second.begin(), own->second.end());
        }
        for (size_t j = 0; j < places.size(); j++) {
            range.bytes = std::make_pair((UINT64)places[j].first, (UINT64)places[j].first + places[j].second);
            // Some hashes name no range
            if (places[j].second != 0)
                covered.push_back(range);
        }
    }
    for (int i = 0; i < model->rowCount(index); i++)
        collectCoveredRanges(model, model->index(i, 0, index), untrusted, covered);
}

// A hash in signed bytes is as hard to change as the signature, and so is one that lies in what that hash covers.
// Where the signature or hash is invalid, someone has changed the bytes, and with them maybe the hashes there
static ByteRanges signedRanges(std::vector<CoveredRange> & covered)
{
    ByteRanges result;
    ByteRanges trusted;
    for (size_t i = 0; i < covered.size(); i++) {
        if (covered[i].isSigned)
            result.push_back(covered[i].bytes);
        if (covered[i].isSigned && covered[i].isTrusted)
            trusted.push_back(covered[i].bytes);
    }
    bool isChanged = !trusted.empty();
    for (int links = 0; links < MAX_HASH_CHAIN && isChanged; links++) {
        isChanged = false;
        trusted = joined(trusted);
        const ByteRanges known = trusted;
        for (size_t i = 0; i < covered.size(); i++) {
            if (covered[i].isSigned || coverageOf(covered[i].hashPlaces, known) != ItemCoverage::Full)
                continue;
            covered[i].isSigned = true;
            result.push_back(covered[i].bytes);
            if (covered[i].isTrusted)
                trusted.push_back(covered[i].bytes);
            isChanged = true;
        }
    }
    return joined(result);
}

// An image can hold several copies of AMI's capsule header, each with a signature over the same areas. One of them
// can be from an earlier state of the image, and says nothing against areas that the signature of another one fits
static void dropStaleCopies(std::vector<CoveredRange> & covered)
{
    std::set<std::pair<UINT64, UINT64>> proven;
    for (size_t i = 0; i < covered.size(); i++) {
        if (covered[i].isByHeaderCopy && covered[i].result == IntegrityResults::Valid)
            proven.insert(covered[i].bytes);
    }
    std::vector<CoveredRange> kept;
    for (size_t i = 0; i < covered.size(); i++) {
        const bool isStale = covered[i].isByHeaderCopy && covered[i].result == IntegrityResults::Invalid;
        if (!isStale || proven.count(covered[i].bytes) == 0)
            kept.push_back(covered[i]);
    }
    covered.swap(kept);
}

static void setCoverageRecursive(TreeModel* model, const UModelIndex & index, const CoveredBytes & covered)
{
    // Compressed data is covered as the bytes it was unpacked from
    if (!model->inImage(index)) {
        const UModelIndex parent = model->parent(index);
        if (model->coverage(parent) != ItemCoverage::None)
            model->setCoverage(index, model->coverage(parent), model->coverageResult(parent),
                               model->coverageKind(parent));
    }
    else {
        const std::vector<std::pair<UINT32, UINT32>> places = model->imageRanges(index);
        const UINT8 coverage = coverageOf(places, covered.all);
        UINT8 result = IntegrityResults::Valid;
        if (coverageOf(places, covered.invalid) != ItemCoverage::None)
            result = IntegrityResults::Invalid;
        else if (coverageOf(places, covered.notVerified) != ItemCoverage::None)
            result = IntegrityResults::NotVerified;
        UINT8 kind = CoverageKinds::Hash;
        if (coverageOf(places, covered.isSigned) != ItemCoverage::None)
            kind = CoverageKinds::Signature;
        if (coverage != ItemCoverage::None)
            model->setCoverage(index, coverage, result, kind);
    }
    for (int i = 0; i < model->rowCount(index); i++)
        setCoverageRecursive(model, model->index(i, 0, index), covered);
}

void findCoveredItems(TreeModel* model, const UModelIndex & root,
                      const std::vector<std::pair<UModelIndex, UINT8>> & untrustedSignatures)
{
    KeyResults untrusted;
    for (size_t i = 0; i < untrustedSignatures.size(); i++)
        untrusted[untrustedSignatures[i].first.internalPointer()] = untrustedSignatures[i].second;
    std::vector<CoveredRange> ranges;
    collectCoveredRanges(model, root, untrusted, ranges);
    if (ranges.empty())
        return;
    dropStaleCopies(ranges);
    std::vector<CoveredRange> validRanges;
    for (size_t i = 0; i < ranges.size(); i++) {
        if (ranges[i].result == IntegrityResults::Valid)
            validRanges.push_back(ranges[i]);
    }
    CoveredBytes covered;
    covered.isSigned = signedRanges(ranges);
    for (size_t i = 0; i < ranges.size(); i++) {
        covered.all.push_back(ranges[i].bytes);
        if (ranges[i].result == IntegrityResults::Invalid)
            covered.invalid.push_back(ranges[i].bytes);
        else if (ranges[i].result != IntegrityResults::Valid)
            covered.notVerified.push_back(ranges[i].bytes);
    }
    covered.all = joined(covered.all);
    covered.notVerified = without(joined(covered.notVerified), signedRanges(validRanges));
    covered.invalid = joined(covered.invalid);
    setCoverageRecursive(model, root, covered);
}

void setOwnResults(TreeModel* model, const std::vector<std::pair<UModelIndex, UINT8>> & results)
{
    for (size_t i = 0; i < results.size(); i++) {
        const UModelIndex & index = results[i].first;
        if (model->coverage(index) != ItemCoverage::None)
            model->setCoverage(index, model->coverage(index), results[i].second, model->coverageKind(index));
    }
}

// A volume of the image, with the executables in it that the firmware runs
struct VolumeWithExecutables {
    UModelIndex volume;
    UINT32 executables;
    bool isCovered; // At least one of them
};

// Files of the other types are data for the firmware, even those with an executable in them
static bool holdsFirmwareCode(const UINT8 fileType)
{
    return fileType >= EFI_FV_FILETYPE_SECURITY_CORE && fileType <= EFI_FV_FILETYPE_MM_CORE_STANDALONE;
}

// The volume whose bytes an item lies in or was unpacked from
static UModelIndex volumeInImage(const TreeModel* model, const UModelIndex & index)
{
    UModelIndex volume = model->findParentOfType(index, Types::Volume);
    while (volume.isValid() && !model->inImage(volume))
        volume = model->findParentOfType(volume, Types::Volume);
    return volume;
}

// Such items are in the tree a second time, in the image that the brute-force search found at their place
static bool isRemoved(const TreeModel* model, const UModelIndex & index)
{
    for (UModelIndex current = index; current.isValid(); current = current.parent()) {
        if (model->action(current) == Actions::Remove)
            return true;
    }
    return false;
}

static std::vector<VolumeWithExecutables> volumesWithExecutables(ParserContext & context)
{
    const TreeModel* model = context.model;
    const std::vector<UModelIndex> & executables = context.itemsToVerify[ItemLists::EfiExecutables];
    std::vector<VolumeWithExecutables> volumes;
    std::map<const void*, size_t> positions;
    for (size_t i = 0; i < executables.size(); i++) {
        const UModelIndex file = model->findParentOfType(executables[i], Types::File);
        if (!file.isValid() || !holdsFirmwareCode(model->subtype(file)))
            continue;
        const UModelIndex volume = volumeInImage(model, file);
        if (!volume.isValid() || isRemoved(model, volume))
            continue;
        const void* const key = volume.internalPointer();
        const std::pair<std::map<const void*, size_t>::iterator, bool> position =
            positions.insert(std::make_pair(key, volumes.size()));
        if (position.second) {
            VolumeWithExecutables found = { };
            found.volume = volume;
            volumes.push_back(found);
        }
        VolumeWithExecutables & found = volumes[position.first->second];
        found.executables += 1;
        found.isCovered = found.isCovered || model->coverage(executables[i]) != ItemCoverage::None;
    }
    return volumes;
}

// Firmware restores a damaged volume from its copy, and checks the copy as the volume before it runs it
static bool isCopyOfOne(const TreeModel* model, const UModelIndex & volume, const std::set<UINT32> & bases)
{
    const std::vector<ItemRecord> records = model->records(volume, RecordKinds::VolumeCopy);
    for (size_t i = 0; i < records.size(); i++) {
        VOLUME_COPY_RECORD copyRecord = { };
        if (ByteReader(records[i].data).read(0, copyRecord) && bases.count(copyRecord.base) > 0)
            return true;
    }
    return false;
}

static UString executablesText(const UINT32 count)
{
    return count == 1 ? UString("1 executable") : usprintf("%u executables", count);
}

// The first uncovered bytes from a place on, up to the end of the volume
static std::pair<UINT64, UINT64> firstUncovered(const ByteRanges & uncovered, const UINT64 place, const UINT64 end)
{
    const ByteRanges::const_iterator range = std::upper_bound(
        uncovered.begin(), uncovered.end(), place,
        [](const UINT64 value, const std::pair<UINT64, UINT64> & other) { return value < other.second; });
    if (range == uncovered.end() || range->first >= end)
        return std::make_pair(end, end);
    return std::make_pair(std::max(place, range->first), std::min(end, range->second));
}

// A place in a volume where an executable could be added
struct RoomForFile {
    UModelIndex item; // That begins there, invalid if there is no such place
    UINT64 size;
};

// The firmware goes from header to header, so it finds an added file only where it looks for the next header. That
// is at each file, whose place the added one can take, and where the free space begins
static RoomForFile findRoomForFile(const TreeModel* model, const UModelIndex & volume,
                                   const ByteRanges & uncovered)
{
    RoomForFile found = { };
    const UINT64 end = (UINT64)model->base(volume) + model->fullSize(volume);
    bool isAtEnd = false;
    for (int i = 0; i < model->rowCount(volume) && !isAtEnd; i++) {
        const UModelIndex item = model->index(i, 0, volume);
        isAtEnd = model->type(item) == Types::FreeSpace;
        if (!isAtEnd && model->type(item) != Types::File)
            continue;
        const UINT64 base = model->base(item);
        const UINT64 headerSize = isAtEnd ? sizeof(EFI_FFS_FILE_HEADER) : (UINT64)model->headerSize(item);
        const std::pair<UINT64, UINT64> room = firstUncovered(uncovered, base, end);
        if (room.first >= base + headerSize || room.second - room.first < SMALLEST_EXECUTABLE_FILE)
            continue;
        found.item = item;
        found.size = room.second - room.first;
        break;
    }
    return found;
}

static void reportRoomForFile(ParserContext & context, const UModelIndex & volume, const ByteRanges & uncovered)
{
    const RoomForFile room = findRoomForFile(context.model, volume, uncovered);
    if (!room.item.isValid())
        return;
    context.msgWarning(
        ImageMessages::UncoveredRoomForFile,
        usprintf("Volume has room for another executable at base %Xh, ", context.model->base(room.item))
            + usprintf("%Xh bytes not covered by any known hash or signature", (UINT32)room.size),
        room.item);
}

// The volumes of the image with files or room for them. The firmware looks for no files in the others, and
// those in compressed data can't be changed without changing the item that holds it
static void findFileVolumes(const TreeModel* model, const UModelIndex & index, std::vector<UModelIndex> & volumes)
{
    if (model->compressed(index) || model->action(index) == Actions::Remove)
        return;
    const UINT8 subtype = model->subtype(index);
    const bool hasFiles =
        subtype == Subtypes::Ffs2Volume || subtype == Subtypes::Ffs3Volume || subtype == Subtypes::PhoenixVolume;
    if (model->type(index) == Types::Volume && hasFiles)
        volumes.push_back(index);
    for (int i = 0; i < model->rowCount(index); i++)
        findFileVolumes(model, model->index(i, 0, index), volumes);
}

// Most images have several of these volumes, so a message for each would hide those about volumes with executables
static void reportOtherVolumes(ParserContext & context, const UModelIndex & root,
                               const std::vector<VolumeWithExecutables> & withExecutables,
                               const ByteRanges & uncovered)
{
    const TreeModel* model = context.model;
    std::set<const void*> reported;
    for (size_t i = 0; i < withExecutables.size(); i++)
        reported.insert(withExecutables[i].volume.internalPointer());
    std::vector<UModelIndex> volumes;
    findFileVolumes(model, root, volumes);
    UModelIndex first;
    UINT32 count = 0;
    for (size_t i = 0; i < volumes.size(); i++) {
        if (reported.count(volumes[i].internalPointer()) > 0)
            continue;
        if (!findRoomForFile(model, volumes[i], uncovered).item.isValid())
            continue;
        if (count == 0)
            first = volumes[i];
        count += 1;
    }
    if (count == 0)
        return;
    UString subject("1 volume without executables is");
    UString place("at base ");
    if (count > 1) {
        subject = usprintf("%u volumes without executables are", count);
        place = UString("the first at base ");
    }
    context.msgWarning(ImageMessages::OtherVolumesNotCovered,
                       subject
                           + UString(" not covered by any known hash or signature, ")
                           + place
                           + usprintf("%Xh", model->base(first)),
                       first);
}

// The bytes of the image that no record covers
static ByteRanges uncoveredBytes(const ParserContext & context, const UModelIndex & root)
{
    std::vector<CoveredRange> ranges;
    collectCoveredRanges(context.model, root, KeyResults(), ranges);
    ByteRanges covered;
    for (size_t i = 0; i < ranges.size(); i++)
        covered.push_back(ranges[i].bytes);
    const UINT64 start = context.model->base(root);
    const UINT64 end = start + context.model->fullSize(root);
    return without(ByteRanges(1, std::make_pair(start, end)), joined(covered));
}

// The volumes with executables that hashes or signatures cover, by what protects those hashes. A copy of a signed
// volume that only a hash covers is none of them, as the firmware checks it as the volume
struct ProtectedVolumes {
    UINT32 isSigned;
    UINT32 isUnderInvalid;      // The hash would count as signed if all above it were valid
    UINT32 hasUnknownSignature; // The table with the hash has a signature that can't be verified
    UINT32 isHashed;
    UModelIndex firstHashed;
};

static ProtectedVolumes countProtectedVolumes(ParserContext & context, const UModelIndex & root)
{
    const TreeModel* model = context.model;
    std::vector<CoveredRange> ranges;
    collectCoveredRanges(model, root, KeyResults(), ranges);
    ByteRanges unknown;
    for (size_t i = 0; i < ranges.size(); i++) {
        if (ranges[i].mechanism == IntegrityMechanisms::LenovoTcpaBlock)
            unknown.push_back(ranges[i].bytes);
        ranges[i].isTrusted = true;
    }
    unknown = joined(unknown);
    const ByteRanges underSignatures = signedRanges(ranges);

    ProtectedVolumes result = { };
    const std::vector<VolumeWithExecutables> volumes = volumesWithExecutables(context);
    std::set<UINT32> signedBases;
    for (size_t i = 0; i < volumes.size(); i++) {
        const UModelIndex & volume = volumes[i].volume;
        if (model->coverageResult(volume) == IntegrityResults::Valid
            && model->coverageKind(volume) == CoverageKinds::Signature)
            signedBases.insert(model->base(volume));
    }
    for (size_t i = 0; i < volumes.size(); i++) {
        const UModelIndex & volume = volumes[i].volume;
        if (model->coverage(volume) == ItemCoverage::None
            || model->coverageResult(volume) != IntegrityResults::Valid)
            continue;
        if (model->coverageKind(volume) == CoverageKinds::Signature) {
            result.isSigned += 1;
        }
        else if (coverageOf(model->imageRanges(volume), underSignatures) != ItemCoverage::None) {
            result.isUnderInvalid += 1;
        }
        else if (coverageOf(model->imageRanges(volume), unknown) != ItemCoverage::None) {
            result.hasUnknownSignature += 1;
        }
        else if (!isCopyOfOne(model, volume, signedBases)) {
            if (result.isHashed == 0)
                result.firstHashed = volume;
            result.isHashed += 1;
        }
    }
    return result;
}

static UString volumesText(const UINT32 count)
{
    return count == 1 ? UString("1 volume with executables") : usprintf("%u volumes with executables", count);
}

void reportUnsignedHashes(ParserContext & context, const UModelIndex & root)
{
    const ProtectedVolumes volumes = countProtectedVolumes(context, root);
    ItemInfo info;
    if (volumes.isSigned != 0)
        info.text("Protected by a signature", volumesText(volumes.isSigned));
    if (volumes.isUnderInvalid != 0)
        info.text("Protected by hashes under an invalid hash or signature", volumesText(volumes.isUnderInvalid));
    if (volumes.hasUnknownSignature != 0)
        info.text("Protected by hashes with an unverified signature", volumesText(volumes.hasUnknownSignature));
    if (volumes.isHashed != 0 && volumes.isSigned != 0)
        info.text("Protected only by hashes that no known signature covers", volumesText(volumes.isHashed));
    else if (volumes.isHashed != 0)
        info.text("Protected by hashes in an image without known signatures", volumesText(volumes.isHashed));
    if (!info.toString().isEmpty())
        context.securityInfo = UString("Root of trust\n") + info.toString() + UString("\n") + context.securityInfo;
    // Without any signature over executables, the image can be a part of one, or have a kind that isn't known
    if (volumes.isHashed == 0 || volumes.isSigned == 0)
        return;
    const char* const verb = volumes.isHashed == 1 ? " is" : " are";
    const char* const place = volumes.isHashed == 1 ? ", at base " : ", the first at base ";
    context.msgWarning(ImageMessages::HashesNotSigned,
                       volumesText(volumes.isHashed)
                           + UString(verb)
                           + UString(" protected only by hashes that no known signature covers")
                           + UString(place)
                           + usprintf("%Xh", context.model->base(volumes.firstHashed)),
                       volumes.firstHashed);
}

// Files with default values have the same entries as a store, but the firmware only reads them
static bool holdsDefaultVariables(const TreeModel* model, const UModelIndex & file)
{
    const UByteArray guid = model->header(file).left(sizeof(EFI_GUID));
    return guid == NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID || guid == NVRAM_NVAR_BB_DEFAULTS_FILE_GUID;
}

// Only a store right in the volume is the one in use. Those deeper in its files are default values too
static bool hasVariableStore(const TreeModel* model, const UModelIndex & volume)
{
    for (int i = 0; i < model->rowCount(volume); i++) {
        const UModelIndex file = model->index(i, 0, volume);
        const bool isRawFile = model->type(file) == Types::File && model->subtype(file) == EFI_FV_FILETYPE_RAW;
        if (!isRawFile || model->rowCount(file) == 0 || holdsDefaultVariables(model, file))
            continue;
        if (model->type(model->index(0, 0, file)) == Types::NvarEntry)
            return true;
    }
    return false;
}

void reportWritableExecutables(ParserContext & context)
{
    const std::vector<VolumeWithExecutables> volumes = volumesWithExecutables(context);
    for (size_t i = 0; i < volumes.size(); i++) {
        if (!hasVariableStore(context.model, volumes[i].volume))
            continue;
        context.msgWarning(ImageMessages::ExecutablesNextToVariables,
                           UString("Volume with ")
                               + executablesText(volumes[i].executables)
                               + UString(" also holds a variable store, so it stays writable"),
                           volumes[i].volume);
    }
}

void reportUncoveredVolumes(ParserContext & context, const UModelIndex & root)
{
    const TreeModel* model = context.model;
    const std::vector<VolumeWithExecutables> volumes = volumesWithExecutables(context);
    std::set<UINT32> covered;
    for (size_t i = 0; i < volumes.size(); i++) {
        if (volumes[i].isCovered)
            covered.insert(model->base(volumes[i].volume));
    }
    // Without any, the firmware either has no hashes at all or none that the parser knows
    if (covered.empty())
        return;
    const ByteRanges uncovered = uncoveredBytes(context, root);
    for (size_t i = 0; i < volumes.size(); i++) {
        if (volumes[i].isCovered)
            reportRoomForFile(context, volumes[i].volume, uncovered);
        if (volumes[i].isCovered || isCopyOfOne(model, volumes[i].volume, covered))
            continue;
        context.msgWarning(ImageMessages::VolumeNotCovered,
                           UString("Volume with ")
                               + executablesText(volumes[i].executables)
                               + UString(" is not covered by any known hash or signature"),
                           volumes[i].volume);
    }
    reportOtherVolumes(context, root, volumes, uncovered);
}
