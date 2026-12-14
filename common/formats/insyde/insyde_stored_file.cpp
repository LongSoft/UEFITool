/* insyde_stored_file.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Insyde's stored files, called through the table of formats.
 */

#include "insyde_stored_file.h"

#include <cstring>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../messagenumbers.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// Real images have one hash. Each one is looked up among the items next to it, and a crafted image can hold
// thousands
#define MAX_VERIFIED_FILES 16

// A name is printable ASCII in UTF-16, with a zero only at its end
static bool isFileName(const std::vector<UINT16> & name)
{
    if (name.back() != 0)
        return false;
    for (size_t i = 0; i + 1 < name.size(); i++) {
        if (name[i] < ' ' || name[i] > '~')
            return false;
    }
    return true;
}

UINT32 insydeStoredFileSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    INSYDE_FILE_HEADER header;
    if (!reader.read(offset, header) || header.DataSize == 0)
        return 0;
    if (header.NameSize < 2 * sizeof(UINT16)
        || header.NameSize > INSYDE_FILE_MAX_NAME_SIZE
        || header.NameSize % sizeof(UINT16) != 0)
        return 0;
    std::vector<UINT16> name;
    if (!reader.readArray((UINT64)offset + sizeof(header), header.NameSize / sizeof(UINT16), name)
        || !isFileName(name))
        return 0;
    const UINT64 size = sizeof(header) + (UINT64)header.NameSize + header.DataSize;
    return reader.fits(offset, size) ? (UINT32)size : 0;
}

USTATUS parseInsydeStoredFile(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent)
{
    TreeModel* model = context.model;
    INSYDE_FILE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    const UString name = uFromUcs2(data.constData() + sizeof(header), header.NameSize);
    const UINT32 headerSize = sizeof(header) + header.NameSize;

    ItemInfo info;
    info.text("File name", name);
    info.hex("State", header.State, 8);
    const UModelIndex index =
        model->addItem(localOffset, Types::VendorData, Subtypes::InsydeVendorData, UString("Insyde stored file"),
                       name, info.toString(), data.left(headerSize), data.mid(headerSize), UByteArray(),
                       fixedStateInRawArea(model, parent), parent);
    if (name == UString(INSYDE_BIOS_BACKUP_FILE))
        context.parseRawArea(index);
    if (name == UString(INSYDE_ME_HASH_FILE) && header.DataSize == SHA256_HASH_SIZE && model->inImage(index))
        context.verifyLater(ItemLists::InsydeStoredHashes, index);
    return U_SUCCESS;
}

// The recovery capsule next to the file with its hash
static UModelIndex findCapsule(const TreeModel* model, const UModelIndex & hashFile)
{
    const UModelIndex parent = model->parent(hashFile);
    for (int i = 0; i < model->rowCount(parent); i++) {
        const UModelIndex file = model->index(i, 0, parent);
        if (model->type(file) == Types::VendorData
            && model->subtype(file) == Subtypes::InsydeVendorData
            && model->text(file) == UString(INSYDE_ME_CAPSULE_FILE))
            return file;
    }
    return UModelIndex();
}

static void verifyCapsuleHash(ParserContext & context, const UModelIndex & hashFile)
{
    TreeModel* model = context.model;
    const UModelIndex capsule = findCapsule(model, hashFile);
    if (!capsule.isValid() || !context.takeHashingBudget(model->bodySize(capsule))) {
        model->addInfoLine(hashFile, UString("Capsule hash: not verified, the file wasn't found"));
        return;
    }
    const UByteArray data = model->body(capsule);
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.constData(), (size_t)data.size(), hash);
    const bool valid = memcmp(hash, model->body(hashFile).constData(), sizeof(hash)) == 0;
    if (valid) {
        model->addInfoLine(hashFile, UString("Capsule hash: valid"));
        return;
    }
    model->addInfoLine(hashFile, UString("Capsule hash: invalid"));
    context.msgError(InsydeMessages::MeRecoveryHashInvalid, UString("Hash of the ME recovery capsule is invalid"),
                     hashFile);
}

void verifyInsydeStoredFiles(ParserContext & context)
{
    const std::vector<UModelIndex> & files = context.itemsToVerify[ItemLists::InsydeStoredHashes];
    for (size_t i = 0; i < files.size() && i < MAX_VERIFIED_FILES; i++)
        verifyCapsuleHash(context, files[i]);
}
