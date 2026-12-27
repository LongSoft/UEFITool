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

// Of the largest header with the fields that all sections of its kind have, and the CRC32 behind them
static const size_t HEADERS_SIZE =
    sizeof(EFI_COMMON_SECTION_HEADER2) + sizeof(EFI_GUID_DEFINED_SECTION) + sizeof(UINT32);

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

// Goes through the sections from one offset up to another, and through those in them
static void findImages(const UByteArray & item, const UINT64 start, const UINT64 end, const FieldFacts & facts,
                       const std::vector<NewSection> & around, std::vector<NewImage> & images)
{
    const ByteReader reader(item);
    UINT64 offset = start;
    while (offset < end) {
        EFI_COMMON_SECTION_HEADER header;
        const UINT32 size = statedSectionSize(reader, offset, facts.ffsVersion, header);
        if (size == 0 || offset + size > end)
            return;
        const UByteArray headers = item.mid((int)offset, (int)HEADERS_SIZE);
        FieldFacts sectionFacts = facts;
        readSectionSizes(headers, sectionFacts);
        const UINT32 inner = innerSectionsOf(headers, facts);
        if (isImageSection(header.Type) && size > sectionFacts.headerSize) {
            const NewImage image = { (UINT32)offset + sectionFacts.headerSize, size - sectionFacts.headerSize,
                                     around };
            images.push_back(image);
        }
        else if (inner != 0 && inner < size && around.size() < MAX_NESTED_SECTIONS) {
            const NewSection section = { (UINT32)offset, size };
            std::vector<NewSection> aroundInner = around;
            aroundInner.push_back(section);
            findImages(item, offset + inner, offset + size, facts, aroundInner, images);
        }
        offset = ALIGN4(offset + size);
    }
}

std::vector<NewImage> imagesInFile(const UByteArray & file, const UINT8 ffsVersion, const UINT8 volumeRevision)
{
    std::vector<NewImage> images;
    FieldFacts facts = { };
    facts.ffsVersion = ffsVersion;
    facts.volumeRevision = volumeRevision;
    readFileSizes(file, facts);
    findImages(file, facts.headerSize, (UINT64)file.size(), facts, std::vector<NewSection>(), images);
    return images;
}

std::vector<NewImage> imagesInSection(const UByteArray & section, const UINT8 ffsVersion)
{
    std::vector<NewImage> images;
    EFI_COMMON_SECTION_HEADER header;
    if (!ByteReader(section).read(0, header))
        return images;
    FieldFacts facts = { };
    facts.ffsVersion = ffsVersion;
    readSectionSizes(section, facts);
    // The header can still state the size of the data that was there before
    const NewSection whole = { 0, (UINT32)section.size() };
    const UINT32 inner = innerSectionsOf(section, facts);
    if (isImageSection(header.Type) && whole.size > facts.headerSize) {
        const NewImage image = { facts.headerSize, whole.size - facts.headerSize, std::vector<NewSection>() };
        images.push_back(image);
    }
    else if (inner != 0) {
        findImages(section, inner, whole.size, facts, std::vector<NewSection>(1, whole), images);
    }
    return images;
}

void putImage(UByteArray & item, const NewImage & image, const UByteArray & bytes, const UINT8 ffsVersion)
{
    item = item.left((int)image.offset) + bytes + item.mid((int)(image.offset + image.size));
    const std::vector<FieldCalculator> fields = sectionFields();
    // The CRC32 of a section covers the headers of those in it, so the innermost comes first
    for (size_t i = image.around.size(); i > 0; i--) {
        const NewSection place = image.around[i - 1];
        UByteArray section = item.mid((int)place.offset, (int)place.size);
        FieldFacts facts = { };
        facts.ffsVersion = ffsVersion;
        readSectionSizes(section, facts);
        for (size_t k = 0; k < fields.size(); k++) {
            DerivedField field = { };
            if (fields[k](section, facts, field))
                writeField(section, field);
        }
        item = item.left((int)place.offset) + section + item.mid((int)(place.offset + place.size));
    }
}
