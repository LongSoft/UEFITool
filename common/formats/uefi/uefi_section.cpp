/* uefi_section.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the sections of files.
 */

#include "uefi_section.h"

#include "../../messages.h"
#include "../../rawarea.h"
#include "../../bytereader.h"
#include <map>
#include <set>
#include <algorithm>
#include <iostream>
#include <iterator>
#include "../../compression/tiano.h"
#include "../amd/amd_psp_directory.h"
#include "../amd/amd_psp_file.h"
#include "../fujitsu/fujitsu_flash_map.h"
#include "uefi_acpi.h"
#include "uefi_depex.h"
#include "uefi_pe.h"
#include "../ami/ami_capsule_header.h"
#include "../ami/ami_hash_file.h"
#include "../ami/ami_rom_layout.h"
#include "../ami/ami_sign_on.h"
#include "../dell/dell_component_list.h"
#include "../hp/hp_boot_block.h"
#include "../hp/hp_boot_copy.h"
#include "../insyde/insyde_sbb_digest.h"
#include "../intel/intel_ppam.h"
#include "../misc/picture_list.h"
#include "../misc/pictures.h"
#include "../misc/smbios_table.h"
#include "../phoenix/phoenix_cmos_map.h"
#include "../phoenix/phoenix_evsa.h"
#include "../phoenix/phoenix_volume.h"
#include "uefi_default_settings.h"
#include "uefi_package_offsets.h"
#include "uefi_secure_boot_keys.h"
#include "../../iteminfo.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../databases.h"
#include "../../nvramparser.h"
#include "../../crypto/rsa.h"
#include "uefi_volume.h"
#include "uefi_file.h"
#include "../ami/ami_nvar.h"
#include "../../parsercontext.h"
#include "../lenovo/lenovo_obb_digest.h"

// AMI firmware key file GUID
extern const UByteArray AMI_FW_KEY_FILE_GUID // 3FEEC852-F14C-4E7F-97FD-4C3A8C5BBECC
    ("\x52\xC8\xEE\x3F\x4C\xF1\x7F\x4E\x97\xFD\x4C\x3A\x8C\x5B\xBE\xCC", 16);
extern const UByteArray AMI_FW_KEY_HASH_FILE_GUID // 5B85965C-455D-4CC6-9C4C-7F086967D2B0
    ("\x5C\x96\x85\x5B\x5D\x45\xC6\x4C\x9C\x4C\x7F\x08\x69\x67\xD2\xB0", 16);
// UEFI certificates
extern const UByteArray EFI_CERT_TYPE_RSA2048_SHA256_GUID // A7717414-C616-4977-9420-844712A735BF
    ("\x14\x74\x71\xA7\x16\xC6\x77\x49\x94\x20\x84\x47\x12\xA7\x35\xBF");
extern const UByteArray EFI_CERT_TYPE_RSA3072_SHA384_GUID // 2F1D5145-AC95-4706-95DD-05B76E0AF02C
    ("\x45\x51\x1D\x2F\x95\xAC\x06\x47\x95\xDD\x05\xB7\x6E\x0A\xF0\x2C", 16);
extern const UByteArray EFI_CERT_TYPE_RSA4096_SHA384_GUID // 455C098C-77AA-4FE2-A920-A8DC1239BBBA
    ("\x8C\x09\x5C\x45\xAA\x77\xE2\x4F\xA9\x20\xA8\xDC\x12\x39\xBB\xBA", 16);
extern const UByteArray EFI_CERT_TYPE_PKCS7_GUID // 4AAFD29D-68DF-49EE-8AA9-347D375665A7
    ("\x9D\xD2\xAF\x4A\xDF\x68\xEE\x49\x8A\xA9\x34\x7D\x37\x56\x65\xA7", 16);
extern const UByteArray EFI_HASH_ALGORITHM_SHA256_GUID // 51AA59DE-FDF2-4EA3-BC63-875FB7842EE9
    ("\xde\x59\xAA\x51\xF2\xFD\xA3\x4E\xBC\x63\x87\x5F\xB7\x84\x2E\xE9");

// GUIDs of GUID-defined sections
extern const UByteArray EFI_GUIDED_SECTION_CRC32 // FC1BCDB0-7D31-49AA-936A-A4600D9DD083
    ("\xB0\xCD\x1B\xFC\x31\x7D\xAA\x49\x93\x6A\xA4\x60\x0D\x9D\xD0\x83", 16);
extern const UByteArray EFI_GUIDED_SECTION_TIANO // A31280AD-481E-41B6-95E8-127F4C984779
    ("\xAD\x80\x12\xA3\x1E\x48\xB6\x41\x95\xE8\x12\x7F\x4C\x98\x47\x79", 16);
extern const UByteArray EFI_GUIDED_SECTION_LZMA // EE4E5898-3914-4259-9D6E-DC7BD79403CF
    ("\x98\x58\x4E\xEE\x14\x39\x59\x42\x9D\x6E\xDC\x7B\xD7\x94\x03\xCF", 16);
extern const UByteArray EFI_GUIDED_SECTION_LZMA_HP // 0ED85E23-F253-413F-A03C-901987B04397
    ("\x23\x5E\xD8\x0E\x53\xF2\x3F\x41\xA0\x3C\x90\x19\x87\xB0\x43\x97", 16);
extern const UByteArray EFI_GUIDED_SECTION_LZMA_MS // BD9921EA-ED91-404A-8B2F-B4D724747C8C
    ("\xEA\x21\x99\xBD\x91\xED\x4A\x40\x8B\x2F\xB4\xD7\x24\x74\x7C\x8C", 16);
extern const UByteArray EFI_GUIDED_SECTION_LZMAF86 // D42AE6BD-1352-4BFB-909A-CA72A6EAE889
    ("\xBD\xE6\x2A\xD4\x52\x13\xFB\x4B\x90\x9A\xCA\x72\xA6\xEA\xE8\x89", 16);
extern const UByteArray EFI_GUIDED_SECTION_GZIP // 1D301FE9-BE79-4353-91C2-D23BC959AE0C
    ("\xE9\x1F\x30\x1D\x79\xBE\x53\x43\x91\xC2\xD2\x3B\xC9\x59\xAE\x0C", 16);
extern const UByteArray EFI_GUIDED_SECTION_ZLIB_AMD // CE3233F5-2CD6-4D87-9152-4A238BB6D1C4
    ("\xF5\x33\x32\xCE\xD6\x2C\x87\x4D\x91\x52\x4A\x23\x8B\xB6\xD1\xC4", 16);
extern const UByteArray EFI_GUIDED_SECTION_BROTLI // 3D532050-5CDA-4FD0-879E-0F7F630D5AFB
    ("\x50\x20\x53\x3d\xDA\x5C\xD0\x4F\x87\x9E\x0F\x7F\x63\x0D\x5A\xFB", 16);
extern const UByteArray EFI_FIRMWARE_CONTENTS_SIGNED_GUID // 0F9D89E8-9259-4F76-A5AF-0C89E34023DF
    ("\xE8\x89\x9D\x0F\x59\x92\x76\x4F\xA5\xAF\x0C\x89\xE3\x40\x23\xDF", 16);

// The version of the file system a section is in, which decides whether its header can have an extended size
static UINT8 parentFfsVersion(ParserContext & context, const UModelIndex & parent)
{
    VOLUME_RECORD volumeRecord;
    if (!volumeFacts(context, parent, volumeRecord))
        return FFS_VERSION_2;
    return volumeRecord.ffsVersion;
}

// The size of the common header of a section, which is longer in a section with an extended size
static UINT32 commonHeaderSize(const EFI_COMMON_SECTION_HEADER & header, const UINT8 ffsVersion)
{
    const bool extendedSize = ffsVersion == FFS_VERSION_3 && uint24ToUint32(header.Size) == EFI_SECTION2_IS_USED;
    return extendedSize ? sizeof(EFI_COMMON_SECTION_HEADER2) : sizeof(EFI_COMMON_SECTION_HEADER);
}

// The common header of a section, and where the fields of its type start behind it
struct SectionStart {
    EFI_COMMON_SECTION_HEADER header;
    UINT32 fieldsOffset;
};

static bool readSectionStart(ParserContext & context, const ByteReader & reader, const UModelIndex & parent,
                             SectionStart & start)
{
    if (!reader.read(0, start.header))
        return false;
    start.fieldsOffset = commonHeaderSize(start.header, parentFfsVersion(context, parent));
    return true;
}

static UString sectionName(const UINT8 type)
{
    return sectionTypeToUString(type) + UString(" section");
}

