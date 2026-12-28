/* hp_volume_blocks.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the $HS2, $HCS and $HSS blocks of HP: two signatures and a checksum of the volume they stand in.
 */

#include "hp_volume_blocks.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../certificates.h"
#include "../../databases.h"
#include "../../der.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

extern const UByteArray HP_HS2_KEY_FILE_GUID // 69B6D35F-F052-4E73-9D07-19442EEB3F38
    ("\x5F\xD3\xB6\x69\x52\xF0\x73\x4E\x9D\x07\x19\x44\x2E\xEB\x3F\x38", 16);

extern const UByteArray HP_HSS_KEY_FILE_GUID // 298CAC74-76C2-4705-8DD2-26E44664E93D
    ("\x74\xAC\x8C\x29\xC2\x76\x05\x47\x8D\xD2\x26\xE4\x46\x64\xE9\x3D", 16);

extern const UByteArray HP_HSS_KEY_FILE_GUID_2 // 9FF956FE-7E07-487B-ACAC-185EE6367EAC
    ("\xFE\x56\xF9\x9F\x07\x7E\x7B\x48\xAC\xAC\x18\x5E\xE6\x36\x7E\xAC", 16);

struct HpVolumeBlock {
    UINT32 signature;
    const char* name;
    UINT32 size;
    UINT32 zerosOffset;
    UINT32 zerosSize;
};

static const HpVolumeBlock* volumeBlock(const ByteReader & reader, const UINT32 offset)
{
    static const UINT32 zerosOffset = offsetof(HP_VOLUME_SIGNATURE_BLOCK, Zeros);
    static const HpVolumeBlock blocks[] = {
        { HP_HS2_SIGNATURE, "HP $HS2 block", sizeof(HP_VOLUME_SIGNATURE_BLOCK), zerosOffset,
          sizeof(HP_VOLUME_SIGNATURE_BLOCK::Zeros) },
        { HP_HCS_SIGNATURE, "HP $HCS block", sizeof(HP_VOLUME_CHECKSUM_BLOCK),
          offsetof(HP_VOLUME_CHECKSUM_BLOCK, Zeros), sizeof(HP_VOLUME_CHECKSUM_BLOCK::Zeros) },
        { HP_HSS_SIGNATURE, "HP $HSS block", sizeof(HP_VOLUME_SIGNATURE_BLOCK), zerosOffset,
          sizeof(HP_VOLUME_SIGNATURE_BLOCK::Zeros) + sizeof(EFI_GUID) },
    };
    UINT32 signature = 0;
    if (!reader.read(offset, signature))
        return NULL;
    for (size_t i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        if (blocks[i].signature == signature)
            return &blocks[i];
    }
    return NULL;
}

UINT32 hpVolumeBlockSize(RawAreaSearch & search, const UINT32 offset)
{
    const HpVolumeBlock* block = volumeBlock(search.reader, offset);
    if (!block
        || !search.reader.fits(offset, block->size)
        || !isFilledWith(search.reader, (UINT64)offset + block->zerosOffset, block->zerosSize, 0))
        return 0;
    return block->size;
}

USTATUS parseHpVolumeBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent)
{
    const ByteReader reader(data);
    const HpVolumeBlock* block = volumeBlock(reader, 0);
    if (!block)
        return U_INVALID_PARAMETER;

    ItemInfo info;
    HP_VOLUME_SIGNATURE_BLOCK signature;
    if (block->signature == HP_HS2_SIGNATURE && reader.read(0, signature))
        info.text("GUID", guidToUString(signature.Guid, false));
    const UModelIndex index =
        context.model->addItem(localOffset, Types::HpVolumeBlock, 0, UString(block->name), UString(),
                               info.toString(), UByteArray(), data, UByteArray(), parent);
    if (context.model->inImage(index))
        context.verifyLater(ItemLists::HpVolumeBlocks, index);
    return U_SUCCESS;
}

bool findHpVolumeChecksum(const UByteArray & volume, UINT32 & offset, HP_VOLUME_CHECKSUM_BLOCK & block)
{
    const ByteReader reader(volume);
    const UINT32 size = (UINT32)volume.size();
    const UINT32 distances[] = { sizeof(block), sizeof(block) + sizeof(HP_VOLUME_SIGNATURE_BLOCK) };
    for (size_t i = 0; i < sizeof(distances) / sizeof(distances[0]); i++) {
        if (size < distances[i])
            return false;
        offset = size - distances[i];
        if (reader.read(offset, block)
            && block.Signature == HP_HCS_SIGNATURE
            && isFilledWith(reader, (UINT64)offset + offsetof(HP_VOLUME_CHECKSUM_BLOCK, Zeros),
                            sizeof(block.Zeros), 0))
            return true;
    }
    return false;
}

// A key of the image, the highest byte first
struct VolumeKey {
    UINT32 signature; // Of the kind of block it is for
    UString line;     // For the Security tab
    std::string modulus;
};

