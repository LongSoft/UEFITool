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

#include "../../ffsparser.h"
#include "../../messagenumbers.h"
#include "../../resolver.h"
#include "../../bytereader.h"
#include <map>
#include <set>
#include <algorithm>
#include <iostream>
#include <iterator>
#include "../../compression/tiano.h"
#include "../amd/amd_psp_directory.h"
#include "../../ffs.h"
#include "uefi_acpi.h"
#include "uefi_capsule.h"
#include "uefi_depex.h"
#include "uefi_pe.h"
#include "../controllers/ene_firmware.h"
#include "../formats.h"
#include "../controllers/microchip_manifest.h"
#include "../ami/ami_capsule_header.h"
#include "../ami/ami_hash_file.h"
#include "../ami/ami_rom_layout.h"
#include "../dell/dell_hash_table.h"
#include "../dell/dell_sist_block.h"
#include "../hp/hp_boot_block.h"
#include "../hp/hp_copy_table.h"
#include "../hp/hp_range_table.h"
#include "../hp/hp_rom_layout.h"
#include "../hp/hp_signature_page.h"
#include "../hp/hp_version_block.h"
#include "../insyde/insyde_stored_file.h"
#include "../intel/intel_bios_info.h"
#include "../intel/intel_bpdt.h"
#include "../intel/intel_cpd.h"
#include "../intel/intel_cse_extension.h"
#include "../intel/intel_fpt.h"
#include "../intel/intel_ifwi.h"
#include "../intel/intel_image.h"
#include "../intel/intel_fit.h"
#include "../intel/intel_fsp.h"
#include "../intel/intel_key_signature.h"
#include "../intel/intel_me_code.h"
#include "../intel/intel_me_manifest.h"
#include "../intel/intel_microcode.h"
#include "../intel/intel_pfr.h"
#include "../intel/intel_string_packs.h"
#include "../microsoft/microsoft_slic.h"
#include "../misc/pictures.h"
#include "../misc/smbios_table.h"
#include "../msi/msi_data.h"
#include "../phoenix/phoenix_cmos_map.h"
#include "../phoenix/phoenix_evsa.h"
#include "../phoenix/phoenix_hash_file.h"
#include "../phoenix/phoenix_volume.h"
#include "uefi_default_settings.h"
#include "uefi_nsdb.h"
#include "uefi_package_offsets.h"
#include "uefi_pcd_database.h"
#include "uefi_option_rom.h"
#include "uefi_build_path.h"
#include "uefi_trusted_key_hash.h"
#include "uefi_fmp_capsule.h"
#include "uefi_startup_ap.h"
#include "uefi_volume_entry.h"
#include "uefi_vss.h"
#include "../../guiddatabase.h"
#include "../../iteminfo.h"
#include "../../nvram.h"
#include "../../peimage.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../../keydatabase.h"
#include "../../nvramparser.h"
#include "../../crypto/rsa.h"
#include "../../crypto/sha1.h"
#include "../../crypto/sha2.h"
#include "../../crypto/sm3.h"
#include "../../parserinvariants.h"
#include "../../protectedranges.h"
#include "uefi_volume.h"
#include "uefi_file.h"

UINT32 getSectionSize(const UByteArray & file, const UINT32 sectionOffset, const UINT8 ffsVersion)
{
    const ByteReader reader(file);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(sectionOffset, sectionHeader)) {
        return 0;
    }

    if (ffsVersion == 2) {
        return uint24ToUint32(sectionHeader.Size);
    }
    else if (ffsVersion == 3) {
        UINT32 size = uint24ToUint32(sectionHeader.Size);
        if (size == EFI_SECTION2_IS_USED) {
            EFI_COMMON_SECTION_HEADER2 sectionHeader2;
            if (!reader.read(sectionOffset, sectionHeader2)) {
                return 0;
            }
            return sectionHeader2.ExtendedSize;
        }

        return size;
    }

    return 0;
}

