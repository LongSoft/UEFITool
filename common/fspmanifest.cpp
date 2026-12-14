/* fspmanifest.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the boot manifest of Intel's FSP and the checks of its signature and of the hash of FSP-T.
 */

#include "fspmanifest.h"

#include <cstring>
#include <string>

#include "crypto/rsa.h"
#include "digest/sha2.h"
#include "ffsparser.h"
#include "types.h"
#include "utility.h"

static bool readFspHashes(const ByteReader & reader, UINT64 & offset, FspComponent & component)
{
    INTEL_FSP_HASH_LIST list;
    if (!reader.read(offset, list) || list.Count > MAX_FSP_DIGESTS)
        return false;
    const UINT64 end = offset + list.Size;
    component.number = list.Component;
    offset += sizeof(list);
    for (UINT32 i = 0; i < list.Count; i++) {
        INTEL_BOOT_GUARD_HASH_HEADER hash;
        FspDigest digest;
        if (!reader.read(offset, hash) || !reader.readArray(offset + sizeof(hash), hash.Size, digest.hash))
            return false;
        digest.algorithm = hash.Algorithm;
        component.digests.push_back(digest);
        offset += sizeof(hash) + hash.Size;
    }
    return offset == end;
}

bool readFspManifest(const ByteReader & reader, const UINT64 offset, INTEL_FSP_MANIFEST_HEADER & header,
                     std::vector<FspComponent> & components)
{
    if (!reader.read(offset, header)
        || header.Header.Signature != INTEL_FSP_MANIFEST_SIGNATURE
        || header.Header.Version != INTEL_FSP_MANIFEST_VERSION) {
        return false;
    }
    UINT64 position = offset + sizeof(header);
    FspComponent unknown;
    if (!readFspHashes(reader, position, unknown))
        return false;
    components.assign(1, unknown);

    UINT8 count = 0;
    if (!reader.read(position + INTEL_FSP_COMPONENT_COUNT, count) || count > MAX_FSP_COMPONENTS)
        return false;
    position += INTEL_FSP_COMPONENT_COUNT + sizeof(count);
    for (UINT32 i = 0; i < count; i++) {
        FspComponent component;
        if (!readFspHashes(reader, position, component))
            return false;
        components.push_back(component);
    }
    // The ranges of the components follow in the same order
    for (UINT32 i = 1; i <= count; i++) {
        INTEL_FSP_RANGE_LIST list;
        if (!reader.read(position, list)
            || list.Component != components[i].number
            || !reader.readArray(position + sizeof(list), list.Count, components[i].ranges)) {
            return false;
        }
        position += sizeof(list) + list.Count * sizeof(INTEL_FSP_RANGE);
    }
    return position == offset + header.Header.KeySignatureOffset;
}

static UString fspComponentName(const UINT8 number)
{
    switch (number) {
        case INTEL_FSP_COMPONENT_T: return UString("FSP-T");
        case INTEL_FSP_COMPONENT_M: return UString("FSP-M");
        case INTEL_FSP_COMPONENT_S: return UString("FSP-S");
    }
    return usprintf("Component %02Xh", number);
}

// The hashes and ranges of a component. Only FSP-T runs in place and has addresses, the ranges of the others count
// from their starts
static UString fspComponentInfo(const FspComponent & component)
{
    const UString name = fspComponentName(component.number);
    UString info;
    for (size_t i = 0; i < component.digests.size(); i++) {
        const std::vector<UINT8> & hash = component.digests[i].hash;
        info += name
            + UString(" hash (")
            + hashTypeToUString(component.digests[i].algorithm)
            + UString("): ")
            + hexBytes(std::string(hash.begin(), hash.end()))
            + UString("\n");
    }
    if (component.ranges.empty())
        return info;
    info += name + UString(" ranges:\n");
    for (size_t i = 0; i < component.ranges.size(); i++) {
        const INTEL_FSP_RANGE & range = component.ranges[i];
        info += usprintf("Flags: %08Xh, %s: %08Xh, Size: %08Xh%s\n", range.Flags,
                         component.number == INTEL_FSP_COMPONENT_T ? "Address" : "Offset", range.Base, range.Size,
                         range.Flags & INTEL_FSP_RANGE_NOT_HASHED ? ", not hashed" : "");
    }
    return info;
}

