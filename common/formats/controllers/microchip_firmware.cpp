/* microchip_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Microchip's firmware of embedded controllers.
 */

#include "microchip_firmware.h"

#include <string>

#include "../../bytereader.h"
#include "../../crypto/ecdsa.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../third-party/zlib/zlib.h"
#include "../formats.h"
#include "../intel/intel_fit.h"
#include "controller_firmware.h"

// Where the parts of the firmware stand. Offsets into the tail count from the end of the code
struct MicrochipLayout {
    UINT32 codeOffset;
    UINT32 codeSize;
    UINT32 tailSize;
    UINT16 hashAlgorithm;
    UINT32 hashSize; // 0 without hashes
    UINT32 headerHashOffset;
    UINT32 codeHashOffset;
    UINT32 keyOffset; // 0 without a key
    UINT32 headerSignatureOffset;
    UINT32 codeSignatureOffset;
    UINT32 signatureSize; // 0 without signatures
    bool encrypted;
    bool otherHashes; // Nothing tells how they are made
};

// Firmware that isn't signed keeps the place of the key and the signatures, with zeros in it
static bool findLargeHashes(const ByteReader & reader, const UINT32 offset, const UINT8 version,
                            MicrochipLayout & layout)
{
    const bool isSmallHeader = layout.codeOffset == MICROCHIP_CODE_OFFSET_2;
    if (!isSmallHeader && (version != MICROCHIP_MAX_VERSION || layout.codeOffset != MICROCHIP_CODE_OFFSET_3))
        return false;
    layout.hashAlgorithm = TCG_HASH_ALGORITHM_ID_SHA384;
    layout.hashSize = SHA384_HASH_SIZE;
    layout.headerHashOffset = MICROCHIP_LARGE_HEADER_HASH;
    layout.codeHashOffset = isSmallHeader ? MICROCHIP_CODE_HASH_2 : MICROCHIP_CODE_HASH_3;
    layout.tailSize = layout.codeHashOffset + layout.hashSize;
    if (version != MICROCHIP_MAX_VERSION)
        return true;

    const UINT32 keySize = 2 * ECDSA_P384_SIZE;
    if (!reader.fits((UINT64)offset + MICROCHIP_KEY, keySize))
        return false;
    layout.tailSize += keySize;
    if (isFilledWith(reader, (UINT64)offset + MICROCHIP_KEY, keySize, 0))
        return true;
    layout.keyOffset = MICROCHIP_KEY;
    layout.headerSignatureOffset = MICROCHIP_HEADER_SIGNATURE;
    layout.codeSignatureOffset = layout.codeHashOffset + layout.hashSize;
    layout.signatureSize = keySize;
    return true;
}

// Nothing but the hash of the header tells encrypted firmware with hashes from the one with signatures there
static bool findSmallHashes(const ByteReader & reader, const UINT32 offset, const UINT8 version,
                            MicrochipLayout & layout)
{
    const UINT32 expectedOffset = version == 0 ? MICROCHIP_CODE_OFFSET_0 : MICROCHIP_CODE_OFFSET_1;
    char start[MICROCHIP_HEADER_HASH];
    char hash[SHA256_HASH_SIZE];
    if (layout.codeOffset != expectedOffset
        || !reader.read(offset, start)
        || !reader.read((UINT64)offset + MICROCHIP_HEADER_HASH, hash))
        return false;
    layout.hashAlgorithm = TCG_HASH_ALGORITHM_ID_SHA256;
    layout.hashSize = SHA256_HASH_SIZE;
    layout.headerHashOffset = MICROCHIP_HEADER_HASH;
    const bool isKeyBehindCode = layout.encrypted || version != 0;
    layout.codeHashOffset = isKeyBehindCode ? MICROCHIP_CODE_HASH_ENCRYPTED : MICROCHIP_CODE_HASH_PLAIN;
    layout.tailSize = layout.codeHashOffset + layout.hashSize;
    if (version != 0 || !layout.encrypted)
        return true;
    if (hashOf(layout.hashAlgorithm, UByteArray(start, sizeof(start))) == UByteArray(hash, sizeof(hash)))
        return true;
    layout.hashSize = 0;
    layout.headerSignatureOffset = layout.headerHashOffset;
    layout.codeSignatureOffset = layout.codeHashOffset;
    layout.signatureSize = 2 * ECDSA_P256_SIZE;
    layout.tailSize = layout.codeSignatureOffset + layout.signatureSize;
    return true;
}

