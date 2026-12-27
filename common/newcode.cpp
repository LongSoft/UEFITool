/* newcode.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "newcode.h"

#include "builderfields.h"
#include "bytereader.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "utility.h"

bool canRunInPlace(const UINT8 fileType)
{
    return fileType == EFI_FV_FILETYPE_SECURITY_CORE
        || fileType == EFI_FV_FILETYPE_PEI_CORE
        || fileType == EFI_FV_FILETYPE_PEIM
        || fileType == EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER;
}

static bool isImageSection(const UINT8 type)
{
    return type == EFI_SECTION_PE32 || type == EFI_SECTION_TE;
}

// The size a section states, in version 3 also behind its header. 0 for a section that isn't there as a whole
static UINT32 statedSectionSize(const ByteReader & reader, const UINT64 offset, const UINT8 ffsVersion,
                                EFI_COMMON_SECTION_HEADER & header)
{
    if (!reader.read(offset, header))
        return 0;
    UINT32 size = uint24ToUint32(header.Size);
    EFI_COMMON_SECTION_HEADER2 largeHeader;
    if (size == EFI_SECTION2_IS_USED && ffsVersion == FFS_VERSION_3 && reader.read(offset, largeHeader))
        size = largeHeader.ExtendedSize;
    const bool isWhole = size >= sizeof(header) && reader.fits(offset, size);
    return isWhole ? size : 0;
}

static std::vector<NewImage> imagesFrom(const UByteArray & item, const UINT32 start, FieldFacts facts)
{
    std::vector<NewImage> images;
    const ByteReader reader(item);
    UINT64 offset = start;
    while (offset < (UINT64)item.size()) {
        EFI_COMMON_SECTION_HEADER header;
        const UINT32 size = statedSectionSize(reader, offset, facts.ffsVersion, header);
        if (size == 0)
            break;
        readSectionSizes(item.mid((int)offset, (int)sizeof(EFI_COMMON_SECTION_HEADER2)), facts);
        if (isImageSection(header.Type) && size > facts.headerSize) {
            const NewImage image = { (UINT32)offset + facts.headerSize, size - facts.headerSize };
            images.push_back(image);
        }
        offset = ALIGN4(offset + size);
    }
    return images;
}

std::vector<NewImage> imagesInFile(const UByteArray & file, const UINT8 ffsVersion, const UINT8 volumeRevision)
{
    FieldFacts facts = { };
    facts.ffsVersion = ffsVersion;
    facts.volumeRevision = volumeRevision;
    readFileSizes(file, facts);
    return imagesFrom(file, facts.headerSize, facts);
}

std::vector<NewImage> imagesInSection(const UByteArray & section, const UINT8 ffsVersion)
{
    std::vector<NewImage> images;
    EFI_COMMON_SECTION_HEADER header;
    if (!ByteReader(section).read(0, header) || !isImageSection(header.Type))
        return images;
    FieldFacts facts = { };
    facts.ffsVersion = ffsVersion;
    readSectionSizes(section, facts);
    // The header can still state the size of the data that was there before
    const UINT32 size = (UINT32)section.size();
    if (size > facts.headerSize) {
        const NewImage image = { facts.headerSize, size - facts.headerSize };
        images.push_back(image);
    }
    return images;
}