// The signature covers the manifest up to its key. The header of the signature states the scheme of PKCS#1 v1.5,
// but the signature is RSASSA-PSS. The key and the signature are little-endian
static UString checkFspSignature(const UByteArray & bytes, const UINT32 keyOffset, UString & keyInfo,
                                 UINT16 & algorithm, UINT8 & verdict)
{
    const UString label("Signature: ");
    const ByteReader reader(bytes);
    INTEL_BOOT_GUARD_KEY_HEADER key;
    INTEL_BOOT_GUARD_SIGNATURE_HEADER signatureHeader;
    UINT32 exponent = 0;
    std::vector<char> modulus;
    std::vector<char> signature;
    verdict = CoverageVerdicts::NotChecked;
    if (!reader.read(keyOffset, key) || key.KeyAlgorithm != INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA)
        return label + UString("not verified, the key isn't supported");
    const UINT32 keySize = key.KeySize / 8;
    const UINT32 modulusOffset = keyOffset + sizeof(key) + sizeof(exponent);
    if (!reader.read(keyOffset + sizeof(key), exponent)
        || !reader.readArray(modulusOffset, keySize, modulus)
        || !reader.read(modulusOffset + keySize, signatureHeader)
        || !reader.readArray(modulusOffset + keySize + sizeof(signatureHeader), keySize, signature)) {
        return label + UString("not verified, the key isn't supported");
    }
    algorithm = signatureHeader.HashAlgorithm;
    keyInfo = usprintf("Public key exponent: %Xh\nPublic key:", exponent)
        + hexBytes(std::string(modulus.begin(), modulus.end()), true)
        + usprintf("\nSignature scheme: %04Xh\nRSA signature:", signatureHeader.Scheme)
        + hexBytes(std::string(signature.begin(), signature.end()), true)
        + UString("\n");

    const std::vector<UINT8> keyBytes(modulus.rbegin(), modulus.rend());
    const std::vector<UINT8> signatureBytes(signature.rbegin(), signature.rend());
    const rsa_signature_check check = rsa_check_signature(
        keyBytes.data(), keySize, exponent, signatureBytes.data(), keySize, TCG_SIGNATURE_SCHEME_ID_RSAPSS,
        algorithm, reinterpret_cast<const UINT8*>(bytes.constData()), keyOffset);
    if (check == RSA_SIGNATURE_NOT_SUPPORTED)
        return label
            + UString("not verified, it isn't supported\nUnsupported type: ")
            + hashTypeToUString(algorithm)
            + usprintf(", %u-bit key", key.KeySize);
    verdict = check == RSA_SIGNATURE_VALID ? CoverageVerdicts::Valid : CoverageVerdicts::Invalid;
    return label + UString(check == RSA_SIGNATURE_VALID ? "valid" : "invalid");
}