USTATUS parseSections(ParserContext & context, const UByteArray & sections, const UModelIndex & index,
                      const bool probe, const UINT32 areaOffset)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    if (!probe && context.nestedTooDeep(index))
        return U_SUCCESS;

    // Search for and parse all sections. They may be in a part of the body only, which a brute-force search found,
    // and are at their offset from the start of the item then too
    UINT32 fileBodySize = (UINT32)sections.size();
    UINT32 fileHeaderSize = model->headerSize(index) + areaOffset;
    UINT32 sectionOffset = 0;
    const int firstRow = model->rowCount(index);
    USTATUS result = U_SUCCESS;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(context, index, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Iterate over sections. Those of a file in older Phoenix firmware follow each other without alignment
    const bool unaligned = isPhoenixFile(model, index);
    UINT32 sectionSize = 0;
    while (sectionOffset < fileBodySize) {
        // Get section size
        sectionSize = getSectionSize(sections, sectionOffset, ffsVersion);

        // Check section size to be sane
        if (sectionSize < sizeof(EFI_COMMON_SECTION_HEADER) || sectionSize > (fileBodySize - sectionOffset)) {
            // Final parsing
            if (!probe) {
                // Add padding to fill the rest of sections
                UByteArray padding = sections.mid(sectionOffset);

                // Add tree item
                UModelIndex dataIndex =
                    model->addItem(fileHeaderSize + sectionOffset, Types::Padding, Subtypes::DataPadding,
                                   UString("Non-UEFI data"), UString(), UString(), UByteArray(), padding,
                                   UByteArray(), Fixed, index);

                // Show message
                context.msgWarning(SectionMessages::NonUefiData, UString("Non-UEFI data found in sections area"),
                                   dataIndex);

                // Exit from parsing loop
                break;
            }
            // Preliminary parsing
            else {
                return U_INVALID_SECTION;
            }
        }

        // Parse section header
        UModelIndex sectionIndex;
        result = parseSectionHeader(context, sections.mid(sectionOffset, sectionSize),
                                    fileHeaderSize + sectionOffset, index, sectionIndex, probe);
        if (result) {
            if (probe)
                return U_INVALID_SECTION;
            context.msgError(SectionMessages::HeaderFailed,
                             UString("Section header parsing failed with error ") + errorCodeToUString(result),
                             index);
            // Keep the bytes of a section that failed to parse in the tree, and continue after it as before
            if (!sectionIndex.isValid()) {
                sectionIndex =
                    model->addItem(fileHeaderSize + sectionOffset, Types::Padding, Subtypes::DataPadding,
                                   UString("Non-UEFI data"), UString(), UString(), UByteArray(),
                                   sections.mid(sectionOffset, sectionSize), UByteArray(), Fixed, index);
            }
        }

        // Move to next section
        sectionOffset += sectionSize;
        if (unaligned)
            continue;

        if (!probe) {
            // Check for alignment bytes after the current section
            // Sections must be aligned to 4 bytes boundary inside the FFS file
            // The alignment byte should be equal to 0x00 regardless of erasePolarity
            UINT32 numAlignmentBytes = ALIGN4(sectionOffset) - sectionOffset;

            // We might be at the very end of the file, need a check for it
            if (fileBodySize < sectionOffset + numAlignmentBytes) {
                numAlignmentBytes = fileBodySize - sectionOffset;
            }

            if (numAlignmentBytes > 0) {
                UByteArray alignmentBytes = sections.mid(sectionOffset, numAlignmentBytes);
                // Check alignment bytes to be sane
                if (!isUniformByte(alignmentBytes, 0x00)) {
                    context.msgWarning(
                        SectionMessages::AlignmentBytesUnexpected,
                        UString("Unexpected bytes found in section alignment area, should all be 00h"),
                        sectionIndex);
                    context.addPin(sectionIndex, PinReasons::NotUnderstood, NotUnderstoodCauses::AlignmentBytes);

                    // Add unexpected alignment bytes to tree item info
                    UString info;
                    for (UINT32 i = 0; i < numAlignmentBytes; i++) {
                        info += usprintf(i ? " %02X" : "%02X", (UINT8)alignmentBytes.at(i));
                    }
                    model->addInfoLine(sectionIndex, UString("Alignment bytes: ") + info);
                }

                // Store alignment bytes for upholding parsing pre/post-conditions (aka "every byte is
                // accounted for")
                model->setAlignmentBytes(sectionIndex, alignmentBytes);
            }
        }

        // Adjust sectionOffset
        sectionOffset = ALIGN4(sectionOffset);
    }

    // Bytes after the last section up to a 4-byte boundary are kept as its alignment bytes. Encapsulated data
    // often pads its last section that way, while files seldom do, and both kinds share a volume, so a record
    // keeps the choice of each parent for the builder instead of one rule per volume
    // Only a padding that reaches a 4-byte boundary at the end of the container shows that choice
    if (!probe
        && !unaligned
        && areaOffset == 0
        && sectionOffset == fileBodySize
        && model->rowCount(index) > firstRow) {
        const UModelIndex lastIndex = model->index(model->rowCount(index) - 1, 0, index);
        if (model->type(lastIndex) == Types::Section && !model->hasEmptyAlignmentBytes(lastIndex)) {
            LAST_SECTION_PADDING_RECORD paddingRecord = { };
            paddingRecord.alignment = 4;
            model->addRecord(index, paddingRecord);
        }
    }

    // Parse bodies, will be skipped if probing
    for (int i = firstRow; i < model->rowCount(index); i++) {
        UModelIndex current = index.model()->index(i, 0, index);

        switch (model->type(current)) {
            case Types::Section: parseSectionBody(context, current); break;
            case Types::Padding:
                // No parsing required
                break;
            default: return U_UNKNOWN_ITEM_TYPE;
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
    TreeModel* model = context.model;
    // Check sanity
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!ByteReader(section).read(0, sectionHeader)) {
        return U_INVALID_SECTION;
    }

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(context, parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields
    UINT32 headerSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        headerSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    UINT8 type = sectionHeader.Type;

    // Check sanity again
    if ((UINT32)section.size() < headerSize) {
        return U_INVALID_SECTION;
    }

    UByteArray header = section.left(headerSize);
    UByteArray body = section.mid(headerSize);

    // Get info
    UString name = sectionTypeToUString(type) + UString(" section");
    UString info = usprintf("Type: %02Xh", type);

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, type, name, UString(), info, header, body,
                               UByteArray(), Movable, parent);
    }

    return U_SUCCESS;
}

