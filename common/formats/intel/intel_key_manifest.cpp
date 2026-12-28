/* intel_key_manifest.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the key manifests of Intel's Boot Guard, called through the table of formats and by the parser of
 the FIT.
 */

#include "intel_key_manifest.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_file.h"

static bool readHash(const ByteReader & reader, const UINT64 offset, const UINT16 size, UByteArray & hash)
{
    std::vector<char> bytes;
    if (!reader.readArray(offset, size, bytes))
        return false;
    hash = UByteArray(bytes.data(), (int)bytes.size());
    return true;
}

// Both versions end with a key signature, which tells a manifest from its signature in code that looks for one
static bool readKeySignature(const ByteReader & reader, const UINT64 offset, IntelKeyManifest & manifest)
{
    if (!readIntelKeySignature(reader, offset + manifest.signedSize, manifest.keySignature))
        return false;
    manifest.size = (UINT32)(manifest.keySignature.end - offset);
    return true;
}

static bool readVersion1(const ByteReader & reader, const UINT64 offset, IntelKeyManifest & manifest)
{
    INTEL_KEY_MANIFEST_V1_HEADER header;
    IntelKeyManifestHash policyKey;
    if (!reader.read(offset, header)
        || !readHash(reader, offset + sizeof(header), header.HashSize, policyKey.hash))
        return false;
    policyKey.usage = INTEL_KEY_MANIFEST_USAGE_BOOT_POLICY;
    policyKey.algorithm = header.HashAlgorithm;
    manifest.hashes.push_back(policyKey);
    manifest.kmVersion = header.KmVersion;
    manifest.kmSvn = header.KmSvn;
    manifest.kmId = header.KmId;
    manifest.fuseHashAlgorithm = 0;
    manifest.headerSize = sizeof(header);
    manifest.signedSize = (UINT32)sizeof(header) + header.HashSize;
    return readKeySignature(reader, offset, manifest);
}

static bool readVersion2(const ByteReader & reader, const UINT64 offset, IntelKeyManifest & manifest)
{
    INTEL_KEY_MANIFEST_V2_HEADER header;
    if (!reader.read(offset, header)
        || header.Header.TotalSize != 0
        || header.HashCount > INTEL_KEY_MANIFEST_MAX_HASHES)
        return false;
    UINT64 hashesSize = 0;
    for (UINT16 i = 0; i < header.HashCount; i++) {
        const UINT64 hashOffset = offset + sizeof(header) + hashesSize;
        INTEL_KEY_MANIFEST_HASH_HEADER hashHeader;
        IntelKeyManifestHash hash;
        if (!reader.read(hashOffset, hashHeader)
            || !readHash(reader, hashOffset + sizeof(hashHeader), hashHeader.HashSize, hash.hash))
            return false;
        hash.usage = hashHeader.Usage;
        hash.algorithm = hashHeader.HashAlgorithm;
        manifest.hashes.push_back(hash);
        hashesSize += sizeof(hashHeader) + hashHeader.HashSize;
    }
    manifest.kmVersion = header.KmVersion;
    manifest.kmSvn = header.KmSvn;
    manifest.kmId = header.KmId;
    manifest.fuseHashAlgorithm = header.FpfHashAlgorithm;
    manifest.headerSize = sizeof(header);
    manifest.signedSize = header.Header.KeySignatureOffset;
    return sizeof(header) + hashesSize <= manifest.signedSize && readKeySignature(reader, offset, manifest);
}

bool readIntelKeyManifest(const ByteReader & reader, const UINT64 offset, IntelKeyManifest & manifest)
{
    INTEL_BOOT_GUARD_MANIFEST_HEADER header;
    if (!reader.read(offset, header) || header.Signature != INTEL_KEY_MANIFEST_SIGNATURE)
        return false;
    manifest.version = header.Version;
    if (header.Version < INTEL_BOOT_GUARD_MANIFEST_VERSION_2)
        return readVersion1(reader, offset, manifest);
    return readVersion2(reader, offset, manifest);
}

