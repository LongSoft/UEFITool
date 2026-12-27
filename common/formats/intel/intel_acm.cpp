/* intel_acm.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Intel's authenticated code modules, called through the table of formats and by the parser of the
 FIT.
 */

#include "intel_acm.h"

#include <algorithm>
#include <cstring>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "intel_boot_guard.h"

const UByteArray INTEL_ACM_INFO_UUID("\xAA\x3A\xC0\x7F\xA7\x46\xDB\x18\x2E\xAC\x69\x8F\x8D\x41\x7F\x5A", 16);

static bool isVersionKnown(const UINT32 version)
{
    switch (version) {
        case INTEL_ACM_HEADER_VERSION_0_0:
        case INTEL_ACM_HEADER_VERSION_3_0:
        case INTEL_ACM_HEADER_VERSION_4_0:
        case INTEL_ACM_HEADER_VERSION_5_4: return true;
    }
    return false;
}

static bool isVersionWithXmss(const UINT32 version)
{
    return version == INTEL_ACM_HEADER_VERSION_4_0 || version == INTEL_ACM_HEADER_VERSION_5_4;
}

// Returns whether the subtype is known
static bool acmSubtype(const UINT16 moduleSubtype, UINT8 & subtype)
{
    switch (moduleSubtype) {
        case INTEL_ACM_SUBTYPE_TXT:        subtype = Subtypes::TxtAcm; return true;
        case INTEL_ACM_SUBTYPE_STARTUP:    subtype = Subtypes::StartupAcm; return true;
        case INTEL_ACM_SUBTYPE_BOOT_GUARD: subtype = Subtypes::BootGuardAcm; return true;
    }
    return false;
}

static bool readBytes(const ByteReader & reader, const UINT64 offset, const UINT64 size, std::string & bytes)
{
    std::vector<char> values;
    if (!reader.readArray(offset, size, values))
        return false;
    bytes.assign(values.begin(), values.end());
    return true;
}

// Nothing but its type and the vendor marks a header, so its sizes have to fit into each other
bool readIntelAcm(const ByteReader & reader, const UINT64 offset, IntelAcm & acm)
{
    const INTEL_ACM_HEADER & header = acm.header;
    if (!reader.read(offset, acm.header)
        || header.ModuleType != INTEL_ACM_MODULE_TYPE
        || header.ModuleVendor != INTEL_ACM_VENDOR)
        return false;
    const UINT64 headerSize = (UINT64)header.HeaderSize * sizeof(UINT32);
    const UINT64 codeOffset = headerSize + (UINT64)header.ScratchSpaceSize * sizeof(UINT32);
    const UINT64 size = (UINT64)header.ModuleSize * sizeof(UINT32);
    const UINT64 keySize = (UINT64)header.KeySize * sizeof(UINT32);
    if (size > UINT32_MAX || !reader.fits(offset, size) || codeOffset > size)
        return false;
    acm.headerSize = (UINT32)headerSize;
    acm.codeOffset = (UINT32)codeOffset;
    acm.size = (UINT32)size;

    UINT64 signatureOffset = sizeof(header) + keySize;
    const bool hasExponent = header.HeaderVersion == INTEL_ACM_HEADER_VERSION_0_0;
    if (hasExponent)
        signatureOffset += sizeof(acm.exponent);
    const UINT64 xmssOffset = signatureOffset + keySize;
    if (keySize == 0 || keySize > INTEL_ACM_MAX_KEY_SIZE || xmssOffset > headerSize)
        return false;
    acm.exponent = INTEL_ACM_HARDCODED_RSA_EXPONENT;
    if (hasExponent)
        (void)reader.read(offset + sizeof(header) + keySize, acm.exponent);
    (void)readBytes(reader, offset + sizeof(header), keySize, acm.key);
    (void)readBytes(reader, offset + signatureOffset, keySize, acm.signature);
    acm.hasXmss = isVersionWithXmss(header.HeaderVersion)
        && xmssOffset + sizeof(acm.xmss) <= headerSize
        && reader.read(offset + xmssOffset, acm.xmss);
    acm.hasInfo = codeOffset + sizeof(acm.info) <= size
        && reader.read(offset + codeOffset, acm.info)
        && memcmp(acm.info.Uuid, INTEL_ACM_INFO_UUID.constData(), sizeof(acm.info.Uuid)) == 0;
    return true;
}