// The key in the section of its file, or nothing
static std::string keyOfSection(const UByteArray & body, const bool isPem)
{
    if (!isPem) {
        const std::string bytes = byteString(body);
        return std::string(bytes.rbegin(), bytes.rend());
    }
    const std::string text = byteString(body);
    const std::string begin = "-----BEGIN PUBLIC KEY-----";
    const std::string::size_type start = text.find(begin);
    if (start == std::string::npos)
        return std::string();
    const std::string::size_type keyStart = start + begin.size();
    const std::string::size_type end = text.find("-----END PUBLIC KEY-----", keyStart);
    if (end == std::string::npos)
        return std::string();
    return byteString(rsaModulusOfKeyInfo(fromBase64(text.substr(keyStart, end - keyStart))));
}

// The files can be in unpacked volumes, and an image can hold each of them more than once
static void collectKeys(const TreeModel* model, const UModelIndex & index, std::vector<VolumeKey> & keys)
{
    if (model->type(index) == Types::File) {
        const UByteArray guid = model->header(index).left(sizeof(EFI_GUID));
        const bool isHs2 = guid == HP_HS2_KEY_FILE_GUID;
        const bool isHss = guid == HP_HSS_KEY_FILE_GUID || guid == HP_HSS_KEY_FILE_GUID_2;
        if (isHs2 || isHss) {
            VolumeKey key;
            key.signature = isHs2 ? HP_HS2_SIGNATURE : HP_HSS_SIGNATURE;
            key.line = UString("Public key: in the file ") + model->name(index) + UString("\n");
            key.modulus = keyOfSection(model->body(model->index(0, 0, index)), isHss);
            if (key.modulus.size() == HP_SIGNATURE_SIZE && keys.size() < MAX_HP_KEY_FILES)
                keys.push_back(key);
            return;
        }
    }
    for (int i = 0; i < model->rowCount(index); i++)
        collectKeys(model, model->index(i, 0, index), keys);
}

static HpOpenedSignature openWithKeys(const std::vector<VolumeKey> & keys, const UINT32 kind,
                                      const std::string & signature)
{
    HpOpenedSignature opened;
    for (size_t i = 0; i < keys.size(); i++) {
        if (keys[i].signature != kind || !openHpSignatureWithKey(keys[i].modulus, signature, opened))
            continue;
        opened.keyLine = keys[i].line;
        break;
    }
    return opened;
}

// The volumes unpacked from what an item holds, without the ones inside of these
static void collectUnpackedVolumes(const TreeModel* model, const UModelIndex & index,
                                   std::vector<UModelIndex> & volumes)
{
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        if (model->type(child) == Types::Volume && !model->inImage(child))
            volumes.push_back(child);
        else
            collectUnpackedVolumes(model, child, volumes);
    }
}

// What a signature covers: the bytes, where they lie in the image or were unpacked from, and how to say it
struct SignedBytes {
    UByteArray bytes;
    ByteRanges range;
    UString text;
};

// The block doesn't say what it covers. That is the unpacked volume in the volume it stands in, except for a $HSS
// without a $HCS in front of it, which covers the bytes in front of itself
static const char* findSignedBytes(const ParserContext & context, const UModelIndex & item,
                                   const UModelIndex & volume, const bool isHss, SignedBytes & found)
{
    const TreeModel* model = context.model;
    const UINT32 base = model->base(volume);
    const UINT32 inFront = model->base(item) - base;
    LE_UINT32 previous = 0;
    const bool hasPrevious = inFront >= sizeof(HP_VOLUME_CHECKSUM_BLOCK)
        && ByteReader(context.openedImage).read(model->base(item) - sizeof(HP_VOLUME_CHECKSUM_BLOCK), previous);
    if (isHss && (!hasPrevious || previous != HP_HCS_SIGNATURE)) {
        found.bytes = context.openedImage.mid((int)base, (int)inFront);
        found.range.push_back(std::make_pair((UINT64)base, (UINT64)base + inFront));
        found.text = usprintf("base %Xh, size %Xh (%u)", base, inFront, inFront);
        return NULL;
    }
    std::vector<UModelIndex> volumes;
    collectUnpackedVolumes(model, volume, volumes);
    if (volumes.empty())
        return "its volume holds no unpacked volume";
    if (volumes.size() > 1)
        return "its volume holds more than one unpacked volume";
    found.bytes = model->full(volumes[0]);
    const UINT32 size = (UINT32)found.bytes.size();
    found.text = usprintf("unpacked volume, size %Xh (%u)", size, size);
    UModelIndex packed = volumes[0];
    while (!model->inImage(packed))
        packed = model->parent(packed);
    found.range.push_back(
        std::make_pair((UINT64)model->base(packed), (UINT64)model->base(packed) + model->fullSize(packed)));
    return NULL;
}