UINT32 intelKeyManifestSize(RawAreaSearch & search, const UINT32 offset)
{
    IntelKeyManifest manifest;
    if (!readIntelKeyManifest(search.reader, offset, manifest)
        || isBodyOfRawFile(search.reader, offset, manifest.size))
        return 0;
    return manifest.size;
}

USTATUS parseIntelKeyManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const UModelIndex & parent)
{
    IntelKeyManifest manifest;
    if (!readIntelKeyManifest(ByteReader(data), 0, manifest))
        return U_INVALID_BOOT_GUARD_KEY_MANIFEST;
    ItemInfo info;
    info.hex("Version", manifest.version, 2);
    info.hex("KM version", manifest.kmVersion, 2);
    info.hex("KM SVN", manifest.kmSvn, 2);
    info.hex("KM ID", manifest.kmId, 2);
    TreeModel* model = context.model;
    model->addItem(localOffset, Types::BootGuardKeyManifest, 0, UString("Boot Guard key manifest"), UString(),
                   info.lines(), data.left((int)manifest.headerSize), data.mid((int)manifest.headerSize),
                   UByteArray(), parent);
    return U_SUCCESS;
}

static const char* usageName(const UINT64 usage)
{
    switch (usage) {
        case INTEL_KEY_MANIFEST_USAGE_BOOT_POLICY:  return " (boot policy)";
        case INTEL_KEY_MANIFEST_USAGE_FIT_PATCH:    return " (FIT patch manifest)";
        case INTEL_KEY_MANIFEST_USAGE_ACM_MANIFEST: return " (ACM manifest)";
        case INTEL_KEY_MANIFEST_USAGE_SDEV:         return " (SDEV)";
        case INTEL_KEY_MANIFEST_USAGE_PFR_ROOT_KEY: return " (PFR root key)";
    }
    return "";
}

static UString hashesText(const IntelKeyManifest & manifest)
{
    if (manifest.hashes.empty())
        return UString("KM hashes: N/A\n");
    if (manifest.version < INTEL_BOOT_GUARD_MANIFEST_VERSION_2) {
        const IntelKeyManifestHash & hash = manifest.hashes[0];
        return UString("KM hash (")
            + hashTypeToUString(hash.algorithm)
            + UString("): ")
            + hexBytes(byteString(hash.hash))
            + UString("\n");
    }
    UString text("KM hashes:\n");
    for (size_t i = 0; i < manifest.hashes.size(); i++) {
        const IntelKeyManifestHash & hash = manifest.hashes[i];
        text += usprintf("Usage flags: %016" PRIX64 "h%s, ", hash.usage, usageName(hash.usage));
        text += hashTypeToUString(hash.algorithm) + UString(": ") + hexBytes(byteString(hash.hash));
        text += UString("\n");
    }
    return text;
}

static bool isRsa(const IntelKeySignature & keySignature)
{
    return keySignature.keyHeader.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA;
}

static UByteArray rsaModulus(const IntelKeySignature & keySignature)
{
    return UByteArray(reinterpret_cast<const char*>(keySignature.key.data()), (int)keySignature.key.size());
}

static UByteArray rsaExponent(const IntelKeySignature & keySignature)
{
    const LE_UINT32 exponent = keySignature.exponent;
    return UByteArray(reinterpret_cast<const char*>(&exponent), sizeof(exponent));
}

// The fuses hold one of these, so nothing in the image tells which one it is
static UString keyHashesText(const IntelKeySignature & keySignature)
{
    const BootGuardPart & part = bootGuardKeyManifest;
    const UByteArray modulus = rsaModulus(keySignature);
    const UByteArray key = modulus + rsaExponent(keySignature);
    UString text = bootGuardKeyHashLine(part, "modulus only, ", TCG_HASH_ALGORITHM_ID_SHA256, modulus);
    text += bootGuardKeyHashLine(part, "modulus only, ", TCG_HASH_ALGORITHM_ID_SHA384, modulus);
    text += bootGuardKeyHashLine(part, "modulus+exponent, ", TCG_HASH_ALGORITHM_ID_SHA256, key);
    text += bootGuardKeyHashLine(part, "modulus+exponent, ", TCG_HASH_ALGORITHM_ID_SHA384, key);
    return text;
}

