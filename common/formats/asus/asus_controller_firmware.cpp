/* asus_controller_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware of controllers in ASUS's handhelds.
 */

#include "asus_controller_firmware.h"

#include <cstddef>
#include <string>

#include "../../bytereader.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../third-party/zlib/zlib.h"
#include "../controllers/controller_firmware.h"
#include "../formats.h"

// The size of what follows the data of a part
static UINT32 tailSize(const UINT32 signature)
{
    switch (signature) {
        case ASUS_CONTROLLER_SIGNED:   return sizeof(ASUS_CONTROLLER_TRAILER);
        case ASUS_CONTROLLER_CHECKSUM: return sizeof(UINT32);
        default:                       return SHA256_HASH_SIZE;
    }
}

static bool isTrailer(const ASUS_CONTROLLER_TRAILER & trailer)
{
    if (trailer.Signature != ASUS_CONTROLLER_TRAILER_SIGNATURE || trailer.Size != sizeof(trailer))
        return false;
    return trailer.HashType == ASUS_CONTROLLER_TRAILER_HASH
        && trailer.KeyType == ASUS_CONTROLLER_TRAILER_KEY
        && trailer.SignatureType == ASUS_CONTROLLER_TRAILER_SIGNED;
}

UINT32 asusControllerFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    ASUS_CONTROLLER_HEADER header;
    if (!search.reader.read(offset, header) || header.HeaderSize != sizeof(header) || header.Zero != 0)
        return 0;
    if ((header.LoadAddress & ASUS_CONTROLLER_LOAD_ADDRESS_MASK) != ASUS_CONTROLLER_LOAD_ADDRESS
        || header.DataSize < ASUS_CONTROLLER_MIN_DATA_SIZE
        || header.DataSize > ASUS_CONTROLLER_MAX_DATA_SIZE)
        return 0;
    const UINT32 dataEnd = (UINT32)sizeof(header) + header.DataSize;
    ASUS_CONTROLLER_TRAILER trailer;
    if (header.Signature == ASUS_CONTROLLER_SIGNED
        && (!search.reader.read((UINT64)offset + dataEnd, trailer) || !isTrailer(trailer)))
        return 0;
    const UINT32 size = dataEnd + tailSize(header.Signature);
    if (!search.reader.fits(offset, size))
        return 0;
    return size;
}

static void verifyChecksum(const UByteArray & data, const UByteArray & tail, ControllerFirmwareInfo & item)
{
    UINT32 stored = 0;
    (void)ByteReader(tail).read(0, stored);
    const UINT32 computed = (UINT32)crc32(0, reinterpret_cast<const Bytef*>(data.constData()), (uInt)data.size());
    item.info.checksum("Checksum", stored, computed, 8);
    if (stored != computed)
        item.addError(ControllerMessages::AsusChecksumInvalid, "checksum is invalid");
}

// Both the hash and the signature cover the firmware from its start
static void verifyHash(const UByteArray & hashed, const UByteArray & tail, const UINT32 hashOffset,
                       ControllerFirmwareInfo & item)
{
    const UByteArray stored = tail.mid(hashOffset, SHA256_HASH_SIZE);
    const bool valid = stored == hashOf(TCG_HASH_ALGORITHM_ID_SHA256, hashed);
    const ItemRange covered = { 0, (UINT32)hashed.size() };
    const ItemRange own = { (UINT32)hashed.size() + hashOffset, SHA256_HASH_SIZE };
    item.addHash(TCG_HASH_ALGORITHM_ID_SHA256, valid, covered, own);
    item.results.result("Hash", valid);
    if (!valid)
        item.addError(ControllerMessages::AsusHashInvalid, "hash is invalid");
}

static void verifySignature(const UByteArray & signedData, const ASUS_CONTROLLER_TRAILER & trailer,
                            ControllerFirmwareInfo & item)
{
    const UINT32 exponent =
        (UINT32)trailer.Exponent[0] << 16 | (UINT32)trailer.Exponent[1] << 8 | trailer.Exponent[2];
    const std::string key(reinterpret_cast<const char*>(trailer.Modulus), sizeof(trailer.Modulus));
    const std::string signature(reinterpret_cast<const char*>(trailer.SignatureBytes),
                                sizeof(trailer.SignatureBytes));
    const bool valid = controllerPssSignatureValid(key, exponent, signature, signedData);
    item.addKey("RSA public key", key);
    item.addKey("RSA signature", signature);
    const ItemRange covered = { 0, (UINT32)signedData.size() };
    const ItemRange own = { (UINT32)signedData.size(), (UINT32)sizeof(trailer) };
    item.addSignature(TCG_HASH_ALGORITHM_ID_SHA256, integrityResultOf(valid), covered, own);
    item.results.result("Signature", valid);
    if (!valid)
        item.addError(ControllerMessages::AsusSignatureInvalid, "signature is invalid");
}

USTATUS parseAsusControllerFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                    const UModelIndex & parent)
{
    ASUS_CONTROLLER_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("ASUS controller firmware", Types::ControllerFirmware,
                                Subtypes::AsusControllerFirmware);
    item.text = fieldText(data.constData(), sizeof(header.Signature));
    item.headerSize = sizeof(header);
    item.tailSize = tailSize(header.Signature);
    item.info.text("Part", item.text);
    item.info.hex("Load address", header.LoadAddress, 8);
    item.info.size("Data size", header.DataSize);
    item.info.hex("Flags", header.Flags, 8);
    if (header.VersionBuild != UINT32_MAX)
        item.info.text("Version",
                       usprintf("%u.%u.%u.%u", header.VersionMajor, header.VersionMinor, header.VersionRevision,
                                header.VersionBuild));

    const UINT32 dataEnd = (UINT32)sizeof(header) + header.DataSize;
    const UByteArray tail = data.mid(dataEnd);
    if (header.Signature == ASUS_CONTROLLER_CHECKSUM) {
        verifyChecksum(data.mid(sizeof(header), header.DataSize), tail, item);
    }
    else if (header.Signature == ASUS_CONTROLLER_SIGNED) {
        ASUS_CONTROLLER_TRAILER trailer = { };
        (void)ByteReader(tail).read(0, trailer);
        verifyHash(data.left(dataEnd), tail, (UINT32)offsetof(ASUS_CONTROLLER_TRAILER, Hash), item);
        verifySignature(data.left(dataEnd), trailer, item);
    }
    else {
        verifyHash(data.left(dataEnd), tail, 0, item);
    }
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