USTATUS parseCompressedSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                     const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    // Check sanity
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(0, sectionHeader))
        return U_INVALID_SECTION;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(context, parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields, which follow a longer common header in a section with an extended size
    UINT32 commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    EFI_COMPRESSION_SECTION compressedSectionHeader;
    UINT32 headerSize = commonHeaderSize + sizeof(EFI_COMPRESSION_SECTION);
    UINT64 sectionEnd = section.size();
    if (isPhoenixFile(model, parent)) {
        // Older Phoenix firmware has the compressed stream right here, which states both sizes. It can keep some
        // room behind it, such as for another logo
        TIANO_STREAM_HEADER streamHeader;
        if (!reader.read(commonHeaderSize, streamHeader))
            return U_INVALID_SECTION;
        compressedSectionHeader.CompressionType = EFI_STANDARD_COMPRESSION;
        compressedSectionHeader.UncompressedLength = streamHeader.UnpackedSize;
        headerSize = commonHeaderSize;
        sectionEnd = std::min(sectionEnd, (UINT64)headerSize + sizeof(streamHeader) + streamHeader.PackedSize);
    }
    else if (!reader.read(commonHeaderSize, compressedSectionHeader))
        return U_INVALID_SECTION;
    const UINT8 compressionType = compressedSectionHeader.CompressionType;
    const UINT32 uncompressedLength = compressedSectionHeader.UncompressedLength;

    UByteArray header = section.left(headerSize);
    UByteArray body = section.mid(headerSize, (int)(sectionEnd - headerSize));
    UByteArray tail = section.mid((int)sectionEnd);

    // Get info
    UString name = sectionTypeToUString(sectionHeader.Type) + UString(" section");
    UString info = usprintf("Type: %02Xh\nCompression type: %02Xh\nDecompressed size: %Xh (%u)",
                            sectionHeader.Type, compressionType, uncompressedLength, uncompressedLength);

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, sectionHeader.Type, name, UString(), info, header,
                               body, tail, Movable, parent);

        // Add the section's record
        COMPRESSED_SECTION_RECORD sectionRecord = { };
        sectionRecord.compressionType = compressionType;
        sectionRecord.uncompressedSize = uncompressedLength;
        model->addRecord(index, sectionRecord);
    }

    return U_SUCCESS;
}

// A section signed with RSA2048/SHA256 keeps a PKCS#1 v1.5 signature with SHA-256 of all that follows the
// certificate, made with the key in the certificate and the exponent 65537. Key and signature are big-endian. A
// section built with room for a signature that was never made keeps erased bytes there
static UString rsa2048Sha256SectionSignature(const EFI_CERT_BLOCK_RSA2048_SHA256 & certificate,
                                             const UByteArray & signedData)
{
    ItemInfo info;
    const UByteArray signature(reinterpret_cast<const char*>(certificate.Signature),
                               sizeof(certificate.Signature));
    const bool erased = signature == UByteArray(sizeof(certificate.Signature), '\x00')
        || signature == UByteArray(sizeof(certificate.Signature), '\xFF');
    if (erased) {
        info.text("Signature", UString("not set"));
        return info.below();
    }
    const UByteArray hashType(reinterpret_cast<const char*>(&certificate.HashType), sizeof(EFI_GUID));
    if (hashType != EFI_HASH_ALGORITHM_SHA256_GUID) {
        info.notVerified("Signature", "its hash isn't SHA-256");
        return info.below();
    }
    if (signedData.isEmpty()) {
        info.notVerified("Signature", "the section holds no data");
        return info.below();
    }
    const rsa_signature_check check =
        rsa_check_signature(certificate.PublicKey, sizeof(certificate.PublicKey), RSA2048_SHA256_SECTION_EXPONENT,
                            certificate.Signature, sizeof(certificate.Signature), TCG_SIGNATURE_SCHEME_ID_RSASSA,
                            TCG_HASH_ALGORITHM_ID_SHA256, reinterpret_cast<const UINT8*>(signedData.constData()),
                            (UINT32)signedData.size());
    if (check == RSA_SIGNATURE_NOT_SUPPORTED)
        info.notVerified("Signature", "the key isn't supported");
    else
        info.result("Signature", check == RSA_SIGNATURE_VALID);
    return info.below();
}

