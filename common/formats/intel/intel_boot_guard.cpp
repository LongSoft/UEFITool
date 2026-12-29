/* intel_boot_guard.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the parts of Intel's Boot Guard have in common, called by the parsers of each of them.
 */

#include "intel_boot_guard.h"

#include "../../crypto/rsa.h"
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_acm.h"

#define BITS_PER_BYTE 8

const BootGuardPart bootGuardModule = { "ACM", "ACM", 0 };
const BootGuardPart bootGuardKeyManifest = { "Key Manifest", "Key manifest",
                                             IntegrityMechanisms::KeyManifestSignature };
const BootGuardPart bootGuardBootPolicy = { "Boot Policy", "Boot policy",
                                            IntegrityMechanisms::BootPolicySignature };

void addBootGuardInfo(ParserContext & context, const UModelIndex & index, const UString & line)
{
    switch (context.model->type(index)) {
        case Types::IntelAcm:
        case Types::BootGuardKeyManifest:
        case Types::BootGuardBootPolicy:
        case Types::PlatformBootPolicy:   context.model->addInfoLine(index, line); break;
    }
}

// Only the first key of each part is kept: images have one ACM and one manifest of each kind, while a crafted FIT
// can point thousands of entries at them. Anyone can sign manifests with a leaked key, and Boot Guard then lets
// any firmware boot
UString addBootGuardPublicKey(ParserContext & context, const BootGuardPart & part, const UByteArray & pem,
                              const UModelIndex & index)
{
    if (pem.isEmpty())
        return UString();
    const UString name(part.name);
    for (size_t i = 0; i < context.bootGuardKeys.size(); i++) {
        if (context.bootGuardKeys[i].first == name)
            return UString();
    }
    context.bootGuardKeys.push_back(std::pair<UString, UByteArray>(name, pem));

    const UString leakedKey = leakedKeyLookup(pem);
    if (leakedKey.isEmpty())
        return UString();
    const UString label = UString(part.label) + UString(" public key is leaked");
    ItemInfo line;
    line.phrases(label.toLocal8Bit(), leakedKey);
    addBootGuardInfo(context, index, line.lines());
    context.msgWarning(BootGuardMessages::KeyLeaked,
                       UString("Opened image uses a leaked Boot Guard ")
                           + name
                           + UString(" key (")
                           + leakedKey
                           + UString("), rendering its Boot Guard useless"),
                       index);
    return line.toString();
}

static bool isEccKey(const IntelKeySignature & keySignature)
{
    return keySignature.keyHeader.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC;
}

// One of the two numbers an ECC key consists of, as its signature does
static std::string eccNumber(const std::vector<UINT8> & numbers, const size_t index)
{
    const std::string bytes(numbers.begin(), numbers.end());
    return bytes.substr(index * bytes.size() / 2, bytes.size() / 2);
}

UString bootGuardKeyHashLine(const BootGuardPart & part, const char* what, const UINT16 algorithm,
                             const UByteArray & data)
{
    return UString(part.label)
        + UString(" public key hash (")
        + UString(what)
        + hashTypeToUString(algorithm)
        + UString("): ")
        + hexBytes(byteString(hashOf(algorithm, data)))
        + UString("\n");
}

// The hashes in the key manifest and in the fuses cover the numbers as they are stored, with SM3 on servers
static UString eccKeyText(ParserContext & context, const BootGuardPart & part,
                          const IntelKeySignature & keySignature, const UModelIndex & item)
{
    const UString label(part.label);
    const std::string qx = eccNumber(keySignature.key, 0);
    const std::string qy = eccNumber(keySignature.key, 1);
    const bool isSm2 = keySignature.signatureHeader.Scheme == TCG_SIGNATURE_SCHEME_ID_SM2;
    UString text = label + UString(" public key Qx:") + hexBytes(qx, true) + UString("\n");
    text += label + UString(" public key Qy:") + hexBytes(qy, true) + UString("\n");
    text += addBootGuardPublicKey(context, part, eccPublicKeyPem(qx, qy, isSm2), item);
    const std::string key = qx + qy;
    const UByteArray data(key.data(), (int)key.size());
    text += bootGuardKeyHashLine(part, "Qx+Qy, ", TCG_HASH_ALGORITHM_ID_SHA256, data);
    text += bootGuardKeyHashLine(part, "Qx+Qy, ", TCG_HASH_ALGORITHM_ID_SHA384, data);
    text += bootGuardKeyHashLine(part, "Qx+Qy, ", TCG_HASH_ALGORITHM_ID_SM3, data);
    return text;
}

