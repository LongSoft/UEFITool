/* intel_me_manifest.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The manifests of Intel's ME, TXE and CSE firmware, whose items the formats that hold them add.
 */

#include "intel_me_manifest.h"

#include <algorithm>
#include <string>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../utility.h"
#include "intel_acm.h"

UByteArray cpdManifestPublicKeyPem(const UByteArray & manifest)
{
    const ByteReader reader(manifest);
    CPD_MANIFEST_HEADER header;
    if (!reader.read(0, header) || header.HeaderId != ME_MANIFEST_HEADER_ID || header.ExponentSize != 1)
        return UByteArray();
    const UINT64 modulusSize = (UINT64)header.ModulusSize * sizeof(UINT32);
    const UINT64 keyEnd = sizeof(CPD_MANIFEST_HEADER) + 2 * modulusSize + sizeof(UINT32);
    UINT32 exponent = 0;
    if (modulusSize == 0
        || modulusSize > 512
        || keyEnd > (UINT64)header.HeaderLength * sizeof(UINT32)
        || !reader.read(sizeof(CPD_MANIFEST_HEADER) + modulusSize, exponent))
        return UByteArray();
    return rsaPublicKeyPem(std::string(manifest.constData() + sizeof(CPD_MANIFEST_HEADER), (size_t)modulusSize),
                           exponent);
}

struct ManifestSignature {
    rsa_signature_check check;
    UINT16 algorithm;        // Of the hash that is signed
    const char* notVerified; // The reason, or NULL
    bool notSet;             // The key and the signature are zeros
};

// The header up to the key and all from the end of the header to the manifest's size, whose sizes were checked
static UByteArray signedPart(const CPD_MANIFEST_HEADER & header, const UByteArray & manifest)
{
    const UINT32 headerLength = header.HeaderLength * (UINT32)sizeof(UINT32);
    const UINT32 manifestSize = header.Size * (UINT32)sizeof(UINT32);
    return manifest.left((int)sizeof(CPD_MANIFEST_HEADER))
        + manifest.mid((int)headerLength, (int)(manifestSize - headerLength));
}

// The signature covers the header up to the key and all from the end of the header to the manifest's size.
// The version of the header alone tells the scheme and the hash. Manifests built without a signature keep
// zeros in place of the key and the signature
static ManifestSignature verifyManifestSignature(ParserContext & context, const CPD_MANIFEST_HEADER & header,
                                                 const UByteArray & manifest)
{
    ManifestSignature result = { RSA_SIGNATURE_NOT_SUPPORTED, TCG_HASH_ALGORITHM_ID_SHA256, NULL, false };
    const UINT64 headerLength = (UINT64)header.HeaderLength * sizeof(UINT32);
    const UINT64 manifestSize = (UINT64)header.Size * sizeof(UINT32);
    const UINT64 keySize = (UINT64)header.ModulusSize * sizeof(UINT32);
    const UINT64 keyEnd = sizeof(CPD_MANIFEST_HEADER) + 2 * keySize + sizeof(UINT32);
    UINT16 scheme = TCG_SIGNATURE_SCHEME_ID_RSASSA;
    if (header.HeaderVersion == ME_MANIFEST_HEADER_VERSION_PSS
        || header.HeaderVersion == ME_MANIFEST_HEADER_VERSION_PSS_XMSS) {
        scheme = TCG_SIGNATURE_SCHEME_ID_RSAPSS;
        result.algorithm = TCG_HASH_ALGORITHM_ID_SHA384;
    }
    else if (header.HeaderVersion != ME_MANIFEST_HEADER_VERSION_PKCS1) {
        result.notVerified = "the header version is unknown";
        return result;
    }
    const bool fits = header.ExponentSize == 1
        && keyEnd <= headerLength
        && headerLength <= manifestSize
        && manifestSize <= (UINT64)manifest.size();
    if (!fits) {
        result.notVerified = "its sizes don't fit the manifest";
        return result;
    }
    const UByteArray key = manifest.mid((int)sizeof(CPD_MANIFEST_HEADER), (int)keySize);
    const UByteArray signature = manifest.mid((int)(keyEnd - keySize), (int)keySize);
    const UByteArray zeros((int)keySize, '\x00');
    result.notSet = key == zeros && signature == zeros;
    if (result.notSet)
        return result;
    if (context.verifiedManifests == MAX_VERIFIED_ME_MANIFESTS) {
        result.notVerified = "the image has too many manifests";
        return result;
    }
    context.verifiedManifests += 1;
    UINT32 exponent = 0;
    (void)ByteReader(manifest).read(sizeof(CPD_MANIFEST_HEADER) + keySize, exponent);
    const std::string littleEndianKey(key.constData(), (size_t)key.size());
    const std::string littleEndianSignature(signature.constData(), (size_t)signature.size());
    const std::string bigEndianKey(littleEndianKey.rbegin(), littleEndianKey.rend());
    const std::string bigEndianSignature(littleEndianSignature.rbegin(), littleEndianSignature.rend());
    const UByteArray signedData = signedPart(header, manifest);
    result.check = rsa_check_signature(
        reinterpret_cast<const UINT8*>(bigEndianKey.data()), (UINT32)bigEndianKey.size(), exponent,
        reinterpret_cast<const UINT8*>(bigEndianSignature.data()), (UINT32)bigEndianSignature.size(), scheme,
        result.algorithm, reinterpret_cast<const UINT8*>(signedData.constData()), (UINT32)signedData.size());
    if (result.check == RSA_SIGNATURE_NOT_SUPPORTED)
        result.notVerified = "the key isn't supported";
    return result;
}