UINT32 getSectionSize(const UByteArray & file, const UINT32 sectionOffset, const UINT8 ffsVersion)
{
    const ByteReader reader(file);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(sectionOffset, sectionHeader))
        return 0;
    if (ffsVersion != FFS_VERSION_2 && ffsVersion != FFS_VERSION_3)
        return 0;
    if (commonHeaderSize(sectionHeader, ffsVersion) == sizeof(EFI_COMMON_SECTION_HEADER))
        return uint24ToUint32(sectionHeader.Size);
    EFI_COMMON_SECTION_HEADER2 sectionHeader2;
    if (!reader.read(sectionOffset, sectionHeader2))
        return 0;
    return sectionHeader2.ExtendedSize;
}

// Whether the size of the section at an offset is at least its header and at most the rest of the data
static bool sectionFits(const UByteArray & sections, const UINT32 sectionOffset, const UINT8 ffsVersion)
{
    const UINT32 sectionSize = getSectionSize(sections, sectionOffset, ffsVersion);
    return sectionSize >= sizeof(EFI_COMMON_SECTION_HEADER)
        && sectionSize <= (UINT32)sections.size() - sectionOffset;
}

bool startsWithSection(ParserContext & context, const UByteArray & sections, const UModelIndex & index)
{
    return sectionFits(sections, 0, parentFfsVersion(context, index));
}

// Sections are aligned to 4 bytes in their file, and the bytes that align them are 00h whatever the erase
// polarity. They are kept with the section in front of them, and its info shows others. Firmware steps over them,
// and some files have blank ones of FFh, so only bytes that can be data are worth a message
static void keepAlignmentBytes(ParserContext & context, const UByteArray & sections, const UINT32 sectionOffset,
                               const UModelIndex & sectionIndex)
{
    TreeModel* model = context.model;
    const UINT32 count =
        std::min((UINT32)ALIGN4(sectionOffset) - sectionOffset, (UINT32)sections.size() - sectionOffset);
    if (count == 0)
        return;
    const UByteArray alignmentBytes = sections.mid(sectionOffset, count);
    if (!isUniformByte(alignmentBytes, 0)) {
        if (!isUniformByte(alignmentBytes, ERASED_BYTE))
            context.msgWarning(SectionMessages::AlignmentBytesUnexpected,
                               UString("Unexpected bytes found in section alignment area, should all be 00h"),
                               sectionIndex);
        context.addPin(sectionIndex, PinReasons::NotUnderstood, NotUnderstoodCauses::AlignmentBytes);
        model->addInfoLine(sectionIndex, UString("Alignment bytes: ") + spacedHexBytes(alignmentBytes));
    }
    // Every byte of the image is in an item
    model->setAlignmentBytes(sectionIndex, alignmentBytes);
}

// Bytes after the last section up to a 4-byte boundary are kept as its alignment bytes. Encapsulated data often
// pads its last section that way, while files seldom do, and both kinds share a volume, so a record keeps the
// choice of each parent for the builder instead of one rule per volume
static void addLastSectionPadding(TreeModel* model, const UModelIndex & index)
{
    const UModelIndex lastIndex = model->index(model->rowCount(index) - 1, 0, index);
    if (model->type(lastIndex) != Types::Section || model->hasEmptyAlignmentBytes(lastIndex))
        return;
    LAST_SECTION_PADDING_RECORD paddingRecord = { };
    paddingRecord.alignment = 4;
    model->addRecord(index, paddingRecord);
}

USTATUS parseSections(ParserContext & context, const UByteArray & sections, const UModelIndex & index,
                      const bool probe, const UINT32 areaOffset)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    if (!probe && context.nestedTooDeep(index))
        return U_SUCCESS;

    // The sections may be in a part of the body only, which a brute-force search found, and are at their offset
    // from the start of the item then too. Those of a file in older Phoenix firmware follow each other without
    // alignment
    const UINT32 fileBodySize = (UINT32)sections.size();
    const UINT32 fileHeaderSize = model->headerSize(index) + areaOffset;
    const int firstRow = model->rowCount(index);
    const UINT8 ffsVersion = parentFfsVersion(context, index);
    const bool unaligned = isPhoenixFile(model, index);
    UINT32 sectionOffset = 0;
    while (sectionOffset < fileBodySize) {
        if (!probe && context.hasMaxItems(index)) {
            model->addItem(fileHeaderSize + sectionOffset, Types::Padding, Subtypes::DataPadding,
                           UString("Data not parsed"), UString(), UString(), UByteArray(),
                           sections.mid(sectionOffset), UByteArray(), index);
            break;
        }
        const bool fits = sectionFits(sections, sectionOffset, ffsVersion);
        if (!fits && probe)
            return U_INVALID_SECTION;
        if (!fits) {
            const UModelIndex dataIndex = model->addItem(
                fileHeaderSize + sectionOffset, Types::Padding, Subtypes::DataPadding, UString("Non-UEFI data"),
                UString(), UString(), UByteArray(), sections.mid(sectionOffset), UByteArray(), index);
            // What a directory of an AMD image lists in just this place becomes its file after the volumes
            if (!pspListsItem(context, dataIndex))
                context.msgWarning(SectionMessages::NonUefiData, UString("Non-UEFI data found in sections area"),
                                   dataIndex);
            break;
        }

        const UINT32 sectionSize = getSectionSize(sections, sectionOffset, ffsVersion);
        UModelIndex sectionIndex;
        const USTATUS result = parseSectionHeader(context, sections.mid(sectionOffset, sectionSize),
                                                  fileHeaderSize + sectionOffset, index, sectionIndex, probe);
        if (result && probe)
            return U_INVALID_SECTION;
        if (result) {
            context.msgError(SectionMessages::HeaderFailed,
                             UString("Section header parsing failed with error ") + errorCodeToUString(result),
                             index);
            // Keep the bytes of a section that failed to parse in the tree, and continue after it as before
            if (!sectionIndex.isValid()) {
                sectionIndex =
                    model->addItem(fileHeaderSize + sectionOffset, Types::Padding, Subtypes::DataPadding,
                                   UString("Non-UEFI data"), UString(), UString(), UByteArray(),
                                   sections.mid(sectionOffset, sectionSize), UByteArray(), index);
            }
        }

        sectionOffset += sectionSize;
        if (unaligned)
            continue;
        if (!probe)
            keepAlignmentBytes(context, sections, sectionOffset, sectionIndex);
        sectionOffset = ALIGN4(sectionOffset);
    }

    // Only a padding that reaches a 4-byte boundary at the end of the container shows the choice of its last
    // section
    const bool endsWithContainer = areaOffset == 0 && sectionOffset == fileBodySize;
    const bool addedSections = !probe && !unaligned && model->rowCount(index) > firstRow;
    if (endsWithContainer && addedSections)
        addLastSectionPadding(model, index);

    // Parse bodies, will be skipped if probing
    for (int i = firstRow; i < model->rowCount(index); i++) {
        UModelIndex current = index.model()->index(i, 0, index);
        switch (model->type(current)) {
            case Types::Section: parseSectionBody(context, current); break;
            case Types::Padding: (void)parseRawArea(context, current); break;
            default:             return U_UNKNOWN_ITEM_TYPE;
        }
    }
    return U_SUCCESS;
}

