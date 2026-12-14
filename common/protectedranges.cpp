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

#include "crypto/sha1.h"
#include "crypto/sha2.h"
#include "crypto/sm3.h"
#include "messagenumbers.h"
#include "records.h"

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

bool isRangeInImage(ParserContext & context, const UModelIndex & root, const PROTECTED_RANGE & range,
                    const char* kind)
{
    if ((UINT64)range.Offset + range.Size <= (UINT64)context.openedImage.size())
        return true;
    context.msgWarning(
        ProtectedRangeMessages::OutsideImage,
        rangeText(kind, range) + UString(" is outside of the opened image, its hash can't be verified"), root);
    return false;
}

UByteArray hashOf(const UINT16 algorithm, const UByteArray & data)
{
    UINT8 hash[SHA512_HASH_SIZE] = { };
    int size = 0;
    switch (algorithm) {
        case TCG_HASH_ALGORITHM_ID_SHA1:
            sha1(data.constData(), data.size(), hash);
            size = SHA1_HASH_SIZE;
            break;
        case TCG_HASH_ALGORITHM_ID_SHA256:
            sha256(data.constData(), data.size(), hash);
            size = SHA256_HASH_SIZE;
            break;
        case TCG_HASH_ALGORITHM_ID_SHA384:
            sha384(data.constData(), data.size(), hash);
            size = SHA384_HASH_SIZE;
            break;
        case TCG_HASH_ALGORITHM_ID_SHA512:
            sha512(data.constData(), data.size(), hash);
            size = SHA512_HASH_SIZE;
            break;
        case TCG_HASH_ALGORITHM_ID_SM3:
            sm3(data.constData(), data.size(), hash);
            size = SM3_HASH_SIZE;
            break;
    }
    return UByteArray(reinterpret_cast<const char*>(hash), size);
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