USTATUS parseGuidedSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                 const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    // Check sanity
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(0, sectionHeader))
        return U_INVALID_SECTION;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(context, parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields, which follow a longer common header in a section with an extended size
    UINT32 commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    EFI_GUID_DEFINED_SECTION guidDefinedSectionHeader;
    if (!reader.read(commonHeaderSize, guidDefinedSectionHeader))
        return U_INVALID_SECTION;
    const UINT32 headerSize = commonHeaderSize + sizeof(EFI_GUID_DEFINED_SECTION);
    const EFI_GUID guid = guidDefinedSectionHeader.SectionDefinitionGuid;
    UINT32 dataOffset = guidDefinedSectionHeader.DataOffset;
    const UINT16 attributes = guidDefinedSectionHeader.Attributes;

    // Check sanity again
    if ((UINT32)section.size() < dataOffset)
        return U_INVALID_SECTION;

    // Check for special GUIDed sections
    UString additionalInfo;
    UByteArray baGuid(reinterpret_cast<const char*>(&guid), sizeof(EFI_GUID));
    bool msgSignedSectionFound = false;
    bool msgNoAuthStatusAttribute = false;
    bool msgNoProcessingRequiredAttributeCompressed = false;
    bool msgNoProcessingRequiredAttributeSigned = false;
    bool msgUnexpectedSignedDataOffset = false;
    bool msgInvalidCrc = false;
    bool msgUnknownCertType = false;
    bool msgUnknownCertSubtype = false;
    bool msgProcessingRequiredAttributeOnUnknownGuidedSection = false;
    UString leakedKey;
    bool msgInvalidCompressedSize = false;
    if (baGuid == EFI_GUIDED_SECTION_CRC32) {
        if ((attributes & EFI_GUIDED_SECTION_AUTH_STATUS_VALID)
            == 0) { // Check that AuthStatusValid attribute is set on compressed GUIDed sections
            msgNoAuthStatusAttribute = true;
        }

        UINT32 crc = 0;
        if (!reader.read(headerSize, crc))
            return U_INVALID_SECTION;

        additionalInfo += UString("\nChecksum type: CRC32");
        // Calculate CRC32 of section data
        UINT32 calculated = (UINT32)crc32(0, reinterpret_cast<const UINT8*>(section.constData()) + dataOffset,
                                          (uInt)(section.size() - dataOffset));
        if (crc == calculated) {
            additionalInfo += usprintf("\nChecksum: %08Xh, valid", crc);
        }
        else {
            additionalInfo += usprintf("\nChecksum: %08Xh, invalid, should be %08Xh", crc, calculated);
            msgInvalidCrc = true;
        }
        // No need to change dataOffset here
    }
    else if (baGuid == EFI_GUIDED_SECTION_LZMA
             || baGuid == EFI_GUIDED_SECTION_LZMA_HP
             || baGuid == EFI_GUIDED_SECTION_LZMA_MS
             || baGuid == EFI_GUIDED_SECTION_LZMAF86
             || baGuid == EFI_GUIDED_SECTION_TIANO
             || baGuid == EFI_GUIDED_SECTION_GZIP) {
        if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED)
            == 0) { // Check that ProcessingRequired attribute is set on compressed GUIDed sections
            msgNoProcessingRequiredAttributeCompressed = true;
        }
        // No need to change dataOffset here
    }
    else if (baGuid == EFI_GUIDED_SECTION_ZLIB_AMD) {
        if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED)
            == 0) { // Check that ProcessingRequired attribute is set on compressed GUIDed sections
            msgNoProcessingRequiredAttributeCompressed = true;
        }

        EFI_AMD_ZLIB_SECTION_HEADER amdZlibSectionHeader;
        if (!reader.read(headerSize, amdZlibSectionHeader))
            return U_INVALID_SECTION;

        // Check the compressed size to be sane
        if ((UINT32)section.size()
            != headerSize + sizeof(EFI_AMD_ZLIB_SECTION_HEADER) + amdZlibSectionHeader.CompressedSize) {
            msgInvalidCompressedSize = true;
        }

        // Adjust dataOffset
        dataOffset += sizeof(EFI_AMD_ZLIB_SECTION_HEADER);
    }
    else if (baGuid == EFI_GUIDED_SECTION_BROTLI) {
        if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED)
            == 0) { // Check that ProcessingRequired attribute is set on compressed GUIDed sections
            msgNoProcessingRequiredAttributeCompressed = true;
        }

        if ((UINT32)section.size() < headerSize + sizeof(EFI_BROTLI_SECTION_HEADER))
            return U_INVALID_SECTION;

        // Adjust dataOffset
        dataOffset += sizeof(EFI_BROTLI_SECTION_HEADER);
    }
    else if (baGuid == EFI_CERT_TYPE_RSA2048_SHA256_GUID) {
        if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED)
            == 0) { // Check that ProcessingRequired attribute is set on signed GUIDed sections
            msgNoProcessingRequiredAttributeSigned = true;
        }

        // Get certificate type and length
        const UINT32 certificateEnd = headerSize + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256);
        if ((UINT32)section.size() < certificateEnd)
            return U_INVALID_SECTION;

        // The data follows the certificate block, where the extraction handler reads it. DataOffset points
        // at the block when ProcessingRequired is set, and past it otherwise, for cores without a handler
        msgUnexpectedSignedDataOffset = (dataOffset != headerSize && dataOffset != certificateEnd);
        dataOffset = certificateEnd;
        additionalInfo += UString("\nCertificate type: RSA2048/SHA256");
        msgSignedSectionFound = true;

        EFI_CERT_BLOCK_RSA2048_SHA256 certificate;
        if (reader.read(headerSize, certificate)) {
            leakedKey = leakedKeyLookup(rsa2048PublicKeyPem(certificate.PublicKey));
            additionalInfo += rsa2048Sha256SectionSignature(certificate, section.mid(certificateEnd));
        }
    }
    else if (baGuid == EFI_FIRMWARE_CONTENTS_SIGNED_GUID) {
        if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED)
            == 0) { // Check that ProcessingRequired attribute is set on signed GUIDed sections
            msgNoProcessingRequiredAttributeSigned = true;
        }

        // Get certificate type and length
        WIN_CERTIFICATE winCertificate;
        if (!reader.read(headerSize, winCertificate))
            return U_INVALID_SECTION;
        UINT32 certLength = winCertificate.Length;
        UINT16 certType = winCertificate.CertificateType;

        // The data follows the certificate, which DataOffset points at or past, as in RSA2048/SHA256 sections.
        // The certificate length comes from the image, so the sum is checked in 64 bits
        if ((UINT64)headerSize + certLength > (UINT64)section.size())
            return U_INVALID_SECTION;
        msgUnexpectedSignedDataOffset = (dataOffset != headerSize && dataOffset != headerSize + certLength);
        dataOffset = headerSize + certLength;

        // Check certificate type
        if (certType == WIN_CERT_TYPE_EFI_GUID) {
            additionalInfo += UString("\nCertificate type: UEFI");

            // Get certificate GUID
            WIN_CERTIFICATE_UEFI_GUID winCertificateUefiGuid;
            if (!reader.read(headerSize, winCertificateUefiGuid))
                return U_INVALID_SECTION;
            UByteArray certTypeGuid(reinterpret_cast<const char*>(&winCertificateUefiGuid.CertType),
                                    sizeof(EFI_GUID));

            if (certTypeGuid == EFI_CERT_TYPE_RSA2048_SHA256_GUID) {
                additionalInfo += UString("\nCertificate subtype: RSA2048/SHA256");

                EFI_CERT_BLOCK_RSA2048_SHA256 certificate;
                if (certLength >= sizeof(WIN_CERTIFICATE_UEFI_GUID) + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256)
                    && reader.read(headerSize + sizeof(WIN_CERTIFICATE_UEFI_GUID), certificate))
                    leakedKey = leakedKeyLookup(rsa2048PublicKeyPem(certificate.PublicKey));
            }
            else {
                ItemInfo subtypeInfo;
                subtypeInfo.phrases("Certificate subtype",
                                    UString("unknown, GUID ") + guidToUString(winCertificateUefiGuid.CertType));
                additionalInfo += subtypeInfo.below();
                msgUnknownCertSubtype = true;
            }
        }
        else {
            additionalInfo += usprintf("\nCertificate type: unknown (%04Xh)", certType);
            msgUnknownCertType = true;
        }
        msgSignedSectionFound = true;
    }
    // Check that ProcessingRequired attribute is not set on GUIDed sections with unknown GUID
    else if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED) == EFI_GUIDED_SECTION_PROCESSING_REQUIRED) {
        msgProcessingRequiredAttributeOnUnknownGuidedSection = true;
    }
    if (!leakedKey.isEmpty())
        additionalInfo += leakedKeyInfo("Signing key is leaked", leakedKey);

    UByteArray header = section.left(dataOffset);
    UByteArray body = section.mid(dataOffset);

    // Get info
    UString name = guidToUString(guid);
    UString info = UString("Section GUID: ")
        + guidToUString(guid, false)
        + usprintf("\nType: %02Xh\nAttributes: %04Xh", sectionHeader.Type, attributes);

    // Append additional info
    info += additionalInfo;

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, sectionHeader.Type, name, UString(), info, header,
                               body, UByteArray(), Movable, parent);

        // Add the section's record
        GUIDED_SECTION_RECORD sectionRecord = { };
        sectionRecord.guid = guid;
        model->addRecord(index, sectionRecord);

        // Show messages
        if (msgSignedSectionFound)
            context.msgInfo(SectionMessages::GuidedSigned,
                            UString("GUIDed section signature may become invalid after modification"), index);
        if (!leakedKey.isEmpty()) {
            context.msgWarning(SectionMessages::GuidedKeyLeaked,
                               UString("GUIDed section is signed with a leaked key (")
                                   + leakedKey
                                   + UString("), anyone can sign a modified one"),
                               index);
        }
        if (msgNoAuthStatusAttribute)
            context.msgWarning(SectionMessages::Crc32WithoutAuthStatus,
                               UString("CRC32 GUIDed section without AuthStatusValid attribute"), index);
        if (msgNoProcessingRequiredAttributeCompressed)
            context.msgWarning(SectionMessages::CompressedWithoutProcessing,
                               UString("Compressed GUIDed section without ProcessingRequired attribute"), index);
        if (msgNoProcessingRequiredAttributeSigned)
            context.msgWarning(SectionMessages::SignedWithoutProcessing,
                               UString("Signed GUIDed section without ProcessingRequired attribute"), index);
        if (msgUnexpectedSignedDataOffset)
            context.msgError(
                SectionMessages::SignedDataOffsetInvalid,
                usprintf("Signed GUIDed section data offset %Xh points neither to its certificate nor past it",
                         guidDefinedSectionHeader.DataOffset),
                index);
        if (msgInvalidCrc)
            context.msgError(SectionMessages::Crc32Invalid, UString("CRC32 GUIDed section with invalid checksum"),
                             index);
        if (msgUnknownCertType)
            context.msgWarning(SectionMessages::CertificateTypeUnknown,
                               UString("Signed GUIDed section with unknown certificate type"), index);
        if (msgUnknownCertSubtype)
            context.msgWarning(SectionMessages::CertificateSubtypeUnknown,
                               UString("Signed GUIDed section with unknown certificate subtype"), index);
        if (msgProcessingRequiredAttributeOnUnknownGuidedSection)
            context.msgWarning(SectionMessages::UnknownGuidNeedsProcessing,
                               UString("Processing required bit set for GUIDed section with unknown GUID"), index);
        if (msgInvalidCompressedSize)
            context.msgError(SectionMessages::AmdZlibSizeInvalid,
                             UString("AMD Zlib-compressed section with invalid compressed size"), index);
    }

    return U_SUCCESS;
}