USTATUS parseSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                           const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    // Check sanity
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!ByteReader(section).read(0, sectionHeader)) {
        return U_INVALID_SECTION;
    }

    // No section has type 00h, but a size at the start of other data reads as the header of one
    if (probe && sectionHeader.Type == EFI_SECTION_ALL)
        return U_INVALID_SECTION;

    switch (sectionHeader.Type) {
        // Special
        case EFI_SECTION_COMPRESSION:
            return parseCompressedSectionHeader(context, section, localOffset, parent, index, probe);
        case EFI_SECTION_GUID_DEFINED:
            return parseGuidedSectionHeader(context, section, localOffset, parent, index, probe);
        case EFI_SECTION_FREEFORM_SUBTYPE_GUID:
            return parseFreeformGuidedSectionHeader(context, section, localOffset, parent, index, probe);
        case EFI_SECTION_VERSION:
            return parseVersionSectionHeader(context, section, localOffset, parent, index, probe);
        case PHOENIX_SECTION_POSTCODE:
        case INSYDE_SECTION_POSTCODE:
            return parsePostcodeSectionHeader(context, section, localOffset, parent, index, probe);
        case PHOENIX_SECTION_CODE_REFERENCE:
            return parsePhoenixCodeReference(context, section, localOffset, parent, index, probe);
        // Common
        case EFI_SECTION_DISPOSABLE:
        case EFI_SECTION_DXE_DEPEX:
        case EFI_SECTION_PEI_DEPEX:
        case EFI_SECTION_MM_DEPEX:
        case EFI_SECTION_PE32:
        case EFI_SECTION_PIC:
        case EFI_SECTION_TE:
        case PHOENIX_SECTION_PE32:
        case EFI_SECTION_COMPATIBILITY16:
        case EFI_SECTION_USER_INTERFACE:
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE:
        case EFI_SECTION_RAW: return parseCommonSectionHeader(context, section, localOffset, parent, index, probe);
        // Unknown
        default:
            USTATUS result = parseCommonSectionHeader(context, section, localOffset, parent, index, probe);
            const bool phoenixType = sectionHeader.Type == PHOENIX_SECTION_UNKNOWN_C6
                || sectionHeader.Type == PHOENIX_SECTION_UNKNOWN_D1;
            if (!probe && !(phoenixType && isPhoenixFile(model, parent)))
                context.msgWarning(SectionMessages::TypeUnknown,
                                   usprintf("Section with unknown type %02Xh", sectionHeader.Type), index);
            return result;
    }
}
USTATUS parseCommonSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                 const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    SectionStart start;
    if (!readSectionStart(context, ByteReader(section), parent, start))
        return U_INVALID_SECTION;
    const UINT32 headerSize = start.fieldsOffset;
    if ((UINT32)section.size() < headerSize)
        return U_INVALID_SECTION;
    if (probe)
        return U_SUCCESS;

    const UINT8 type = start.header.Type;
    ItemInfo info;
    info.hex("Type", type, 2);
    index = context.model->addItem(localOffset, Types::Section, type, sectionName(type), UString(), info.lines(),
                                   section.left(headerSize), section.mid(headerSize), UByteArray(), parent);
    return U_SUCCESS;
}

USTATUS parseCompressedSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                     const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    const ByteReader reader(section);
    SectionStart start;
    if (!readSectionStart(context, reader, parent, start))
        return U_INVALID_SECTION;

    // Older Phoenix firmware has the compressed stream right behind the common header, which states both sizes.
    // It can keep some room behind it, such as for another logo
    EFI_COMPRESSION_SECTION compressedSectionHeader;
    UINT32 headerSize = start.fieldsOffset + sizeof(EFI_COMPRESSION_SECTION);
    UINT64 sectionEnd = section.size();
    if (isPhoenixFile(model, parent)) {
        TIANO_STREAM_HEADER streamHeader;
        if (!reader.read(start.fieldsOffset, streamHeader))
            return U_INVALID_SECTION;
        compressedSectionHeader.CompressionType = EFI_STANDARD_COMPRESSION;
        compressedSectionHeader.UncompressedLength = streamHeader.UnpackedSize;
        headerSize = start.fieldsOffset;
        sectionEnd = std::min(sectionEnd, (UINT64)headerSize + sizeof(streamHeader) + streamHeader.PackedSize);
    }
    else if (!reader.read(start.fieldsOffset, compressedSectionHeader)) {
        return U_INVALID_SECTION;
    }
    if (probe)
        return U_SUCCESS;

    const UINT8 type = start.header.Type;
    ItemInfo info;
    info.hex("Type", type, 2);
    info.hex("Compression type", compressedSectionHeader.CompressionType, 2);
    info.size("Decompressed size", compressedSectionHeader.UncompressedLength);
    index = model->addItem(localOffset, Types::Section, type, sectionName(type), UString(), info.lines(),
                           section.left(headerSize), section.mid(headerSize, (int)(sectionEnd - headerSize)),
                           section.mid((int)sectionEnd), parent);

    COMPRESSED_SECTION_RECORD sectionRecord = { };
    sectionRecord.compressionType = compressedSectionHeader.CompressionType;
    sectionRecord.uncompressedSize = compressedSectionHeader.UncompressedLength;
    model->addRecord(index, sectionRecord);
    return U_SUCCESS;
}

// A section signed with RSA2048/SHA256 keeps a PKCS#1 v1.5 signature with SHA-256 of all that follows the
// certificate, made with the key in the certificate and the exponent 65537. Key and signature are big-endian. A
// section built with room for a signature that was never made keeps erased bytes there. Returns the result, or 0
// without a signature
static UINT8 addRsa2048Sha256Signature(ParserContext & context, const EFI_CERT_BLOCK_RSA2048_SHA256 & certificate,
                                       const UByteArray & signedData, ItemInfo & info)
{
    const UByteArray signature(reinterpret_cast<const char*>(certificate.Signature),
                               sizeof(certificate.Signature));
    const bool erased = signature == UByteArray(sizeof(certificate.Signature), '\x00')
        || signature == UByteArray(sizeof(certificate.Signature), '\xFF');
    if (erased) {
        info.text("Signature", UString("not set"));
        return 0;
    }
    const UByteArray hashType(reinterpret_cast<const char*>(&certificate.HashType), sizeof(EFI_GUID));
    if (hashType != EFI_HASH_ALGORITHM_SHA256_GUID) {
        info.notVerified("Signature", "its hash isn't SHA-256");
        return IntegrityResults::NotVerified;
    }
    if (signedData.isEmpty()) {
        info.notVerified("Signature", "the section holds no data");
        return IntegrityResults::NotVerified;
    }
    if (!context.mayVerifySignature()) {
        info.notVerified("Signature", "the image has too many signatures");
        return IntegrityResults::NotVerified;
    }
    const rsa_signature_check check =
        rsa_check_signature(certificate.PublicKey, sizeof(certificate.PublicKey), RSA2048_SHA256_SECTION_EXPONENT,
                            certificate.Signature, sizeof(certificate.Signature), TCG_SIGNATURE_SCHEME_ID_RSASSA,
                            TCG_HASH_ALGORITHM_ID_SHA256, reinterpret_cast<const UINT8*>(signedData.constData()),
                            (UINT32)signedData.size());
    if (check == RSA_SIGNATURE_NOT_SUPPORTED) {
        info.notVerified("Signature", "the key isn't supported");
        return IntegrityResults::NotVerified;
    }
    info.result("Signature", check == RSA_SIGNATURE_VALID);
    return integrityResultOf(check == RSA_SIGNATURE_VALID);
}

// What the header of a GUID defined section shows beyond its own fields, where its data starts, and what is
// wrong with it, in the order of its messages
struct GuidedSectionFacts {
    GuidedSectionFacts()
        : dataOffset(0),
          certificateOffset(0),
          signature(0),
          signedSection(false),
          noAuthStatus(false),
          noProcessingCompressed(false),
          noProcessingSigned(false),
          unexpectedDataOffset(false),
          invalidCrc(false),
          unknownCertificateType(false),
          unknownCertificateSubtype(false),
          processingOnUnknownGuid(false),
          invalidCompressedSize(false)
    { }
    UINT32 dataOffset;
    UINT32 certificateOffset; // Of the key and signature of an RSA2048/SHA256 certificate, or 0
    UINT8 signature;          // The result for the one in it, or 0
    ItemInfo info;
    UString leakedKey;
    bool signedSection;
    bool noAuthStatus;
    bool noProcessingCompressed;
    bool noProcessingSigned;
    bool unexpectedDataOffset;
    bool invalidCrc;
    bool unknownCertificateType;
    bool unknownCertificateSubtype;
    bool processingOnUnknownGuid;
    bool invalidCompressedSize;
};

// The GUIDs of the sections whose data is compressed with a header of no fields of its own
static bool isPlainCompressionGuid(const UByteArray & guid)
{
    const UByteArray* const guids[] = {
        &EFI_GUIDED_SECTION_LZMA,    &EFI_GUIDED_SECTION_LZMA_HP, &EFI_GUIDED_SECTION_LZMA_MS,
        &EFI_GUIDED_SECTION_LZMAF86, &EFI_GUIDED_SECTION_TIANO,   &EFI_GUIDED_SECTION_GZIP,
    };
    for (size_t i = 0; i < sizeof(guids) / sizeof(guids[0]); i++) {
        if (guid == *guids[i])
            return true;
    }
    return false;
}

static bool checkCrc32Section(const UByteArray & section, const UINT32 headerSize, GuidedSectionFacts & facts)
{
    UINT32 crc = 0;
    if (!ByteReader(section).read(headerSize, crc))
        return false;
    const UINT32 calculated =
        (UINT32)crc32(0, reinterpret_cast<const UINT8*>(section.constData()) + facts.dataOffset,
                      (uInt)(section.size() - facts.dataOffset));
    facts.info.text("Checksum type", UString("CRC32"));
    facts.info.checksum("Checksum", crc, calculated, 8);
    facts.invalidCrc = crc != calculated;
    return true;
}