UINT32 intelAcmSize(RawAreaSearch & search, const UINT32 offset)
{
    IntelAcm acm;
    UINT8 subtype = 0;
    if (!readIntelAcm(search.reader, offset, acm)
        || !acmSubtype(acm.header.ModuleSubtype, subtype)
        || !isVersionKnown(acm.header.HeaderVersion))
        return 0;
    return acm.size;
}

static UString dateText(const INTEL_ACM_HEADER & header)
{
    return usprintf("%02X.%02X.%04X", header.DateDay, header.DateMonth, header.DateYear);
}

struct AcmSignature {
    rsa_signature_check check;
    UINT16 algorithm;        // Of the hash that is signed
    const char* notVerified; // The reason, or NULL
};

// Version 0.0 signs the hash alone, with its bytes in reverse order. Nothing tells its algorithm, which is SHA-1
// in the first modules and SHA-256 in all others
static AcmSignature verifyBareHash(const IntelAcm & acm, const std::string & key, const std::string & signature,
                                   const UByteArray & signedData)
{
    AcmSignature result = { RSA_SIGNATURE_INVALID, TCG_HASH_ALGORITHM_ID_SHA256, NULL };
    const UINT16 algorithms[] = { TCG_HASH_ALGORITHM_ID_SHA256, TCG_HASH_ALGORITHM_ID_SHA1 };
    for (size_t i = 0; i < 2; i++) {
        const std::string hash = byteString(hashOf(algorithms[i], signedData));
        const std::string reversed(hash.rbegin(), hash.rend());
        const rsa_signature_check check =
            rsa_check_bare_hash(reinterpret_cast<const UINT8*>(key.data()), (UINT32)key.size(), acm.exponent,
                                reinterpret_cast<const UINT8*>(signature.data()), (UINT32)signature.size(),
                                reinterpret_cast<const UINT8*>(reversed.data()), (UINT32)reversed.size());
        if (check == RSA_SIGNATURE_INVALID)
            continue;
        result.check = check;
        result.algorithm = algorithms[i];
        return result;
    }
    return result;
}

// The header up to the key and all behind the scratch space are signed as one. The module starts with the first
// byte of the data
static UByteArray signedPart(const IntelAcm & acm, const UByteArray & module)
{
    return module.left((int)sizeof(acm.header))
        + module.mid((int)acm.codeOffset, (int)(acm.size - acm.codeOffset));
}

// The version of the header alone tells the scheme and the hash
static AcmSignature verifyRsaNumbers(const IntelAcm & acm, const UByteArray & module)
{
    const UByteArray signedData = signedPart(acm, module);
    const std::string key(acm.key.rbegin(), acm.key.rend());
    const std::string signature(acm.signature.rbegin(), acm.signature.rend());

    AcmSignature result = { RSA_SIGNATURE_NOT_SUPPORTED, TCG_HASH_ALGORITHM_ID_SHA256, NULL };
    UINT16 scheme = TCG_SIGNATURE_SCHEME_ID_RSAPSS;
    switch (acm.header.HeaderVersion) {
        case INTEL_ACM_HEADER_VERSION_0_0: return verifyBareHash(acm, key, signature, signedData);
        case INTEL_ACM_HEADER_VERSION_3_0: scheme = TCG_SIGNATURE_SCHEME_ID_RSASSA; break;
        case INTEL_ACM_HEADER_VERSION_4_0: break;
        case INTEL_ACM_HEADER_VERSION_5_4: result.algorithm = TCG_HASH_ALGORITHM_ID_SHA384; break;
    }
    result.check = rsa_check_signature(
        reinterpret_cast<const UINT8*>(key.data()), (UINT32)key.size(), acm.exponent,
        reinterpret_cast<const UINT8*>(signature.data()), (UINT32)signature.size(), scheme, result.algorithm,
        reinterpret_cast<const UINT8*>(signedData.constData()), (UINT32)signedData.size());
    return result;
}

// An image can be full of small modules, and each takes some milliseconds
static AcmSignature verifyRsaSignature(ParserContext & context, const IntelAcm & acm, const UByteArray & module)
{
    AcmSignature result = { RSA_SIGNATURE_NOT_SUPPORTED, TCG_HASH_ALGORITHM_ID_SHA256, NULL };
    if (!isVersionKnown(acm.header.HeaderVersion)) {
        result.notVerified = "the header version is unknown";
        return result;
    }
    if (context.verifiedAcms == MAX_VERIFIED_ACMS) {
        result.notVerified = "the image has too many ACMs";
        return result;
    }
    context.verifiedAcms += 1;
    result = verifyRsaNumbers(acm, module);
    if (result.check == RSA_SIGNATURE_NOT_SUPPORTED)
        result.notVerified = "it isn't supported";
    return result;
}

