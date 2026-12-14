/* intel_key_signature.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Reads the public key and the signature at the end of Boot Guard's manifests and of the FSP boot manifest.
 */

#include "intel_key_signature.h"

#define BITS_PER_BYTE 8

static bool isKeyHeader(const INTEL_BOOT_GUARD_KEY_HEADER & header)
{
    const bool isKnownAlgorithm = header.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA
        || header.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC;
    const bool isWholeBytes = header.KeySize != 0 && header.KeySize % BITS_PER_BYTE == 0;
    return isKnownAlgorithm
        && isWholeBytes
        && header.Version == INTEL_BOOT_GUARD_KEY_VERSION
        && header.KeyVersion == INTEL_BOOT_GUARD_KEY_VERSION;
}

bool readIntelKeySignature(const ByteReader & reader, const UINT64 offset, IntelKeySignature & keySignature)
{
    INTEL_BOOT_GUARD_KEY_HEADER & keyHeader = keySignature.keyHeader;
    INTEL_BOOT_GUARD_SIGNATURE_HEADER & signatureHeader = keySignature.signatureHeader;
    if (!reader.read(offset, keyHeader) || !isKeyHeader(keyHeader))
        return false;

    const bool isEcc = keyHeader.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC;
    const UINT32 numberSize = keyHeader.KeySize / BITS_PER_BYTE;
    const UINT32 size = isEcc ? 2 * numberSize : numberSize;
    UINT64 at = offset + sizeof(keyHeader);
    keySignature.exponent = 0;
    if (!isEcc) {
        if (!reader.read(at, keySignature.exponent))
            return false;
        at += sizeof(keySignature.exponent);
    }
    if (!reader.readArray(at, size, keySignature.key))
        return false;
    at += size;
    if (!reader.read(at, signatureHeader)
        || signatureHeader.Version != INTEL_BOOT_GUARD_KEY_VERSION
        || signatureHeader.KeySize != keyHeader.KeySize)
        return false;
    at += sizeof(signatureHeader);
    keySignature.end = at + size;
    return reader.readArray(at, size, keySignature.signature);
}

UINT64 intelKeySignatureEnd(const ByteReader & reader, const UINT64 offset)
{
    IntelKeySignature keySignature;
    return readIntelKeySignature(reader, offset, keySignature) ? keySignature.end : 0;
}
