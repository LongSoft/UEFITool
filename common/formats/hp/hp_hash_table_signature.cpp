/* hp_hash_table_signature.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the signatures of HP's flash hash table, called through the table of formats.
 */

#include "hp_hash_table_signature.h"

#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../controllers/controller_firmware.h"
#include "../formats.h"

// Where the parts of the item stand in it
static const UINT32 HSS_SIGNATURE_OFFSET = sizeof(HP_HASH_TABLE_SIGNATURE_HEADER);
static const UINT32 RSA_SIGNATURE_OFFSET = HSS_SIGNATURE_OFFSET + HP_CONTROLLER_HSS_SIGNATURE_SIZE;
static const UINT32 RSA_KEY_OFFSET = RSA_SIGNATURE_OFFSET + HP_RANGE_SIGNATURE_3072;

// Both signatures cover the table from its second field on. The HSS one ends in front of the mask that names its
// key, and the RSA one covers the HSS signature too
static const UINT32 SIGNED_OFFSET = sizeof(UINT32);

static const UINT32 LAST_MONTH = 12;
static const UINT32 LAST_DAY = 31;

UINT32 hpHashTableSignatureSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    HP_HASH_TABLE_SIGNATURE_HEADER header;
    LE_UINT32 levels = { };
    if (!reader.fits(offset, HP_HASH_TABLE_SIGNATURE_SIZE)
        || !reader.read(offset, header)
        || !reader.read((UINT64)offset + HSS_SIGNATURE_OFFSET, levels))
        return 0;
    const bool hasDate = header.Year != 0 && header.Month - 1U < LAST_MONTH && header.Day - 1U < LAST_DAY;
    if (levels != 0
        || !hasDate
        || !isFilledWith(reader, offset, sizeof(header.Reserved), 0)
        || fieldText(header.Platform, sizeof(header.Platform)).isEmpty())
        return 0;
    return HP_HASH_TABLE_SIGNATURE_SIZE;
}

// Written as HP does it, 01.09.02
static UString biosVersion(const HP_HASH_TABLE_SIGNATURE_HEADER & header)
{
    return usprintf("%02u.%02u.%02u", header.VersionFirst, header.VersionMiddle, header.VersionLast);
}

static ItemInfo signatureInfo(const HP_HASH_TABLE_SIGNATURE_HEADER & header)
{
    static const char* const storeNames[HP_HASH_TABLE_SIGNATURE_STORES] = { "Variable store", "FTW store",
                                                                            "Spare area" };
    ItemInfo info;
    info.text("Platform", fieldText(header.Platform, sizeof(header.Platform)));
    info.text("BIOS version", biosVersion(header));
    info.text("Date", usprintf("%02u.%02u.%04u", header.Day, header.Month, header.Year));
    info.text("Revision", fieldText(header.Revision, sizeof(header.Revision)));
    for (size_t i = 0; i < HP_HASH_TABLE_SIGNATURE_STORES; i++) {
        const HP_RANGE & store = header.Stores[i];
        if (store.Address != HP_RANGE_UNUSED_ADDRESS && store.Size != 0)
            info.phrases(storeNames[i], usprintf("address %08Xh, size %Xh", store.Address, store.Size));
    }
    info.hex("HSS key mask", header.HssKeyMask, 2);
    return info;
}

USTATUS parseHpHashTableSignature(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent)
{
    HP_HASH_TABLE_SIGNATURE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    TreeModel* model = context.model;
    const int headerSize = (int)sizeof(header);
    const UString text = fieldText(header.Platform, sizeof(header.Platform)) + UString(" ") + biosVersion(header);
    const UModelIndex index = model->addItem(
        localOffset, Types::HpHashTableSignature, 0, UString("HP flash hash table signature"), text,
        signatureInfo(header).toString(), data.left(headerSize), data.mid(headerSize), UByteArray(), parent);
    if (model->inImage(index))
        context.verifyLater(ItemLists::HpHashTableSignatures, index);
    return U_SUCCESS;
}

// What was found out about one of the two signatures
struct TableSignature {
    TableSignature() : result(IntegrityResults::NotVerified), hssKey(0) { }

    UINT8 result;
    UINT32 hssKey;       // The number of the key that made the HSS signature, from 1
    UModelIndex keyItem; // The controller firmware whose key made it
};

static TableSignature verifyHssSignature(const ParserContext & context, const UByteArray & signature,
                                         const UByteArray & data)
{
    TableSignature found;
    for (size_t i = 0; i < context.controllerKeys.size(); i++) {
        const UModelIndex & item = context.controllerKeys[i].second;
        const UByteArray keys = hpControllerHssKeys(context.model->header(item));
        const HpHssSignature check = verifyHpHssSignature(keys, signature, data);
        if (!check.verified)
            continue;
        found.result = integrityResultOf(check.key != 0);
        if (check.key != 0) {
            found.hssKey = check.key;
            found.keyItem = item;
            break;
        }
    }
    return found;
}