static void keepPolicyKeyHash(const IntelKeyManifest & manifest, BootGuardChain & chain)
{
    for (size_t i = 0; i < manifest.hashes.size(); i++) {
        if (manifest.hashes[i].usage != INTEL_KEY_MANIFEST_USAGE_BOOT_POLICY)
            continue;
        chain.policyKeyHash = manifest.hashes[i].hash;
        chain.policyKeyHashAlgorithm = manifest.hashes[i].algorithm;
    }
}

// Keeps the hashes that other parts of the image are compared with
static void keepHashes(ParserContext & context, const IntelKeyManifest & manifest, BootGuardChain & chain)
{
    keepPolicyKeyHash(manifest, chain);
    for (size_t i = 0; i < manifest.hashes.size(); i++) {
        const IntelKeyManifestHash & hash = manifest.hashes[i];
        if (hash.usage == INTEL_KEY_MANIFEST_USAGE_PFR_ROOT_KEY) {
            context.pfrRootKeyHash = hash.hash;
            context.pfrRootKeyHashAlgorithm = hash.algorithm;
        }
    }
    if (isRsa(manifest.keySignature))
        chain.manifestKeyHash = hashOf(TCG_HASH_ALGORITHM_ID_SHA384,
                                       rsaModulus(manifest.keySignature) + rsaExponent(manifest.keySignature));
}

USTATUS showIntelKeyManifest(ParserContext & context, const UByteArray & data, const BootGuardManifest & place,
                             BootGuardChain & chain, ItemInfo & info)
{
    IntelKeyManifest manifest;
    if (!readIntelKeyManifest(ByteReader(data), place.offset, manifest))
        return U_INVALID_BOOT_GUARD_KEY_MANIFEST;
    info.hex("Local offset", place.offset, 8);
    info.hex("Manifest version", manifest.version, 2);
    info.hex("KM version", manifest.kmVersion, 2);
    info.hex("KM SVN", manifest.kmSvn, 2);

    ItemInfo header;
    header.text("Tag", UString("'__KEYM__'"));
    header.hex("Version", manifest.version, 2);
    header.hex("KM version", manifest.kmVersion, 2);
    header.hex("KM SVN", manifest.kmSvn, 2);
    header.hex("KM ID", manifest.kmId, 2);
    if (manifest.version >= INTEL_BOOT_GUARD_MANIFEST_VERSION_2) {
        header.hex("Key signature offset", manifest.signedSize, 4);
        header.hex("FPF hash algorithm ID", manifest.fuseHashAlgorithm, 4);
        header.hex("Hash count", manifest.hashes.size(), 4);
    }
    UString text = usprintf("Intel Boot Guard Key Manifest found at base %Xh\n",
                            context.model->base(place.item) + place.offset);
    text += header.toString() + hashesText(manifest);
    if (manifest.hashes.empty())
        context.msgError(KeyManifestMessages::WithoutHashes, UString("Key Manifest without KM hashes"),
                         place.item);
    if (place.checked)
        keepHashes(context, manifest, chain);
    text += bootGuardKeyText(context, bootGuardKeyManifest, manifest.keySignature, place.item);
    if (isRsa(manifest.keySignature))
        text += keyHashesText(manifest.keySignature);
    const UByteArray signedData = data.mid((int)place.offset, (int)manifest.signedSize);
    text += bootGuardSignatureText(context, bootGuardKeyManifest, manifest.keySignature, signedData, place);
    context.securityInfo += text + UString("\n");
    return U_SUCCESS;
}

bool verifySecondKeyManifest(ParserContext & context, const UModelIndex & item, const UINT32 offset,
                             BootGuardChain & chain)
{
    const UByteArray data = context.model->full(item);
    IntelKeyManifest manifest;
    if (!readIntelKeyManifest(ByteReader(data), offset, manifest))
        return false;
    keepPolicyKeyHash(manifest, chain);
    if (isBootGuardSignatureVerified(context.model, bootGuardKeyManifest, item))
        return true;
    const BootGuardManifest place = { item, offset, true };
    (void)bootGuardSignatureText(context, bootGuardKeyManifest, manifest.keySignature,
                                 data.mid((int)offset, (int)manifest.signedSize), place);
    return true;
}