// AMD's Zlib sections and Brotli sections have a header of their own in front of the compressed data
static bool checkAmdZlibSection(const UByteArray & section, const UINT32 headerSize, GuidedSectionFacts & facts)
{
    EFI_AMD_ZLIB_SECTION_HEADER amdZlibSectionHeader;
    if (!ByteReader(section).read(headerSize, amdZlibSectionHeader))
        return false;
    facts.invalidCompressedSize = (UINT32)section.size()
        != headerSize + sizeof(EFI_AMD_ZLIB_SECTION_HEADER) + amdZlibSectionHeader.CompressedSize;
    facts.dataOffset += sizeof(EFI_AMD_ZLIB_SECTION_HEADER);
    return true;
}

static bool checkBrotliSection(const UByteArray & section, const UINT32 headerSize, GuidedSectionFacts & facts)
{
    if ((UINT32)section.size() < headerSize + sizeof(EFI_BROTLI_SECTION_HEADER))
        return false;
    facts.dataOffset += sizeof(EFI_BROTLI_SECTION_HEADER);
    return true;
}

// The data follows the certificate block, where the extraction handler reads it. DataOffset points at the block
// when ProcessingRequired is set, and past it otherwise, for cores without a handler
static bool checkRsa2048Sha256Section(const UByteArray & section, const UINT32 headerSize,
                                      GuidedSectionFacts & facts)
{
    const UINT32 certificateEnd = headerSize + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256);
    if ((UINT32)section.size() < certificateEnd)
        return false;
    facts.unexpectedDataOffset = facts.dataOffset != headerSize && facts.dataOffset != certificateEnd;
    facts.dataOffset = certificateEnd;
    facts.info.text("Certificate type", UString("RSA2048/SHA256"));
    facts.signedSection = true;

    EFI_CERT_BLOCK_RSA2048_SHA256 certificate;
    if (!ByteReader(section).read(headerSize, certificate))
        return true;
    facts.leakedKey = leakedKeyLookup(rsa2048PublicKeyPem(certificate.PublicKey));
    facts.certificateOffset = headerSize;
    return true;
}

// The data follows the certificate, which DataOffset points at or past, as in RSA2048/SHA256 sections. The
// certificate length comes from the image, so the sum is checked in 64 bits
static bool checkSignedSection(const UByteArray & section, const UINT32 headerSize, GuidedSectionFacts & facts)
{
    const ByteReader reader(section);
    WIN_CERTIFICATE winCertificate;
    if (!reader.read(headerSize, winCertificate))
        return false;
    const UINT32 certificateLength = winCertificate.Length;
    if ((UINT64)headerSize + certificateLength > (UINT64)section.size())
        return false;
    facts.unexpectedDataOffset =
        facts.dataOffset != headerSize && facts.dataOffset != headerSize + certificateLength;
    facts.dataOffset = headerSize + certificateLength;

    if (winCertificate.CertificateType != WIN_CERT_TYPE_EFI_GUID) {
        facts.info.text("Certificate type", usprintf("unknown (%04Xh)", winCertificate.CertificateType));
        facts.unknownCertificateType = true;
        facts.signedSection = true;
        return true;
    }
    facts.info.text("Certificate type", UString("UEFI"));
    WIN_CERTIFICATE_UEFI_GUID winCertificateUefiGuid;
    if (!reader.read(headerSize, winCertificateUefiGuid))
        return false;
    facts.signedSection = true;
    const UByteArray certificateTypeGuid(reinterpret_cast<const char*>(&winCertificateUefiGuid.CertType),
                                         sizeof(EFI_GUID));
    if (certificateTypeGuid != EFI_CERT_TYPE_RSA2048_SHA256_GUID) {
        facts.info.phrases("Certificate subtype",
                           UString("unknown, GUID ") + guidToUString(winCertificateUefiGuid.CertType));
        facts.unknownCertificateSubtype = true;
        return true;
    }
    facts.info.text("Certificate subtype", UString("RSA2048/SHA256"));
    const bool holdsBlock =
        certificateLength >= sizeof(WIN_CERTIFICATE_UEFI_GUID) + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256);
    EFI_CERT_BLOCK_RSA2048_SHA256 certificate;
    const UINT32 blockOffset = headerSize + (UINT32)sizeof(WIN_CERTIFICATE_UEFI_GUID);
    if (holdsBlock && reader.read(blockOffset, certificate)) {
        facts.leakedKey = leakedKeyLookup(rsa2048PublicKeyPem(certificate.PublicKey));
        facts.certificateOffset = blockOffset;
    }
    return true;
}

// Checks what the GUID of the section says about its data, and finds where the data starts. Returns false when
// the section is too small for what its GUID needs
static bool checkGuidedSection(const UByteArray & section, const UINT32 headerSize, const EFI_GUID & guid,
                               const UINT16 attributes, GuidedSectionFacts & facts)
{
    const UByteArray baGuid(reinterpret_cast<const char*>(&guid), sizeof(EFI_GUID));
    const bool processingRequired = (attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED) != 0;
    if (baGuid == EFI_GUIDED_SECTION_CRC32) {
        facts.noAuthStatus = (attributes & EFI_GUIDED_SECTION_AUTH_STATUS_VALID) == 0;
        return checkCrc32Section(section, headerSize, facts);
    }
    const bool compressed = isPlainCompressionGuid(baGuid)
        || baGuid == EFI_GUIDED_SECTION_ZLIB_AMD
        || baGuid == EFI_GUIDED_SECTION_BROTLI;
    if (compressed)
        facts.noProcessingCompressed = !processingRequired;
    if (baGuid == EFI_GUIDED_SECTION_ZLIB_AMD)
        return checkAmdZlibSection(section, headerSize, facts);
    if (baGuid == EFI_GUIDED_SECTION_BROTLI)
        return checkBrotliSection(section, headerSize, facts);
    if (compressed)
        return true;

    const bool signedData =
        baGuid == EFI_CERT_TYPE_RSA2048_SHA256_GUID || baGuid == EFI_FIRMWARE_CONTENTS_SIGNED_GUID;
    if (signedData)
        facts.noProcessingSigned = !processingRequired;
    if (baGuid == EFI_CERT_TYPE_RSA2048_SHA256_GUID)
        return checkRsa2048Sha256Section(section, headerSize, facts);
    if (baGuid == EFI_FIRMWARE_CONTENTS_SIGNED_GUID)
        return checkSignedSection(section, headerSize, facts);
    facts.processingOnUnknownGuid = processingRequired;
    return true;
}

static void reportGuidedSection(ParserContext & context, const GuidedSectionFacts & facts,
                                const UINT16 statedDataOffset, const UModelIndex & index)
{
    if (facts.signedSection)
        context.msgInfo(SectionMessages::GuidedSigned,
                        UString("GUIDed section signature may become invalid after modification"), index);
    if (!facts.leakedKey.isEmpty())
        context.msgWarning(SectionMessages::GuidedKeyLeaked,
                           UString("GUIDed section is signed with a leaked key (")
                               + facts.leakedKey
                               + UString("), anyone can sign a modified one"),
                           index);
    if (facts.noAuthStatus)
        context.msgWarning(SectionMessages::Crc32WithoutAuthStatus,
                           UString("CRC32 GUIDed section without AuthStatusValid attribute"), index);
    if (facts.noProcessingCompressed)
        context.msgWarning(SectionMessages::CompressedWithoutProcessing,
                           UString("Compressed GUIDed section without ProcessingRequired attribute"), index);
    if (facts.noProcessingSigned)
        context.msgWarning(SectionMessages::SignedWithoutProcessing,
                           UString("Signed GUIDed section without ProcessingRequired attribute"), index);
    if (facts.unexpectedDataOffset)
        context.msgError(
            SectionMessages::SignedDataOffsetInvalid,
            usprintf("Signed GUIDed section data offset %Xh points neither to its certificate nor past it",
                     statedDataOffset),
            index);
    if (facts.invalidCrc)
        context.msgError(SectionMessages::Crc32Invalid, UString("CRC32 GUIDed section with invalid checksum"),
                         index);
    // A section in packed data has no place in the image, and only the message tells that a change broke it
    if (facts.signature == IntegrityResults::Invalid)
        context.msgError(SectionMessages::SignatureInvalid,
                         UString("RSA2048/SHA256 signature of the GUIDed section is invalid"), index);
    if (facts.unknownCertificateType)
        context.msgWarning(SectionMessages::CertificateTypeUnknown,
                           UString("Signed GUIDed section with unknown certificate type"), index);
    if (facts.unknownCertificateSubtype)
        context.msgWarning(SectionMessages::CertificateSubtypeUnknown,
                           UString("Signed GUIDed section with unknown certificate subtype"), index);
    if (facts.processingOnUnknownGuid)
        context.msgWarning(SectionMessages::UnknownGuidNeedsProcessing,
                           UString("Processing required bit set for GUIDed section with unknown GUID"), index);
    if (facts.invalidCompressedSize)
        context.msgError(SectionMessages::AmdZlibSizeInvalid,
                         UString("AMD Zlib-compressed section with invalid compressed size"), index);
}