USTATUS parseFreeformGuidedSectionHeader(ParserContext & context, const UByteArray & section,
                                         const UINT32 localOffset, const UModelIndex & parent, UModelIndex & index,
                                         const bool probe)
{
    TreeModel* model = context.model;
    // Check sanity
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(0, sectionHeader))
        return U_INVALID_SECTION;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(context, parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields, which follow a longer common header in a section with an extended size
    UINT32 commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    EFI_FREEFORM_SUBTYPE_GUID_SECTION fsgSectionHeader;
    if (!reader.read(commonHeaderSize, fsgSectionHeader))
        return U_INVALID_SECTION;
    const UINT32 headerSize = commonHeaderSize + sizeof(EFI_FREEFORM_SUBTYPE_GUID_SECTION);
    const EFI_GUID guid = fsgSectionHeader.SubTypeGuid;
    const UINT8 type = sectionHeader.Type;

    UByteArray header = section.left(headerSize);
    UByteArray body = section.mid(headerSize);

    // Get info
    UString name = sectionTypeToUString(type) + (" section");
    UString info = usprintf("Type: %02Xh\nSubtype GUID: ", type) + guidToUString(guid, false);

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, type, name, UString(), info, header, body,
                               UByteArray(), Movable, parent);

        // Add the section's record
        FREEFORM_GUIDED_SECTION_RECORD sectionRecord = { };
        sectionRecord.guid = guid;
        model->addRecord(index, sectionRecord);

        // Rename section
        model->setName(index, guidToUString(guid));
    }

    return U_SUCCESS;
}

