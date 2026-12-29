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
    UINT32 alignment; // Of the address, 0 for none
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
    links.alignment = header.SectionAlignment;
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
    LE_UINT16 magic = { };
    const UINT64 optionalHeader = offset + sizeof(peHeader) + sizeof(fileHeader);
    if (!reader.read(offset, peHeader)
        || peHeader.Signature != EFI_IMAGE_PE_SIGNATURE
        || !reader.read(offset + sizeof(peHeader), fileHeader)
        || !reader.read(optionalHeader, magic))
        return false;
    links.sectionTable = optionalHeader + fileHeader.SizeOfOptionalHeader;
    links.sectionCount = fileHeader.NumberOfSections;
    bool isRead = false;
    if (magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC)
        isRead = readOptionalHeader<EFI_IMAGE_OPTIONAL_HEADER64>(reader, optionalHeader, links);
    else if (magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC)
        isRead = readOptionalHeader<EFI_IMAGE_OPTIONAL_HEADER32>(reader, optionalHeader, links);
    return isRead && !(fileHeader.Characteristics & EFI_IMAGE_FILE_RELOCS_STRIPPED);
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
        LE_UINT16 relocation = { };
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

static UINT64 readAddress(const UByteArray & image, const Address & address)
{
    const UINT8* const bytes = reinterpret_cast<const UINT8*>(image.constData()) + address.first;
    UINT64 value = 0;
    for (UINT8 i = 0; i < address.second; i++)
        value |= (UINT64)bytes[i] << (8 * i);
    return value;
}

static void writeAddress(UByteArray & image, const Address & address, const UINT64 value)
{
    UINT8* const bytes = reinterpret_cast<UINT8*>(image.data()) + address.first;
    for (UINT8 i = 0; i < address.second; i++)
        bytes[i] = (UINT8)(value >> (8 * i));
}

// Finds all that has to change in an image that is linked for another address. Returns false when that isn't
// certain
static bool readLinks(const ByteReader & reader, ImageLinks & links, std::vector<Address> & addresses)
{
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
    return true;
}

static void addDistance(UByteArray & image, const ImageLinks & links, const std::vector<Address> & addresses,
                        const UINT64 distance)
{
    const Address base(links.baseOffset, links.baseWidth);
    writeAddress(image, base, readAddress(image, base) + distance);
    for (size_t i = 0; i < addresses.size(); i++)
        writeAddress(image, addresses[i], readAddress(image, addresses[i]) + distance);
}

bool rebaseImage(UByteArray & image, const UINT32 distance)
{
    ImageLinks links = { };
    std::vector<Address> addresses;
    if (!readLinks(ByteReader(image), links, addresses))
        return false;
    // An address of 64 bits goes down for a distance that does, which the upper half of 32 bits stands for
    addDistance(image, links, addresses, (UINT64)(INT64)(INT32)distance);
    return true;
}

// How many addresses in an image lead out of its sections if its first byte lies at an address
static size_t addressesOutside(const UByteArray & image, const ImageLinks & links,
                               const std::vector<Address> & addresses, const UINT64 start)
{
    const ByteReader reader(image);
    INT64 first = image.size();
    INT64 end = image.size();
    for (UINT32 i = 0; i < links.sectionCount; i++) {
        EFI_IMAGE_SECTION_HEADER section;
        if (!reader.read(links.sectionTable + (UINT64)i * sizeof(section), section))
            break;
        const INT64 offset = links.toFile + section.VirtualAddress;
        first = std::min(first, offset);
        end = std::max(end, offset + section.Misc.VirtualSize);
    }
    size_t count = 0;
    for (size_t i = 0; i < addresses.size(); i++) {
        const INT64 offset = (INT64)(readAddress(image, addresses[i]) - start);
        if (offset < first || offset >= end)
            count++;
    }
    return count;
}

// The base that an image has to state so that its first byte can lie at an address
static UINT64 baseForPlace(const ImageLinks & links, const UINT32 address, const bool statesPlace)
{
    if (statesPlace)
        return address;
    return address + (UINT64)links.toFile; // 0 for PE32 images, the negative size of the bytes taken off for TE
}

bool linkImageAt(UByteArray & image, const UINT32 address, const bool statesPlace)
{
    ImageLinks links = { };
    std::vector<Address> addresses;
    if (!readLinks(ByteReader(image), links, addresses))
        return false;
    const Address base(links.baseOffset, links.baseWidth);
    const UINT64 stated = readAddress(image, base);
    const UINT64 strippedSize = (UINT64)-links.toFile; // 0 for PE32 images
    const size_t asPlace = addressesOutside(image, links, addresses, stated);
    const size_t asStart = addressesOutside(image, links, addresses, stated + strippedSize);
    bool wasPlace = asPlace < asStart;
    if (asPlace == asStart)
        wasPlace = statesPlace && stated != 0;
    UINT64 place = stated;
    if (!wasPlace)
        place += strippedSize;
    addDistance(image, links, addresses, address - place);
    writeAddress(image, base, baseForPlace(links, address, statesPlace));
    return true;
}

// Finds the base of an image, with or without relocations. The readers fail for one without them, but only once
// they found where its base lies
static bool readBase(const UByteArray & image, ImageLinks & links, UINT64 & base)
{
    const ByteReader reader(image);
    links = ImageLinks();
    (void)readTeLinks(reader, links);
    if (links.baseWidth == 0) {
        links = ImageLinks();
        (void)readPeLinks(reader, links);
    }
    if (links.baseWidth == 0 || !reader.fits(links.baseOffset, links.baseWidth))
        return false;
    base = readAddress(image, Address(links.baseOffset, links.baseWidth));
    return true;
}

bool isLinkedAt(const UByteArray & image, const UINT32 address, const bool statesPlace)
{
    ImageLinks links = { };
    UINT64 base = 0;
    return readBase(image, links, base)
        && base == baseForPlace(links, address, statesPlace)
        && runsInPlace(ByteReader(image), links);
}

bool imageBaseOf(const UByteArray & image, UINT64 & base)
{
    ImageLinks links = { };
    return readBase(image, links, base);
}

UINT32 imageAlignment(const UByteArray & image)
{
    ImageLinks links = { };
    (void)readPeLinks(ByteReader(image), links);
    return links.alignment;
}

bool losesTeAlignment(const UByteArray & image, const UINT32 distance)
{
    static const UINT32 alignment = 0x10;
    EFI_IMAGE_TE_HEADER header;
    if (!ByteReader(image).read(0, header) || header.Signature != EFI_IMAGE_TE_SIGNATURE)
        return false;
    switch (header.Machine) {
        case EFI_IMAGE_FILE_MACHINE_AMD64:
        case EFI_IMAGE_FILE_MACHINE_AARCH64:
        case EFI_IMAGE_FILE_MACHINE_RISCV64:
        case EFI_IMAGE_FILE_MACHINE_LOONGARCH64: break;
        default:                                 return false;
    }
    return header.ImageBase % alignment == 0 && distance % alignment != 0;
}
