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

#include <cstring>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../keydatabase.h"
#include "../../parsercontext.h"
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
    if (keySize == 0 || xmssOffset > headerSize)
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
    TreeModel* model = context.model;
    model->addItem(localOffset, Types::IntelAcm, subtype,
                   itemSubtypeToUString(Types::IntelAcm, subtype) + UString(" ACM"), UString(), info.lines(),
                   data.left((int)acm.headerSize), data.mid((int)acm.headerSize), UByteArray(),
                   fixedStateInRawArea(model, parent), parent);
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

static UString keyText(ParserContext & context, const IntelAcm & acm, const UModelIndex & item)
{
    ItemInfo info;
    info.hex("ACM RSA public key exponent", acm.exponent);
    UString text = info.toString();
    text += UString("ACM RSA public key:") + hexBytes(acm.key, true) + UString("\n");
    text += addBootGuardPublicKey(context, bootGuardModule, rsaPublicKeyPem(acm.key, acm.exponent), item);
    text += UString("ACM RSA signature:") + hexBytes(acm.signature, true) + UString("\n");
    if (!acm.hasXmss)
        return text;
    // The bytes of the XMSS signature would take some 84 lines, so only its index is shown
    const std::string root(reinterpret_cast<const char*>(acm.xmss.Root), sizeof(acm.xmss.Root));
    const std::string seed(reinterpret_cast<const char*>(acm.xmss.Seed), sizeof(acm.xmss.Seed));
    text += UString("ACM XMSS public key root:") + hexBytes(root, true) + UString("\n");
    text += UString("ACM XMSS public key seed:") + hexBytes(seed, true) + UString("\n");
    text += usprintf("ACM XMSS signature index: %u\n", acm.xmss.SignatureIndex);
    return text;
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
    text += keyText(context, acm, item);
    if (isVersionWithXmss(header.HeaderVersion) && !acm.hasXmss)
        context.msgError(AcmMessages::TooSmallForXmss,
                         usprintf("Intel ACM header of version %08Xh is too small for its XMSS key and signature",
                                  header.HeaderVersion),
                         item);
    context.securityInfo += text + UString("\n");
    return U_SUCCESS;
}
