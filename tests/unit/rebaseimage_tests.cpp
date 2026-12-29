/* rebaseimage_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of linking executable images for another address.
 */

#include <string>
#include <vector>

#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/rebaseimage.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("rebase image");

static const size_t SECTION_START = 0x200;
static const size_t ADDRESS_32 = 0x210;
static const size_t ADDRESS_64 = 0x218;
static const size_t RELOCATIONS = 0x300;
static const UINT32 LINKED_AT = 0xFFE00000;

// The relocations of both addresses, with one that fills the block up
static std::string relocations(const UINT16 otherKind = EFI_IMAGE_REL_BASED_ABSOLUTE)
{
    std::string block(0x10, '\0');
    put(block, 4, 0x10, 4);
    put(block, 8, (EFI_IMAGE_REL_BASED_HIGHLOW << 12) | ADDRESS_32, 2);
    put(block, 10, (EFI_IMAGE_REL_BASED_DIR64 << 12) | ADDRESS_64, 2);
    put(block, 12, otherKind << 12 | 0x230, 2);
    return block;
}

static std::string sectionHeader(const size_t address, const size_t fileOffset)
{
    std::string header(sizeof(EFI_IMAGE_SECTION_HEADER), '\0');
    put(header, offsetof(EFI_IMAGE_SECTION_HEADER, VirtualAddress), address, 4);
    put(header, offsetof(EFI_IMAGE_SECTION_HEADER, PointerToRawData), fileOffset, 4);
    put(header, offsetof(EFI_IMAGE_SECTION_HEADER, SizeOfRawData), 0x200, 4);
    return header;
}

// What follows the headers: code with two addresses in it, and the relocations
static void addData(std::string & image, const std::string & block)
{
    image.resize(0x400, '\0');
    put(image, ADDRESS_32, LINKED_AT + 0x234, 4);
    put(image, ADDRESS_64, LINKED_AT + 0x238, 8);
    image.replace(RELOCATIONS, block.size(), block);
}

static const size_t PE_BASE_32 = 0x40 + 24 + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, ImageBase);
static const size_t PE_BASE_64 = 0x40 + 24 + offsetof(EFI_IMAGE_OPTIONAL_HEADER64, ImageBase);

template <typename T>
static std::string peImage(const UINT16 magic, const std::string & block, const size_t fileOffset = SECTION_START,
                           const UINT16 characteristics = 0)
{
    const size_t optional = 0x40 + sizeof(EFI_IMAGE_PE_HEADER) + sizeof(EFI_IMAGE_FILE_HEADER);
    const size_t directory = optional
        + offsetof(T, DataDirectory)
        + EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC * sizeof(EFI_IMAGE_DATA_DIRECTORY);
    std::string image(optional + sizeof(T), '\0');
    put(image, 0, EFI_IMAGE_DOS_SIGNATURE, 2);
    put(image, offsetof(EFI_IMAGE_DOS_HEADER, e_lfanew), 0x40, 4);
    put(image, 0x40, EFI_IMAGE_PE_SIGNATURE, 4);
    put(image, 0x44 + offsetof(EFI_IMAGE_FILE_HEADER, NumberOfSections), 1, 2);
    put(image, 0x44 + offsetof(EFI_IMAGE_FILE_HEADER, SizeOfOptionalHeader), sizeof(T), 2);
    put(image, 0x44 + offsetof(EFI_IMAGE_FILE_HEADER, Characteristics), characteristics, 2);
    put(image, optional, magic, 2);
    put(image, optional + offsetof(T, ImageBase), LINKED_AT, sizeof(T::ImageBase));
    put(image, optional + offsetof(T, NumberOfRvaAndSizes), EFI_IMAGE_NUMBER_OF_DIRECTORY_ENTRIES, 4);
    put(image, directory, RELOCATIONS, 4);
    put(image, directory + 4, block.size(), 4);
    image += sectionHeader(SECTION_START, fileOffset);
    addData(image, block);
    return image;
}

