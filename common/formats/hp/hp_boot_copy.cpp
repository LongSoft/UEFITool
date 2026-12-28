/* hp_boot_copy.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the signed copy of the boot block in older firmware of HP.
 */

#include "hp_boot_copy.h"

#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_section.h"
#include "hp_signature.h"

extern const UByteArray HP_BOOT_COPY_FILE_GUID // 05B3AFFD-F7CC-4C0A-A19A-A9774E2675D7
    ("\xFD\xAF\xB3\x05\xCC\xF7\x0A\x4C\xA1\x9A\xA9\x77\x4E\x26\x75\xD7", 16);

extern const UByteArray HP_BOOT_COPY_SIGNATURE_FILE_GUID // 0CFC0607-AD48-479A-8DAA-FFCBD38583CE
    ("\x07\x06\xFC\x0C\x48\xAD\x9A\x47\x8D\xAA\xFF\xCB\xD3\x85\x83\xCE", 16);

static bool hasMark(const ByteReader & reader, const UINT64 offset)
{
    HP_BOOT_COPY_MARK mark;
    return reader.read(offset, mark)
        && hasHpMarker(mark.Marker, HP_BOOT_COPY_MARKER)
        && mark.Number == HP_BOOT_COPY_NUMBER;
}

UINT32 hpBootCopyMarkSize(RawAreaSearch & search, const UINT32 offset)
{
    const UINT32 blankSize = HP_BOOT_COPY_PAGE_SIZE - (UINT32)sizeof(HP_BOOT_COPY_MARK);
    if (!hasMark(search.reader, offset)
        || !isFilledWith(search.reader, (UINT64)offset + sizeof(HP_BOOT_COPY_MARK), blankSize, ERASED_BYTE))
        return 0;
    return HP_BOOT_COPY_PAGE_SIZE;
}

USTATUS parseHpBootCopyMark(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    ItemInfo info;
    info.text("Marker", UString(HP_BOOT_COPY_MARKER));
    context.model->addItem(localOffset, Types::HpBootCopyMark, 0, UString("HP boot block copy, already used"),
                           UString(), info.toString(), data.left(sizeof(HP_BOOT_COPY_MARK)),
                           data.mid(sizeof(HP_BOOT_COPY_MARK)), UByteArray(), parent);
    return U_SUCCESS;
}

USTATUS parseHpBootCopySignature(ParserContext & context, const UModelIndex & section)
{
    TreeModel* model = context.model;
    if (model->bodySize(section) != HP_SIGNATURE_SIZE)
        return U_INVALID_PARAMETER;
    const UModelIndex file = model->findParentOfType(section, Types::File);
    model->setText(file, UString("Signature of the boot block copy"));
    if (model->inImage(file) && model->parent(section) == file)
        context.verifyLater(ItemLists::HpBootCopySignatures, file);
    return U_SUCCESS;
}

// The file with the copy, in the volume of the one with the signature
static UModelIndex findCopy(const TreeModel* model, const UModelIndex & volume)
{
    for (int i = 0; i < model->rowCount(volume); i++) {
        const UModelIndex file = model->index(i, 0, volume);
        const bool isFile = model->type(file) == Types::File;
        if (isFile && model->header(file).left(sizeof(EFI_GUID)) == HP_BOOT_COPY_FILE_GUID)
            return file;
    }
    return UModelIndex();
}

// The copy is the end of the flash, packed into a compressed section with a raw one in it
static bool findBootBlock(const TreeModel* model, const UModelIndex & copy, const UModelIndex & bootVolume,
                          BOOT_BLOCK_COPY_RECORD & bootBlock)
{
    const UModelIndex unpacked = model->index(0, 0, model->index(0, 0, copy));
    if (!unpacked.isValid() || !bootVolume.isValid() || model->type(unpacked) != Types::Section)
        return false;
    const UINT32 flashEnd = model->base(bootVolume) + model->fullSize(bootVolume);
    if (model->subtype(unpacked) != EFI_SECTION_RAW || model->bodySize(unpacked) > flashEnd)
        return false;
    bootBlock.offset = flashEnd - model->bodySize(unpacked);
    bootBlock.size = model->bodySize(unpacked);
    return bootBlock.size != 0;
}