static std::string reversedBytes(const UINT8* bytes, const size_t size)
{
    const std::string littleEndian(reinterpret_cast<const char*>(bytes), size);
    return std::string(littleEndian.rbegin(), littleEndian.rend());
}

xmss_signature_check verifyIntelXmss(const INTEL_ACM_XMSS & xmss, const UByteArray & message)
{
    const std::string root = reversedBytes(xmss.Root, sizeof(xmss.Root));
    const std::string seed = reversedBytes(xmss.Seed, sizeof(xmss.Seed));
    const std::string randomizer = reversedBytes(xmss.Randomizer, sizeof(xmss.Randomizer));
    const std::string chains = reversedBytes(xmss.WotsSignature[0], sizeof(xmss.WotsSignature));
    const std::string path = reversedBytes(xmss.AuthenticationPath[0], sizeof(xmss.AuthenticationPath));
    return xmss_check_signature(
        reinterpret_cast<const UINT8*>(root.data()), reinterpret_cast<const UINT8*>(seed.data()),
        xmss.SignatureIndex, reinterpret_cast<const UINT8*>(randomizer.data()),
        reinterpret_cast<const UINT8*>(chains.data()), reinterpret_cast<const UINT8*>(path.data()),
        INTEL_ACM_XMSS_LEVELS, reinterpret_cast<const UINT8*>(message.constData()), (UINT32)message.size());
}

// The XMSS signature covers what the RSA signature covers: version 4.0 signs the data itself, 5.4 their SHA-384.
// It is verified when the RSA signature is, which the number of modules of an image limits
static AcmSignature verifyXmssSignature(const IntelAcm & acm, const UByteArray & module, const AcmSignature & rsa)
{
    AcmSignature result = { RSA_SIGNATURE_NOT_SUPPORTED, TCG_HASH_ALGORITHM_ID_SHA256, NULL };
    if (!acm.hasXmss) {
        result.notVerified = "the header has no room for it";
        return result;
    }
    if (rsa.notVerified) {
        result.notVerified = rsa.notVerified;
        return result;
    }
    UByteArray message = signedPart(acm, module);
    if (acm.header.HeaderVersion == INTEL_ACM_HEADER_VERSION_5_4) {
        result.algorithm = TCG_HASH_ALGORITHM_ID_SHA384;
        message = hashOf(result.algorithm, message);
    }
    const xmss_signature_check check = verifyIntelXmss(acm.xmss, message);
    result.check = check == XMSS_SIGNATURE_VALID ? RSA_SIGNATURE_VALID : RSA_SIGNATURE_INVALID;
    return result;
}

static void addSignatureLine(ItemInfo & info, const AcmSignature & signature, const char* label)
{
    if (signature.notVerified)
        info.notVerified(label, signature.notVerified);
    else
        info.result(label, signature.check == RSA_SIGNATURE_VALID);
}

static void reportInvalidSignatures(ParserContext & context, const AcmSignature & signature,
                                    const AcmSignature & xmss, const UModelIndex & item)
{
    if (signature.check == RSA_SIGNATURE_INVALID)
        context.msgError(AcmMessages::SignatureInvalid, UString("RSA signature of the Intel ACM is invalid"),
                         item);
    if (xmss.check == RSA_SIGNATURE_INVALID)
        context.msgError(AcmMessages::XmssSignatureInvalid, UString("XMSS signature of the Intel ACM is invalid"),
                         item);
}

// Both parts in one group, as one signature covers them. Records are about bytes of the image, which a module in
// decompressed data has none of
static void addSignatureRecords(ParserContext & context, const IntelAcm & acm, const AcmSignature & signature,
                                const UINT8 mechanism, const UModelIndex & item)
{
    if (!context.model->inImage(item))
        return;
    UINT8 result = IntegrityResults::NotVerified;
    if (signature.check == RSA_SIGNATURE_VALID)
        result = IntegrityResults::Valid;
    else if (signature.check == RSA_SIGNATURE_INVALID)
        result = IntegrityResults::Invalid;
    const UINT32 base = context.model->base(item);
    context.integrityGroups += 1;
    context.addIntegrity(item, mechanism, signature.algorithm, result, context.integrityGroups, base,
                         (UINT32)sizeof(acm.header));
    if (acm.codeOffset < acm.size)
        context.addIntegrity(item, mechanism, signature.algorithm, result, context.integrityGroups,
                             base + acm.codeOffset, acm.size - acm.codeOffset);
    // The processor checks the signature in the scratch space, so nothing it holds before is used
    context.addSignatureBlock(item, base + (UINT32)sizeof(acm.header), base + std::min(acm.codeOffset, acm.size));
}

