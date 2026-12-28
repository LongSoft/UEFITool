/* ene_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of ENE's firmware of embedded controllers.
 */

#include "ene_firmware.h"

#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../ami/ami_capsule_header.h"
#include "../formats.h"
#include "controller_firmware.h"

// An empty text if it isn't a date
static UString eneDateText(const UINT8 date[4])
{
    const bool isDate = date[0] == ENE_DATE_CENTURY
        && isBcd(date[1], 0, BCD_LAST_BYTE)
        && isBcd(date[2], 1, BCD_LAST_MONTH)
        && isBcd(date[3], 1, BCD_LAST_DAY);
    if (!isDate)
        return UString();
    return bcdDateText((UINT16)(date[0] << 8 | date[1]), date[2], date[3]);
}

static bool hasNoFamily(const ENE_HEADER & header)
{
    return std::string(header.ChipFamily, sizeof(header.ChipFamily)) == std::string(ENE_CHIP_FAMILY_SIZE, '\0');
}

static bool isHaru(const ENE_HARU_HEADER & header)
{
    return header.Code[0] == ENE_HARU_JUMP && std::string(header.Name, sizeof(header.Name)) == ENE_HARU_NAME;
}

// The size follows from the chip, 0 for an unknown one
static UINT32 sizeOfFamily(const ENE_HEADER & header)
{
    const std::string family(header.ChipFamily, sizeof(header.ChipFamily));
    if (hasNoFamily(header) || family == "905x")
        return ENE_FIRMWARE_SIZE;
    if (family == "904x" || family == "954x" || family == "9800")
        return ENE_FIRMWARE_SIZE_LARGE;
    return 0;
}

UINT32 eneFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    ENE_HEADER header;
    ENE_HARU_HEADER haru;
    if (!reader.read((UINT64)offset + ENE_HEADER_OFFSET, header)
        || !reader.read(offset, haru)
        || !isBcd(header.Version, 0x00, BCD_LAST_BYTE)
        || eneDateText(header.Date).isEmpty())
        return 0;
    UINT32 size = 0;
    if (haru.Code[0] == ENE_FIRMWARE_JUMP)
        size = sizeOfFamily(header);
    else if (isHaru(haru) && hasNoFamily(header))
        size = ENE_FIRMWARE_SIZE;
    if (!reader.fits(offset, size))
        return 0;
    return size;
}

USTATUS parseEneFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                         const UModelIndex & parent)
{
    const ByteReader reader(data);
    ENE_HEADER header;
    ENE_HARU_HEADER haru;
    if (!reader.read(ENE_HEADER_OFFSET, header) || !reader.read(0, haru))
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("ENE controller firmware", Types::EmbeddedControllerFirmware,
                                Subtypes::EneControllerFirmware);
    if (isHaru(haru)) {
        item.text = UString(ENE_HARU_NAME);
        item.info.text("Firmware name", item.text);
        const UString date = eneDateText(haru.Date);
        if (!date.isEmpty())
            item.info.text("Firmware date", date);
    }
    else if (!hasNoFamily(header)) {
        item.text = fieldText(header.ChipFamily, sizeof(header.ChipFamily));
        item.info.text("Chip family", item.text);
    }
    item.info.text("Boot code version", usprintf("%02X", header.Version));
    item.info.text("Boot code date", eneDateText(header.Date));

    const bool isSigned = data.size() == ENE_FIRMWARE_SIZE_LARGE
        && !isBlankData(data.mid(MSI_ENE_SIGNATURE_OFFSET, MSI_ENE_SIGNATURE_SIZE));
    if (isSigned)
        item.tailSize = MSI_ENE_SIGNATURE_SIZE;
    const UModelIndex index = addControllerFirmware(context, data, localOffset, parent, item);
    if (isSigned)
        context.verifyLater(ItemLists::SignedEneFirmware, index);
    return U_SUCCESS;
}

// The keys in all the files of the image that MSI keeps one in, big-endian
static std::vector<std::string> msiKeys(const UByteArray & image)
{
    std::vector<std::string> keys;
    for (int file = image.indexOf(MSI_FW_CAPSULE_HEADER_FILE_GUID);
         file >= 0 && keys.size() < MAX_CONTROLLER_PUBLIC_KEYS;
         file = image.indexOf(MSI_FW_CAPSULE_HEADER_FILE_GUID, file + 1)) {
        const UByteArray key = image.mid(file + MSI_ENE_KEY_OFFSET, MSI_ENE_SIGNATURE_SIZE);
        if (key.size() == MSI_ENE_SIGNATURE_SIZE)
            keys.push_back(byteString(key));
    }
    return keys;
}

// The key the signature fits, or an empty one. Both have the highest byte first, unlike those in other firmware
static std::string keyOfSignature(const std::vector<std::string> & keys, const std::string & signature,
                                  const UByteArray & data)
{
    const std::string reversed(signature.rbegin(), signature.rend());
    for (size_t i = 0; i < keys.size(); i++) {
        if (controllerSignatureValid(std::string(keys[i].rbegin(), keys[i].rend()), reversed, data))
            return keys[i];
    }
    return std::string();
}

static void verifySignature(ParserContext & context, const UModelIndex & index,
                            const std::vector<std::string> & keys)
{
    const std::string signature = byteString(context.model->tail(index));
    const UByteArray data = context.model->body(index).left(MSI_ENE_SIGNED_SIZE);
    std::string key = keyOfSignature(keys, signature, data);
    const bool valid = !key.empty();
    // Neither the bytes between the signed ones and the signature nor the image's key are covered
    ItemProtection protection = { IntegrityMechanisms::ControllerSignature,
                                  TCG_HASH_ALGORITHM_ID_SHA256,
                                  integrityResultOf(valid),
                                  { 0, (UINT32)data.size() },
                                  { (UINT32)context.model->body(index).size(), (UINT32)signature.size() } };
    if (keys.empty())
        protection.result = IntegrityResults::NotVerified;
    context.addOwnProtection(index, protection);
    ItemInfo info;
    UString & security = context.securityInfo;
    security += context.model->name(index) + usprintf(" found at base %Xh\n", context.model->base(index));
    if (keys.empty()) {
        info.notVerified("Signature", "the image doesn't hold the key");
    }
    else {
        info.result("Signature", valid);
        if (!valid)
            key = keys.front();
        security += UString("RSA public key:") + hexBytes(key, true) + UString("\n");
    }
    security += UString("RSA signature:") + hexBytes(signature, true) + UString("\n");
    security += info.toString() + UString("\n");
    context.model->addInfoLine(index, info.lines());
    if (!keys.empty() && !valid)
        context.msgError(ControllerMessages::EneSignatureInvalid,
                         context.model->name(index) + UString(" signature is invalid"), index);
}

void verifyEneFirmware(ParserContext & context)
{
    const std::vector<UModelIndex> & items = context.itemsToVerify[ItemLists::SignedEneFirmware];
    if (items.empty())
        return;
    const std::vector<std::string> keys = msiKeys(context.openedImage);
    for (size_t i = 0; i < items.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifySignature(context, items[i], keys);
    context.leaveUnverified(items, MAX_VERIFIED_ITEMS, "Signature", "signed ENE firmware images",
                            IntegrityMechanisms::ControllerSignature, TCG_HASH_ALGORITHM_ID_SHA256);
}