USTATUS parseGuidedSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                 const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    const ByteReader reader(section);
    SectionStart start;
    if (!readSectionStart(context, reader, parent, start))
        return U_INVALID_SECTION;
    EFI_GUID_DEFINED_SECTION guidDefinedSectionHeader;
    if (!reader.read(start.fieldsOffset, guidDefinedSectionHeader))
        return U_INVALID_SECTION;
    const UINT32 headerSize = start.fieldsOffset + sizeof(EFI_GUID_DEFINED_SECTION);
    const EFI_GUID guid = guidDefinedSectionHeader.SectionDefinitionGuid;
    const UINT16 attributes = guidDefinedSectionHeader.Attributes;
    if ((UINT32)section.size() < guidDefinedSectionHeader.DataOffset)
        return U_INVALID_SECTION;

    GuidedSectionFacts facts;
    facts.dataOffset = guidDefinedSectionHeader.DataOffset;
    if (!checkGuidedSection(section, headerSize, guid, attributes, facts))
        return U_INVALID_SECTION;
    if (probe)
        return U_SUCCESS;
    EFI_CERT_BLOCK_RSA2048_SHA256 certificate;
    if (facts.certificateOffset != 0 && reader.read(facts.certificateOffset, certificate)) {
        const UByteArray signedData = section.mid(facts.dataOffset);
        facts.signature = addRsa2048Sha256Signature(context, certificate, signedData, facts.info);
    }

    ItemInfo info;
    info.text("Section GUID", guidToUString(guid, false));
    info.hex("Type", start.header.Type, 2);
    info.hex("Attributes", attributes, 4);
    info.add(facts.info);
    UString text = info.lines();
    if (!facts.leakedKey.isEmpty())
        text += leakedKeyInfo("Signing key is leaked", facts.leakedKey);
    index = model->addItem(localOffset, Types::Section, start.header.Type, guidToUString(guid), UString(), text,
                           section.left(facts.dataOffset), section.mid(facts.dataOffset), UByteArray(), parent);

    GUIDED_SECTION_RECORD sectionRecord = { };
    sectionRecord.guid = guid;
    model->addRecord(index, sectionRecord);
    // The signature covers what follows its certificate, and not the header of the section
    if (facts.signature != 0) {
        const ItemProtection protection = { IntegrityMechanisms::SectionSignature,
                                            TCG_HASH_ALGORITHM_ID_SHA256,
                                            facts.signature,
                                            { facts.dataOffset, (UINT32)section.size() - facts.dataOffset },
                                            { headerSize, facts.dataOffset - headerSize } };
        context.addOwnProtection(index, protection);
    }
    reportGuidedSection(context, facts, guidDefinedSectionHeader.DataOffset, index);
    return U_SUCCESS;
}

USTATUS parseFreeformGuidedSectionHeader(ParserContext & context, const UByteArray & section,
                                         const UINT32 localOffset, const UModelIndex & parent, UModelIndex & index,
                                         const bool probe)
{
    TreeModel* model = context.model;
    const ByteReader reader(section);
    SectionStart start;
    if (!readSectionStart(context, reader, parent, start))
        return U_INVALID_SECTION;
    EFI_FREEFORM_SUBTYPE_GUID_SECTION fsgSectionHeader;
    if (!reader.read(start.fieldsOffset, fsgSectionHeader))
        return U_INVALID_SECTION;
    if (probe)
        return U_SUCCESS;

    const UINT32 headerSize = start.fieldsOffset + sizeof(EFI_FREEFORM_SUBTYPE_GUID_SECTION);
    const EFI_GUID guid = fsgSectionHeader.SubTypeGuid;
    const UINT8 type = start.header.Type;
    ItemInfo info;
    info.hex("Type", type, 2);
    info.text("Subtype GUID", guidToUString(guid, false));
    index = model->addItem(localOffset, Types::Section, type, guidToUString(guid), UString(), info.lines(),
                           section.left(headerSize), section.mid(headerSize), UByteArray(), parent);

    FREEFORM_GUIDED_SECTION_RECORD sectionRecord = { };
    sectionRecord.guid = guid;
    model->addRecord(index, sectionRecord);
    return U_SUCCESS;
}

USTATUS parseVersionSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                  const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    const ByteReader reader(section);
    SectionStart start;
    if (!readSectionStart(context, reader, parent, start))
        return U_INVALID_SECTION;
    EFI_VERSION_SECTION versionHeader;
    if (!reader.read(start.fieldsOffset, versionHeader))
        return U_INVALID_SECTION;
    if (probe)
        return U_SUCCESS;

    const UINT32 headerSize = start.fieldsOffset + sizeof(EFI_VERSION_SECTION);
    const UINT8 type = start.header.Type;
    ItemInfo info;
    info.hex("Type", type, 2);
    info.number("Build number", versionHeader.BuildNumber);
    index = context.model->addItem(localOffset, Types::Section, type, sectionName(type), UString(), info.lines(),
                                   section.left(headerSize), section.mid(headerSize), UByteArray(), parent);
    return U_SUCCESS;
}

USTATUS parsePostcodeSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                   const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    const ByteReader reader(section);
    SectionStart start;
    if (!readSectionStart(context, reader, parent, start))
        return U_INVALID_SECTION;
    POSTCODE_SECTION postcodeHeader;
    if (!reader.read(start.fieldsOffset, postcodeHeader))
        return U_INVALID_SECTION;
    if (probe)
        return U_SUCCESS;

    const UINT32 headerSize = start.fieldsOffset + sizeof(POSTCODE_SECTION);
    const UINT8 type = start.header.Type;
    ItemInfo info;
    info.hex("Type", type, 2);
    info.hex("Postcode", postcodeHeader.Postcode);
    index = context.model->addItem(localOffset, Types::Section, type, sectionName(type), UString(), info.lines(),
                                   section.left(headerSize), section.mid(headerSize), UByteArray(), parent);
    return U_SUCCESS;
}

USTATUS parseSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    UByteArray header = model->header(index);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!ByteReader(header).read(0, sectionHeader))
        return U_INVALID_SECTION;

    switch (sectionHeader.Type) {
        // Encapsulation
        case EFI_SECTION_COMPRESSION:  return parseCompressedSectionBody(context, index);
        case EFI_SECTION_GUID_DEFINED: return parseGuidedSectionBody(context, index);
        case EFI_SECTION_DISPOSABLE:   return parseSections(context, model->body(index), index);
        // Leaf
        case EFI_SECTION_FREEFORM_SUBTYPE_GUID: return parseFreeformGuidedSectionBody(context, index);
        case EFI_SECTION_VERSION:               return parseVersionSectionBody(context, index);
        case EFI_SECTION_DXE_DEPEX:
        case EFI_SECTION_PEI_DEPEX:             return parseDepexSectionBody(context, index);
        case EFI_SECTION_MM_DEPEX:              return parseMmDepexSectionBody(context, index);
        case EFI_SECTION_TE:                    return parseTeImageSectionBody(context, index);
        case EFI_SECTION_PE32:
        case EFI_SECTION_PIC:
        case PHOENIX_SECTION_PE32:              return parsePeImageSectionBody(context, index);
        case EFI_SECTION_USER_INTERFACE:        return parseUiSectionBody(context, index);
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE: return parseRawArea(context, index);
        case EFI_SECTION_RAW:                   return parseRawSectionBody(context, index);
        // No parsing needed
        case EFI_SECTION_COMPATIBILITY16:
        case PHOENIX_SECTION_POSTCODE:
        case INSYDE_SECTION_POSTCODE:
        default:                          return U_SUCCESS;
    }
}