USTATUS parseVersionSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                  const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    // Check sanity
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(0, sectionHeader))
        return U_INVALID_SECTION;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(context, parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields, which follow a longer common header in a section with an extended size
    UINT32 commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    EFI_VERSION_SECTION versionHeader;
    if (!reader.read(commonHeaderSize, versionHeader))
        return U_INVALID_SECTION;
    const UINT32 headerSize = commonHeaderSize + sizeof(EFI_VERSION_SECTION);
    const UINT16 buildNumber = versionHeader.BuildNumber;
    const UINT8 type = sectionHeader.Type;

    UByteArray header = section.left(headerSize);
    UByteArray body = section.mid(headerSize);

    // Get info
    UString name = sectionTypeToUString(type) + (" section");
    UString info = usprintf("Type: %02Xh\nBuild number: %u", type, buildNumber);

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, type, name, UString(), info, header, body,
                               UByteArray(), Movable, parent);
    }

    return U_SUCCESS;
}

USTATUS parsePostcodeSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                   const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    TreeModel* model = context.model;
    // Check sanity
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(0, sectionHeader))
        return U_INVALID_SECTION;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(context, parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields, which follow a longer common header in a section with an extended size
    UINT32 commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    POSTCODE_SECTION postcodeHeader;
    if (!reader.read(commonHeaderSize, postcodeHeader))
        return U_INVALID_SECTION;
    const UINT32 headerSize = commonHeaderSize + sizeof(POSTCODE_SECTION);
    const UINT32 postCode = postcodeHeader.Postcode;
    const UINT8 type = sectionHeader.Type;

    UByteArray header = section.left(headerSize);
    UByteArray body = section.mid(headerSize);

    // Get info
    UString name = sectionTypeToUString(type) + (" section");
    UString info = usprintf("Type: %02Xh\nPostcode: %Xh", type, postCode);

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, sectionHeader.Type, name, UString(), info, header,
                               body, UByteArray(), Movable, parent);
    }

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
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE: return context.parseRawArea(index);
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
    // UEFIFind's default mode parses UEFI PI and what leads to it, so it searches the body for volumes only
    if (!context.nonPiParsing)
        return context.parseRawArea(index);

    // The GUID is the last field of the header, whose size depends on the size of the section
    const UByteArray subtypeGuid = model->header(index).right(sizeof(EFI_GUID));
    if (subtypeGuid == AMI_ROM_LAYOUT_SECTION_GUID && parseAmiOlderRomLayout(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (subtypeGuid == AMI_CAPSULE_HEADER_SECTION_GUID && parseAmiCapsuleHeader(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (subtypeGuid == SMBIOS_STATIC_DATA_SECTION_GUID && parseSmbiosTable(context, index) == U_SUCCESS)
        return U_SUCCESS;
    // AMI's store of option ROMs keeps a UEFI driver in a section of this kind as a bare executable, without an
    // option ROM around it. It is shown like one in a raw section, and the section keeps its GUID as its name
    if (parsePeImageSectionBody(context, index, true) == U_SUCCESS)
        return U_SUCCESS;
    return context.parseRawArea(index);
}

USTATUS parseCompressedSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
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

    // Decompress section. The sections before it tell the format if its own data leave it open
    UINT8 algorithm = context.imageState.standardCompression;
    UINT32 dictionarySize = 0;
    UByteArray decompressed;
    const char* damage = NULL;
    USTATUS result =
        decompress(model->body(index), compressionType, algorithm, dictionarySize, decompressed, &damage);
    if (result) {
        context.msgError(SectionMessages::CompressedUnpackFailed,
                         UString("Decompression failed with error ") + errorCodeToUString(result), index);
        return U_SUCCESS;
    }
    if (compressionType == EFI_STANDARD_COMPRESSION && !damage)
        context.imageState.standardCompression = algorithm;

    // Check reported uncompressed size
    const bool sizeDiffers = uncompressedSize != (UINT32)decompressed.size();
    if (damage) {
        context.msgError(SectionMessages::CompressedDataDamaged,
                         usprintf("Compressed data is damaged: %s", damage), index);
    }
    else if (sizeDiffers) {
        context.msgError(SectionMessages::CompressedSizeDiffers,
                         usprintf("Decompressed size stored in header %Xh (%u) differs from actual %Xh (%u)",
                                  uncompressedSize, uncompressedSize, (UINT32)decompressed.size(),
                                  (UINT32)decompressed.size()),
                         index);
    }
    if (sizeDiffers) {
        model->addInfo(index,
                       usprintf("\nActual decompressed size: %Xh (%u)", (UINT32)decompressed.size(),
                                (UINT32)decompressed.size()));
    }

    // Add info
    model->addInfo(index, UString("\nCompression algorithm: ") + compressionTypeToUString(algorithm));
    const bool isLzma = algorithm == COMPRESSION_ALGORITHM_LZMA
        || algorithm == COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY
        || algorithm == COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE;
    if (isLzma)
        model->addInfo(index, usprintf("\nLZMA dictionary size: %Xh", dictionarySize));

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
    if (context.parseHpBootBlockSection(index))
        return U_SUCCESS;
    return parseSections(context, decompressed, index);
}

USTATUS parseGuidedSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Obtain required information from the section's record
    EFI_GUID guid = { 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0 } };
    GUIDED_SECTION_RECORD sectionRecord;
    if (model->record(index, sectionRecord)) {
        guid = sectionRecord.guid;
    }

    // Check if section requires processing
    UByteArray processed = model->body(index);
    UString info;
    bool parseCurrentSection = true;
    UINT8 algorithm = COMPRESSION_ALGORITHM_NONE;
    UINT32 dictionarySize = 0;
    UByteArray baGuid = UByteArray(reinterpret_cast<const char*>(&guid), sizeof(EFI_GUID));
    // Tiano compressed section
    if (baGuid == EFI_GUIDED_SECTION_TIANO) {
        const char* damage = NULL;
        algorithm = COMPRESSION_ALGORITHM_TIANO;
        USTATUS result = decompress(model->body(index), EFI_STANDARD_COMPRESSION, algorithm, dictionarySize,
                                    processed, &damage);
        if (result) {
            context.msgError(SectionMessages::TianoUnpackFailed,
                             UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }
        if (damage) {
            context.msgError(SectionMessages::TianoDataDamaged, usprintf("Compressed data is damaged: %s", damage),
                             index);
        }

        info = UString("\nCompression algorithm: ")
            + compressionTypeToUString(algorithm)
            + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size());
    }
    // LZMA compressed section
    else if (baGuid == EFI_GUIDED_SECTION_LZMA
             || baGuid == EFI_GUIDED_SECTION_LZMA_HP
             || baGuid == EFI_GUIDED_SECTION_LZMA_MS) {
        USTATUS result =
            decompress(model->body(index), EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize, processed);
        if (result) {
            context.msgError(SectionMessages::LzmaUnpackFailed,
                             UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        if (algorithm == COMPRESSION_ALGORITHM_LZMA) {
            info = UString("\nCompression algorithm: LZMA")
                + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size())
                + usprintf("\nLZMA dictionary size: %Xh", dictionarySize);
        }
        else {
            info = UString("\nCompression algorithm: unknown");
            parseCurrentSection = false;
        }
    }
    // LZMAF86 compressed section
    else if (baGuid == EFI_GUIDED_SECTION_LZMAF86) {
        USTATUS result = decompress(model->body(index), EFI_CUSTOMIZED_COMPRESSION_LZMAF86, algorithm,
                                    dictionarySize, processed);
        if (result) {
            context.msgError(SectionMessages::Lzmaf86UnpackFailed,
                             UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        if (algorithm == COMPRESSION_ALGORITHM_LZMAF86) {
            info = UString("\nCompression algorithm: LZMAF86")
                + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size())
                + usprintf("\nLZMA dictionary size: %Xh", dictionarySize);
        }
        else {
            info = UString("\nCompression algorithm: unknown");
            parseCurrentSection = false;
        }
    }
    // GZip compressed section
    else if (baGuid == EFI_GUIDED_SECTION_GZIP) {
        USTATUS result = gzipDecompress(model->body(index), processed);
        if (result) {
            context.msgError(SectionMessages::GzipUnpackFailed,
                             UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        algorithm = COMPRESSION_ALGORITHM_GZIP;
        info = UString("\nCompression algorithm: GZip")
            + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size());
    }
    // Zlib compressed section
    else if (baGuid == EFI_GUIDED_SECTION_ZLIB_AMD) {
        USTATUS result = zlibDecompress(model->body(index), processed);
        if (result) {
            context.msgError(SectionMessages::ZlibUnpackFailed,
                             UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        algorithm = COMPRESSION_ALGORITHM_ZLIB;
        info = UString("\nCompression algorithm: Zlib")
            + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size());
    }
    // Brotli compressed section
    else if (baGuid == EFI_GUIDED_SECTION_BROTLI) {
        USTATUS result = brotliDecompress(model->body(index), processed);
        if (result) {
            context.msgError(SectionMessages::BrotliUnpackFailed,
                             UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        algorithm = COMPRESSION_ALGORITHM_BROTLI;
        info = UString("\nCompression algorithm: Brotli")
            + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size());
    }

    // Add info
    model->addInfo(index, info);

    // Keep what the decompression found as a record of its own, beside the facts of the section header
    GUIDED_SECTION_BODY_RECORD bodyRecord = { };
    bodyRecord.dictionarySize = dictionarySize;
    model->addRecord(index, bodyRecord);

    // Set compression data, an item without uncompressed data can't be a compression boundary
    if (algorithm != COMPRESSION_ALGORITHM_NONE && processed.isEmpty()) {
        context.msgError(SectionMessages::GuidedDataEmpty, UString("Decompressed data is empty"), index);
    }
    else if (algorithm != COMPRESSION_ALGORITHM_NONE) {
        model->setUncompressedData(index, processed);
        model->setCompressed(index, true);
        context.addPspDecompression(index);
    }

    if (!parseCurrentSection) {
        context.msgError(SectionMessages::GuidedNotProcessed, UString("GUID defined section can not be processed"),
                         index);
        return U_SUCCESS;
    }

    if (model->compressed(index) && context.parseHpBootBlockSection(index))
        return U_SUCCESS;
    return parseSections(context, processed, index, false);
}

USTATUS parseVersionSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Add info
    UByteArray body = model->body(index);
    model->addInfo(index, UString("\nVersion string: ") + uFromUcs2(body.constData(), body.size()));

    return U_SUCCESS;
}

USTATUS parseUiSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    const auto body = model->body(index);
    UString text = uFromUcs2(body.constData(), body.size());

    // Add info
    model->addInfo(index, UString("\nText: ") + text);

    // Rename parent file
    model->setText(model->findParentOfType(index, Types::File), text);

    return U_SUCCESS;
}

USTATUS parseAprioriRawSection(ParserContext & context, const UByteArray & body, UString & parsed)
{
    // Sanity check
    if (body.size() % sizeof(EFI_GUID)) {
        context.msgError(SectionMessages::AprioriSizeInvalid,
                         UString("Apriori file has size that is not a multiple of 16"));
    }
    parsed.clear();
    std::vector<EFI_GUID> guids;
    if (ByteReader(body).readArray(0, body.size() / sizeof(EFI_GUID), guids)) {
        for (size_t i = 0; i < guids.size(); i++)
            parsed += "\n" + guidToUString(guids[i]);
    }

    return U_SUCCESS;
}

USTATUS parseRawSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Check for apriori file
    UModelIndex parentFile = model->findParentOfType(index, Types::File);
    if (!parentFile.isValid())
        return U_INVALID_RAW_AREA;

    // Get the parent file's GUID
    UByteArray parentFileGuid(model->header(parentFile).constData(), sizeof(EFI_GUID));

    // The firmware accepts capsules signed with the key in an AMI key file, or with keys it signs. The section is
    // then parsed as before, as nothing else is known about it
    if (context.nonPiParsing && parentFileGuid == AMI_FW_KEY_FILE_GUID) {
        const UByteArray key = model->body(index);
        const UString leakedKey = key.size() == 256
            ? leakedKeyLookup(rsa2048PublicKeyPem(reinterpret_cast<const UINT8*>(key.constData())))
            : UString();
        if (!leakedKey.isEmpty()) {
            model->addInfo(index, leakedKeyInfo("Key is leaked", leakedKey));
            context.msgWarning(AmiMessages::FirmwareKeyLeaked,
                               UString("AMI firmware key is leaked (")
                                   + leakedKey
                                   + UString("), anyone can sign capsules this firmware accepts"),
                               index);
        }
    }

    // Apple describes the firmware in a text of this file: its model, version and build date. In some firmware the
    // text is only a line break, which says nothing
    if (context.nonPiParsing && parentFileGuid == EFI_APPLE_ROM_INFO_FILE_GUID) {
        const UByteArray body = model->body(index);
        const UString romInformation = uFromLatin1(body.constData(), (size_t)body.size());
        if (romInformation.isEmpty() || romInformation == UString("\n"))
            return U_SUCCESS;

        const UString text = UString("Apple ROM information:\n") + romInformation;
        model->addInfoLine(index, text);
        model->addInfoLine(parentFile, text);
        return U_SUCCESS;
    }

    if (parentFileGuid == EFI_PEI_APRIORI_FILE_GUID) { // PEI apriori file
        // Set parent file text
        model->setText(parentFile, UString("PEI apriori file"));
        // Parse apriori file list
        UString str;
        USTATUS result = parseAprioriRawSection(context, model->body(index), str);
        if (!result && !str.isEmpty())
            model->addInfo(index, UString("\nFile list:") + str);
        return result;
    }
    else if (parentFileGuid == EFI_DXE_APRIORI_FILE_GUID) { // DXE apriori file
        // Rename parent file
        model->setText(parentFile, UString("DXE apriori file"));
        // Parse apriori file list
        UString str;
        USTATUS result = parseAprioriRawSection(context, model->body(index), str);
        if (!result && !str.isEmpty())
            model->addInfo(index, UString("\nFile list:") + str);
        return result;
    }

    // UEFIFind's default mode parses UEFI PI and what leads to it. Of raw sections, PI knows only apriori files,
    // so the others are searched for volumes only, which it then looks for
    if (!context.nonPiParsing)
        return context.parseRawArea(index);

    if (parentFileGuid == NVRAM_NVAR_EXTERNAL_DEFAULTS_FILE_GUID) { // AMI NVRAM external defaults
        // Rename parent file
        model->setText(parentFile, UString("NVRAM external defaults"));
        // Parse NVAR area
        return context.parseNvarStore(index);
    }
    else if (parentFileGuid == PHOENIX_EVSA_FILE_GUID) { // Phoenix NVRAM external defaults
        // Rename parent file
        model->setText(parentFile, UString("Phoenix NVRAM EVSA"));
        // Parse NVAR area
        return context.parseNvramStores(index);
    }
    else if (isAmiHashFile(parentFileGuid)) {
        return parseAmiHashFile(context, parentFileGuid, index);
    }
    else if (parentFileGuid == PHOENIX_CMOS_MAP_FILE_GUID && parsePhoenixCmosMap(context, index) == U_SUCCESS) {
        return U_SUCCESS;
    }
    const bool hasSettings =
        parentFileGuid == DEFAULT_SETTINGS_FILE_GUID || parentFileGuid == SHORT_DEFAULT_SETTINGS_FILE_GUID;
    if (hasSettings && parseDefaultSettings(context, index) == U_SUCCESS)
        return U_SUCCESS;
    if (addPackageOffsets(context, index))
        return U_SUCCESS;

    // Brute-force mode tries the body as an image once the normal parse is done, which it keeps
    if (context.bruteForce)
        context.bruteForceImageBodies.push_back(index);
    if (parseAmiNvar(context, index, true) == U_SUCCESS) {
        // Rename parent file
        model->setName(index, UString(sectionTypeToUString(EFI_SECTION_RAW) + " section with NVAR store"));
        return U_SUCCESS;
    }
    else if (parsePeImageSectionBody(context, index, true) == U_SUCCESS) {
        // Rename parent file
        model->setName(index, UString(sectionTypeToUString(EFI_SECTION_RAW) + " section with PE32 image"));
        return U_SUCCESS;
    }
    else if (parseTeImageSectionBody(context, index, true) == U_SUCCESS) {
        // Rename parent file
        model->setName(index, UString(sectionTypeToUString(EFI_SECTION_RAW) + " section with TE image"));
        return U_SUCCESS;
    }
    else if (parseAcpiTableBody(context, index) == U_SUCCESS) {
        return U_SUCCESS;
    }

    // Parse as raw area
    return context.parseRawArea(index);
}