static bool readLayout(const ByteReader & reader, const UINT32 offset, MicrochipLayout & layout)
{
    MICROCHIP_FIRMWARE_HEADER header;
    if (!reader.read(offset, header) || header.CodeBlocks == 0 || header.Version > MICROCHIP_MAX_VERSION)
        return false;
    layout = MicrochipLayout();
    const bool isLarge = header.Version >= MICROCHIP_LARGE_VERSION;
    const UINT32 blockSize = isLarge ? MICROCHIP_LARGE_BLOCK_SIZE : MICROCHIP_BLOCK_SIZE;
    layout.codeOffset = header.CodeOffset;
    layout.codeSize = header.CodeBlocks * blockSize;
    layout.encrypted = (header.Flags[1] & MICROCHIP_FLAG_ENCRYPTED) != 0;
    if (isLarge)
        return findLargeHashes(reader, offset, header.Version, layout);
    if (header.Version == 0 && header.CodeOffset == MICROCHIP_CODE_OFFSET_CHECKSUM) {
        layout.tailSize = sizeof(UINT32);
        return true;
    }
    layout.otherHashes = (header.Flags[1] & MICROCHIP_FLAG_OTHER_HASHES) != 0;
    return findSmallHashes(reader, offset, header.Version, layout);
}

UINT32 microchipFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    MicrochipLayout layout;
    if (!readLayout(search.reader, offset, layout))
        return 0;
    const UINT32 size = layout.codeOffset + layout.codeSize + layout.tailSize;
    if (!search.reader.fits(offset, size))
        return 0;
    return size;
}

// Made with ECDSA on the curve P-384, over the bytes that the hash next to the signature covers. All numbers are
// big-endian
static bool isSignatureValid(const std::string & key, const std::string & signature, const UByteArray & data)
{
    const std::string hash = byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA384, data));
    return ecdsa_check_signature(ECDSA_P384_SIZE, reinterpret_cast<const UINT8*>(key.data()),
                                 reinterpret_cast<const UINT8*>(signature.data()),
                                 reinterpret_cast<const UINT8*>(hash.data()), SHA384_HASH_SIZE)
        == ECDSA_SIGNATURE_VALID;
}

// The sum of encrypted firmware was made in front of the encryption, so it can only be shown
static void describeChecksum(const UByteArray & code, const UByteArray & tail, const bool encrypted,
                             ControllerFirmwareInfo & item)
{
    UINT32 stored = 0;
    (void)ByteReader(tail).read(0, stored);
    if (encrypted) {
        item.info.hex("Code checksum", stored, 8);
        return;
    }
    const UINT32 computed = (UINT32)crc32(0, reinterpret_cast<const Bytef*>(code.constData()), (uInt)code.size());
    item.info.checksum("Code checksum", stored, computed, 8);
    if (stored != computed)
        item.addError(ControllerMessages::MicrochipCodeChecksumInvalid, "code checksum is invalid");
}

// A part of the firmware with a hash and a signature of its own, the header or the code
struct MicrochipPart {
    UByteArray data; // What both of them cover
    ItemRange covered;
    ItemRange ownHash;
    ItemRange ownSignature;
    UByteArray hash;
    std::string signature;
};

static void describeHashes(const MicrochipLayout & layout, const MicrochipPart & header,
                           const MicrochipPart & code, ControllerFirmwareInfo & item)
{
    const bool headerValid = header.hash == hashOf(layout.hashAlgorithm, header.data);
    const bool codeValid = code.hash == hashOf(layout.hashAlgorithm, code.data);
    item.addKey("Stored header hash", byteString(header.hash));
    item.addKey("Stored code hash", byteString(code.hash));
    item.addHash(layout.hashAlgorithm, headerValid, header.covered, header.ownHash);
    item.addHash(layout.hashAlgorithm, codeValid, code.covered, code.ownHash);
    item.results.result("Header hash", headerValid);
    item.results.result("Code hash", codeValid);
    if (!headerValid)
        item.addError(ControllerMessages::MicrochipHeaderHashInvalid, "header hash is invalid");
    if (!codeValid)
        item.addError(ControllerMessages::MicrochipCodeHashInvalid, "code hash is invalid");
}