USTATUS parseFreeformGuidedSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // The GUID is the last field of the header, whose size depends on the size of the section
    const UByteArray subtypeGuid = model->header(index).right(sizeof(EFI_GUID));
    if (subtypeGuid == AMI_ROM_LAYOUT_SECTION_GUID && parseAmiOlderRomLayout(context, index) == U_SUCCESS)
        return U_SUCCESS;
    const bool hasCapsuleHeader =
        subtypeGuid == AMI_CAPSULE_HEADER_SECTION_GUID || subtypeGuid == AMI_HASHED_HEADER_SECTION_GUID;
    if (hasCapsuleHeader && parseAmiCapsuleHeader(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (subtypeGuid == SMBIOS_STATIC_DATA_SECTION_GUID && parseSmbiosTable(context, index) == U_SUCCESS)
        return U_SUCCESS;
    const bool isSignOnSection =
        subtypeGuid == AMI_SIGN_ON_SECTION_GUID || subtypeGuid == AMI_SIGN_ON_SECTION_GUID2;
    if (isSignOnSection && parseAmiSignOn(context, index) == U_SUCCESS)
        return U_SUCCESS;
    // AMI's store of option ROMs keeps a UEFI driver in a section of this kind as a bare executable, without an
    // option ROM around it. The section shows the headers of the executable, and keeps its GUID as its name
    if (parsePeImageSectionBody(context, index, true) == U_SUCCESS)
        return U_SUCCESS;
    return parseRawArea(context, index);
}

// Nothing unpacks the bytes behind the end of a stream, and packing the data again drops them
static void reportBytesBehindStream(ParserContext & context, const UModelIndex & index, const UINT32 streamSize)
{
    const UByteArray rest = context.model->body(index).mid((int)streamSize);
    if (isEmptyPlace(rest))
        return;
    const UINT32 size = (UINT32)rest.size();
    context.msgWarning(SectionMessages::BytesBehindLzmaStream,
                       usprintf("Section has %Xh (%u) bytes behind the end of its LZMA stream", size, size),
                       index);
}

USTATUS parseCompressedSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Obtain required information from the section's record
    UINT8 compressionType = EFI_NOT_COMPRESSED;
    UINT32 uncompressedSize = model->bodySize(index);
    COMPRESSED_SECTION_RECORD sectionRecord;
    if (model->record(index, sectionRecord)) {
        compressionType = sectionRecord.compressionType;
        uncompressedSize = sectionRecord.uncompressedSize;
    }

    // The size counts before, as data that fail can take the time for all of it
    const bool isPacked = compressionType != EFI_NOT_COMPRESSED;
    if (isPacked && !context.mayUnpack(index, statedDecompressedSize(model->body(index), compressionType))) {
        model->setPacking(index, COMPRESSION_ALGORITHM_UNKNOWN);
        return U_SUCCESS;
    }

    // Decompress section. The sections before it tell the format if its own data leave it open
    UINT8 algorithm = context.imageState.standardCompression;
    UINT32 dictionarySize = 0;
    UByteArray decompressed;
    const char* damage = NULL;
    UINT32 streamSize = 0;
    bool isAmbiguous = false;
    USTATUS result = decompress(model->body(index), compressionType, algorithm, dictionarySize, decompressed,
                                &damage, &streamSize, &isAmbiguous);
    model->setPacking(index, algorithm);
    if (result) {
        model->setPacking(index, COMPRESSION_ALGORITHM_UNKNOWN);
        context.msgError(SectionMessages::CompressedUnpackFailed,
                         UString("Decompression failed with error ") + errorCodeToUString(result), index);
        return U_SUCCESS;
    }
    if (compressionType == EFI_STANDARD_COMPRESSION && !damage)
        context.imageState.standardCompression = algorithm;

    // Check reported uncompressed size
    const UINT32 decompressedSize = (UINT32)decompressed.size();
    const bool sizeDiffers = uncompressedSize != decompressedSize;
    if (damage) {
        context.msgError(SectionMessages::CompressedDataDamaged,
                         usprintf("Compressed data is damaged: %s", damage), index);
    }
    else if (sizeDiffers) {
        context.msgError(SectionMessages::CompressedSizeDiffers,
                         usprintf("Decompressed size stored in header %Xh (%u) differs from actual %Xh (%u)",
                                  uncompressedSize, uncompressedSize, decompressedSize, decompressedSize),
                         index);
    }
    reportBytesBehindStream(context, index, streamSize);

    ItemInfo info;
    if (sizeDiffers)
        info.size("Actual decompressed size", decompressedSize);
    info.text("Compression algorithm", compressionTypeToUString(algorithm));
    if (isAmbiguous) {
        const bool isTiano = algorithm == COMPRESSION_ALGORITHM_TIANO;
        const UINT8 other = isTiano ? COMPRESSION_ALGORITHM_EFI11 : COMPRESSION_ALGORITHM_TIANO;
        info.text("Also unpacks as", compressionTypeToUString(other) + UString(", to different data"));
    }
    const bool isLzma = algorithm == COMPRESSION_ALGORITHM_LZMA
        || algorithm == COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY
        || algorithm == COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE;
    if (isLzma)
        info.hex("LZMA dictionary size", dictionarySize);
    model->addInfo(index, info.below());

    // Set compression data, an item without uncompressed data can't be a compression boundary
    if (algorithm != COMPRESSION_ALGORITHM_NONE && decompressed.isEmpty()) {
        context.msgError(SectionMessages::CompressedDataEmpty, UString("Decompressed data is empty"), index);
    }
    else if (algorithm != COMPRESSION_ALGORITHM_NONE) {
        model->setUncompressedData(index, decompressed);
        model->setCompressed(index, true);
    }

    // Keep what the decompression found as a record of its own, beside the facts of the section header
    COMPRESSED_SECTION_BODY_RECORD bodyRecord = { };
    bodyRecord.algorithm = algorithm;
    bodyRecord.dictionarySize = dictionarySize;
    model->addRecord(index, bodyRecord);

    // Parse decompressed data
    if (parseHpBootBlockSection(context, index))
        return U_SUCCESS;
    return parseSections(context, decompressed, index);
}

// What unpacking the data of a GUID defined section found. A GUID that names no compression leaves the data as it
// is, and the algorithm none
struct GuidedUnpacking {
    GuidedUnpacking()
        : algorithm(COMPRESSION_ALGORITHM_NONE),
          dictionarySize(0),
          streamSize(0),
          memory(0),
          damage(NULL)
    { }
    UINT8 algorithm;
    UINT32 dictionarySize;
    UINT32 streamSize; // Of LZMA and Tiano data, 0 for others
    UINT64 memory; // What Brotli has used
    UByteArray data;
    const char* damage;
};

// The message of a failure, for each compression a GUID can name
static UINT32 unpackFailedMessage(const UINT8 compression)
{
    switch (compression) {
        case COMPRESSION_ALGORITHM_TIANO:   return SectionMessages::TianoUnpackFailed;
        case COMPRESSION_ALGORITHM_LZMAF86: return SectionMessages::Lzmaf86UnpackFailed;
        case COMPRESSION_ALGORITHM_GZIP:    return SectionMessages::GzipUnpackFailed;
        case COMPRESSION_ALGORITHM_ZLIB:    return SectionMessages::ZlibUnpackFailed;
        case COMPRESSION_ALGORITHM_BROTLI:  return SectionMessages::BrotliUnpackFailed;
        default:                            return SectionMessages::LzmaUnpackFailed;
    }
}

UINT8 compressionOfGuid(const EFI_GUID & guid)
{
    const UByteArray name(reinterpret_cast<const char*>(&guid), (int)sizeof(guid));
    if (name == EFI_GUIDED_SECTION_TIANO)
        return COMPRESSION_ALGORITHM_TIANO;
    if (name == EFI_GUIDED_SECTION_LZMA
        || name == EFI_GUIDED_SECTION_LZMA_HP
        || name == EFI_GUIDED_SECTION_LZMA_MS)
        return COMPRESSION_ALGORITHM_LZMA;
    if (name == EFI_GUIDED_SECTION_LZMAF86)
        return COMPRESSION_ALGORITHM_LZMAF86;
    if (name == EFI_GUIDED_SECTION_GZIP)
        return COMPRESSION_ALGORITHM_GZIP;
    if (name == EFI_GUIDED_SECTION_ZLIB_AMD)
        return COMPRESSION_ALGORITHM_ZLIB;
    if (name == EFI_GUIDED_SECTION_BROTLI)
        return COMPRESSION_ALGORITHM_BROTLI;
    return COMPRESSION_ALGORITHM_NONE;
}

UINT8 compressionOfSection(const TreeModel* model, const UModelIndex & index)
{
    COMPRESSED_SECTION_BODY_RECORD compressedRecord = { };
    if (model->record(index, compressedRecord))
        return compressedRecord.algorithm;
    GUIDED_SECTION_RECORD guidedRecord = { };
    if (model->record(index, guidedRecord))
        return compressionOfGuid(guidedRecord.guid);
    return COMPRESSION_ALGORITHM_NONE;
}

