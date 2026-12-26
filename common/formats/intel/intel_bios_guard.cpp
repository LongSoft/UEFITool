/* intel_bios_guard.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of BIOS Guard scripts, called through the table of formats.
 */

#include "intel_bios_guard.h"

#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The name of the platform, or an empty string if the field isn't one
static std::string platformName(const BIOS_GUARD_HEADER & header)
{
    std::string name;
    size_t i = 0;
    for (; i < sizeof(header.Platform) && header.Platform[i] != 0; i++) {
        if (header.Platform[i] < ' ' || header.Platform[i] > '~')
            return std::string();
        name += header.Platform[i];
    }
    for (; i < sizeof(header.Platform); i++) {
        if (header.Platform[i] != 0)
            return std::string();
    }
    return name;
}

struct CertificateType {
    UINT32 keyType;
    UINT32 signatureType;
    UINT32 keySize; // In bytes
    UINT16 hashAlgorithm;
};

static const CertificateType certificateTypes[] = {
    { 1, 1, 0x100, TCG_HASH_ALGORITHM_ID_SHA256 },
    { 2, 3, 0x180, TCG_HASH_ALGORITHM_ID_SHA256 },
    { 3, 5, 0x180, TCG_HASH_ALGORITHM_ID_SHA384 },
};

static const CertificateType* certificateTypeAt(const ByteReader & reader, const UINT64 offset)
{
    BIOS_GUARD_CERTIFICATE_HEADER header;
    if (!reader.read(offset, header))
        return NULL;
    for (size_t i = 0; i < sizeof(certificateTypes) / sizeof(certificateTypes[0]); i++) {
        const CertificateType & type = certificateTypes[i];
        if (header.KeyType == type.keyType && header.SignatureType == type.signatureType)
            return &type;
    }
    return NULL;
}

static UINT32 certificateSize(const CertificateType & type)
{
    return (UINT32)(sizeof(BIOS_GUARD_CERTIFICATE_HEADER) + type.keySize + sizeof(UINT32) + type.keySize);
}

static bool readHeader(const ByteReader & reader, const UINT32 offset, BIOS_GUARD_HEADER & header)
{
    if (!reader.read(offset, header) || platformName(header).empty() || header.DataSize != 0)
        return false;
    const UINT32 size = header.ScriptSize;
    if (size == 0 || size > BIOS_GUARD_MAX_SCRIPT_SIZE || size % BIOS_GUARD_INSTRUCTION_SIZE != 0)
        return false;
    const UINT64 last = (UINT64)offset + sizeof(header) + size - BIOS_GUARD_INSTRUCTION_SIZE;
    UINT8 code;
    return reader.read(last, code)
        && code == BIOS_GUARD_END_INSTRUCTION
        && isFilledWith(reader, last + sizeof(code), BIOS_GUARD_INSTRUCTION_SIZE - sizeof(code), 0);
}

UINT32 intelBiosGuardScriptSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    BIOS_GUARD_HEADER header;
    if (!readHeader(reader, offset, header))
        return 0;
    const UINT32 size = (UINT32)sizeof(header) + header.ScriptSize;
    if ((header.Attributes & BIOS_GUARD_ATTRIBUTE_SIGNED) == 0)
        return size;
    const CertificateType* const type = certificateTypeAt(reader, (UINT64)offset + size);
    if (type == NULL || !reader.fits((UINT64)offset + size, certificateSize(*type)))
        return size;
    return size + certificateSize(*type);
}

static ItemInfo scriptInfo(const BIOS_GUARD_HEADER & header)
{
    ItemInfo info;
    info.text("Version", usprintf("%u.%u", header.VersionMajor, header.VersionMinor));
    info.text("Platform", UString(platformName(header).c_str()));
    const std::vector<const char*> attributes = { "signed" };
    info.bits("Attributes", header.Attributes, attributes, 8);
    info.text("Script version", usprintf("%u.%u", header.ScriptVersionMajor, header.ScriptVersionMinor));
    info.size("Script size", header.ScriptSize);
    info.hex("BIOS SVN", header.BiosSvn, 8);
    info.hex("EC SVN", header.EcSvn, 8);
    info.hex("Vendor info", header.VendorInfo, 8);
    return info;
}

