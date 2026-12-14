/* parsercontext.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the parsers of all formats share.
 */

#include "parsercontext.h"

#include <algorithm>

#include "bytereader.h"
#include "types.h"

void ParserContext::reset(const UByteArray & image)
{
    openedImage = image;
    addressDiff = 0x100000000ULL;
    securityInfo = "";
    pfrRootKeyHash = UByteArray();
    pfrRootKeyHashAlgorithm = 0;
    itemsToVerify.clear();
    markedProtectedRanges.clear();
    coverageGroups = 0;
    coverageRefusedSources.clear();
}

void ParserContext::verifyLater(const UModelIndex & index)
{
    itemsToVerify[model->type(index)].push_back(index);
}

void ParserContext::addPin(const UModelIndex & index, const UINT8 reason, const UINT8 detail)
{
    if (!model->hasFixedAddress(index))
        return;
    const std::vector<ItemRecord> pins = model->records(index, RecordKinds::Pin);
    for (size_t i = 0; i < pins.size(); i++) {
        PIN_RECORD pinRecord = { };
        if (ByteReader(pins[i].data).read(0, pinRecord)
            && pinRecord.reason == reason
            && pinRecord.detail == detail)
            return;
    }
    PIN_RECORD pinRecord = { };
    pinRecord.reason = reason;
    pinRecord.detail = detail;
    model->addRecord(index, pinRecord);
}

void ParserContext::dropRecord(const UModelIndex & index)
{
    if (model->recordCount(index) != MAX_ITEM_RECORDS - 1)
        return;
    addPin(index, PinReasons::NotUnderstood, NotUnderstoodCauses::RecordsDropped);
    msgWarning(usprintf("%s: too many records for one item, the rest are left out and the item stays where it is",
                        __FUNCTION__),
               index);
}

// The name of a check in messages
static UString coverageCheckName(const UINT8 check)
{
    switch (check) {
        case CoverageChecks::BootGuardIbb:         return UString("Boot Guard IBB");
        case CoverageChecks::BootGuardPostIbb:     return UString("Boot Guard post-IBB");
        case CoverageChecks::BootGuardObb:         return UString("Boot Guard OBB");
        case CoverageChecks::KeyManifestSignature: return UString("Key Manifest signature");
        case CoverageChecks::BootPolicySignature:  return UString("Boot Policy signature");
        case CoverageChecks::MicrosoftPmda:        return UString("Microsoft PMDA");
        case CoverageChecks::AmiV1:                return UString("AMI v1");
        case CoverageChecks::AmiV2:                return UString("AMI v2");
        case CoverageChecks::AmiV3:                return UString("AMI v3");
        case CoverageChecks::Phoenix:              return UString("Phoenix");
        case CoverageChecks::Insyde:               return UString("Insyde");
        case CoverageChecks::HpRanges:             return UString("HP signed ranges");
        case CoverageChecks::DellRanges:           return UString("Dell hashed ranges");
        case CoverageChecks::FspManifestSignature: return UString("Intel FSP boot manifest signature");
        case CoverageChecks::FspHash:              return UString("Intel FSP hash");
        case CoverageChecks::HpSignature:          return UString("HP signature");
        case CoverageChecks::PfrRanges:            return UString("Intel PFR flash ranges");
    }
    return usprintf("check %u", (UINT32)check);
}

void ParserContext::addCoverage(const UModelIndex & source, const UINT8 check, const UINT16 algorithm,
                                const UINT8 verdict, const UINT32 group, const UINT32 offset, const UINT32 size)
{
    if (!source.isValid())
        return;
    if (!model->inImage(source)) {
        if (coverageRefusedSources.insert(source.internalPointer()).second)
            msgInfo(UString(__FUNCTION__)
                        + UString(": the ")
                        + coverageCheckName(check)
                        + UString(" hash is held in decompressed data, the bytes it covers are not recorded"),
                    source);
        return;
    }
    COVERAGE_RECORD coverageRecord = { };
    coverageRecord.offset = offset;
    coverageRecord.size = size;
    coverageRecord.group = group;
    coverageRecord.algorithm = algorithm;
    coverageRecord.check = check;
    coverageRecord.verdict = verdict;
    (void)addRecord(source, coverageRecord);
}

void ParserContext::markProtectedRange(const UModelIndex & index, const PROTECTED_RANGE & range)
{
    markedProtectedRanges.push_back(range);
    markProtectedRangeRecursive(index, range);
}

USTATUS ParserContext::markProtectedRangeRecursive(const UModelIndex & index, const PROTECTED_RANGE & range)
{
    if (!index.isValid())
        return U_SUCCESS;

    // Mark compressed items
    UModelIndex parentIndex = model->parent(index);
    if (parentIndex.isValid() && model->compressed(index) && model->compressed(parentIndex)) {
        model->setMarking(index, model->marking(parentIndex));
    }
    // Mark normal items
    else {
        // An item across the cut of split data has two places, and is fully in range only with both
        const std::vector<std::pair<UINT32, UINT32>> places = model->imageRanges(index);
        bool partiallyInRange = false;
        bool fullyInRange = true;
        for (size_t i = 0; i < places.size(); i++) {
            const UINT32 currentOffset = places[i].first;
            const UINT32 currentSize = places[i].second;
            if (std::min(currentOffset + currentSize, range.Offset + range.Size)
                > std::max(currentOffset, range.Offset))
                partiallyInRange = true;
            if (range.Offset > currentOffset || currentOffset + currentSize > range.Offset + range.Size)
                fullyInRange = false;
        }

        if (partiallyInRange) {
            if (fullyInRange) { // Mark as fully in range
                if (range.Type == PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB) {
                    model->setMarking(index, BootGuardMarking::BootGuardFullyInRange);
                }
                else {
                    model->setMarking(index, BootGuardMarking::VendorFullyInRange);
                }
            }
            else { // Mark as partially in range
                model->setMarking(index, BootGuardMarking::PartiallyInRange);
            }
        }
    }

    for (int i = 0; i < model->rowCount(index); i++) {
        markProtectedRangeRecursive(index.model()->index(i, 0, index), range);
    }

    return U_SUCCESS;
}
