/* hp_boot_block.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's boot block backups, called through the table of formats.
 */

#include "hp_boot_block.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"

// File with the end of the flash in HP's backup of the boot block
extern const UByteArray HP_BOOT_BLOCK_BIOS_FILE_GUID // 6C2625BF-FCEF-4F5E-A3A0-7AB20086C4FB
    ("\xBF\x25\x26\x6C\xEF\xFC\x5E\x4F\xA3\xA0\x7A\xB2\x00\x86\xC4\xFB", 16);

UINT32 hpBootBlockSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    HP_BOOT_BLOCK_HEADER header;
    if (!reader.read(offset, header) || header.Size < HP_BOOT_BLOCK_MIN_SIZE || !reader.fits(offset, header.Size))
        return 0;
    if (!hasHpMarker(header.Marker, HP_BOOT_BLOCK_MARKER) && !hasHpMarker(header.Marker, HP_BOOT_BLOCK_MARKER2))
        return 0;
    const UINT64 contentOffset = (UINT64)offset + sizeof(header);
    const UINT32 contentSize = header.Size - sizeof(header);
    EFI_FFS_FILE_HEADER fileHeader;
    if (readValidFileHeader(reader, contentOffset, fileHeader) && uint24ToUint32(fileHeader.Size) <= contentSize)
        return header.Size;
    if (header.Size == HP_BOOT_BLOCK_MIN_SIZE && isFilledWith(reader, contentOffset, contentSize, ERASED_BYTE))
        return header.Size;
    return isLzmaStream(reader, contentOffset, HP_BOOT_BLOCK_MAX_UNPACKED) ? (UINT32)header.Size : 0;
}

static void parsePackedVolumes(ParserContext & context, const UByteArray & data, const UModelIndex & index)
{
    if (!context.mayUnpack(index))
        return;
    UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
    UINT32 dictionarySize = 0;
    UByteArray unpacked;
    const UByteArray stream = data.mid(sizeof(HP_BOOT_BLOCK_HEADER));
    const USTATUS result = decompress(stream, EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize, unpacked);
    if (result != U_SUCCESS || unpacked.isEmpty()) {
        context.model->setPacking(index, COMPRESSION_ALGORITHM_LZMA);
        context.msgError(HpMessages::BootBlockUnpackFailed, UString("HP boot block backup can't be unpacked"),
                         index);
        return;
    }
    context.model->addInfoLine(index, UString("Compression algorithm: ") + compressionTypeToUString(algorithm));
    if (!context.mayUnpack(index, (UINT64)unpacked.size()))
        return;
    context.setUnpackedData(index, unpacked, algorithm);
    context.searchUnpackedData(index);
}

// What follows the files is blank
static void parseFiles(ParserContext & context, const UByteArray & data, const UModelIndex & index)
{
    const ByteReader reader(data);
    UINT32 offset = sizeof(HP_BOOT_BLOCK_HEADER);
    EFI_FFS_FILE_HEADER fileHeader;
    while (readValidFileHeader(reader, offset, fileHeader) && !context.hasMaxItems(index)) {
        const UByteArray file = data.mid(offset, uint24ToUint32(fileHeader.Size));
        if (parseFile(context, file, offset, index) != U_SUCCESS)
            addPadding(context.model, offset, file, index);
        offset += (UINT32)file.size();
    }
    if (offset != sizeof(HP_BOOT_BLOCK_HEADER) && offset < (UINT32)data.size())
        addPadding(context.model, offset, data.mid(offset), index);
}

USTATUS parseHpBootBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    const ByteReader reader(data);
    HP_BOOT_BLOCK_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_PARAMETER;
    const UINT32 contentSize = (UINT32)data.size() - sizeof(header);
    const bool signatureOnly = isFilledWith(reader, sizeof(header), contentSize, ERASED_BYTE);
    const char* name = signatureOnly ? "HP boot block signature" : "HP boot block backup";
    const UINT8 subtype = signatureOnly ? Subtypes::SignatureHpBootBlock : Subtypes::BackupHpBootBlock;
    ItemInfo info;
    if (hasHpMarker(header.Marker, HP_BOOT_BLOCK_MARKER)) {
        info.text("Marker", UString(HP_BOOT_BLOCK_MARKER));
        info.hex("Number", header.Number);
    }
    else {
        info.text("Marker", UString(HP_BOOT_BLOCK_MARKER2));
    }
    const UModelIndex index =
        context.model->addItem(localOffset, Types::HpBootBlock, subtype, UString(name), UString(), info.toString(),
                               data.left(sizeof(header)), data.mid(sizeof(header)), UByteArray(), parent);
    if (isLzmaStream(reader, sizeof(header), HP_BOOT_BLOCK_MAX_UNPACKED))
        parsePackedVolumes(context, data, index);
    else
        parseFiles(context, data, index);
    if (context.model->inImage(index))
        context.verifyLater(ItemLists::HpBootBlocks, index);
    return U_SUCCESS;
}

struct SignedRange {
    UINT32 offset;
    UINT32 size; // 0 if it isn't known
};