USTATUS parseIntelBiosGuardScript(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent)
{
    BIOS_GUARD_HEADER header;
    if (!readHeader(ByteReader(data), 0, header))
        return U_INVALID_PARAMETER;
    TreeModel* model = context.model;
    const UINT32 headerSize = sizeof(header);
    const UModelIndex index =
        model->addItem(localOffset, Types::BiosGuardScript, 0, UString("BIOS Guard script"),
                       UString(platformName(header).c_str()), scriptInfo(header).toString(),
                       data.left((int)headerSize), data.mid((int)headerSize, (int)(UINT32)header.ScriptSize),
                       data.mid((int)(headerSize + header.ScriptSize)), parent);
    if (header.Attributes & BIOS_GUARD_ATTRIBUTE_SIGNED)
        context.verifyLater(ItemLists::BiosGuardScripts, index);
    return U_SUCCESS;
}

// The signature is one of all in front of the certificate
static void verifyScript(ParserContext & context, const UModelIndex & script)
{
    const char* const label = "Signature";
    TreeModel* model = context.model;
    const UByteArray certificate = model->tail(script);
    const CertificateType* const type = certificateTypeAt(ByteReader(certificate), 0);
    ItemInfo info;
    if (type == NULL) {
        info.notVerified(label, "no known certificate follows the script");
        model->addInfoLine(script, info.toString());
        return;
    }

    const UINT32 modulusOffset = sizeof(BIOS_GUARD_CERTIFICATE_HEADER);
    const UINT32 signatureOffset = modulusOffset + type->keySize + sizeof(UINT32);
    const std::string stored = byteString(certificate.mid((int)modulusOffset, (int)type->keySize));
    const std::string modulus(stored.rbegin(), stored.rend());
    const std::string signature = byteString(certificate.mid((int)signatureOffset, (int)type->keySize));
    LE_UINT32 exponent = { };
    if (!ByteReader(certificate).read(modulusOffset + type->keySize, exponent))
        return;
    const UByteArray data = model->header(script) + model->body(script);
    const rsa_signature_check check = rsa_check_signature(
        reinterpret_cast<const UINT8*>(modulus.data()), type->keySize, exponent,
        reinterpret_cast<const UINT8*>(signature.data()), type->keySize, TCG_SIGNATURE_SCHEME_ID_RSASSA,
        type->hashAlgorithm, reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size());
    info.text("Signature scheme",
              usprintf("RSA-%u with ", type->keySize * 8) + hashTypeToUString(type->hashAlgorithm));
    UINT8 result = IntegrityResults::NotVerified;
    if (check == RSA_SIGNATURE_NOT_SUPPORTED) {
        info.notVerified(label, "its key isn't supported");
    }
    else {
        result = integrityResultOf(check == RSA_SIGNATURE_VALID);
        info.result(label, check == RSA_SIGNATURE_VALID);
    }
    const ItemProtection protection = { IntegrityMechanisms::BiosGuardSignature,
                                        type->hashAlgorithm,
                                        result,
                                        { 0, (UINT32)data.size() },
                                        { (UINT32)data.size(), (UINT32)certificate.size() } };
    context.addOwnProtection(script, protection);
    if (check == RSA_SIGNATURE_INVALID)
        context.msgError(BiosGuardMessages::SignatureInvalid, UString("BIOS Guard script signature is invalid"),
                         script);
    model->addInfoLine(script, info.toString());

    ItemInfo platform;
    platform.text("Platform", model->text(script));
    context.securityInfo += UString("BIOS Guard script found");
    if (model->inImage(script))
        context.securityInfo += usprintf(" at base %Xh", model->base(script));
    context.securityInfo += UString("\n") + platform.toString() + info.toString();
    context.securityInfo += UString("RSA public key:") + hexBytes(modulus, true) + UString("\n");
    context.securityInfo += UString("\n");
}

void verifyIntelBiosGuardScripts(ParserContext & context)
{
    const std::vector<UModelIndex> & scripts = context.itemsToVerify[ItemLists::BiosGuardScripts];
    for (size_t i = 0; i < scripts.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyScript(context, scripts[i]);
}