// The key behind the signature proves nothing by itself, so only one of the controller firmware counts. Without
// the one that made the signature it stays open whether the table was changed
static TableSignature verifyRsaSignature(const ParserContext & context, const std::string & ownKey,
                                         const std::string & signature, const UByteArray & data)
{
    TableSignature found;
    for (size_t i = 0; i < context.controllerKeys.size(); i++) {
        const std::string & key = context.controllerKeys[i].first;
        if (key.size() != signature.size())
            continue;
        if (controllerSignatureValid(key, signature, data)) {
            found.result = IntegrityResults::Valid;
            found.keyItem = context.controllerKeys[i].second;
            break;
        }
        if (key == ownKey)
            found.result = IntegrityResults::Invalid;
    }
    return found;
}

static void addResult(const ParserContext & context, const TableSignature & signature, const char* label,
                      ItemInfo & info)
{
    if (signature.result == IntegrityResults::NotVerified) {
        info.notVerified(label, "the image holds no controller firmware with its key");
        return;
    }
    info.result(label, signature.result == IntegrityResults::Valid);
    if (!signature.keyItem.isValid())
        return;
    const UString place = usprintf("controller firmware at base %Xh", context.model->base(signature.keyItem));
    if (signature.hssKey != 0)
        info.text("HSS key", usprintf("number %u, ", signature.hssKey) + place);
    else
        info.text("RSA key", place);
}

// The table lies in front of the signatures, which have no field for its place
static UModelIndex tableOf(const ParserContext & context, const UModelIndex & signatures)
{
    const std::map<UINT8, std::vector<UModelIndex>>::const_iterator tables =
        context.itemsToVerify.find(ItemLists::HpHashTables);
    if (tables == context.itemsToVerify.end())
        return UModelIndex();
    const UINT64 base = context.model->base(signatures);
    for (size_t i = 0; i < tables->second.size(); i++) {
        if ((UINT64)context.model->base(tables->second[i]) + HP_HASH_TABLE_SIGNATURE_DISTANCE == base)
            return tables->second[i];
    }
    return UModelIndex();
}

static ItemInfo verifySignatures(ParserContext & context, const UModelIndex & item)
{
    const TreeModel* model = context.model;
    ItemInfo info;
    const UModelIndex table = tableOf(context, item);
    if (!table.isValid()) {
        const char* const reason = "there is no table in front of it";
        info.notVerified("HSS signature", reason);
        info.notVerified("RSA signature", reason);
        return info;
    }

    const UINT32 signedStart = model->base(table) + SIGNED_OFFSET;
    const UINT32 hssSignature = model->base(item) + HSS_SIGNATURE_OFFSET;
    const UINT32 rsaSignature = model->base(item) + RSA_SIGNATURE_OFFSET;
    const UINT32 maskOffset = hssSignature - (UINT32)sizeof(UINT8);
    const UByteArray & image = context.openedImage;
    const UByteArray hssData = image.mid((int)signedStart, (int)(maskOffset - signedStart));
    const UByteArray rsaData = image.mid((int)signedStart, (int)(rsaSignature - signedStart));
    const std::string ownKey =
        byteString(image.mid((int)(model->base(item) + RSA_KEY_OFFSET), HP_RANGE_SIGNATURE_3072));

    const TableSignature hss =
        verifyHssSignature(context, image.mid((int)hssSignature, HP_CONTROLLER_HSS_SIGNATURE_SIZE), hssData);
    const TableSignature rsa = verifyRsaSignature(
        context, ownKey, byteString(image.mid((int)rsaSignature, HP_RANGE_SIGNATURE_3072)), rsaData);
    addResult(context, hss, "HSS signature", info);
    addResult(context, rsa, "RSA signature", info);
    if (hss.result == IntegrityResults::Invalid)
        context.msgError(HpMessages::HashTableHssSignatureInvalid,
                         UString("HSS signature of the HP flash hash table is invalid"), item);
    if (rsa.result == IntegrityResults::Invalid)
        context.msgError(HpMessages::HashTableRsaSignatureInvalid,
                         UString("RSA signature of the HP flash hash table is invalid"), item);

    const UINT8 mechanism = IntegrityMechanisms::HpHashTableSignature;
    context.integrityGroups++;
    context.addIntegrity(item, mechanism, TCG_HASH_ALGORITHM_ID_SHA512, hss.result, context.integrityGroups,
                         signedStart, (UINT32)hssData.size());
    context.addSignatureBlock(item, hssSignature, rsaSignature);
    context.integrityGroups++;
    context.addIntegrity(item, mechanism, TCG_HASH_ALGORITHM_ID_SHA384, rsa.result, context.integrityGroups,
                         signedStart, (UINT32)rsaData.size());
    context.addSignatureBlock(item, rsaSignature, model->base(item) + HP_HASH_TABLE_SIGNATURE_SIZE);
    return info;
}

void verifyHpHashTableSignatures(ParserContext & context)
{
    TreeModel* model = context.model;
    const std::vector<UModelIndex> & items = context.itemsToVerify[ItemLists::HpHashTableSignatures];
    for (size_t i = 0; i < items.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const ItemInfo results = verifySignatures(context, items[i]);
        model->addInfoLine(items[i], results.toString());
        context.securityInfo +=
            usprintf("HP flash hash table signature found at base %Xh\n", model->base(items[i]));
        context.securityInfo += model->text(items[i]) + UString("\n") + results.toString() + UString("\n");
    }
    context.leaveUnverified(items, MAX_VERIFIED_ITEMS, "Signatures", "signed HP flash hash tables",
                            IntegrityMechanisms::HpHashTableSignature, TCG_HASH_ALGORITHM_ID_SHA512);
}
