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
#include <set>

#include "formats/ami/ami_hash_file.h"
#include "formats/controllers/microchip_manifest.h"
#include "formats/hp/hp_range_table.h"
#include "formats/intel/intel_pfr.h"
#include "formats/phoenix/phoenix_hash_file.h"
#include "messagenumbers.h"
#include "records.h"
#include "types.h"
#include "utility.h"

bool isUsedRange(const UINT32 base, const UINT32 size)
{
    return base != UINT32_MAX && size != 0 && size != UINT32_MAX;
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

UINT64 rangeAddressDiff(const ParserContext & context, const PROTECTED_RANGE & range)
{
    UModelIndex source = range.Source;
    while (source.isValid() && context.model->compressed(source))
        source = context.model->parent(source);
    if (!source.isValid())
        return context.imageState.addressDiff;
    return context.itemAddress(source) - context.model->base(source);
}

void placeRange(const ParserContext & context, PROTECTED_RANGE & range)
{
    range.Offset -= (UINT32)rangeAddressDiff(context, range);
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

bool isRangeInImage(ParserContext & context, const UModelIndex & root, const PROTECTED_RANGE & range,
                    const char* kind)
{
    if ((UINT64)range.Offset + range.Size <= (UINT64)context.openedImage.size())
        return true;
    context.msgWarning(ProtectedRangeMessages::OutsideImage,
                       outsideRangeText(context, range, kind)
                           + UString(" is outside of the opened image, its hash can't be verified"),
                       root);
    return false;
}

UINT8 verifyRange(const ParserContext & context, const PROTECTED_RANGE & range)
{
    const UByteArray hash = hashOf(range.AlgorithmId, context.openedImage.mid(range.Offset, range.Size));
    if (hash.isEmpty())
        return IntegrityResults::NotVerified;
    return hash == range.Hash ? IntegrityResults::Valid : IntegrityResults::Invalid;
}

UString rangeText(const char* kind, const PROTECTED_RANGE & range)
{
    return usprintf("%s protected range [%Xh:%Xh]", kind, range.Offset, range.Offset + range.Size);
}

UString rangeMismatchText(const char* kind, const PROTECTED_RANGE & range)
{
    return rangeText(kind, range) + UString(" hash mismatch, opened image may refuse to boot");
}

void keepRangeResult(ParserContext & context, const UModelIndex & root, const PROTECTED_RANGE & range,
                     const UINT8 mechanism, const UINT8 result)
{
    context.integrityGroups++;
    context.addIntegrity(range.Source, mechanism, range.AlgorithmId, result, context.integrityGroups, range.Offset,
                         range.Size);
    context.markProtectedRange(root, range);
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
        return;
    }
    const UModelIndex volume = model->findLastParentOfType(dxeCore, Types::Volume);
    if (!volume.isValid()) {
        context.msgWarning(
            ProtectedRangeMessages::PostIbbWithoutDxeVolume,
            UString("Can't determine DXE volume offset, post-IBB protected range hash can't be verified"), root);
        return;
    }
    range.Offset = model->base(volume);
    range.Size = model->fullSize(volume);
    if (!isRangeInImage(context, root, range, "Post-IBB"))
        return;
    const UINT8 result = verifyRange(context, range);
    if (result == IntegrityResults::NotVerified)
        context.msgWarning(ProtectedRangeMessages::PostIbbAlgorithmUnknown,
                           rangeText("Post-IBB", range)
                               + usprintf(" uses unknown hash algorithm %04Xh", range.AlgorithmId),
                           model->findByBase(range.Offset));
    if (result != IntegrityResults::Valid)
        context.msgError(ProtectedRangeMessages::PostIbbHashInvalid, rangeMismatchText("Post-IBB", range),
                         model->findByBase(range.Offset));
    keepRangeResult(context, root, range, IntegrityMechanisms::BootGuardPostIbb, result);
}

static void verifyMicrosoftRange(ParserContext & context, const UModelIndex & root, PROTECTED_RANGE range)
{
    placeRange(context, range);
    if (!isRangeInImage(context, root, range, "Microsoft PMDA"))
        return;
    const UINT8 result = verifyRange(context, range);
    if (result == IntegrityResults::NotVerified)
        context.msgWarning(ProtectedRangeMessages::MicrosoftAlgorithmUnknown,
                           rangeText("Microsoft PMDA", range)
                               + usprintf(" uses unknown hash algorithm %04Xh", range.AlgorithmId),
                           context.model->findByBase(range.Offset));
    if (result == IntegrityResults::Invalid)
        context.msgError(ProtectedRangeMessages::MicrosoftHashInvalid, rangeMismatchText("Microsoft PMDA", range),
                         context.model->findByBase(range.Offset));
    keepRangeResult(context, root, range, IntegrityMechanisms::MicrosoftPmda, result);
}

static void verifyInsydeRange(ParserContext & context, const UModelIndex & root, PROTECTED_RANGE range)
{
    placeRange(context, range);
    if (!isRangeInImage(context, root, range, "Insyde"))
        return;
    const UINT8 result = verifyRange(context, range);
    if (result == IntegrityResults::Invalid)
        context.msgError(ProtectedRangeMessages::InsydeHashInvalid, rangeMismatchText("Insyde", range),
                         context.model->findByBase(range.Offset));
    keepRangeResult(context, root, range, IntegrityMechanisms::Insyde, result);
}

// Verifies the ranges of one item, all of one type. Those of the IBB were verified before
static void verifyRangesOfItem(ParserContext & context, const UModelIndex & root,
                               const std::vector<PROTECTED_RANGE> & ranges)
{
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
        }
    }
}