static std::string pe32(const std::string & block, const size_t fileOffset = SECTION_START,
                        const UINT16 characteristics = 0)
{
    return peImage<EFI_IMAGE_OPTIONAL_HEADER32>(EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC, block, fileOffset,
                                                characteristics);
}

// The same image as TE, with the first bytes taken off
static const UINT16 STRIPPED = 0x100;
static const size_t TE_SHIFT = STRIPPED - sizeof(EFI_IMAGE_TE_HEADER);

static std::string teImage(const std::string & block)
{
    std::string whole;
    addData(whole, block);
    std::string image(sizeof(EFI_IMAGE_TE_HEADER), '\0');
    put(image, offsetof(EFI_IMAGE_TE_HEADER, Signature), EFI_IMAGE_TE_SIGNATURE, 2);
    put(image, offsetof(EFI_IMAGE_TE_HEADER, NumberOfSections), 1, 1);
    put(image, offsetof(EFI_IMAGE_TE_HEADER, StrippedSize), STRIPPED, 2);
    put(image, offsetof(EFI_IMAGE_TE_HEADER, ImageBase), LINKED_AT, 8);
    put(image, offsetof(EFI_IMAGE_TE_HEADER, DataDirectory), RELOCATIONS, 4);
    put(image, offsetof(EFI_IMAGE_TE_HEADER, DataDirectory) + 4, block.size(), 4);
    const std::string section = sectionHeader(SECTION_START, SECTION_START);
    image += section;
    return image + whole.substr(STRIPPED + section.size());
}

static bool rebased(std::string & image, const UINT32 distance)
{
    UByteArray bytes = toBytes(image);
    const bool isDone = rebaseImage(bytes, distance);
    image = std::string(bytes.constData(), (size_t)bytes.size());
    return isDone;
}

TEST_CASE("The alignment that an image asks for is the one of its sections, and a TE image has none")
{
    const size_t optional = 0x40 + sizeof(EFI_IMAGE_PE_HEADER) + sizeof(EFI_IMAGE_FILE_HEADER);
    const std::string block = relocations();
    std::string images[] = {
        pe32(block),
        peImage<EFI_IMAGE_OPTIONAL_HEADER64>(EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC, block),
        teImage(block),
        "none",
    };
    const UINT32 alignments[] = { 0x200, 0x1000, 0, 0 };
    // Without relocations it can't be linked, and still asks for it
    put(images[0], 0x44 + offsetof(EFI_IMAGE_FILE_HEADER, Characteristics), EFI_IMAGE_FILE_RELOCS_STRIPPED, 2);
    put(images[0], optional + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, SectionAlignment), 0x200, 4);
    put(images[1], optional + offsetof(EFI_IMAGE_OPTIONAL_HEADER64, SectionAlignment), 0x1000, 4);
    for (size_t i = 0; i < sizeof(alignments) / sizeof(alignments[0]); i++) {
        CAPTURE(i);
        CHECK(imageAlignment(toBytes(images[i])) == alignments[i]);
    }
}

TEST_CASE("An image is linked for a place when its header states the base it has to have there")
{
    // The same with and without relocations, as the base alone tells it
    std::string stripped = pe32(relocations());
    put(stripped, 0x44 + offsetof(EFI_IMAGE_FILE_HEADER, Characteristics), EFI_IMAGE_FILE_RELOCS_STRIPPED, 2);
    const std::string images[] = { pe32(relocations()), stripped };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        CHECK(isLinkedAt(toBytes(images[i]), LINKED_AT, false));
        CHECK(isLinkedAt(toBytes(images[i]), LINKED_AT, true));
        CHECK_FALSE(isLinkedAt(toBytes(images[i]), LINKED_AT + 1, false));
    }
    // The base of a TE image is the one of the bytes taken off its start, or the one of its first byte
    std::string te = teImage(relocations());
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        CHECK(isLinkedAt(toBytes(te), LINKED_AT + (UINT32)TE_SHIFT, false));
        CHECK_FALSE(isLinkedAt(toBytes(te), LINKED_AT + (UINT32)TE_SHIFT, true));
        CHECK(isLinkedAt(toBytes(te), LINKED_AT, true));
        CHECK_FALSE(isLinkedAt(toBytes(te), LINKED_AT, false));
        put(te, offsetof(EFI_IMAGE_TE_HEADER, DataDirectory), 0, 8);
    }
    // One whose data lies elsewhere in memory has to be loaded, and can't run where it is
    CHECK_FALSE(isLinkedAt(toBytes(pe32(relocations(), SECTION_START + 0x20)), LINKED_AT, false));
    CHECK_FALSE(isLinkedAt(toBytes("none"), 0, true));
    CHECK_FALSE(isLinkedAt(UByteArray(), 0, false));
}

