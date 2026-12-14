/* hp_signature_page.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's signature pages, called through the table of formats.
 */

#include "hp_signature_page.h"

#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../messagenumbers.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The second signature of the page that starts at the offset. Returns false if it has none
static bool readSecondSignature(const ByteReader & reader, const UINT64 offset, HP_SIGNATURE_PAGE_SECOND & second)
{
    return reader.read(offset + sizeof(HP_SIGNATURE_PAGE_HEADER), second)
        && hasHpMarker(second.Marker, HP_SIGNATURE_PAGE_SECOND_MARKER)
        && second.Zero == 0
        && hasHpMarker(second.End, HP_SIGNATURE_PAGE_END);
}

UINT32 hpSignaturePageSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    HP_SIGNATURE_PAGE_HEADER header;
    if (!reader.read(offset, header) || !hasHpMarker(header.Marker, HP_SIGNATURE_PAGE_MARKER) || header.Zero != 0)
        return 0;
    UINT32 size = sizeof(header);
    HP_SIGNATURE_PAGE_SECOND second;
    if (readSecondSignature(reader, offset, second))
        size += sizeof(second);
    if (!isFilledWith(reader, (UINT64)offset + size, HP_SIGNATURE_PAGE_SIZE - size, ERASED_BYTE))
        return 0;
    return HP_SIGNATURE_PAGE_SIZE;
}

USTATUS parseHpSignaturePage(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    HP_SIGNATURE_PAGE_SECOND second;
    const UINT32 signatureCount = readSecondSignature(ByteReader(data), 0, second) ? 2 : 1;
    ItemInfo info;
    info.number("Signatures", signatureCount);
    const UModelIndex index = context.model->addItem(
        localOffset, Types::VendorData, Subtypes::HpVendorData, UString("HP $FVMNSIG page"), UString(),
        info.toString(), UByteArray(), data, UByteArray(), fixedStateInRawArea(context.model, parent), parent);
    if (context.model->inImage(index))
        context.verifyLater(ItemLists::HpSignaturePages, index);
    return U_SUCCESS;
}

struct FlashVolume {
    UModelIndex index;
    UByteArray hash;
};

// The volumes of the flash with their hashes, without the ones inside of volumes or unpacked data
static void hashFlashVolumes(const ParserContext & context, const UModelIndex & index,
                             std::vector<FlashVolume> & volumes)
{
    const TreeModel* model = context.model;
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        if (!model->inImage(child))
            continue;
        if (model->type(child) != Types::Volume) {
            hashFlashVolumes(context, child, volumes);
            continue;
        }
        const UByteArray data = context.openedImage.mid(model->base(child), model->fullSize(child));
        UINT8 hash[SHA256_HASH_SIZE];
        sha256(data.constData(), (size_t)data.size(), hash);
        const FlashVolume volume = { child, UByteArray(reinterpret_cast<const char*>(hash), sizeof(hash)) };
        volumes.push_back(volume);
    }
}

// Looks for the volume that the first signature is the one of, as the page doesn't tell
static ItemInfo verifyFirstSignature(ParserContext & context, const UModelIndex & root, const UModelIndex & item,
                                     const UByteArray & hash, std::vector<FlashVolume> & volumes)
{
    const TreeModel* model = context.model;
    const char* label = "Signature 1";
    ItemInfo info;
    if (hash.isEmpty()) {
        info.notVerified(label, "the image doesn't hold the key");
        return info;
    }
    if (volumes.empty())
        hashFlashVolumes(context, root, volumes);
    for (size_t i = 0; i < volumes.size(); i++) {
        if (volumes[i].hash != hash)
            continue;
        const UINT32 offset = model->base(volumes[i].index);
        const UINT32 size = model->fullSize(volumes[i].index);
        info.result(label, true);
        info.text("Signed volume", usprintf("base %Xh, size %Xh (%u)", offset, size, size));
        addHpSignedRange(context, root, item, offset, size, true);
        return info;
    }
    info.text(label, UString("invalid, no volume has the signed hash"));
    context.msgError(HpMessages::SignaturePageHashUnknown,
                     UString("No volume has the hash that the HP $FVMNSIG page signs"), item);
    return info;
}

static void verifyPage(ParserContext & context, const UModelIndex & root, const UModelIndex & item,
                       std::vector<FlashVolume> & volumes)
{
    const UByteArray bytes = context.model->body(item);
    const ByteReader reader(bytes);
    HP_SIGNATURE_PAGE_HEADER header;
    if (!reader.read(0, header))
        return;
    context.securityInfo += usprintf("HP $FVMNSIG page found at base %Xh\n", context.model->base(item));
    const std::string signature(reinterpret_cast<const char*>(header.Signature), sizeof(header.Signature));
    UString keyLine;
    const UByteArray hash = openHpSignature(context, signature, keyLine);
    context.securityInfo += keyLine;
    ItemInfo info = verifyFirstSignature(context, root, item, hash, volumes);
    context.securityInfo += UString("RSA signature 1:") + hexBytes(signature, true) + UString("\n");

    HP_SIGNATURE_PAGE_SECOND second;
    if (readSecondSignature(reader, 0, second)) {
        info.notVerified("Signature 2", "the signed data isn't known");
        const std::string other(reinterpret_cast<const char*>(second.Signature), sizeof(second.Signature));
        context.securityInfo += UString("RSA signature 2:") + hexBytes(other, true) + UString("\n");
    }
    context.model->addInfoLine(item, info.toString());
    context.securityInfo += info.toString() + UString("\n");
}

// All volumes are hashed once for all pages
void verifyHpSignaturePages(ParserContext & context, const UModelIndex & root)
{
    const std::vector<UModelIndex> & pages = context.itemsToVerify[ItemLists::HpSignaturePages];
    std::vector<FlashVolume> volumes;
    for (size_t i = 0; i < pages.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyPage(context, root, pages[i], volumes);
}