// Whether a range is one of the segments of an IBB set
static bool isIbbSegmentOf(const PROTECTED_RANGE & range, const UINT8 set)
{
    return range.Type == PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB && range.IbbSet == set;
}

// Places and marks the IBB segments, and returns the sets they belong to. A segment outside the image leaves no
// set to verify, as each set is hashed as a whole; the segments in front of it stay marked
static std::vector<UINT8> placeIbbSegments(ParserContext & context, const UModelIndex & index)
{
    std::vector<PROTECTED_RANGE> & protectedRanges = context.protectedRanges;
    std::vector<UINT8> ibbSets;
    for (size_t i = 0; i < protectedRanges.size(); i++) {
        if (protectedRanges[i].Type != PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB)
            continue;
        placeRange(context, protectedRanges[i]);
        if (!isRangeInImage(context, index, protectedRanges[i], "IBB"))
            return std::vector<UINT8>();
        if (std::find(ibbSets.begin(), ibbSets.end(), protectedRanges[i].IbbSet) == ibbSets.end())
            ibbSets.push_back(protectedRanges[i].IbbSet);
        context.markProtectedRange(index, protectedRanges[i]);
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
    UByteArray ibbParts;
    for (size_t i = 0; i < protectedRanges.size(); i++) {
        if (isIbbSegmentOf(protectedRanges[i], ibbSet))
            ibbParts += context.openedImage.mid(protectedRanges[i].Offset, protectedRanges[i].Size);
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

    UString computedHashes;
    for (size_t a = 0; a < sizeof(algorithms) / sizeof(algorithms[0]); a++) {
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

    // The segments of the set are one check. A segment listed twice is hashed twice, but its bytes are covered
    // once
    context.integrityGroups++;
    const UINT32 group = context.integrityGroups;
    std::set<std::pair<UINT32, UINT32>> covered;
    for (size_t i = 0; i < protectedRanges.size(); i++) {
        const std::pair<UINT32, UINT32> segment(protectedRanges[i].Offset, protectedRanges[i].Size);
        if (!isIbbSegmentOf(protectedRanges[i], ibbSet) || covered.count(segment) > 0)
            continue;
        covered.insert(segment);
        context.addIntegrity(protectedRanges[i].Source, IntegrityMechanisms::BootGuardIbb, resultAlgorithm, result,
                             group, segment.first, segment.second);
    }
}

USTATUS checkProtectedRanges(ParserContext & context, const UModelIndex & index)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // HP's ranges hold the whole BIOS, so they go first and leave the Boot Guard ones their own marking
    verifyHpRangeTables(context, index);
    verifyPfrRootKeys(context, index);
    verifyControllerManifests(context, index);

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

// Without an uncompressed volume top file, only the banks of an AMD image are mapped, and ranges given by address
// anywhere else can't be found. Those of Phoenix count from the start of their flash image, and the AMI v1 one is
// the DXE volume, so they need no addresses
void checkUnmappedProtectedRanges(ParserContext & context, const UModelIndex & index)
{
    std::vector<PROTECTED_RANGE> & protectedRanges = context.protectedRanges;
    std::vector<PROTECTED_RANGE> found;
    for (size_t i = 0; i < protectedRanges.size(); i++) {
        const UINT8 type = protectedRanges[i].Type;
        if (type == PROTECTED_RANGE_VENDOR_HASH_PHOENIX
            || type == PROTECTED_RANGE_VENDOR_HASH_AMI_V1
            || rangeAddressDiff(context, protectedRanges[i]) < 0x100000000ULL)
            found.push_back(protectedRanges[i]);
    }
    if (found.size() != protectedRanges.size())
        context.msgWarning(
            ProtectedRangeMessages::WithoutVolumeTopFile,
            usprintf("Protected ranges given by address (%u) can't be verified, as no volume top file maps the "
                     "image",
                     (UINT32)(protectedRanges.size() - found.size())),
            index);
    protectedRanges.swap(found);
    checkProtectedRanges(context, index);
}