TEST_CASE("An image that runs in place is linked for another address")
{
    const UINT32 distances[] = { 0x1000, (UINT32)-0x2340, 0 };
    for (size_t i = 0; i < sizeof(distances) / sizeof(distances[0]); i++) {
        CAPTURE(i);
        const UINT32 at = LINKED_AT + distances[i];
        const struct {
            std::string image;
            size_t base;
            size_t baseWidth;
            size_t shift;
        } cases[] = {
            { pe32(relocations()), PE_BASE_32, 4, 0 },
            { peImage<EFI_IMAGE_OPTIONAL_HEADER64>(EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC, relocations()), PE_BASE_64,
              8, 0 },
            { teImage(relocations()), offsetof(EFI_IMAGE_TE_HEADER, ImageBase), 8, TE_SHIFT },
        };
        for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
            CAPTURE(k);
            std::string expected = cases[k].image;
            put(expected, cases[k].base, at, cases[k].baseWidth);
            put(expected, ADDRESS_32 - cases[k].shift, at + 0x234, 4);
            put(expected, ADDRESS_64 - cases[k].shift, at + 0x238, 8);
            std::string image = cases[k].image;
            CHECK(rebased(image, distances[i]));
            CHECK(image == expected);
        }
    }
}

// An image linked for an address, with its base stated as the address of its first byte or of the bytes taken off
static std::string linkedFor(const std::string & image, const size_t base, const size_t shift, const UINT64 start,
                             const bool statesPlace = false)
{
    std::string linked = image;
    size_t width = sizeof(UINT64);
    if (base == PE_BASE_32)
        width = sizeof(UINT32);
    UINT64 statedBase = start;
    if (statesPlace)
        statedBase = start + shift;
    put(linked, base, statedBase, width);
    put(linked, ADDRESS_32 - shift, start + 0x234, 4);
    put(linked, ADDRESS_64 - shift, start + 0x238, 8);
    return linked;
}

static bool linked(std::string & image, const UINT32 address, const bool statesPlace = false)
{
    UByteArray bytes = toBytes(image);
    const bool isDone = linkImageAt(bytes, address, statesPlace);
    image = std::string(bytes.constData(), (size_t)bytes.size());
    return isDone;
}

TEST_CASE("A new image is linked for the address of its first byte, whatever it was linked for")
{
    const UINT64 oldStarts[] = { 0, 0x10000, 0xFFE00000 };
    const UINT32 newStart = 0xFFF12340;
    const struct {
        std::string image;
        size_t base;
        size_t shift;
    } cases[] = {
        { pe32(relocations()), PE_BASE_32, 0 },
        { peImage<EFI_IMAGE_OPTIONAL_HEADER64>(EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC, relocations()), PE_BASE_64, 0 },
        { teImage(relocations()), offsetof(EFI_IMAGE_TE_HEADER, ImageBase), TE_SHIFT },
    };
    for (size_t i = 0; i < sizeof(oldStarts) / sizeof(oldStarts[0]); i++) {
        for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
            CAPTURE(i);
            CAPTURE(k);
            std::string image = linkedFor(cases[k].image, cases[k].base, cases[k].shift, oldStarts[i]);
            REQUIRE(linked(image, newStart + (UINT32)cases[k].shift));
            CHECK(image == linkedFor(cases[k].image, cases[k].base, cases[k].shift, newStart));
        }
    }
}