UString FfsParser::checkFspHash(const UModelIndex & item, const FspComponent & component, const UINT64 itemAddress)
{
    const UString label("FSP-T hash: ");
    const FspDigest* digest = NULL;
    for (size_t i = 0; i < component.digests.size() && !digest; i++) {
        const FspDigest & candidate = component.digests[i];
        if ((candidate.algorithm == TCG_HASH_ALGORITHM_ID_SHA384 && candidate.hash.size() == SHA384_HASH_SIZE)
            || (candidate.algorithm == TCG_HASH_ALGORITHM_ID_SHA256 && candidate.hash.size() == SHA256_HASH_SIZE))
            digest = &candidate;
    }
    if (!digest)
        return label + UString("not verified, its algorithm isn't supported");

    // Ranges can name the same data again and again, so together they can't be larger than the image
    UByteArray data;
    std::vector<std::pair<UINT32, UINT32>> covered;
    for (size_t i = 0; i < component.ranges.size(); i++) {
        const INTEL_FSP_RANGE & range = component.ranges[i];
        if (range.Flags & INTEL_FSP_RANGE_NOT_HASHED)
            continue;
        const INT64 offset = (INT64)model->base(item) + (INT64)range.Base - (INT64)itemAddress;
        if (offset < 0
            || (UINT64)offset + range.Size > (UINT64)openedImage.size()
            || (UINT64)data.size() + range.Size > (UINT64)openedImage.size()) {
            return label + UString("not verified, a range lies outside of the image");
        }
        data += openedImage.mid((int)offset, (int)range.Size);
        covered.push_back(std::make_pair((UINT32)offset, range.Size));
    }
    if (covered.empty())
        return label + UString("not verified, it has no ranges");

    UINT8 hash[SHA384_HASH_SIZE];
    if (digest->algorithm == TCG_HASH_ALGORITHM_ID_SHA384)
        sha384(data.constData(), (unsigned long)data.size(), hash);
    else
        sha256(data.constData(), (unsigned long)data.size(), hash);
    const bool valid = memcmp(hash, digest->hash.data(), digest->hash.size()) == 0;
    const UINT32 group = ++coverageGroups;
    for (size_t i = 0; i < covered.size(); i++)
        addCoverage(item, CoverageChecks::FspHash, digest->algorithm,
                    valid ? CoverageVerdicts::Valid : CoverageVerdicts::Invalid, group, covered[i].first,
                    covered[i].second);
    if (!valid)
        msgError(usprintf("%s: FSP-T has an invalid hash in the Intel FSP boot manifest", __FUNCTION__), item);
    return label + UString(valid ? "valid" : "invalid");
}

void FfsParser::checkFspManifests()
{
    if (fspManifests.empty())
        return;
    // The boot block can come in several copies, and the addresses of each one are those of the last, which is the
    // one the processor starts from. Without a volume top file the flash image still ends at 4 GB
    const UINT64 imageDiff = addressDiff < 0x100000000ULL ? addressDiff : 0x100000000ULL - openedImage.size();
    const UINT64 itemAddress = imageDiff + model->base(fspManifests.back());
    for (size_t i = 0; i < fspManifests.size(); i++) {
        const UModelIndex & item = fspManifests[i];
        const UByteArray bytes = model->header(item) + model->body(item);
        INTEL_FSP_MANIFEST_HEADER header;
        std::vector<FspComponent> components;
        if (!readFspManifest(ByteReader(bytes), 0, header, components))
            continue;

        UString keyInfo;
        UINT16 algorithm = 0;
        UINT8 verdict = 0;
        const UINT32 keyOffset = header.Header.KeySignatureOffset;
        UString results = checkFspSignature(bytes, keyOffset, keyInfo, algorithm, verdict);
        model->addInfoLine(item, results);
        addCoverage(item, CoverageChecks::FspManifestSignature, algorithm, verdict, ++coverageGroups,
                    model->base(item), keyOffset);
        if (verdict == CoverageVerdicts::Invalid)
            msgError(usprintf("%s: Intel FSP boot manifest signature is invalid", __FUNCTION__), item);

        securityInfo += usprintf("Intel FSP boot manifest found at base %Xh\n", model->base(item))
            + fspManifestInfo(header)
            + UString("\n");
        for (size_t j = 0; j < components.size(); j++) {
            securityInfo += fspComponentInfo(components[j]);
            if (components[j].number != INTEL_FSP_COMPONENT_T)
                continue;
            const UString result = checkFspHash(item, components[j], itemAddress);
            model->addInfoLine(item, result);
            results += UString("\n") + result;
        }
        securityInfo += keyInfo + results + UString("\n\n");
    }
}

UString fspManifestInfo(const INTEL_FSP_MANIFEST_HEADER & header)
{
    return usprintf("Version: %02Xh\nFSP version: %02X.%02X.%04X.%04X", header.Header.Version, header.Major,
                    header.Minor, header.Revision, header.Build);
}
