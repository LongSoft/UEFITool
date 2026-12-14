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

#include "messagenumbers.h"
#include "records.h"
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
