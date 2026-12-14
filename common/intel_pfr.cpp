/* intel_pfr.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the signed blocks of Intel's platform firmware resilience (PFR), and the checks of their signatures
 and of the flash ranges that the manifests in them describe.
 */

#include "intel_pfr.h"

#include <cstring>
#include <string>
#include <vector>

#include "bytereader.h"
#include "crypto/ecdsa.h"
#include "digest/sha2.h"
#include "ffsparser.h"
#include "intel_fit.h"
#include "types.h"
#include "utility.h"

// A range of the flash, with the hashes a manifest has of it. Most ranges of the platform's manifest have none
struct PfrRange {
    PFR_RANGE_DEFINITION definition;
    UINT16 algorithm; // Of the hash, or 0 without one
    std::vector<UINT8> hash;
};

// The ranges that a manifest starts with, after its header. It goes on with definitions of other types, and the
// ones that aren't known have no size that would lead to the next one
static std::vector<PfrRange> pfrRanges(const ByteReader & reader)
{
    std::vector<PfrRange> ranges;
    UINT64 offset = PFR_MANIFEST_DEFINITIONS_OFFSET;
    PfrRange range;
    while (ranges.size() < MAX_PFR_RANGES
           && reader.read(offset, range.definition)
           && range.definition.Type == PFR_DEFINITION_RANGE) {
        offset += sizeof(range.definition);
        range.algorithm = 0;
        range.hash.clear();
        // With both hashes, the longer one comes last
        if (range.definition.HashTypes & PFR_RANGE_HASH_SHA256) {
            range.algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
            if (!reader.readArray(offset, SHA256_HASH_SIZE, range.hash))
                break;
            offset += SHA256_HASH_SIZE;
        }
        if (range.definition.HashTypes & PFR_RANGE_HASH_SHA384) {
            range.algorithm = TCG_HASH_ALGORITHM_ID_SHA384;
            if (!reader.readArray(offset, SHA384_HASH_SIZE, range.hash))
                break;
            offset += SHA384_HASH_SIZE;
        }
        ranges.push_back(range);
    }
    return ranges;
}

// The size of a number on the curve of a key, or 0 for a curve that isn't known
static UINT32 pfrNumberSize(const PFR_KEY & key)
{
    return key.Curve == PFR_CURVE_P256 ? ECDSA_P256_SIZE : key.Curve == PFR_CURVE_P384 ? ECDSA_P384_SIZE : 0;
}

// The two numbers of a key or a signature, which take the first bytes of their fields
static std::string pfrNumbers(const UINT8* first, const UINT8* second, const UINT32 size)
{
    return std::string(reinterpret_cast<const char*>(first), size)
        + std::string(reinterpret_cast<const char*>(second), size);
}

static bool pfrSignatureValid(const PFR_KEY & key, const PFR_SIGNATURE & signature, const UByteArray & data)
{
    const UINT32 size = pfrNumberSize(key);
    const std::string publicKey = pfrNumbers(key.X, key.Y, size);
    const std::string numbers = pfrNumbers(signature.R, signature.S, size);
    UINT8 hash[SHA384_HASH_SIZE];
    if (size == ECDSA_P256_SIZE)
        sha256(data.constData(), (size_t)data.size(), hash);
    else
        sha384(data.constData(), (size_t)data.size(), hash);
    return ecdsa_check_signature(size, reinterpret_cast<const UINT8*>(publicKey.data()),
                                 reinterpret_cast<const UINT8*>(numbers.data()), hash,
                                 size == ECDSA_P256_SIZE ? SHA256_HASH_SIZE : SHA384_HASH_SIZE)
        == ECDSA_SIGNATURE_VALID;
}

