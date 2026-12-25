/* coreboot_vboot.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of key blocks, called through the table of formats, and the check of their signatures.
 */

#include "coreboot_vboot.h"

#include <cstddef>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

namespace {

struct VbootBlock {
    VBOOT_KEY_BLOCK keyBlock;
    VBOOT_PREAMBLE preamble;
    UINT32 keyBlockSize;
    UINT32 size; // Of both
};

// A number of the format stands for a key and a hash
struct VbootAlgorithm {
    UINT32 keyBits; // 0 for an unknown algorithm
    UINT32 exponent;
    UINT16 hash;
    const char* hashName;
};

// The public key of a key block, with the highest byte first
struct VbootDataKey {
    std::string modulus; // Empty if the key doesn't fit its algorithm
    VbootAlgorithm algorithm;
};

// What a signature is over, and where it is itself, in the opened image
struct SignedRange {
    UINT32 offset;
    UINT32 size;
    UINT32 signatureOffset;
    UINT32 signatureSize;
};

// What was found out about a signature
struct SignatureCheck {
    UINT8 result;
    const char* reason; // Why it isn't verified
};

}

// Three hashes for each of these keys, in this order. The last two have a small exponent
static VbootAlgorithm algorithmOf(const UINT64 number)
{
    static const UINT32 keyBits[] = { 1024, 2048, 4096, 8192, 2048, 3072 };
    static const UINT16 hashes[] = { TCG_HASH_ALGORITHM_ID_SHA1, TCG_HASH_ALGORITHM_ID_SHA256,
                                     TCG_HASH_ALGORITHM_ID_SHA512 };
    static const char* const hashNames[] = { "SHA-1", "SHA-256", "SHA-512" };
    static const size_t keyCount = sizeof(keyBits) / sizeof(keyBits[0]);
    static const size_t hashCount = sizeof(hashes) / sizeof(hashes[0]);
    static const size_t firstSmallExponent = 4;
    static const UINT32 smallExponent = 3;
    static const UINT32 usualExponent = 0x10001;
    if (number >= keyCount * hashCount) {
        const VbootAlgorithm unknown = { 0, 0, TCG_HASH_ALGORITHM_ID_NULL, "" };
        return unknown;
    }
    const size_t key = (size_t)number / hashCount;
    const size_t hash = (size_t)number % hashCount;
    VbootAlgorithm algorithm = { keyBits[key], usualExponent, hashes[hash], hashNames[hash] };
    if (key >= firstSmallExponent)
        algorithm.exponent = smallExponent;
    return algorithm;
}

static UString algorithmName(const UINT64 number)
{
    const VbootAlgorithm algorithm = algorithmOf(number);
    if (algorithm.keyBits == 0)
        return UString("unknown");
    return usprintf("RSA-%u with %s", algorithm.keyBits, algorithm.hashName);
}

// Whether what a structure at this offset leads to ends inside its part of the block. The offsets count from the
// structures themselves
static bool fitsPart(const size_t structure, const UINT64 offset, const UINT64 size, const UINT64 partSize)
{
    return offset <= partSize && size <= partSize && structure + offset + size <= partSize;
}

static bool keyFits(const size_t structure, const VBOOT_KEY & key, const UINT64 partSize)
{
    return fitsPart(structure, key.Offset, key.Size, partSize);
}

static bool signatureFits(const size_t structure, const VBOOT_SIGNATURE & signature, const UINT64 partSize)
{
    return fitsPart(structure, signature.Offset, signature.Size, partSize);
}

static bool readKeyBlock(const ByteReader & reader, const UINT64 offset, VBOOT_KEY_BLOCK & block)
{
    if (!reader.read(offset, block)
        || block.Signature1 != VBOOT_KEY_BLOCK_VALUE
        || block.Signature2 != VBOOT_KEY_BLOCK_VALUE2
        || block.MajorVersion != VBOOT_MAJOR_VERSION)
        return false;
    if (block.Size < sizeof(block) || block.Size > UINT32_MAX || !reader.fits(offset, block.Size))
        return false;
    return keyFits(offsetof(VBOOT_KEY_BLOCK, DataKey), block.DataKey, block.Size)
        && signatureFits(offsetof(VBOOT_KEY_BLOCK, Signature), block.Signature, block.Size);
}

static bool readPreamble(const ByteReader & reader, const UINT64 offset, VBOOT_PREAMBLE & preamble)
{
    if (!reader.read(offset, preamble) || preamble.MajorVersion != VBOOT_MAJOR_VERSION)
        return false;
    if (preamble.Size < sizeof(preamble) || preamble.Size > UINT32_MAX || !reader.fits(offset, preamble.Size))
        return false;
    // Its signature has to cover all of its fields
    return preamble.Signature.DataSize >= sizeof(preamble)
        && preamble.Signature.DataSize <= preamble.Size
        && signatureFits(offsetof(VBOOT_PREAMBLE, Signature), preamble.Signature, preamble.Size)
        && signatureFits(offsetof(VBOOT_PREAMBLE, BodySignature), preamble.BodySignature, preamble.Size);
}

