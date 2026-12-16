/* uefi_section.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The sections of files.
 */

#ifndef UEFI_SECTION_H
#define UEFI_SECTION_H

#include "../../basetypes.h"
#include "../../messagenumbers.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;
struct RawAreaItem;
struct RawAreaSearch;
struct VolumeEntries;

// An AMI firmware key file holds the modulus of an RSA2048 key alone, big-endian
#define AMI_FIRMWARE_KEY_SIZE 256

namespace SectionMessages {
enum SectionMessage {
    NonUefiData = MessageFormats::Section + 1,
    HeaderFailed = MessageFormats::Section + 2,
    AlignmentBytesUnexpected = MessageFormats::Section + 3,
    TypeUnknown = MessageFormats::Section + 4,
    GuidedSigned = MessageFormats::Section + 5,
    GuidedKeyLeaked = MessageFormats::Section + 6,
    Crc32WithoutAuthStatus = MessageFormats::Section + 7,
    CompressedWithoutProcessing = MessageFormats::Section + 8,
    SignedWithoutProcessing = MessageFormats::Section + 9,
    SignedDataOffsetInvalid = MessageFormats::Section + 10,
    Crc32Invalid = MessageFormats::Section + 11,
    CertificateTypeUnknown = MessageFormats::Section + 12,
    CertificateSubtypeUnknown = MessageFormats::Section + 13,
    UnknownGuidNeedsProcessing = MessageFormats::Section + 14,
    AmdZlibSizeInvalid = MessageFormats::Section + 15,
    CompressedUnpackFailed = MessageFormats::Section + 16,
    CompressedSizeDiffers = MessageFormats::Section + 17,
    CompressedDataDamaged = MessageFormats::Section + 18,
    CompressedDataEmpty = MessageFormats::Section + 19,
    TianoUnpackFailed = MessageFormats::Section + 20,
    TianoDataDamaged = MessageFormats::Section + 21,
    LzmaUnpackFailed = MessageFormats::Section + 22,
    Lzmaf86UnpackFailed = MessageFormats::Section + 23,
    GzipUnpackFailed = MessageFormats::Section + 24,
    ZlibUnpackFailed = MessageFormats::Section + 25,
    BrotliUnpackFailed = MessageFormats::Section + 26,
    GuidedDataEmpty = MessageFormats::Section + 27,
    GuidedNotProcessed = MessageFormats::Section + 28,
    AprioriSizeInvalid = MessageFormats::Section + 29,
};
}

UINT32 getSectionSize(const UByteArray & file, const UINT32 sectionOffset, const UINT8 ffsVersion);
USTATUS parseSections(ParserContext & context, const UByteArray & sections, const UModelIndex & index,
                      const bool probe = false, const UINT32 areaOffset = 0);
USTATUS parseSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                           const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parseCommonSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                 const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parseCompressedSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                     const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parseGuidedSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                 const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parseFreeformGuidedSectionHeader(ParserContext & context, const UByteArray & section,
                                         const UINT32 localOffset, const UModelIndex & parent, UModelIndex & index,
                                         const bool probe = false);
USTATUS parseVersionSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                  const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parsePostcodeSectionHeader(ParserContext & context, const UByteArray & section, const UINT32 localOffset,
                                   const UModelIndex & parent, UModelIndex & index, const bool probe = false);
USTATUS parseSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseFreeformGuidedSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseCompressedSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseGuidedSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseVersionSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseUiSectionBody(ParserContext & context, const UModelIndex & index);
USTATUS parseRawSectionBody(ParserContext & context, const UModelIndex & index);

#endif // UEFI_SECTION_H