UINT64 statedUnpackerMemory(const TreeModel* model, const UModelIndex & index)
{
    const UByteArray header = model->header(index);
    EFI_BROTLI_SECTION_HEADER brotliHeader;
    if (compressionOfSection(model, index) != COMPRESSION_ALGORITHM_BROTLI
        || (size_t)header.size() < sizeof(brotliHeader)
        || !ByteReader(header).read((size_t)header.size() - sizeof(brotliHeader), brotliHeader))
        return 0;
    return brotliHeader.ScratchBufferSize;
}

// Only these state a size
static UINT64 statedGuidedSize(const UINT8 compression, const UByteArray & body)
{
    switch (compression) {
        case COMPRESSION_ALGORITHM_TIANO: return statedDecompressedSize(body, EFI_STANDARD_COMPRESSION);
        case COMPRESSION_ALGORITHM_LZMA:  return statedDecompressedSize(body, EFI_CUSTOMIZED_COMPRESSION);
        case COMPRESSION_ALGORITHM_LZMAF86:
            return statedDecompressedSize(body, EFI_CUSTOMIZED_COMPRESSION_LZMAF86);
        default: return 0;
    }
}

static USTATUS unpackGuidedSection(const UINT8 compression, GuidedUnpacking & unpacking)
{
    const UByteArray body = unpacking.data;
    unpacking.algorithm = compression;
    switch (compression) {
        case COMPRESSION_ALGORITHM_TIANO:
            return decompress(body, EFI_STANDARD_COMPRESSION, unpacking.algorithm, unpacking.dictionarySize,
                              unpacking.data, &unpacking.damage);
        case COMPRESSION_ALGORITHM_LZMA:
            return decompress(body, EFI_CUSTOMIZED_COMPRESSION, unpacking.algorithm, unpacking.dictionarySize,
                              unpacking.data, &unpacking.damage, &unpacking.streamSize);
        case COMPRESSION_ALGORITHM_LZMAF86:
            return decompress(body, EFI_CUSTOMIZED_COMPRESSION_LZMAF86, unpacking.algorithm,
                              unpacking.dictionarySize, unpacking.data, &unpacking.damage, &unpacking.streamSize);
        case COMPRESSION_ALGORITHM_GZIP:   return gzipDecompress(body, unpacking.data);
        case COMPRESSION_ALGORITHM_ZLIB:   return zlibDecompress(body, unpacking.data);
        case COMPRESSION_ALGORITHM_BROTLI: return brotliDecompress(body, unpacking.data, &unpacking.memory);
        default:                           return U_SUCCESS;
    }
}

USTATUS parseGuidedSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Obtain required information from the section's record
    EFI_GUID guid = { 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0 } };
    GUIDED_SECTION_RECORD sectionRecord = { };
    if (model->record(index, sectionRecord))
        guid = sectionRecord.guid;
    const UINT8 compression = compressionOfGuid(guid);

    // Data that fail can take the time for all of it, so they count as well
    const bool isPacked = compression != COMPRESSION_ALGORITHM_NONE;
    const UINT64 statedSize = statedGuidedSize(compression, model->body(index));
    if (isPacked && !context.mayUnpack(index, statedSize)) {
        model->setPacking(index, COMPRESSION_ALGORITHM_UNKNOWN);
        return U_SUCCESS;
    }

    GuidedUnpacking unpacking;
    unpacking.data = model->body(index);
    const USTATUS result = unpackGuidedSection(compression, unpacking);
    // Brotli keeps what it unpacks in its memory, and all of that is lost when it fails
    UINT64 unpackedSize = (UINT64)unpacking.data.size();
    if (result)
        unpackedSize = std::max(unpackedSize, unpacking.memory);
    const bool isCounted = !isPacked || statedSize != 0;
    const bool isTooMuch = !isCounted && !context.mayUnpack(index, unpackedSize);
    model->setPacking(index, unpacking.algorithm);
    if (result) {
        model->setPacking(index, compression);
        context.msgError(unpackFailedMessage(compression),
                         UString("Decompression failed with error ") + errorCodeToUString(result), index);
        return U_SUCCESS;
    }
    if (isTooMuch) {
        model->setPacking(index, COMPRESSION_ALGORITHM_UNKNOWN);
        return U_SUCCESS;
    }

    // A GUID of LZMA whose data holds another compression can't be processed
    const bool isLzma = compression == COMPRESSION_ALGORITHM_LZMA || compression == COMPRESSION_ALGORITHM_LZMAF86;
    if (unpacking.damage) {
        const UINT32 number = isLzma ? SectionMessages::LzmaDataDamaged : SectionMessages::TianoDataDamaged;
        context.msgError(number, usprintf("Compressed data is damaged: %s", unpacking.damage), index);
    }
    if (isLzma)
        reportBytesBehindStream(context, index, unpacking.streamSize);
    const bool processable = !isLzma || unpacking.algorithm == compression;
    ItemInfo info;
    if (!processable) {
        model->setPacking(index, COMPRESSION_ALGORITHM_UNKNOWN);
        info.text("Compression algorithm", UString("unknown"));
    }
    else if (compression != COMPRESSION_ALGORITHM_NONE) {
        info.text("Compression algorithm", compressionTypeToUString(unpacking.algorithm));
        info.size("Decompressed size", (UINT32)unpacking.data.size());
    }
    const bool hasDictionary =
        unpacking.algorithm == COMPRESSION_ALGORITHM_LZMA || unpacking.algorithm == COMPRESSION_ALGORITHM_LZMAF86;
    if (processable && hasDictionary)
        info.hex("LZMA dictionary size", unpacking.dictionarySize);
    model->addInfo(index, info.below());

    // Keep what the decompression found as a record of its own, beside the facts of the section header
    GUIDED_SECTION_BODY_RECORD bodyRecord = { };
    bodyRecord.dictionarySize = unpacking.dictionarySize;
    model->addRecord(index, bodyRecord);

    // Set compression data, an item without uncompressed data can't be a compression boundary
    if (unpacking.algorithm != COMPRESSION_ALGORITHM_NONE && unpacking.data.isEmpty()) {
        context.msgError(SectionMessages::GuidedDataEmpty, UString("Decompressed data is empty"), index);
    }
    else if (unpacking.algorithm != COMPRESSION_ALGORITHM_NONE) {
        model->setUncompressedData(index, unpacking.data);
        model->setCompressed(index, true);
        addPspDecompression(context, index);
    }

    if (!processable) {
        context.msgError(SectionMessages::GuidedNotProcessed, UString("GUID defined section can not be processed"),
                         index);
        return U_SUCCESS;
    }
    if (model->compressed(index) && parseHpBootBlockSection(context, index))
        return U_SUCCESS;
    return parseSections(context, unpacking.data, index, false);
}

USTATUS parseVersionSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    const UByteArray body = model->body(index);
    ItemInfo info;
    info.text("Version string", uFromUcs2(body.constData(), body.size()));
    model->addInfo(index, info.below());
    return U_SUCCESS;
}

USTATUS parseUiSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    const UByteArray body = model->body(index);
    const UString text = uFromUcs2(body.constData(), body.size());
    ItemInfo info;
    info.text("Text", text);
    model->addInfo(index, info.below());

    // The file is named by the text of its UI section
    model->setText(model->findParentOfType(index, Types::File), text);
    return U_SUCCESS;
}

// The PEI and DXE apriori files list by GUID the files their dispatcher starts first
static UString aprioriFileList(ParserContext & context, const UModelIndex & index)
{
    const UByteArray body = context.model->body(index);
    if (body.size() % sizeof(EFI_GUID)) {
        context.msgError(SectionMessages::AprioriSizeInvalid,
                         UString("Apriori file has size that is not a multiple of 16"), index);
    }
    const ByteReader reader(body);
    RowLimit limit(context.rowBudget);
    std::vector<UString> rows;
    EFI_GUID guid;
    for (UINT64 offset = 0; reader.read(offset, guid); offset += sizeof(guid)) {
        if (limit.take())
            rows.push_back(guidToUString(guid));
    }
    if (!limit.rest().isEmpty())
        rows.push_back(limit.rest());
    if (rows.empty())
        return UString();
    ItemInfo info;
    info.rows("File list", rows);
    return info.below();
}

static void parseAprioriFile(ParserContext & context, const UModelIndex & index, const UModelIndex & file,
                             const char* text)
{
    context.model->setText(file, UString(text));
    context.model->addInfo(index, aprioriFileList(context, index));
}