USTATUS parseIntelAcm(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent)
{
    IntelAcm acm;
    UINT8 subtype = 0;
    if (!readIntelAcm(ByteReader(data), 0, acm) || !acmSubtype(acm.header.ModuleSubtype, subtype))
        return U_INVALID_ACM;
    const INTEL_ACM_HEADER & header = acm.header;
    ItemInfo info;
    info.hex("Header version", header.HeaderVersion, 8);
    info.hex("Chipset ID", header.ChipsetId, 4);
    info.hex("Flags", header.Flags, 4);
    info.text("Date", dateText(header));
    info.hex("ACM SVN", header.AcmSvn, 4);
    info.hex("SE SVN", header.SeSvn, 4);
    info.hex("Entry point", header.EntryPoint, 8);
    const AcmSignature signature = verifyRsaSignature(context, acm, data);
    addSignatureLine(info, signature, "RSA signature");
    const bool withXmss = isVersionWithXmss(header.HeaderVersion);
    AcmSignature xmss = { RSA_SIGNATURE_NOT_SUPPORTED, TCG_HASH_ALGORITHM_ID_SHA256, NULL };
    if (withXmss) {
        xmss = verifyXmssSignature(acm, data, signature);
        addSignatureLine(info, xmss, "XMSS signature");
    }
    TreeModel* model = context.model;
    const UModelIndex item =
        model->addItem(localOffset, Types::IntelAcm, subtype,
                       itemSubtypeToUString(Types::IntelAcm, subtype) + UString(" ACM"), UString(), info.lines(),
                       data.left((int)acm.headerSize), data.mid((int)acm.headerSize), UByteArray(), parent);
    reportInvalidSignatures(context, signature, xmss, item);
    addSignatureRecords(context, acm, signature, IntegrityMechanisms::AcmSignature, item);
    if (withXmss && acm.hasXmss)
        addSignatureRecords(context, acm, xmss, IntegrityMechanisms::AcmXmss, item);
    return U_SUCCESS;
}

// Reads the entries behind the header of a list of the information table. Returns false if they run past the end
// of the module
template <typename Entry>
static bool readEntries(const ByteReader & reader, const IntelAcm & acm, const UINT64 listOffset,
                        const UINT32 listHeaderSize, const UINT32 count, std::vector<Entry> & entries)
{
    const UINT64 start = listOffset + listHeaderSize;
    return count <= (acm.size - start) / sizeof(Entry) && reader.readArray(start, count, entries);
}

// Whether the table names the list. Its header has to lie in the code of the module then
static bool hasList(const IntelAcm & acm, const UINT32 listOffset, const size_t listHeaderSize)
{
    return listOffset >= acm.codeOffset && (UINT64)listOffset + listHeaderSize <= acm.size;
}

static bool addChipsets(const ByteReader & reader, const IntelAcm & acm, UString & text)
{
    const UINT32 offset = acm.info.ChipsetListOffset;
    UINT32 count = 0;
    if (!hasList(acm, offset, sizeof(count)) || !reader.read(offset, count))
        return true;
    std::vector<INTEL_ACM_CHIPSET> chipsets;
    if (!readEntries(reader, acm, offset, sizeof(count), count, chipsets))
        return false;
    text += usprintf("Chipset IDs: %u\n", count);
    for (size_t i = 0; i < chipsets.size(); i++)
        text += usprintf("Flags: %08Xh, Vendor ID: %04Xh, Device ID: %04Xh, Revision ID: %04Xh\n",
                         chipsets[i].Flags, chipsets[i].VendorId, chipsets[i].DeviceId, chipsets[i].RevisionId);
    return true;
}

