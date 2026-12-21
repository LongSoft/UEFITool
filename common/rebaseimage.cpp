/* rebaseimage.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "rebaseimage.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "bytereader.h"
#include "formats/uefi/uefi_pe.h"

// A relocation has its kind in the upper four bits, and the place in its page of 1000h bytes in the others
static const UINT32 RELOCATION_KIND_SHIFT = 12;
static const UINT32 RELOCATION_PLACE_MASK = 0x0FFF;

namespace {

// What has to be known of an image to link it for another address
struct ImageLinks {
    UINT64 baseOffset; // Of the image base
    UINT8 baseWidth;
    INT64 toFile; // From an address in the image to the offset in the file
    UINT64 sectionTable;
    UINT32 sectionCount;
    EFI_IMAGE_DATA_DIRECTORY relocations;
};

// The offset and width of an address in the file
typedef std::pair<UINT64, UINT8> Address;

} // namespace

template <typename T>
static bool readOptionalHeader(const ByteReader & reader, const UINT64 offset, ImageLinks & links)
{
    T header;
    if (!reader.read(offset, header))
        return false;
    links.baseOffset = offset + offsetof(T, ImageBase);
    links.baseWidth = sizeof(header.ImageBase);
    if (header.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC)
        links.relocations = header.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC];
    return true;
}

static bool readPeLinks(const ByteReader & reader, ImageLinks & links)
{
    EFI_IMAGE_DOS_HEADER dosHeader;
    if (!reader.read(0, dosHeader))
        return false;
    UINT64 offset = 0;
    if (dosHeader.e_magic == EFI_IMAGE_DOS_SIGNATURE)
        offset = dosHeader.e_lfanew;
    EFI_IMAGE_PE_HEADER peHeader;
    EFI_IMAGE_FILE_HEADER fileHeader;
    LE_UINT16 magic;
    const UINT64 optionalHeader = offset + sizeof(peHeader) + sizeof(fileHeader);
    if (!reader.read(offset, peHeader)
        || peHeader.Signature != EFI_IMAGE_PE_SIGNATURE
        || !reader.read(offset + sizeof(peHeader), fileHeader)
        || !reader.read(optionalHeader, magic))
        return false;
    if (fileHeader.Characteristics & EFI_IMAGE_FILE_RELOCS_STRIPPED)
        return false;
    links.sectionTable = optionalHeader + fileHeader.SizeOfOptionalHeader;
    links.sectionCount = fileHeader.NumberOfSections;
    if (magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC)
        return readOptionalHeader<EFI_IMAGE_OPTIONAL_HEADER64>(reader, optionalHeader, links);
    return magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC
        && readOptionalHeader<EFI_IMAGE_OPTIONAL_HEADER32>(reader, optionalHeader, links);
}

static bool readTeLinks(const ByteReader & reader, ImageLinks & links)
{
    EFI_IMAGE_TE_HEADER header;
    if (!reader.read(0, header) || header.Signature != EFI_IMAGE_TE_SIGNATURE)
        return false;
    links.baseOffset = offsetof(EFI_IMAGE_TE_HEADER, ImageBase);
    links.baseWidth = sizeof(header.ImageBase);
    links.toFile = (INT64)sizeof(header) - header.StrippedSize;
    links.sectionTable = sizeof(header);
    links.sectionCount = header.NumberOfSections;
    links.relocations = header.DataDirectory[EFI_IMAGE_TE_DIRECTORY_ENTRY_BASERELOC];
    // One without a size and an address has lost its relocations
    return links.relocations.Size != 0 || links.relocations.VirtualAddress != 0;
}

// Whether every section with data lies in the file where it does in memory
static bool runsInPlace(const ByteReader & reader, const ImageLinks & links)
{
    for (UINT32 i = 0; i < links.sectionCount; i++) {
        EFI_IMAGE_SECTION_HEADER section;
        if (!reader.read(links.sectionTable + (UINT64)i * sizeof(section), section))
            return false;
        if (section.SizeOfRawData != 0 && section.PointerToRawData != section.VirtualAddress)
            return false;
    }
    return true;
}

// Finds the addresses a block of relocations names. Their place is counted from the start of its page
static bool addAddresses(const ByteReader & reader, const ImageLinks & links, const UINT64 offset,
                         const EFI_IMAGE_BASE_RELOCATION & block, std::vector<Address> & addresses)
{
    for (UINT32 at = sizeof(block); at + sizeof(UINT16) <= block.SizeOfBlock; at += sizeof(UINT16)) {
        LE_UINT16 relocation;
        if (!reader.read(offset + at, relocation))
            return false;
        const UINT32 kind = relocation >> RELOCATION_KIND_SHIFT;
        if (kind == EFI_IMAGE_REL_BASED_ABSOLUTE) // Fills the block up
            continue;
        UINT8 width = sizeof(UINT32);
        if (kind == EFI_IMAGE_REL_BASED_DIR64)
            width = sizeof(UINT64);
        else if (kind != EFI_IMAGE_REL_BASED_HIGHLOW)
            return false;
        const INT64 place = links.toFile + block.VirtualAddress + (relocation & RELOCATION_PLACE_MASK);
        if (place < 0 || !reader.fits((UINT64)place, width))
            return false;
        addresses.push_back(Address((UINT64)place, width));
    }
    return true;
}

static bool findAddresses(const ByteReader & reader, const ImageLinks & links, std::vector<Address> & addresses)
{
    const INT64 start = links.toFile + links.relocations.VirtualAddress;
    if (links.relocations.Size == 0)
        return true;
    if (start < 0 || !reader.fits((UINT64)start, links.relocations.Size))
        return false;
    for (UINT32 position = 0; position < links.relocations.Size;) {
        EFI_IMAGE_BASE_RELOCATION block;
        const UINT32 left = links.relocations.Size - position;
        if (left < sizeof(block) || !reader.read((UINT64)start + position, block))
            return false;
        // Some linkers fill the rest with zeros
        if (block.SizeOfBlock == 0 && block.VirtualAddress == 0)
            return true;
        if (block.SizeOfBlock < sizeof(block) || block.SizeOfBlock > left)
            return false;
        if (!addAddresses(reader, links, (UINT64)start + position, block, addresses))
            return false;
        position += block.SizeOfBlock;
    }
    return true;
}

// An address of 64 bits goes down for a distance that does, which the upper half of 32 bits stands for
static void addDistance(UByteArray & image, const Address & address, const UINT32 distance)
{
    UINT8* const bytes = reinterpret_cast<UINT8*>(image.data()) + address.first;
    UINT64 value = 0;
    for (UINT8 i = 0; i < address.second; i++)
        value |= (UINT64)bytes[i] << (8 * i);
    value += (UINT64)(INT64)(INT32)distance;
    for (UINT8 i = 0; i < address.second; i++)
        bytes[i] = (UINT8)(value >> (8 * i));
}

bool rebaseImage(UByteArray & image, const UINT32 distance)
{
    const ByteReader reader(image);
    ImageLinks links = { };
    std::vector<Address> addresses;
    if (!readTeLinks(reader, links)) {
        links = ImageLinks();
        if (!readPeLinks(reader, links))
            return false;
    }
    if (!runsInPlace(reader, links) || !findAddresses(reader, links, addresses))
        return false;

    // Two relocations at one place would move it twice, and one in the header another field
    std::sort(addresses.begin(), addresses.end());
    const UINT64 headersEnd = links.sectionTable + (UINT64)links.sectionCount * sizeof(EFI_IMAGE_SECTION_HEADER);
    UINT64 lastEnd = headersEnd;
    for (size_t i = 0; i < addresses.size(); i++) {
        if (addresses[i].first < lastEnd)
            return false;
        lastEnd = addresses[i].first + addresses[i].second;
    }

    addDistance(image, Address(links.baseOffset, links.baseWidth), distance);
    for (size_t i = 0; i < addresses.size(); i++)
        addDistance(image, addresses[i], distance);
    return true;
}