// The firmware accepts capsules signed with the key in an AMI key file, or with keys it signs. The file holds the
// key, or the SHA-256 of its modulus. The section is then parsed as before, as nothing else is known about it
static void checkAmiFirmwareKey(ParserContext & context, const UModelIndex & index, const UByteArray & fileGuid)
{
    const UByteArray key = context.model->body(index);
    UString leakedKey;
    if (fileGuid == AMI_FW_KEY_FILE_GUID && key.size() == AMI_FIRMWARE_KEY_SIZE)
        leakedKey = leakedKeyLookup(rsa2048PublicKeyPem(reinterpret_cast<const UINT8*>(key.constData())));
    if (fileGuid == AMI_FW_KEY_HASH_FILE_GUID && key.size() == SHA256_HASH_SIZE) {
        const std::vector<UString> leaked = leakedKeyHashesIn(key);
        if (!leaked.empty())
            leakedKey = leaked[0];
    }
    if (leakedKey.isEmpty())
        return;
    context.model->addInfo(index, leakedKeyInfo("Key is leaked", leakedKey));
    context.msgWarning(AmiMessages::FirmwareKeyLeaked,
                       UString("AMI firmware key is leaked (")
                           + leakedKey
                           + UString("), anyone can sign capsules this firmware accepts"),
                       index);
}

// The lines of a text, with an empty last one when it ends in a line break
static std::vector<UString> textLines(ParserContext & context, const UString & text)
{
    RowLimit limit(context.rowBudget);
    std::vector<UString> lines;
    int start = 0;
    for (int i = 0; i < text.size(); i++) {
        if (text[i] != '\n')
            continue;
        if (limit.take())
            lines.push_back(text.mid(start, i - start));
        start = i + 1;
    }
    if (limit.take())
        lines.push_back(text.mid(start));
    if (!limit.rest().isEmpty())
        lines.push_back(limit.rest());
    return lines;
}

// Apple describes the firmware in a text of this file: its model, version and build date. In some firmware the
// text is only a line break, which says nothing
static void addAppleRomInformation(ParserContext & context, const UModelIndex & index, const UModelIndex & file)
{
    TreeModel* model = context.model;
    const UByteArray body = model->body(index);
    const UString romInformation = uFromLatin1(body.constData(), (size_t)body.size());
    if (romInformation.isEmpty() || romInformation == UString("\n"))
        return;
    ItemInfo info;
    info.rows("Apple ROM information", textLines(context, romInformation));
    model->addInfoLine(index, info.lines());
    model->addInfoLine(file, info.lines());
}

USTATUS parseRawSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    const UModelIndex parentFile = model->findParentOfType(index, Types::File);
    if (!parentFile.isValid())
        return U_INVALID_RAW_AREA;
    const UByteArray parentFileGuid(model->header(parentFile).constData(), sizeof(EFI_GUID));

    if (parentFileGuid == AMI_FW_KEY_FILE_GUID || parentFileGuid == AMI_FW_KEY_HASH_FILE_GUID)
        checkAmiFirmwareKey(context, index, parentFileGuid);
    if (parentFileGuid == EFI_APPLE_ROM_INFO_FILE_GUID) {
        addAppleRomInformation(context, index, parentFile);
        return U_SUCCESS;
    }
    if (parentFileGuid == EFI_PEI_APRIORI_FILE_GUID) {
        parseAprioriFile(context, index, parentFile, "PEI apriori file");
        return U_SUCCESS;
    }
    if (parentFileGuid == EFI_DXE_APRIORI_FILE_GUID) {
        parseAprioriFile(context, index, parentFile, "DXE apriori file");
        return U_SUCCESS;
    }

    if (parentFileGuid == NVRAM_NVAR_EXTERNAL_DEFAULTS_FILE_GUID) {
        model->setText(parentFile, UString("NVRAM external defaults"));
        return parseAmiNvar(context, index);
    }
    if (parentFileGuid == PHOENIX_EVSA_FILE_GUID) {
        model->setText(parentFile, UString("Phoenix NVRAM EVSA"));
        return parseNvramStores(context, index);
    }
    if (isAmiHashFile(parentFileGuid))
        return parseAmiHashFile(context, parentFileGuid, index);
    if (isLenovoObbDigestFile(parentFileGuid) && parseLenovoObbDigest(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (parentFileGuid == INSYDE_SBB_DIGEST_FILE_GUID && parseInsydeSbbDigest(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (parentFileGuid == HP_BOOT_COPY_SIGNATURE_FILE_GUID
        && parseHpBootCopySignature(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (parentFileGuid == PHOENIX_CMOS_MAP_FILE_GUID && parsePhoenixCmosMap(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (parentFileGuid == FUJITSU_FLASH_MAP_FILE_GUID && parseFujitsuFlashMap(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (parentFileGuid == INTEL_PPAM_MODULE_FILE_GUID && parseIntelPpamModule(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (parentFileGuid == INTEL_PPAM_MANIFEST_FILE_GUID && parseIntelPpamManifest(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (parentFileGuid == DELL_COMPONENT_LIST_FILE_GUID && parseDellComponentList(context, index) == U_SUCCESS)
        return U_SUCCESS;
    const bool hasSettings =
        parentFileGuid == DEFAULT_SETTINGS_FILE_GUID || parentFileGuid == SHORT_DEFAULT_SETTINGS_FILE_GUID;
    if (hasSettings && parseDefaultSettings(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (isSecureBootKeyFile(parentFileGuid) && parseSecureBootKeyFile(context, parentFileGuid, index) == U_SUCCESS)
        return U_SUCCESS;
    if (addPackageOffsets(context, index))
        return U_SUCCESS;

    // Brute-force mode tries the body as an image once the normal parse is done, which it keeps
    if (context.bruteForce)
        context.bruteForceImageBodies.push_back(index);
    if (parseAmiNvar(context, index, true) == U_SUCCESS) {
        model->setName(index, sectionName(EFI_SECTION_RAW) + UString(" with NVAR store"));
        return U_SUCCESS;
    }
    if (parseExecutableBody(context, index))
        return U_SUCCESS;
    // An image that is cut short, or whose end isn't known for another reason, is shown as the section itself
    if (parsePeImageSectionBody(context, index, true) == U_SUCCESS) {
        model->setName(index, sectionName(EFI_SECTION_RAW) + UString(" with PE32 image"));
        return U_SUCCESS;
    }
    if (parseTeImageSectionBody(context, index, true) == U_SUCCESS) {
        model->setName(index, sectionName(EFI_SECTION_RAW) + UString(" with TE image"));
        return U_SUCCESS;
    }
    if (parseAcpiTableBody(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (parseCertificateBody(context, index) == U_SUCCESS || pspParseOwnDirectory(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (parseSectionPicture(context, index) == U_SUCCESS || parsePictureList(context, index) == U_SUCCESS)
        return U_SUCCESS;
    return parseRawArea(context, index);
}

UString sectionTypeToUString(const UINT8 type)
{
    switch (type) {
        case EFI_SECTION_COMPRESSION:           return UString("Compressed");
        case EFI_SECTION_GUID_DEFINED:          return UString("GUID defined");
        case EFI_SECTION_DISPOSABLE:            return UString("Disposable");
        case EFI_SECTION_PE32:                  return UString("PE32 image");
        case EFI_SECTION_PIC:                   return UString("PIC image");
        case EFI_SECTION_TE:                    return UString("TE image");
        case EFI_SECTION_DXE_DEPEX:             return UString("DXE dependency");
        case EFI_SECTION_VERSION:               return UString("Version");
        case EFI_SECTION_USER_INTERFACE:        return UString("UI");
        case EFI_SECTION_COMPATIBILITY16:       return UString("16-bit image");
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE: return UString("Volume image");
        case EFI_SECTION_FREEFORM_SUBTYPE_GUID: return UString("Freeform subtype GUID");
        case EFI_SECTION_RAW:                   return UString("Raw");
        case EFI_SECTION_PEI_DEPEX:             return UString("PEI dependency");
        case EFI_SECTION_MM_DEPEX:              return UString("MM dependency");
        case INSYDE_SECTION_POSTCODE:           return UString("Insyde postcode");
        case PHOENIX_SECTION_POSTCODE:          return UString("Phoenix postcode");
        case PHOENIX_SECTION_PE32:              return UString("Phoenix PE32 image");
        case PHOENIX_SECTION_CODE_REFERENCE:    return UString("Phoenix code reference");
    }
    return usprintf("Unknown %02Xh", type);
}