// Code that looks for the block holds its signature too, so all fields have to make sense
static bool readBlock(const ByteReader & reader, const UINT32 offset, VbootBlock & block)
{
    if (!readKeyBlock(reader, offset, block.keyBlock)
        || !readPreamble(reader, offset + block.keyBlock.Size, block.preamble)
        || block.keyBlock.Size + block.preamble.Size > UINT32_MAX)
        return false;
    block.keyBlockSize = (UINT32)block.keyBlock.Size;
    block.size = (UINT32)(block.keyBlock.Size + block.preamble.Size);
    return true;
}

UINT32 vbootBlockSize(RawAreaSearch & search, const UINT32 offset)
{
    VbootBlock block;
    return readBlock(search.reader, offset, block) ? block.size : 0;
}

USTATUS parseVbootBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent)
{
    VbootBlock block;
    if (!readBlock(ByteReader(data), 0, block))
        return U_INVALID_PARAMETER;

    const VBOOT_KEY_BLOCK & keyBlock = block.keyBlock;
    const VBOOT_PREAMBLE & preamble = block.preamble;
    ItemInfo info;
    info.text("Key block version", usprintf("%u.%u", keyBlock.MajorVersion, keyBlock.MinorVersion));
    info.named("Data key algorithm", keyBlock.DataKey.Algorithm, algorithmName(keyBlock.DataKey.Algorithm));
    info.number("Data key version", keyBlock.DataKey.Version);
    info.text("Preamble version", usprintf("%u.%u", preamble.MajorVersion, preamble.MinorVersion));
    info.number("Firmware version", preamble.FirmwareVersion);
    if (preamble.BodySignature.DataSize != 0 && preamble.BodySignature.DataSize <= UINT32_MAX)
        info.size("Signed size", (UINT32)preamble.BodySignature.DataSize);
    TreeModel* model = context.model;
    const int headerSize = (int)block.keyBlockSize;
    const UModelIndex index =
        model->addItem(localOffset, Types::VbootBlock, 0, UString("Verified boot block"), UString(),
                       info.toString(), data.left(headerSize), data.mid(headerSize), UByteArray(), parent);
    if (model->inImage(index)) {
        UINT32 areaEnd = 0;
        model->setText(index, context.flashAreaAt(model->base(index), areaEnd));
        context.verifyLater(ItemLists::VbootBlocks, index);
    }
    return U_SUCCESS;
}

static VbootDataKey readDataKey(const ByteReader & reader, const UINT32 base, const VBOOT_KEY & key)
{
    VbootDataKey result;
    result.algorithm = algorithmOf(key.Algorithm);
    static const UINT32 bitsPerWord = 32;
    const UINT64 offset = base + offsetof(VBOOT_KEY_BLOCK, DataKey) + key.Offset;
    const UINT32 modulusSize = result.algorithm.keyBits / 8;
    VBOOT_KEY_DATA start;
    std::vector<UINT8> modulus;
    const bool fits = key.Size >= sizeof(start) + (UINT64)modulusSize
        && reader.read(offset, start)
        && start.ModulusWords == result.algorithm.keyBits / bitsPerWord
        && reader.readArray(offset + sizeof(start), modulusSize, modulus);
    if (fits)
        result.modulus.assign(modulus.rbegin(), modulus.rend());
    return result;
}

static SignatureCheck verifySignature(const UByteArray & image, const VbootDataKey & key,
                                      const SignedRange & range)
{
    SignatureCheck check = { IntegrityResults::NotVerified, "the algorithm isn't supported" };
    if (key.modulus.empty())
        return check;
    const UByteArray signature = image.mid((int)range.signatureOffset, (int)range.signatureSize);
    const UByteArray data = image.mid((int)range.offset, (int)range.size);
    const rsa_signature_check result =
        rsa_check_signature(reinterpret_cast<const UINT8*>(key.modulus.data()), (UINT32)key.modulus.size(),
                            key.algorithm.exponent, reinterpret_cast<const UINT8*>(signature.constData()),
                            (UINT32)signature.size(), TCG_SIGNATURE_SCHEME_ID_RSASSA, key.algorithm.hash,
                            reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size());
    if (result != RSA_SIGNATURE_NOT_SUPPORTED)
        check.result = integrityResultOf(result == RSA_SIGNATURE_VALID);
    return check;
}