UString bootGuardKeyText(ParserContext & context, const BootGuardPart & part,
                         const IntelKeySignature & keySignature, const UModelIndex & item)
{
    const UString label(part.label);
    ItemInfo header;
    header.hex("Version", keySignature.keyHeader.Version, 2);
    header.hex("Key ID", keySignature.keyHeader.KeyAlgorithm, 4);
    header.hex("Signature scheme", keySignature.signatureHeader.Scheme, 4);
    UString text = label + UString(" key signature:\n") + header.toString();
    if (isEccKey(keySignature))
        return text + eccKeyText(context, part, keySignature, item);

    const std::string modulus(keySignature.key.begin(), keySignature.key.end());
    text += label + usprintf(" public key exponent: %Xh\n", keySignature.exponent);
    text += label + UString(" public key:") + hexBytes(modulus, true) + UString("\n");
    text += addBootGuardPublicKey(context, part, rsaPublicKeyPem(modulus, keySignature.exponent), item);
    return text;
}

static UString signatureNumbersText(const UString & label, const IntelKeySignature & keySignature)
{
    if (!isEccKey(keySignature)) {
        const std::string signature(keySignature.signature.begin(), keySignature.signature.end());
        return label + UString(":") + hexBytes(signature, true) + UString("\n");
    }
    UString text = label + UString(" R:") + hexBytes(eccNumber(keySignature.signature, 0), true) + UString("\n");
    text += label + UString(" S:") + hexBytes(eccNumber(keySignature.signature, 1), true) + UString("\n");
    return text;
}

// Tells in words what came out as well. ECDSA and SM2 signatures aren't verified: no image signed with one has
// turned up to test the check against, and a wrong guess at their layout would call valid images unbootable.
// The modulus is little-endian, the signature big-endian. Some manifests are signed with exponent 17, the one
// older modules use, while their key states 10001h
static UINT8 verifySignature(const IntelKeySignature & keySignature, const UByteArray & signedData,
                             UString & words)
{
    words = UString("not verified, it isn't supported");
    if (isEccKey(keySignature))
        return IntegrityResults::NotVerified;
    const std::vector<UINT8> key(keySignature.key.rbegin(), keySignature.key.rend());
    const UINT32 exponents[] = { keySignature.exponent, INTEL_ACM_OLD_RSA_EXPONENT };
    for (size_t i = 0; i < 2; i++) {
        const rsa_signature_check check =
            rsa_check_signature(key.data(), (UINT32)key.size(), exponents[i], keySignature.signature.data(),
                                (UINT32)keySignature.signature.size(), keySignature.signatureHeader.Scheme,
                                keySignature.signatureHeader.HashAlgorithm,
                                reinterpret_cast<const UINT8*>(signedData.constData()), (UINT32)signedData.size());
        if (check == RSA_SIGNATURE_NOT_SUPPORTED)
            return IntegrityResults::NotVerified;
        if (check == RSA_SIGNATURE_INVALID)
            continue;
        words = UString("valid");
        if (exponents[i] != keySignature.exponent)
            words += usprintf(" with exponent %Xh, the key states %Xh", exponents[i], keySignature.exponent);
        return IntegrityResults::Valid;
    }
    words = UString("invalid");
    return IntegrityResults::Invalid;
}