// Header version 41002h has an XMSS key and signature behind the RSA signature, up to the end of the header. The
// XMSS signature covers the SHA-384 of what the RSA signature covers, and is verified when that is
static ManifestSignature verifyManifestXmss(const CPD_MANIFEST_HEADER & header, const UByteArray & manifest,
                                            const ManifestSignature & rsa)
{
    ManifestSignature result = rsa;
    result.check = RSA_SIGNATURE_NOT_SUPPORTED;
    result.algorithm = TCG_HASH_ALGORITHM_ID_SHA384;
    if (rsa.notSet || rsa.notVerified)
        return result;
    const UINT64 keySize = (UINT64)header.ModulusSize * sizeof(UINT32);
    const UINT64 xmssOffset = sizeof(CPD_MANIFEST_HEADER) + 2 * keySize + sizeof(UINT32);
    INTEL_ACM_XMSS xmss;
    const bool fits = xmssOffset + sizeof(xmss) == (UINT64)header.HeaderLength * sizeof(UINT32)
        && ByteReader(manifest).read(xmssOffset, xmss);
    if (!fits) {
        result.notVerified = "the header has no room for it";
        return result;
    }
    const xmss_signature_check check =
        verifyIntelXmss(xmss, hashOf(result.algorithm, signedPart(header, manifest)));
    result.check = check == XMSS_SIGNATURE_VALID ? RSA_SIGNATURE_VALID : RSA_SIGNATURE_INVALID;
    return result;
}

static void addSignatureLine(ItemInfo & info, const ManifestSignature & signature, const char* label)
{
    if (signature.notSet)
        info.text(label, UString("not set"));
    else if (signature.notVerified)
        info.notVerified(label, signature.notVerified);
    else
        info.result(label, signature.check == RSA_SIGNATURE_VALID);
}

// The two signed parts in one group, as one signature covers them. Records are about bytes of the image, which
// a manifest in decompressed data has none of
static void addSignatureRecords(ParserContext & context, const CPD_MANIFEST_HEADER & header,
                                const ManifestSignature & signature, const UINT8 mechanism,
                                const UModelIndex & item)
{
    if (!context.model->inImage(item) || signature.notSet)
        return;
    UINT8 result = IntegrityResults::NotVerified;
    if (signature.check == RSA_SIGNATURE_VALID)
        result = IntegrityResults::Valid;
    else if (signature.check == RSA_SIGNATURE_INVALID)
        result = IntegrityResults::Invalid;
    const UINT32 base = context.model->base(item);
    const UINT32 headerLength = header.HeaderLength * (UINT32)sizeof(UINT32);
    // The size can be wrong, or the manifest cut short. Only the bytes that are there can be in a record
    const UINT64 statedSize = (UINT64)header.Size * sizeof(UINT32);
    const UINT32 manifestSize = (UINT32)std::min(statedSize, (UINT64)context.model->fullSize(item));
    const UINT32 signedHeaderSize = std::min((UINT32)sizeof(CPD_MANIFEST_HEADER), manifestSize);
    context.integrityGroups += 1;
    context.addIntegrity(item, mechanism, signature.algorithm, result, context.integrityGroups, base,
                         signedHeaderSize);
    if (headerLength < manifestSize)
        context.addIntegrity(item, mechanism, signature.algorithm, result, context.integrityGroups,
                             base + headerLength, manifestSize - headerLength);
    context.addSignatureBlock(item, base + (UINT32)sizeof(CPD_MANIFEST_HEADER),
                              base + std::min(headerLength, manifestSize));
}

static void recordRsaSignature(ParserContext & context, const CPD_MANIFEST_HEADER & header,
                               const ManifestSignature & signature, const UModelIndex & index)
{
    addSignatureRecords(context, header, signature, IntegrityMechanisms::MeManifestSignature, index);
    if (signature.check == RSA_SIGNATURE_INVALID)
        context.msgError(MeMessages::ManifestSignatureInvalid,
                         UString("RSA signature of the ME manifest is invalid"), index);
}

static void recordXmssSignature(ParserContext & context, const CPD_MANIFEST_HEADER & header,
                                const ManifestSignature & signature, const UModelIndex & index)
{
    addSignatureRecords(context, header, signature, IntegrityMechanisms::MeManifestXmss, index);
    if (signature.check == RSA_SIGNATURE_INVALID)
        context.msgError(MeMessages::ManifestXmssSignatureInvalid,
                         UString("XMSS signature of the ME manifest is invalid"), index);
}