// The area that holds the files a key block is for, in the flash map that has the area of the block
static const FlashMapArea* signedArea(const ParserContext & context, const UINT32 base)
{
    static const struct {
        const char* block;
        const char* files;
    } pairs[] = { { "VBLOCK_A", "FW_MAIN_A" }, { "VBLOCK_B", "FW_MAIN_B" } };
    const std::vector<FlashMapArea> & areas = context.flashMapAreas;
    for (size_t pair = 0; pair < sizeof(pairs) / sizeof(pairs[0]); pair++) {
        for (size_t i = 0; i < areas.size(); i++) {
            if (base < areas[i].start || base >= areas[i].end || areas[i].name != UString(pairs[pair].block))
                continue;
            for (size_t j = 0; j < areas.size(); j++) {
                if (areas[j].map == areas[i].map && areas[j].name == UString(pairs[pair].files))
                    return &areas[j];
            }
        }
    }
    return NULL;
}

static void addResult(ParserContext & context, const UModelIndex & item, const VbootDataKey & key,
                      const SignedRange & range, const SignatureCheck & check)
{
    context.integrityGroups++;
    context.addIntegrity(item, IntegrityMechanisms::VbootSignature, key.algorithm.hash, check.result,
                         context.integrityGroups, range.offset, range.size);
    context.addSignatureBlock(item, range.signatureOffset, range.signatureOffset + range.signatureSize);
}

static void addInfo(const char* label, const SignatureCheck & check, ItemInfo & info)
{
    if (check.result == IntegrityResults::NotVerified)
        info.notVerified(label, check.reason);
    else
        info.result(label, check.result == IntegrityResults::Valid);
}

static void verifyPreamble(ParserContext & context, const UModelIndex & item, const VbootDataKey & key,
                           const VbootBlock & block, ItemInfo & info)
{
    const VBOOT_SIGNATURE & signature = block.preamble.Signature;
    const UINT32 start = context.model->base(item) + block.keyBlockSize;
    const SignedRange range = { start, (UINT32)signature.DataSize,
                                (UINT32)(start + offsetof(VBOOT_PREAMBLE, Signature) + signature.Offset),
                                (UINT32)signature.Size };
    const SignatureCheck check = verifySignature(context.openedImage, key, range);
    addResult(context, item, key, range, check);
    addInfo("Preamble signature", check, info);
    if (check.result == IntegrityResults::Invalid)
        context.msgError(VbootMessages::PreambleSignatureInvalid,
                         UString("Signature of the verified boot block is invalid"), item);
}

static void verifyFiles(ParserContext & context, const UModelIndex & item, const VbootDataKey & key,
                        const VbootBlock & block, ItemInfo & info)
{
    static const char* const label = "Firmware signature";
    const VBOOT_SIGNATURE & signature = block.preamble.BodySignature;
    const FlashMapArea* const area = signedArea(context, context.model->base(item));
    if (area == NULL) {
        info.notVerified(label, "no flash map has the area for it");
        return;
    }
    if (signature.DataSize > area->end - area->start) {
        info.notVerified(label, "the area is too small");
        return;
    }
    // The files with these headers can be anywhere in the area
    if (signature.DataSize == 0) {
        info.notVerified(label, "a hash of the file headers takes its place");
        context.integrityGroups++;
        context.addIntegrity(item, IntegrityMechanisms::VbootSignature, key.algorithm.hash,
                             IntegrityResults::NotVerified, context.integrityGroups, (UINT32)area->start,
                             (UINT32)(area->end - area->start));
        return;
    }
    const UINT32 preamble = context.model->base(item) + block.keyBlockSize;
    const SignedRange range = { (UINT32)area->start, (UINT32)signature.DataSize,
                                (UINT32)(preamble + offsetof(VBOOT_PREAMBLE, BodySignature) + signature.Offset),
                                (UINT32)signature.Size };
    const SignatureCheck check = verifySignature(context.openedImage, key, range);
    addResult(context, item, key, range, check);
    addInfo(label, check, info);
    if (check.result == IntegrityResults::Invalid)
        context.msgError(VbootMessages::FilesSignatureInvalid,
                         UString("Signature of the firmware in ") + area->name + UString(" is invalid"), item);
}

void verifyVbootBlocks(ParserContext & context)
{
    TreeModel* model = context.model;
    const std::vector<UModelIndex> & items = context.itemsToVerify[ItemLists::VbootBlocks];
    const ByteReader reader(context.openedImage);
    for (size_t i = 0; i < items.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const UINT32 base = model->base(items[i]);
        VbootBlock block;
        if (!readBlock(reader, base, block))
            continue;
        const VbootDataKey key = readDataKey(reader, base, block.keyBlock.DataKey);
        ItemInfo results;
        results.notVerified("Key block signature", "its key is in another area");
        verifyPreamble(context, items[i], key, block, results);
        verifyFiles(context, items[i], key, block, results);
        model->addInfoLine(items[i], results.toString());
        context.securityInfo += usprintf("Verified boot block found at base %Xh\n", base);
        context.securityInfo += model->text(items[i]) + UString("\n") + results.toString() + UString("\n");
    }
}