UString bootGuardSignatureText(ParserContext & context, const BootGuardPart & part,
                               const IntelKeySignature & keySignature, const UByteArray & signedData,
                               const BootGuardManifest & manifest)
{
    const UString label = UString(part.label) + UString(" signature");
    const UString text = signatureNumbersText(label, keySignature);
    if (!manifest.checked)
        return text;

    const INTEL_BOOT_GUARD_SIGNATURE_HEADER & header = keySignature.signatureHeader;
    UString words;
    const UINT8 result = verifySignature(keySignature, signedData, words);
    ItemInfo line;
    line.phrases(label.toLocal8Bit(), words);
    if (result == IntegrityResults::NotVerified) {
        const char* const kind = isEccKey(keySignature) ? "ECC " : "";
        line.text("Unsupported type",
                  usprintf("scheme %04Xh, ", header.Scheme)
                      + hashTypeToUString(header.HashAlgorithm)
                      + usprintf(", %u-bit %skey", header.KeySize, kind));
    }
    else if (result == IntegrityResults::Invalid) {
        context.msgError(BootGuardMessages::ManifestSignatureInvalid,
                         UString("Boot Guard ")
                             + UString(part.name)
                             + UString(" signature is invalid, opened image may refuse to boot"),
                         manifest.item);
    }
    addBootGuardInfo(context, manifest.item, line.lines());
    context.integrityGroups += 1;
    const UINT32 base = context.model->base(manifest.item);
    const UINT32 signedEnd = base + manifest.offset + (UINT32)signedData.size();
    context.addIntegrity(manifest.item, part.mechanism, header.HashAlgorithm, result, context.integrityGroups,
                         base + manifest.offset, (UINT32)signedData.size());
    context.addSignatureBlock(manifest.item, signedEnd, base + (UINT32)keySignature.end);
    return text + line.toString();
}

static bool isSignatureInvalid(const TreeModel* model, const BootGuardPart & part, const UModelIndex & item)
{
    const std::vector<ItemRecord> records = model->records(item, RecordKinds::Integrity);
    for (size_t i = 0; i < records.size(); i++) {
        INTEGRITY_RECORD record = { };
        if (ByteReader(records[i].data).read(0, record)
            && record.mechanism == part.mechanism
            && record.result == IntegrityResults::Invalid)
            return true;
    }
    return false;
}

bool isBootGuardSignatureVerified(const TreeModel* model, const BootGuardPart & part, const UModelIndex & item)
{
    const std::vector<ItemRecord> records = model->records(item, RecordKinds::Integrity);
    for (size_t i = 0; i < records.size(); i++) {
        INTEGRITY_RECORD record;
        if (ByteReader(records[i].data).read(0, record) && record.mechanism == part.mechanism)
            return true;
    }
    return false;
}

// The fuses vouch for the key of the key manifest, and the key manifest for the one of the boot policy. Without
// this link anyone could sign a boot policy, so the Security tab and the items of both manifests tell whether it
// holds
UString verifyBootPolicyKeyHash(ParserContext & context, const BootGuardChain & chain,
                                const UModelIndex & keyManifest, const UModelIndex & bootPolicy)
{
    const UByteArray hash = hashOf(chain.policyKeyHashAlgorithm, chain.policyKey);
    const char* const label = "Boot policy key hash";
    ItemInfo line;
    if (chain.policyKeyHash.isEmpty()) {
        line.notVerified(label, "the manifest has no hash");
    }
    else if (chain.policyKey.isEmpty()) {
        line.notVerified(label, "the policy has no key");
    }
    else if (hash.isEmpty()) {
        line.text(label,
                  UString("not verified, ")
                      + hashTypeToUString(chain.policyKeyHashAlgorithm)
                      + UString(" isn't supported"));
    }
    else {
        const bool isValid = hash == chain.policyKeyHash;
        line.result(label, isValid);
        if (!isValid)
            context.msgError(
                BootGuardMessages::BootPolicyKeyHashDiffers,
                UString("Boot Policy key hash stored in Key Manifest differs from the hash of the public key "
                        "stored in Boot Policy"),
                bootPolicy);
        // Whoever changed the key manifest could have put the hash of any key there
        const UINT8 result = isValid ? IntegrityResults::Valid : IntegrityResults::Invalid;
        if (!isValid || isSignatureInvalid(context.model, bootGuardKeyManifest, keyManifest))
            context.untrustedSignatures.push_back(std::make_pair(bootPolicy, result));
    }
    addBootGuardInfo(context, keyManifest, line.lines());
    addBootGuardInfo(context, bootPolicy, line.lines());
    return line.toString();
}
