/* huawei_controller_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware of embedded controllers in Huawei's laptops.
 */

#include "huawei_controller_firmware.h"

#include <cstddef>
#include <cstring>
#include <string>

#include "../../bytereader.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../controllers/controller_firmware.h"
#include "../formats.h"

UINT32 huaweiAreaTableSize(RawAreaSearch & search, const UINT32 offset)
{
    HUAWEI_AREA_TABLE table;
    if (!search.reader.read(offset, table)
        || memcmp(table.Signature, HUAWEI_AREA_SIGNATURE2, sizeof(table.Signature)) != 0
        || !search.reader.fits(offset, HUAWEI_AREA_SIZE))
        return 0;
    return HUAWEI_AREA_SIZE;
}

USTATUS parseHuaweiAreaTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    HUAWEI_AREA_TABLE table;
    if (!ByteReader(data).read(0, table))
        return U_INVALID_PARAMETER;
    const UINT32 hashOffset = offsetof(HUAWEI_AREA_TABLE, Hash);
    const bool valid =
        data.mid(hashOffset, SHA256_HASH_SIZE) == hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data.left(hashOffset));
    ControllerFirmwareInfo item("Huawei controller area table", Types::EmbeddedControllerFirmware,
                                Subtypes::HuaweiControllerFirmware);
    item.headerSize = sizeof(table);
    item.info.hex("Distance between copies", table.CopyDistance);
    const ItemRange covered = { 0, hashOffset };
    const ItemRange own = { hashOffset, SHA256_HASH_SIZE };
    item.addHash(TCG_HASH_ALGORITHM_ID_SHA256, valid, covered, own);
    item.info.result("Hash", valid);
    if (!valid)
        item.addError(ControllerMessages::HuaweiAreaHashInvalid, "hash is invalid");
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}

UINT32 huaweiControllerFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    HUAWEI_FIRMWARE_HEADER header;
    if (!search.reader.read(offset, header)
        || memcmp(header.Signature, HUAWEI_FIRMWARE_SIGNATURE2, sizeof(header.Signature)) != 0
        || header.Size < HUAWEI_FIRMWARE_MIN_SIZE
        || header.Size > HUAWEI_FIRMWARE_MAX_SIZE)
        return 0;
    const UINT32 size = (UINT32)offsetof(HUAWEI_FIRMWARE_HEADER, FirmwareVerification) + header.Size;
    if (!search.reader.fits(offset, size))
        return 0;
    return size;
}

// One of the two fields that verify something, and the names of the lines about it
struct HuaweiVerification {
    const char* hashLabel;
    const char* signatureLabel;
    const char* keyName;
    const char* signatureName;
    const UINT8* field;
    const UINT8* key;
    UINT32 exponent; // 0 when the field holds a hash
    UByteArray data;
    ItemRange covered; // Where the data is in the firmware
    ItemRange own;     // The field itself, with the key when it is next to it
};

static void verify(const HuaweiVerification & verification, ControllerFirmwareInfo & item)
{
    const char* field = reinterpret_cast<const char*>(verification.field);
    if (verification.exponent == 0) {
        const UByteArray hash(field, SHA256_HASH_SIZE);
        const bool valid = hash == hashOf(TCG_HASH_ALGORITHM_ID_SHA256, verification.data);
        item.addHash(TCG_HASH_ALGORITHM_ID_SHA256, valid, verification.covered, verification.own);
        item.results.result(verification.hashLabel, valid);
        if (!valid)
            item.addError(ControllerMessages::HuaweiHashInvalid, "hash is invalid");
        return;
    }
    const std::string key(reinterpret_cast<const char*>(verification.key), HUAWEI_KEY_SIZE);
    const std::string signature(field, HUAWEI_KEY_SIZE);
    const bool valid = controllerPssSignatureValid(key, verification.exponent, signature, verification.data);
    item.addKey(verification.keyName, key);
    item.addKey(verification.signatureName, signature);
    item.addSignature(TCG_HASH_ALGORITHM_ID_SHA256, integrityResultOf(valid), verification.covered,
                      verification.own);
    item.results.result(verification.signatureLabel, valid);
    if (!valid)
        item.addError(ControllerMessages::HuaweiSignatureInvalid, "signature is invalid");
}

USTATUS parseHuaweiControllerFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                      const UModelIndex & parent)
{
    HUAWEI_FIRMWARE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    const UByteArray code = data.mid(sizeof(header));
    ControllerFirmwareInfo item("Huawei controller firmware", Types::EmbeddedControllerFirmware,
                                Subtypes::HuaweiControllerFirmware);
    item.headerSize = sizeof(header);
    describeControllerCode(code, item);
    item.info.size("Firmware size", (UINT32)code.size());

    const UINT32 restOfHeader = offsetof(HUAWEI_FIRMWARE_HEADER, Unknown);
    const UINT32 firmwareField = offsetof(HUAWEI_FIRMWARE_HEADER, FirmwareVerification);
    const UINT32 headerField = offsetof(HUAWEI_FIRMWARE_HEADER, HeaderVerification);
    const HuaweiVerification verifications[] = {
        { "Firmware hash",
          "Firmware signature",
          "RSA public key of the firmware",
          "RSA signature of the firmware",
          header.FirmwareVerification,
          header.FirmwareKey,
          bigEndian32(header.FirmwareExponent),
          data.mid(headerField),
          { headerField, (UINT32)data.size() - headerField },
          { firmwareField, headerField - firmwareField } },
        { "Header hash",
          "Header signature",
          "RSA public key of the header",
          "RSA signature of the header",
          header.HeaderVerification,
          header.HeaderKey,
          bigEndian32(header.HeaderExponent),
          data.mid(restOfHeader, (UINT32)sizeof(header) - restOfHeader),
          { restOfHeader, (UINT32)sizeof(header) - restOfHeader },
          { headerField, restOfHeader - headerField } },
    };
    for (size_t i = 0; i < sizeof(verifications) / sizeof(verifications[0]); i++)
        verify(verifications[i], item);
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