USTATUS FfsParser::parsePfrBlock(const UByteArray & block, const UINT32 localOffset, const UModelIndex & parent)
{
    const ByteReader reader(block);
    PFR_BLOCK_HEADER blockHeader;
    if (!reader.read(0, blockHeader) || block.size() <= PFR_BLOCK_CONTENT_OFFSET)
        return U_INVALID_PARAMETER;

    // Other types hold other firmware
    const UByteArray content = block.mid(PFR_BLOCK_CONTENT_OFFSET);
    PFR_MANIFEST_HEADER manifest = { };
    (void)ByteReader(content).read(0, manifest);
    const bool chipsetManifest = blockHeader.ContentType == PFR_CONTENT_PCH_MANIFEST;
    const bool platformManifest = chipsetManifest && manifest.Signature == PFR_PLATFORM_MANIFEST_SIGNATURE;
    const bool volumeManifest = chipsetManifest && manifest.Signature == PFR_VOLUME_MANIFEST_SIGNATURE;
    UINT8 subtype = Subtypes::UnknownPfrBlock;
    if (platformManifest)
        subtype = Subtypes::PlatformManifestPfrBlock;
    else if (volumeManifest)
        subtype = Subtypes::VolumeManifestPfrBlock;
    else if (blockHeader.ContentType == PFR_CONTENT_PCH_UPDATE_CAPSULE)
        subtype = Subtypes::UpdateCapsulePfrBlock;
    else if (blockHeader.ContentType == PFR_CONTENT_ATTESTATION_MANIFEST)
        subtype = Subtypes::AttestationManifestPfrBlock;

    UINT8 digest[sizeof(blockHeader.Sha384)];
    sha384(content.constData(), content.size(), digest);
    const bool hashValid = memcmp(digest, blockHeader.Sha384, sizeof(blockHeader.Sha384)) == 0;

    // Get info
    UString info;
    if (subtype != Subtypes::UnknownPfrBlock)
        info += UString("Content: ") + itemSubtypeToUString(Types::PfrBlock, subtype) + UString("\n");
    info +=
        usprintf("Content type: %Xh\nContent hash: %s", blockHeader.ContentType, hashValid ? "valid" : "invalid");
    if (platformManifest || volumeManifest)
        info +=
            usprintf("\nSVN: %u\nRevision: %u.%u", manifest.Svn, manifest.MajorRevision, manifest.MinorRevision);
    if (volumeManifest)
        info += usprintf("\nVolume type: %Xh", manifest.VolumeType);
    if (platformManifest || volumeManifest)
        info += usprintf("\nRange count: %u", (UINT32)pfrRanges(ByteReader(content)).size());

    // Add tree item
    const UModelIndex index =
        model->addItem(localOffset, Types::PfrBlock, subtype, UString("Intel PFR block"), UString(), info,
                       block.left(PFR_BLOCK_CONTENT_OFFSET), content, UByteArray(), Fixed, parent);
    if (!hashValid)
        msgError(usprintf("%s: content hash of the Intel PFR block is invalid", __FUNCTION__), index);
    if (model->inImage(index) && pfrBlocks.size() < MAX_CHECKED_PFR_BLOCKS)
        pfrBlocks.push_back(index);

    // A capsule leaves out the erased pages of the flash, so what looks like a volume in it isn't a whole one
    if (blockHeader.ContentType != PFR_CONTENT_PCH_UPDATE_CAPSULE)
        (void)parseRawArea(index);
    return U_SUCCESS;
}

// The root key signs the signing key, which signs the header with the hash of the content. The platform knows the
// hash of its root key, and nothing in the image tells it
void FfsParser::checkPfrSignatures(const UModelIndex & item)
{
    const UByteArray header = model->header(item);
    const ByteReader reader(header);
    PFR_BLOCK_KEYS keys;
    if (!reader.read(PFR_BLOCK_KEYS_OFFSET, keys)
        || keys.RootKey.Tag != PFR_ROOT_KEY_TAG
        || keys.SigningKey.Tag != PFR_SIGNING_KEY_TAG
        || keys.HeaderTag != PFR_HEADER_SIGNATURE_TAG
        || pfrNumberSize(keys.RootKey) == 0
        || pfrNumberSize(keys.SigningKey) == 0) {
        const UString result("Signature check: not checked, the keys are stored in an unknown way\n");
        model->addInfoLine(item, result);
        securityInfo += result;
        return;
    }

    const UINT32 keyOffset = PFR_BLOCK_KEYS_OFFSET + offsetof(PFR_BLOCK_KEYS, SigningKey);
    const bool keyValid = pfrSignatureValid(
        keys.RootKey, keys.SigningKeySignature,
        header.mid(keyOffset + offsetof(PFR_KEY, Curve), sizeof(PFR_KEY) - offsetof(PFR_KEY, Curve)));
    const bool headerValid =
        pfrSignatureValid(keys.SigningKey, keys.HeaderSignature, header.left(sizeof(PFR_BLOCK_HEADER)));
    const UINT32 rootSize = pfrNumberSize(keys.RootKey);
    const UINT32 signingSize = pfrNumberSize(keys.SigningKey);
    securityInfo += usprintf("ECDSA P-%u root key:", rootSize * 8)
        + hexBytes(pfrNumbers(keys.RootKey.X, keys.RootKey.Y, rootSize), true)
        + usprintf("\nECDSA P-%u signing key %Xh:", signingSize * 8, keys.SigningKey.KeyId)
        + hexBytes(pfrNumbers(keys.SigningKey.X, keys.SigningKey.Y, signingSize), true)
        + UString("\nSigning key signature:")
        + hexBytes(pfrNumbers(keys.SigningKeySignature.R, keys.SigningKeySignature.S, rootSize), true)
        + usprintf("\nSigning key signature check: %s\nHeader signature:", keyValid ? "passed" : "failed")
        + hexBytes(pfrNumbers(keys.HeaderSignature.R, keys.HeaderSignature.S, signingSize), true)
        + usprintf("\nHeader signature check: %s\n", headerValid ? "passed" : "failed");
    model->addInfoLine(item, usprintf("Signature check: %s\n", keyValid && headerValid ? "passed" : "failed"));
    if (!keyValid)
        msgError(usprintf("%s: signature of the signing key in the Intel PFR block is invalid", __FUNCTION__),
                 item);
    if (!headerValid)
        msgError(usprintf("%s: signature of the Intel PFR block header is invalid", __FUNCTION__), item);
}

