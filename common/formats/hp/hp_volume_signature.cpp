/* hp_volume_signature.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the signature of a volume with the version block of HP.
 */

#include "hp_volume_signature.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../protectedranges.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "hp_signature.h"
#include "hp_version_block.h"

// Nothing marks a signature, so only its place between free space and the version block tells what it is
UINT32 hpVolumeSignatureSize(RawAreaSearch & search, const UINT32 offset)
{
    const UINT64 blockOffset = (UINT64)offset + HP_SIGNATURE_SIZE;
    if (blockOffset + sizeof(HP_VERSION_BLOCK) != (UINT64)search.data.size()
        || hpVersionBlockSize(search, (UINT32)blockOffset) == 0
        || isUniformByte(search.data.mid(offset, HP_SIGNATURE_SIZE), (UINT8)search.data.at(offset)))
        return 0;
    return HP_SIGNATURE_SIZE;
}

USTATUS parseHpVolumeSignature(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent)
{
    const UModelIndex index =
        context.model->addItem(localOffset, Types::HpVolumeSignature, 0, UString("HP volume signature"), UString(),
                               UString(), UByteArray(), data, UByteArray(), parent);
    if (context.model->inImage(index))
        context.verifyLater(ItemLists::HpVolumeSignatures, index);
    return U_SUCCESS;
}

// Whether the signed hash is the one of the volume. Returns why that can't be told, or NULL
static const char* judgeSignature(ParserContext & context, const HASHED_REGION_RECORD & volume,
                                  const ByteRanges & ranges, const HpOpenedSignature & opened, UINT8 & result)
{
    result = IntegrityResults::NotVerified;
    if (opened.hash.isEmpty())
        return "the image doesn't hold the key";
    if (!context.takeHashingBudget(volume.size))
        return "there is too much to hash";
    const UByteArray bytes = withErasedGaps(context.openedImage, volume, ranges);
    if (hashOf(opened.algorithm, bytes) == opened.hash)
        result = IntegrityResults::Valid;
    else if (volume.offset % HP_SIGNED_VOLUME_BOUNDARY == 0)
        result = IntegrityResults::Invalid;
    else
        return "the signed data isn't known";
    return NULL;
}

static ItemInfo verifySignature(ParserContext & context, const UModelIndex & item,
                                const HpOpenedSignature & opened)
{
    const char* label = "Signature";
    const TreeModel* model = context.model;
    const UModelIndex volume = model->findParentOfType(item, Types::Volume);
    const UINT32 signatureStart = model->base(item);
    const UINT32 signatureEnd = signatureStart + HP_SIGNATURE_SIZE;
    HASHED_REGION_RECORD signedVolume = { };
    if (volume.isValid()) {
        signedVolume.offset = model->base(volume);
        signedVolume.size = model->fullSize(volume);
    }
    ItemInfo info;
    if (signedVolume.offset + signedVolume.size != signatureEnd + sizeof(HP_VERSION_BLOCK)) {
        info.notVerified(label, "it isn't at the end of a volume");
        return info;
    }
    // All but the signature itself and the checksum at the end of the version block
    ByteRanges ranges;
    ranges.push_back(std::make_pair((UINT64)signedVolume.offset, (UINT64)signatureStart));
    ranges.push_back(
        std::make_pair((UINT64)signatureEnd, (UINT64)signatureEnd + offsetof(HP_VERSION_BLOCK, Checksum)));

    UINT8 result = IntegrityResults::NotVerified;
    const char* problem = judgeSignature(context, signedVolume, ranges, opened, result);
    if (problem != NULL)
        info.notVerified(label, problem);
    else
        info.result(label, result == IntegrityResults::Valid);
    if (!opened.hash.isEmpty())
        info.text("Hash algorithm", hashTypeToUString(opened.algorithm));
    if (problem == NULL)
        info.text("Signed volume",
                  usprintf("base %Xh, size %Xh (%u)", (UINT32)signedVolume.offset, (UINT32)signedVolume.size,
                           (UINT32)signedVolume.size));
    addHpSignedRanges(context, item, opened.algorithm, result, ranges);
    context.addSignatureBlock(item, signatureStart, signatureEnd);
    if (result == IntegrityResults::Invalid)
        context.msgError(HpMessages::VolumeSignatureInvalid, UString("HP volume signature is invalid"), item);
    return info;
}

void verifyHpVolumeSignatures(ParserContext & context, const UModelIndex & root)
{
    TreeModel* model = context.model;
    const std::vector<UModelIndex> & items = context.itemsToVerify[ItemLists::HpVolumeSignatures];
    for (size_t i = 0; i < items.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const std::string signature = byteString(model->body(items[i]));
        const HpOpenedSignature opened = openHpSignatureWithBootKey(context, root, signature);
        const ItemInfo info = verifySignature(context, items[i], opened);
        model->addInfoLine(items[i], info.lines());
        context.securityInfo += usprintf("HP volume signature found at base %Xh\n", model->base(items[i]));
        context.securityInfo += opened.keyLine;
        context.securityInfo += UString("RSA signature:") + hexBytes(signature, true) + UString("\n");
        context.securityInfo += info.toString() + UString("\n");
    }
    context.leaveUnverified(items, MAX_VERIFIED_ITEMS, "Signature", "HP volume signatures",
                            IntegrityMechanisms::HpSignature, TCG_HASH_ALGORITHM_ID_SHA256);
}