static ItemInfo verifyCopy(ParserContext & context, const UModelIndex & item, const UModelIndex & copy,
                           const HpOpenedSignature & opened)
{
    const char* label = "Signature";
    const TreeModel* model = context.model;
    const UINT32 offset = model->base(copy) + model->headerSize(copy);
    const UINT32 size = model->bodySize(copy);
    UINT8 result = IntegrityResults::NotVerified;
    ItemInfo info;
    if (opened.hash.isEmpty())
        info.notVerified(label, "the image doesn't hold the key");
    else if (!context.takeHashingBudget(size))
        info.notVerified(label, "there is too much to hash");
    else {
        const bool valid = hashOf(opened.algorithm, model->body(copy)) == opened.hash;
        result = integrityResultOf(valid);
        info.result(label, valid);
        info.text("Hash algorithm", hashTypeToUString(opened.algorithm));
        info.text("Signed data", usprintf("base %Xh, size %Xh (%u)", offset, size, size));
    }
    const ByteRanges range(1, std::make_pair((UINT64)offset, (UINT64)offset + size));
    addHpSignedRanges(context, item, opened.algorithm, result, range);
    const UModelIndex section = model->index(0, 0, item);
    const UINT32 signature = model->base(section) + model->headerSize(section);
    context.addSignatureBlock(item, signature, signature + HP_SIGNATURE_SIZE);
    if (result == IntegrityResults::Invalid)
        context.msgError(HpMessages::BootCopySignatureInvalid,
                         UString("Signature of the HP boot block copy is invalid"), item);

    // The firmware takes only a copy that is signed, and that it didn't mark yet
    const UModelIndex volume = model->parent(copy);
    const UByteArray volumeHeader = model->header(volume);
    const bool isUsed = hasMark(ByteReader(volumeHeader), 0);
    BOOT_BLOCK_COPY_RECORD bootBlock = { };
    if (findBootBlock(model, copy, opened.bootVolume, bootBlock)) {
        info.text("Boot block",
                  usprintf("base %Xh, size %Xh (%u)", (UINT32)bootBlock.offset, (UINT32)bootBlock.size,
                           (UINT32)bootBlock.size));
        if (result == IntegrityResults::Valid && !isUsed)
            (void)context.addRecord(item, bootBlock);
    }
    info.yesNo("Already used", isUsed);
    return info;
}

void verifyHpBootCopies(ParserContext & context, const UModelIndex & root)
{
    TreeModel* model = context.model;
    const std::vector<UModelIndex> & items = context.itemsToVerify[ItemLists::HpBootCopySignatures];
    for (size_t i = 0; i < items.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const UModelIndex copy = findCopy(model, model->parent(items[i]));
        const std::string signature = byteString(model->body(model->index(0, 0, items[i])));
        ItemInfo info;
        HpOpenedSignature opened;
        if (copy.isValid()) {
            model->setText(copy, UString("Boot block copy"));
            opened = openHpSignatureWithBootKey(context, root, signature);
            info = verifyCopy(context, items[i], copy, opened);
        }
        else {
            info.notVerified("Signature", "its volume holds no copy");
        }
        model->addInfoLine(items[i], info.lines());
        context.securityInfo +=
            usprintf("Signature of the HP boot block copy found at base %Xh\n", model->base(items[i]));
        context.securityInfo += opened.keyLine;
        context.securityInfo += UString("RSA signature:") + hexBytes(signature, true) + UString("\n");
        context.securityInfo += info.toString() + UString("\n");
    }
    context.leaveUnverified(items, MAX_VERIFIED_ITEMS, "Signature", "signed copies of the boot block",
                            IntegrityMechanisms::HpSignature, TCG_HASH_ALGORITHM_ID_SHA256);
}
