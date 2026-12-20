/* smsc_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of SMSC's signed firmware of embedded controllers.
 */

#include "smsc_firmware.h"

#include <string>

#include "../../bytereader.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "controller_firmware.h"

UINT32 smscFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    SMSC_FIRMWARE_HEADER header;
    if (!search.reader.read(offset, header)
        || header.Version != SMSC_FIRMWARE_VERSION
        || header.CodeOffset != sizeof(header)
        || header.Exponent != CONTROLLER_RSA_EXPONENT)
        return 0;
    const UINT32 codeSize = (UINT32)header.CodeBlocks * SMSC_CODE_BLOCK_SIZE;
    const UINT32 size = (UINT32)sizeof(header) + codeSize + SMSC_KEY_SIZE;
    if (codeSize == 0 || !search.reader.fits(offset, size))
        return 0;
    return size;
}

USTATUS parseSmscFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent)
{
    SMSC_FIRMWARE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    const UINT32 codeSize = (UINT32)header.CodeBlocks * SMSC_CODE_BLOCK_SIZE;
    const UByteArray code = data.mid(sizeof(header), codeSize);
    ControllerFirmwareInfo item("SMSC controller firmware", Types::EmbeddedControllerFirmware,
                                Subtypes::SmscControllerFirmware);
    item.headerSize = sizeof(header);
    item.tailSize = SMSC_KEY_SIZE;
    item.info.number("Header version", header.Version);
    item.info.hex("Flags", littleEndian24(header.Flags), 2 * sizeof(header.Flags));
    describeControllerCode(code, item);
    item.info.hex("Load address", header.LoadAddress, 8);
    item.info.hex("Entry point", header.EntryPoint, 8);
    item.info.size("Code size", codeSize);

    // Genuine firmware can have a header signature made with another key, so only the one of the code is verified
    item.publicKey = std::string(reinterpret_cast<const char*>(header.Modulus), sizeof(header.Modulus));
    const std::string signature = byteString(data.mid(sizeof(header) + codeSize, SMSC_KEY_SIZE));
    const bool valid = controllerSignatureValid(item.publicKey, signature, code);
    item.addKey("RSA public key", item.publicKey);
    item.addKey("RSA signature", signature);
    const ItemRange covered = { (UINT32)sizeof(header), codeSize };
    const ItemRange own = { (UINT32)sizeof(header) + codeSize, SMSC_KEY_SIZE };
    item.addSignature(TCG_HASH_ALGORITHM_ID_SHA256, integrityResultOf(valid), covered, own);
    item.results.result("Signature", valid);
    if (!valid)
        item.addError(ControllerMessages::SmscSignatureInvalid, "signature is invalid");
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