static bool addProcessors(const ByteReader & reader, const IntelAcm & acm, UString & text)
{
    const UINT32 offset = acm.info.ProcessorListOffset;
    UINT32 count = 0;
    if (acm.info.Version < INTEL_ACM_INFO_VERSION_PROCESSORS
        || !hasList(acm, offset, sizeof(count))
        || !reader.read(offset, count))
        return true;
    std::vector<INTEL_ACM_PROCESSOR> processors;
    if (!readEntries(reader, acm, offset, sizeof(count), count, processors))
        return false;
    text += usprintf("Processor IDs: %u\n", count);
    for (size_t i = 0; i < processors.size(); i++)
        text += usprintf(
            "FMS: %08Xh, FMS mask: %08Xh, Platform ID: %016" PRIX64 "h, Platform mask: %016" PRIX64 "h\n",
            processors[i].Fms, processors[i].FmsMask, processors[i].PlatformId, processors[i].PlatformMask);
    return true;
}

static bool addTpmAlgorithms(const ByteReader & reader, const IntelAcm & acm, UString & text)
{
    const UINT32 offset = acm.info.TpmListOffset;
    INTEL_ACM_TPM_LIST list;
    if (acm.info.Version < INTEL_ACM_INFO_VERSION_TPM
        || !hasList(acm, offset, sizeof(list))
        || !reader.read(offset, list))
        return true;
    std::vector<UINT16> algorithms;
    if (!readEntries(reader, acm, offset, sizeof(list), list.Count, algorithms))
        return false;
    text += usprintf("TPM capabilities: %08Xh\n", list.Capabilities);
    text += UString("TPM algorithms:");
    for (size_t i = 0; i < algorithms.size(); i++)
        text += UString(" ") + tcgAlgorithmToUString(algorithms[i]);
    text += UString("\n");
    return true;
}

// The information table holds the version of the module, which advisories name, and what it runs on. The offsets
// and counts of its lists come from the image, so a list that doesn't fit is left out, with a message
static UString infoTableText(ParserContext & context, const ByteReader & reader, const IntelAcm & acm,
                             const UModelIndex & item)
{
    const INTEL_ACM_INFO_TABLE & table = acm.info;
    ItemInfo info;
    info.hex("Chipset ACM type", table.ChipsetAcmType, 2);
    info.hex("Version", table.Version, 2);
    info.hex("Length", table.Length, 4);
    info.hex("OS SINIT data version", table.OsSinitDataVersion, 8);
    info.hex("Minimal MLE header version", table.MinMleHeaderVersion, 8);
    info.hex("Capabilities", table.Capabilities, 8);
    info.hex("ACM version", table.AcmVersion, 2);
    info.text("ACM revision",
              usprintf("%u.%u.%u", table.AcmRevision[0], table.AcmRevision[1], table.AcmRevision[2]));
    UString text = UString("ACM information table:\n") + info.toString();
    const bool chipsetsFit = addChipsets(reader, acm, text);
    const bool processorsFit = addProcessors(reader, acm, text);
    const bool algorithmsFit = addTpmAlgorithms(reader, acm, text);
    if (!chipsetsFit || !processorsFit || !algorithmsFit)
        context.msgError(AcmMessages::InformationTableUnreadable,
                         UString("Unable to parse the lists of the ACM information table"), item);
    return text;
}

static UString headerText(const INTEL_ACM_HEADER & header)
{
    ItemInfo info;
    info.hex("Module type", header.ModuleType, 4);
    info.hex("Module subtype", header.ModuleSubtype, 4);
    info.hex("Header size", header.HeaderSize * (UINT32)sizeof(UINT32), 8);
    info.hex("Header version", header.HeaderVersion, 8);
    info.hex("Chipset ID", header.ChipsetId, 4);
    info.hex("Flags", header.Flags, 4);
    info.hex("Module vendor", header.ModuleVendor, 4);
    info.text("Date", dateText(header));
    info.hex("Module size", header.ModuleSize * (UINT32)sizeof(UINT32), 8);
    info.hex("ACM SVN", header.AcmSvn, 4);
    info.hex("SE SVN", header.SeSvn, 4);
    info.hex("Code control flags", header.CodeControlFlags, 8);
    info.hex("Error entry point", header.ErrorEntryPoint, 8);
    info.hex("GDT max", header.GdtMax, 8);
    info.hex("GDT base", header.GdtBase, 8);
    info.hex("Segment selector", header.SegmentSel, 8);
    info.hex("Entry point", header.EntryPoint, 8);
    info.hex("Key size", header.KeySize * (UINT32)sizeof(UINT32), 8);
    info.hex("Scratch space size", header.ScratchSpaceSize * (UINT32)sizeof(UINT32), 8);
    return info.toString();
}