// The ranges are places in the flash, so only an image with the start of the flash can be checked
void FfsParser::checkPfrRanges(const UModelIndex & index, const UModelIndex & item, UINT64 & sizeLeft)
{
    const UByteArray content = model->body(item);
    const std::vector<PfrRange> ranges = pfrRanges(ByteReader(content));
    const UModelIndex image = model->findParentOfType(item, Types::Image);
    const bool hasFlashStart = image.isValid() && model->subtype(image) == Subtypes::IntelImage;
    const UINT64 flashStart = hasFlashStart ? model->base(image) : 0;
    bool checked = false;
    bool failed = false;
    for (size_t i = 0; i < ranges.size(); i++) {
        const PFR_RANGE_DEFINITION & definition = ranges[i].definition;
        securityInfo += usprintf("Flash range: %08Xh-%08Xh Protection: %02Xh\n", definition.Start, definition.End,
                                 definition.Protection);
        if (ranges[i].algorithm == 0)
            continue;
        const std::string stored(ranges[i].hash.begin(), ranges[i].hash.end());
        const UINT64 size = (UINT64)definition.End - definition.Start;
        const bool canCheck = hasFlashStart
            && definition.Start < definition.End
            && flashStart + definition.End <= (UINT64)openedImage.size()
            && size <= sizeLeft;
        bool valid = false;
        if (canCheck) {
            sizeLeft -= size;
            const char* data = openedImage.constData() + flashStart + definition.Start;
            UINT8 hash[SHA384_HASH_SIZE];
            if (ranges[i].algorithm == TCG_HASH_ALGORITHM_ID_SHA256)
                sha256(data, (size_t)size, hash);
            else
                sha384(data, (size_t)size, hash);
            valid = memcmp(hash, stored.data(), stored.size()) == 0;
            checked = true;
            failed = failed || !valid;
            PROTECTED_RANGE range = { };
            range.Offset = (UINT32)(flashStart + definition.Start);
            range.Size = (UINT32)size;
            range.AlgorithmId = ranges[i].algorithm;
            range.Type = PROTECTED_RANGE_INTEL_PFR;
            range.Source = item;
            addCoverage(item, CoverageChecks::PfrRanges, range.AlgorithmId,
                        valid ? CoverageVerdicts::Valid : CoverageVerdicts::Invalid, ++coverageGroups,
                        range.Offset, range.Size);
            markProtectedRange(index, range);
        }
        securityInfo += UString("Hash: ")
            + hexBytes(stored, false)
            + usprintf("\nHash check: %s\n",
                       !canCheck   ? "not checked"
                           : valid ? "passed"
                                   : "failed");
        if (canCheck && !valid)
            msgError(usprintf("%s: flash range %Xh-%Xh in the Intel PFR block has an invalid hash", __FUNCTION__,
                              definition.Start, definition.End),
                     item);
    }
    model->addInfoLine(item,
                       usprintf("Range check: %s\n",
                                !checked     ? "not checked, no range with a hash lies in the image"
                                    : failed ? "failed"
                                             : "passed"));
}

void FfsParser::checkPfrBlocks(const UModelIndex & index)
{
    UINT64 sizeLeft = (UINT64)openedImage.size() * MAX_PFR_CHECK_IMAGE_SIZES;
    for (size_t i = 0; i < pfrBlocks.size(); i++) {
        const UModelIndex & item = pfrBlocks[i];
        const UINT8 subtype = model->subtype(item);
        securityInfo += usprintf("Intel PFR block found at base %Xh\nContent: ", model->base(item))
            + itemSubtypeToUString(Types::PfrBlock, subtype)
            + UString("\n");
        checkPfrSignatures(item);
        if (subtype == Subtypes::PlatformManifestPfrBlock || subtype == Subtypes::VolumeManifestPfrBlock)
            checkPfrRanges(index, item, sizeLeft);
        securityInfo += UString("\n");
    }
}