static void describeSignatures(ParserContext & context, const MicrochipLayout & layout, const std::string & key,
                               const MicrochipPart & header, const MicrochipPart & code,
                               ControllerFirmwareInfo & item)
{
    if (!key.empty())
        item.addKey("ECDSA public key", key);
    item.addKey("ECDSA header signature", header.signature);
    item.addKey("ECDSA code signature", code.signature);
    const UINT16 algorithm = layout.hashAlgorithm;
    const char* notVerified = NULL;
    if (key.empty())
        notVerified = "the firmware doesn't hold the key";
    else if (!context.mayVerifySignature())
        notVerified = "the image has too many signatures";
    if (notVerified) {
        item.addSignature(algorithm, IntegrityResults::NotVerified, header.covered, header.ownSignature);
        item.addSignature(algorithm, IntegrityResults::NotVerified, code.covered, code.ownSignature);
        item.results.notVerified("Signature", notVerified);
        return;
    }
    const bool headerValid = isSignatureValid(key, header.signature, header.data);
    const bool codeValid = isSignatureValid(key, code.signature, code.data);
    item.addSignature(algorithm, integrityResultOf(headerValid), header.covered, header.ownSignature);
    item.addSignature(algorithm, integrityResultOf(codeValid), code.covered, code.ownSignature);
    item.results.result("Header signature", headerValid);
    item.results.result("Code signature", codeValid);
    if (!headerValid)
        item.addError(ControllerMessages::MicrochipHeaderSignatureInvalid, "header signature is invalid");
    if (!codeValid)
        item.addError(ControllerMessages::MicrochipCodeSignatureInvalid, "code signature is invalid");
}

USTATUS parseMicrochipFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent)
{
    const ByteReader reader(data);
    MICROCHIP_FIRMWARE_HEADER header;
    MicrochipLayout layout;
    if (!reader.read(0, header) || !readLayout(reader, 0, layout))
        return U_INVALID_PARAMETER;
    const UByteArray code = data.mid(layout.codeOffset, layout.codeSize);
    const UByteArray tail = data.mid(layout.codeOffset + layout.codeSize);
    const char* const encrypted = layout.encrypted ? "yes" : "no";
    ControllerFirmwareInfo item("Microchip controller firmware", Types::EmbeddedControllerFirmware,
                                Subtypes::MicrochipControllerFirmware);
    item.headerSize = layout.codeOffset;
    item.tailSize = layout.tailSize;
    item.info.number("Header version", header.Version);
    item.info.hex("Flags", uint24ToUint32(header.Flags), 2 * sizeof(header.Flags));
    item.info.text("Encrypted", encrypted);
    if (!layout.encrypted)
        describeControllerCode(code, item);
    item.info.hex("Load address", header.LoadAddress, 8);
    item.info.hex("Entry point", header.EntryPoint, 8);
    item.info.size("Code size", layout.codeSize);
    if (layout.hashSize == 0 && layout.signatureSize == 0)
        describeChecksum(code, tail, layout.encrypted, item);

    const UINT32 tailOffset = layout.codeOffset + layout.codeSize;
    const MicrochipPart headerPart = { data.left(layout.headerHashOffset),
                                       { 0, layout.headerHashOffset },
                                       { layout.headerHashOffset, layout.hashSize },
                                       { layout.headerSignatureOffset, layout.signatureSize },
                                       data.mid(layout.headerHashOffset, layout.hashSize),
                                       byteString(data.mid(layout.headerSignatureOffset, layout.signatureSize)) };
    const MicrochipPart codePart = { code + tail.left(layout.codeHashOffset),
                                     { layout.codeOffset, layout.codeSize + layout.codeHashOffset },
                                     { tailOffset + layout.codeHashOffset, layout.hashSize },
                                     { tailOffset + layout.codeSignatureOffset, layout.signatureSize },
                                     tail.mid(layout.codeHashOffset, layout.hashSize),
                                     byteString(tail.mid(layout.codeSignatureOffset, layout.signatureSize)) };
    if (layout.otherHashes)
        item.results.notVerified("Hashes", "how they are made isn't known");
    else if (layout.hashSize != 0)
        describeHashes(layout, headerPart, codePart, item);
    if (layout.signatureSize != 0) {
        std::string key;
        if (layout.keyOffset != 0)
            key = byteString(data.mid(layout.keyOffset, layout.signatureSize));
        describeSignatures(context, layout, key, headerPart, codePart, item);
    }
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