static ItemInfo verifySignature(ParserContext & context, const UModelIndex & item, const UModelIndex & volume,
                                const bool isHss, const HpOpenedSignature & opened)
{
    const char* label = "Signature";
    ItemInfo info;
    SignedBytes covered;
    const char* problem = findSignedBytes(context, item, volume, isHss, covered);
    if (problem == NULL && opened.hash.isEmpty())
        problem = "the image doesn't hold the key";
    if (problem == NULL && !context.takeHashingBudget((UINT64)covered.bytes.size()))
        problem = "there is too much to hash";
    UINT8 result = IntegrityResults::NotVerified;
    if (problem == NULL) {
        result = integrityResultOf(hashOf(opened.algorithm, covered.bytes) == opened.hash);
        info.result(label, result == IntegrityResults::Valid);
        info.text("Hash algorithm", hashTypeToUString(opened.algorithm));
        info.text("Signed data", covered.text);
    }
    else {
        info.notVerified(label, problem);
    }
    if (!covered.range.empty()) {
        addHpSignedRanges(context, item, opened.algorithm, result, covered.range);
        const UINT32 signature = context.model->base(item) + offsetof(HP_VOLUME_SIGNATURE_BLOCK, RsaSignature);
        context.addSignatureBlock(item, signature, signature + HP_SIGNATURE_SIZE);
    }
    if (result == IntegrityResults::Invalid)
        context.msgError(HpMessages::VolumeBlockSignatureInvalid,
                         UString("Signature of the ") + context.model->name(item) + UString(" is invalid"), item);
    return info;
}

static ItemInfo verifyChecksum(ParserContext & context, const UModelIndex & item, const UModelIndex & volume,
                               const UINT32 stored)
{
    const char* label = "Checksum";
    ItemInfo info;
    const UINT32 size = context.model->fullSize(volume);
    std::vector<UINT32> words;
    if (size % sizeof(UINT32) != 0
        || !ByteReader(context.openedImage).readArray(context.model->base(volume), size / sizeof(UINT32), words)) {
        info.notVerified(label, "its volume has no whole number of words");
        return info;
    }
    UINT32 sum = 0;
    for (size_t i = 0; i < words.size(); i++)
        sum += words[i];
    const UINT32 computed = stored - sum;
    if (stored == HP_VOLUME_CHECKSUM_NOT_SET && computed != stored) {
        info.text(label, UString("not set"));
        return info;
    }
    info.checksum(label, stored, computed, 8);
    if (computed != stored)
        context.msgError(HpMessages::VolumeBlockChecksumInvalid,
                         UString("Checksum of the HP $HCS block is invalid"), item);
    return info;
}

static void verifyBlock(ParserContext & context, const UModelIndex & item, const std::vector<VolumeKey> & keys)
{
    TreeModel* model = context.model;
    const UByteArray body = model->body(item);
    const ByteReader reader(body);
    const UModelIndex volume = model->findParentOfType(item, Types::Volume);
    ItemInfo info;
    HP_VOLUME_CHECKSUM_BLOCK checksum;
    if (reader.read(0, checksum) && checksum.Signature == HP_HCS_SIGNATURE) {
        if (volume.isValid())
            info = verifyChecksum(context, item, volume, checksum.Checksum);
        else
            info.notVerified("Checksum", "the block isn't in a volume");
        model->addInfoLine(item, info.lines());
        return;
    }
    HP_VOLUME_SIGNATURE_BLOCK block;
    if (!reader.read(0, block))
        return;
    const std::string signature(reinterpret_cast<const char*>(block.RsaSignature), sizeof(block.RsaSignature));
    const HpOpenedSignature opened = openWithKeys(keys, block.Signature, signature);
    if (volume.isValid())
        info = verifySignature(context, item, volume, block.Signature == HP_HSS_SIGNATURE, opened);
    else
        info.notVerified("Signature", "the block isn't in a volume");
    model->addInfoLine(item, info.lines());
    context.securityInfo += model->name(item) + usprintf(" found at base %Xh\n", model->base(item));
    context.securityInfo += opened.keyLine;
    context.securityInfo += UString("RSA signature:") + hexBytes(signature, true) + UString("\n");
    context.securityInfo += info.toString() + UString("\n");
}

void verifyHpVolumeBlocks(ParserContext & context, const UModelIndex & root)
{
    const std::vector<UModelIndex> & items = context.itemsToVerify[ItemLists::HpVolumeBlocks];
    if (items.empty())
        return;
    std::vector<VolumeKey> keys;
    collectKeys(context.model, root, keys);
    for (size_t i = 0; i < items.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyBlock(context, items[i], keys);
    context.leaveUnverified(items, MAX_VERIFIED_ITEMS, "Signature or checksum", "HP volume blocks",
                            IntegrityMechanisms::HpSignature, TCG_HASH_ALGORITHM_ID_SHA256);
}