static UString keyText(ParserContext & context, const IntelAcm & acm, const AcmSignature & signature,
                       const AcmSignature & xmss, const UModelIndex & item)
{
    ItemInfo info;
    info.hex("ACM RSA public key exponent", acm.exponent);
    UString text = info.toString();
    text += UString("ACM RSA public key:") + hexBytes(acm.key, true) + UString("\n");
    text += addBootGuardPublicKey(context, bootGuardModule, rsaPublicKeyPem(acm.key, acm.exponent), item);
    text += UString("ACM RSA signature:") + hexBytes(acm.signature, true) + UString("\n");
    ItemInfo result;
    addSignatureLine(result, signature, "ACM RSA signature");
    text += result.toString();
    if (!acm.hasXmss)
        return text;
    // The bytes of the XMSS signature would take some 84 lines, so only its index is shown
    const std::string root(reinterpret_cast<const char*>(acm.xmss.Root), sizeof(acm.xmss.Root));
    const std::string seed(reinterpret_cast<const char*>(acm.xmss.Seed), sizeof(acm.xmss.Seed));
    text += UString("ACM XMSS public key root:") + hexBytes(root, true) + UString("\n");
    text += UString("ACM XMSS public key seed:") + hexBytes(seed, true) + UString("\n");
    text += usprintf("ACM XMSS signature index: %u\n", acm.xmss.SignatureIndex);
    ItemInfo xmssResult;
    addSignatureLine(xmssResult, xmss, "ACM XMSS signature");
    return text + xmssResult.toString();
}

USTATUS showIntelAcm(ParserContext & context, const UByteArray & data, const UINT32 offset,
                     const UModelIndex & item, ItemInfo & info, UINT32 & size)
{
    // What isn't part of the module is of no interest, and its lists have their offsets from the start of it
    IntelAcm acm;
    if (!readIntelAcm(ByteReader(data), offset, acm))
        return U_INVALID_ACM;
    const UByteArray module = data.mid((int)offset, (int)acm.size);
    const INTEL_ACM_HEADER & header = acm.header;
    size = acm.size;
    info.hex("Local offset", offset, 8);
    info.hex("Entry point", header.EntryPoint, 8);
    info.hex("ACM SVN", header.AcmSvn, 4);
    info.text("Date", dateText(header));
    // A module that is an item was verified when the item was made, with its message
    const AcmSignature signature = verifyRsaSignature(context, acm, module);
    addSignatureLine(info, signature, "RSA signature");
    AcmSignature xmss = { RSA_SIGNATURE_NOT_SUPPORTED, TCG_HASH_ALGORITHM_ID_SHA256, NULL };
    if (isVersionWithXmss(header.HeaderVersion))
        xmss = verifyXmssSignature(acm, module, signature);
    if (context.model->type(item) != Types::IntelAcm)
        reportInvalidSignatures(context, signature, xmss, item);

    if (!isVersionKnown(header.HeaderVersion))
        context.msgWarning(AcmMessages::HeaderVersionUnknown,
                           usprintf("Intel ACM with unknown header version %08Xh found", header.HeaderVersion),
                           item);
    UINT8 subtype = 0;
    UString text;
    if (acmSubtype(header.ModuleSubtype, subtype)) {
        text = itemSubtypeToUString(Types::IntelAcm, subtype) + UString(" ACM");
    }
    else {
        text = usprintf("Unknown ACM (%04Xh)", header.ModuleSubtype);
        context.msgWarning(AcmMessages::SubtypeUnknown,
                           usprintf("Intel ACM with unknown subtype %04Xh found", header.ModuleSubtype), item);
    }
    text += usprintf(" found at base %Xh\n", context.model->base(item) + offset);
    text += headerText(header);
    if (acm.hasInfo)
        text += infoTableText(context, ByteReader(module), acm, item);
    text += keyText(context, acm, signature, xmss, item);
    if (isVersionWithXmss(header.HeaderVersion) && !acm.hasXmss)
        context.msgError(AcmMessages::TooSmallForXmss,
                         usprintf("Intel ACM header of version %08Xh is too small for its XMSS key and signature",
                                  header.HeaderVersion),
                         item);
    context.securityInfo += text + UString("\n");
    return U_SUCCESS;
}