void verifyKeyFile(ParserContext & context, const UModelIndex & index)
{
    const UByteArray manifest = context.model->body(index);
    CPD_MANIFEST_HEADER header = { };
    if (!ByteReader(manifest).read(0, header) || header.HeaderId != ME_MANIFEST_HEADER_ID)
        return;
    const ManifestSignature signature = verifyManifestSignature(context, header, manifest);
    const bool withXmss = header.HeaderVersion == ME_MANIFEST_HEADER_VERSION_PSS_XMSS;
    ManifestSignature xmss = signature;
    if (withXmss)
        xmss = verifyManifestXmss(header, manifest, signature);
    ItemInfo info;
    addSignatureLine(info, signature, "RSA signature");
    if (withXmss)
        addSignatureLine(info, xmss, "XMSS signature");
    context.model->addInfoLine(index, info.lines());
    recordRsaSignature(context, header, signature, index);
    if (withXmss)
        recordXmssSignature(context, header, xmss, index);
}

UModelIndex addMeManifest(ParserContext & context, const UINT32 offset, const UINT8 type, const UINT8 subtype,
                          const UString & name, const UByteArray & header, const UByteArray & body,
                          const UModelIndex & parent)
{
    TreeModel* model = context.model;
    CPD_MANIFEST_HEADER manifestHeader = { };
    (void)ByteReader(header).read(0, manifestHeader);
    const UINT32 headerLength = manifestHeader.HeaderLength * (UINT32)sizeof(UINT32);
    const UINT32 manifestSize = manifestHeader.Size * (UINT32)sizeof(UINT32);
    const UINT32 modulusSize = manifestHeader.ModulusSize * (UINT32)sizeof(UINT32);
    const UINT32 exponentSize = manifestHeader.ExponentSize * (UINT32)sizeof(UINT32);
    ItemInfo info;
    info.number("Header type", manifestHeader.HeaderType);
    info.size("Header length", headerLength);
    info.hex("Header version", manifestHeader.HeaderVersion);
    info.hex("Flags", manifestHeader.Flags, 8);
    info.hex("Vendor", manifestHeader.Vendor);
    const UString date = bcdDateText(manifestHeader.Date);
    if (date.isEmpty())
        info.hex("Date", manifestHeader.Date);
    else
        info.text("Date", date);
    info.size("Size", manifestSize);
    info.text("Version",
              usprintf("%u.%u.%u.%u", manifestHeader.VersionMajor, manifestHeader.VersionMinor,
                       manifestHeader.VersionBugfix, manifestHeader.VersionBuild));
    info.number("Security version number", manifestHeader.SecurityVersion);
    info.size("Modulus size", modulusSize);
    info.size("Exponent size", exponentSize);
    const UByteArray manifest = header + body;
    const ManifestSignature signature = verifyManifestSignature(context, manifestHeader, manifest);
    addSignatureLine(info, signature, "RSA signature");
    const bool withXmss = manifestHeader.HeaderVersion == ME_MANIFEST_HEADER_VERSION_PSS_XMSS;
    ManifestSignature xmss = signature;
    if (withXmss) {
        xmss = verifyManifestXmss(manifestHeader, manifest, signature);
        addSignatureLine(info, xmss, "XMSS signature");
    }
    const UString leakedKey = leakedKeyLookup(cpdManifestPublicKeyPem(header));
    if (!leakedKey.isEmpty())
        info.phrases("Signing key is leaked", leakedKey);

    const UModelIndex index =
        model->addItem(offset, type, subtype, name, UString(), info.lines(), header, body, UByteArray(), parent);
    recordRsaSignature(context, manifestHeader, signature, index);
    if (!leakedKey.isEmpty()) {
        context.msgWarning(MeMessages::ManifestKeyLeaked,
                           UString("Manifest is signed with a leaked key (")
                               + leakedKey
                               + UString("), anyone can sign a modified one"),
                           index);
    }
    if (withXmss)
        recordXmssSignature(context, manifestHeader, xmss, index);
    return index;
}

UString getMeVersionFromPartition(const UByteArray & partition)
{
    // Search for new signature
    LE_UINT32 mn2Sig = ME_VERSION_SIGNATURE2; // $MN2
    UByteArray sig2(reinterpret_cast<const char*>(&mn2Sig), sizeof(mn2Sig));
    INT32 vOff = (INT32)partition.indexOf(sig2);
    if (vOff < 0) { // No $MN2 in this partition
        // Search for old signature
        LE_UINT32 manSig = ME_VERSION_SIGNATURE; // $MAN
        UByteArray sig(reinterpret_cast<const char*>(&manSig), sizeof(manSig));
        vOff = (INT32)partition.indexOf(sig);
        if (vOff < 0) { // No $MAN in this partition
            return UString("");
        }
    }

    ME_VERSION ver;
    if (!ByteReader(partition).read((UINT32)vOff, ver))
        return UString(""); // Not enough data
    return usprintf("%u.%u.%u.%u", ver.Major, ver.Minor, ver.Bugfix, ver.Build);
}