// The signature covers the files of the backup. A block without them has the signature of the boot block itself,
// from the end of the volume that the page in front signs to the end of the flash
static SignedRange findSignedRange(const TreeModel* model, const UModelIndex & item, const bool isBackup)
{
    const UINT32 bodyOffset = model->base(item) + model->headerSize(item);
    SignedRange range = { bodyOffset, 0 };
    for (int i = 0; i < model->rowCount(item); i++) {
        const UModelIndex file = model->index(i, 0, item);
        if (model->type(file) == Types::File)
            range.size = model->base(file) + model->fullSize(file) - bodyOffset;
    }
    if (isBackup || item.row() == 0)
        return range;
    const UModelIndex parent = model->parent(item);
    INTEGRITY_RECORD page;
    if (!model->record(model->index(item.row() - 1, 0, parent), page)
        || page.mechanism != IntegrityMechanisms::HpSignature
        || page.result != IntegrityResults::Valid)
        return range;
    range.offset = page.offset + page.size;
    const UINT32 flashEnd = model->base(parent) + model->fullSize(parent);
    range.size = std::max(range.offset, flashEnd) - range.offset;
    return range;
}

static ItemInfo verifySignedRange(ParserContext & context, const UModelIndex & item, const UByteArray & signedHash,
                                  const bool isBackup)
{
    const char* label = "Signature";
    ItemInfo info;
    const SignedRange range = findSignedRange(context.model, item, isBackup);
    const char* problem = NULL;
    if (range.size == 0)
        problem = "the signed data wasn't found";
    else if (!context.takeHashingBudget(range.size))
        problem = "there is too much to hash";
    if (problem != NULL) {
        info.notVerified(label, problem);
        return info;
    }
    const UByteArray data = context.openedImage.mid(range.offset, range.size);
    const UINT32 size = (UINT32)data.size();
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.constData(), (size_t)size, hash);
    const bool valid = memcmp(hash, signedHash.constData(), sizeof(hash)) == 0;
    info.result(label, valid);
    info.text("Signed data", usprintf("base %Xh, size %Xh (%u)", range.offset, size, size));
    addHpSignedRange(context, item, range.offset, size, valid);
    if (!valid) {
        const char* backup = isBackup ? " backup" : "";
        context.msgError(HpMessages::BootBlockSignatureInvalid,
                         usprintf("Signature of the HP boot block%s is invalid", backup), item);
    }
    return info;
}

static void verifyBlock(ParserContext & context, const UModelIndex & item)
{
    TreeModel* model = context.model;
    const UByteArray header = model->header(item);
    const std::string signature(header.constData() + offsetof(HP_BOOT_BLOCK_HEADER, Signature), HP_SIGNATURE_SIZE);
    ItemInfo info;
    if (signature == std::string(HP_SIGNATURE_SIZE, '\0')) {
        info.text("Signature", UString("none"));
        model->addInfoLine(item, info.toString());
        return;
    }
    UString keyLine;
    const UByteArray signedHash = openHpSignature(context, signature, keyLine);
    if (signedHash.isEmpty()) {
        info.notVerified("Signature", "the image doesn't hold the key");
    }
    else {
        const UByteArray body = model->body(item);
        const bool isBackup = !isFilledWith(ByteReader(body), 0, (UINT32)body.size(), ERASED_BYTE);
        info = verifySignedRange(context, item, signedHash, isBackup);
    }
    model->addInfoLine(item, info.toString());
    context.securityInfo += model->name(item) + usprintf(" found at base %Xh\n", model->base(item));
    context.securityInfo += keyLine;
    context.securityInfo += UString("RSA signature:") + hexBytes(signature, true) + UString("\n");
    context.securityInfo += info.toString() + UString("\n");
}

void verifyHpBootBlocks(ParserContext & context)
{
    const std::vector<UModelIndex> & blocks = context.itemsToVerify[ItemLists::HpBootBlocks];
    for (size_t i = 0; i < blocks.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyBlock(context, blocks[i]);
    context.leaveUnverified(blocks, MAX_VERIFIED_ITEMS, "Signature", "HP boot blocks",
                            IntegrityMechanisms::HpSignature, TCG_HASH_ALGORITHM_ID_SHA256);
}

// The packed sections of the files in HP's boot block backup hold areas of the flash instead of more sections.
// Returns whether the section is such a one
bool parseHpBootBlockSection(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UModelIndex block = model->parent(model->parent(index));
    if (!block.isValid() || model->type(block) != Types::HpBootBlock)
        return false;
    if (!context.mayUnpack(index))
        return true;
    // One of the files holds the end of the flash, on AMD platforms with the directories of the PSP in it
    UModelIndex imageIndex;
    if (model->header(model->parent(index)).left(sizeof(EFI_GUID)) != HP_BOOT_BLOCK_BIOS_FILE_GUID
        || parseNestedImage(context, NestedAmdFlashEnd, model->wholeBody(index), model->headerSize(index), index,
                            imageIndex)
            != U_SUCCESS)
        context.searchUnpackedData(index);
    return true;
}