TEST_CASE("The addresses in a TE image tell which of both ways it states its base in")
{
    const size_t base = offsetof(EFI_IMAGE_TE_HEADER, ImageBase);
    const std::string te = teImage(relocations());
    const UINT32 oldStart = 0xFFE00000;
    const UINT32 newStart = 0xFFF12340;
    const UINT32 address = newStart + (UINT32)TE_SHIFT;
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(i);
        const bool wasPlace = i % 2 != 0;
        const bool becomesPlace = i / 2 != 0;
        // The last byte of the image and one of its first make only one way possible
        std::string image = linkedFor(te, base, TE_SHIFT, oldStart, wasPlace);
        put(image, ADDRESS_32 - TE_SHIFT, oldStart + 0x1FF + 0x200, 4);
        put(image, ADDRESS_64 - TE_SHIFT, oldStart + SECTION_START, 8);
        std::string expected = linkedFor(te, base, TE_SHIFT, newStart, becomesPlace);
        put(expected, ADDRESS_32 - TE_SHIFT, newStart + 0x1FF + 0x200, 4);
        put(expected, ADDRESS_64 - TE_SHIFT, newStart + SECTION_START, 8);
        REQUIRE(linked(image, address, becomesPlace));
        CHECK(image == expected);
    }

    // Where both are possible, it is made like the other images of its volume. One linked for 0 has no place
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string image = linkedFor(te, base, TE_SHIFT, oldStart, i != 0);
        REQUIRE(linked(image, address, i != 0));
        CHECK(image == linkedFor(te, base, TE_SHIFT, newStart, i != 0));
        image = linkedFor(te, base, TE_SHIFT, 0);
        REQUIRE(linked(image, address, i != 0));
        CHECK(image == linkedFor(te, base, TE_SHIFT, newStart, i != 0));
    }
}

TEST_CASE("An image without anything to relocate only gets another base")
{
    std::string image = pe32("");
    std::string expected = image;
    put(expected, PE_BASE_32, LINKED_AT + 0x1000, 4);
    CHECK(rebased(image, 0x1000));
    CHECK(image == expected);
}

TEST_CASE("An image that isn't understood in full stays as it was")
{
    std::string longBlock = relocations();
    put(longBlock, 4, 0x20, 4);
    std::string shortBlock = relocations();
    put(shortBlock, 4, 6, 4);
    std::string farBlock = relocations();
    put(farBlock, 0, 0x1000, 4);
    std::string twice = relocations();
    put(twice, 10, (EFI_IMAGE_REL_BASED_HIGHLOW << 12) | (ADDRESS_32 + 2), 2);
    std::string inHeader = relocations();
    put(inHeader, 8, (EFI_IMAGE_REL_BASED_HIGHLOW << 12) | 0x44, 2);
    std::string lostTe = teImage("");
    put(lostTe, offsetof(EFI_IMAGE_TE_HEADER, DataDirectory), 0, 4);
    std::string manySections = pe32(relocations());
    put(manySections, 0x44 + offsetof(EFI_IMAGE_FILE_HEADER, NumberOfSections), 0xFFFF, 2);
    const std::string images[] = {
        "",
        std::string(0x400, 'x'),
        pe32(relocations()).substr(0, 0x80),
        pe32(relocations(EFI_IMAGE_REL_BASED_HIGH)),
        pe32(relocations(), SECTION_START + 0x20), // Not where it lies in memory
        pe32(relocations(), SECTION_START, EFI_IMAGE_FILE_RELOCS_STRIPPED),
        pe32(longBlock),
        pe32(shortBlock),
        pe32(farBlock),
        pe32(twice),
        pe32(inHeader),
        lostTe,
        manySections,
    };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        std::string image = images[i];
        CHECK_FALSE(rebased(image, 0x1000));
        CHECK_FALSE(linked(image, 0x1000));
        CHECK(image == images[i]);
    }
}

TEST_SUITE_END();

}
