/* qualcomm_image_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of Qualcomm's ELF files.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/qualcomm_images.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_volume.h"
#include "qualcomm_image.h"

namespace {

TEST_SUITE_BEGIN("qualcomm_image");

// Around a file, so that it is neither the whole image nor at its start
static const std::string AROUND(0x100, '\xFF');

static std::string volumeWithFile()
{
    return ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc")), 0x1000);
}

// One that has to lie at a multiple of 1000h
static std::string alignedVolume()
{
    std::string volume = volumeWithFile();
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Attributes), 0xCFEFF, 4);
    sumVolumeHeader(volume);
    return volume;
}

// The items below one, each by its type, name, offset and size
static std::string itemsBelow(const TreeModel & model, const UModelIndex & index)
{
    std::string items;
    const std::vector<UModelIndex> children = childrenOf(model, index);
    for (size_t i = 0; i < children.size(); i++) {
        items += str(itemTypeToUString(model.type(children[i])))
            + ", "
            + str(model.name(children[i]))
            + str(usprintf(": %Xh+%Xh\n", model.offset(children[i]), model.fullSize(children[i])));
    }
    return items;
}

TEST_CASE("An ELF file with a hash segment has an item for each segment with data")
{
    for (int large = 0; large <= 1; large++) {
        CAPTURE(large);
        TestElfFile file = elfFileWith(volumeWithFile(), 0x9FC00000, large != 0);
        TestSegment blank(QualcommSegments::Data, "", 0x9FD00000);
        blank.memorySize = 0x2000;
        file.add(blank);
        file.add(TestSegment(QualcommSegments::Data, std::string(0x20, 'x'), 0x9FE00000));
        const std::vector<size_t> places = file.places();
        const Parsed image(AROUND + file.make() + AROUND);
        const UModelIndex item = firstItem(image.model, Types::QualcommImage);
        REQUIRE(item.isValid());
        CHECK(image.model.base(item) == AROUND.size());
        CHECK(image.model.fullSize(item) == file.make().size());
        std::string expected = str(usprintf("ELF headers, ELF headers: 0h+%Xh\n", (UINT32)file.headersSize()));
        if (places[0] > file.headersSize())
            expected += str(usprintf("Padding, Padding: %Xh+%Xh\n", (UINT32)file.headersSize(),
                                     (UINT32)(places[0] - file.headersSize())));
        expected += str(usprintf("Hash segment, Segment 1: %Xh+80h\nELF segment, Segment 2: %Xh+1000h\n"
                                 "ELF segment, Segment 4: %Xh+20h\n",
                                 (UINT32)places[0], (UINT32)places[1], (UINT32)places[3]));
        CHECK(itemsBelow(image.model, item) == expected);
        CHECK(countItems(image.model, Types::Volume) == 1);
        const std::string info = str(image.model.info(item));
        const char* const className = large != 0 ? "Class: 64-bit\n" : "Class: 32-bit\n";
        CHECK(info.find(className) != std::string::npos);
        CHECK(info.find("Entry point: 80001000h\n") != std::string::npos);
        CHECK(info.find("Segments: 5\n") != std::string::npos);
        CHECK(info.find("Segment 3: no data, 2000h bytes at 9FD00000h\n") != std::string::npos);
        const std::string segmentInfo = str(image.model.info(childrenOf(image.model, item).back()));
        CHECK(segmentInfo.find("Load address: 9FE00000h\n") != std::string::npos);
    }
}

TEST_CASE("A volume in a segment is aligned by its load address")
{
    // A place in the file that is no multiple of the volume's alignment
    const UINT64 place = 0x2010;
    UINT64 address = 0x9FC00000;
    std::string front;
    bool unaligned = false;
    SUBCASE("At its start") { }
    SUBCASE("Behind other data")
    {
        front = std::string(0x1000, 'x');
    }
    SUBCASE("At an odd address")
    {
        address += 0x10;
        unaligned = true;
    }
    SUBCASE("At an address that is no multiple only by the data in front of it")
    {
        front = std::string(0x800, 'x');
        unaligned = true;
    }
    TestElfFile file = elfFileWith(front + alignedVolume(), address);
    file.segments[1].place = place;
    const Parsed image(AROUND + file.make());
    REQUIRE(countItems(image.model, Types::Volume) == 1);
    CHECK((image.messagesWith("Unaligned volume") != 0) == unaligned);
}

TEST_CASE("Outside of a segment a volume is aligned by its place, as before")
{
    const Parsed image(AROUND + elfFileWith("data").make() + AROUND + alignedVolume());
    REQUIRE(countItems(image.model, Types::QualcommImage) == 1);
    CHECK(image.messagesWith("Unaligned volume") == 1);
}

TEST_CASE("An ELF file in a segment is parsed too")
{
    const std::string inner = elfFileWith(alignedVolume(), 0x80400000).make();
    TestElfFile file = elfFileWith("data");
    file.add(TestSegment(QualcommSegments::NestedElf, inner, 0x14000010));
    const Parsed image(AROUND + file.make());
    REQUIRE(countItems(image.model, Types::QualcommImage) == 2);
    const UModelIndex outer = firstItem(image.model, Types::QualcommImage);
    const UModelIndex nested = image.model.index(0, 0, childrenOf(image.model, outer).back());
    CHECK(image.model.type(nested) == Types::QualcommImage);
    // The address of the inner segment counts
    CHECK(countItems(image.model, Types::Volume) == 1);
    CHECK(image.messagesWith("Unaligned volume") == 0);
}

TEST_CASE("ELF files behind each other are items of their own, also a first one without hashes")
{
    TestElfFile first;
    first.hasHeadersSegment = false;
    first.add(TestSegment(QualcommSegments::Data, std::string(0x40, 'x'), 0x1000));
    const Parsed image(first.make() + elfFileWith("one").make() + elfFileWith("two").make() + AROUND);
    const std::vector<UModelIndex> items = childrenOf(image.model, image.model.index(0, 0));
    REQUIRE(items.size() == 4);
    for (size_t i = 0; i < 3; i++)
        CHECK(image.model.type(items[i]) == Types::QualcommImage);
    CHECK(image.model.type(items[3]) == Types::Padding);
    CHECK(countItems(image.model, Types::QualcommHashSegment) == 2);
}

TEST_CASE("An ELF file that isn't Qualcomm's stays a padding, and what is in it is found")
{
    TestElfFile other;
    other.hasHeadersSegment = false;
    other.add(TestSegment(QualcommSegments::Data, volumeWithFile(), 0x1000));
    std::string image;
    int count = 0;
    SUBCASE("Alone")
    {
        image = other.make() + AROUND;
    }
    SUBCASE("In front of another one")
    {
        image = other.make() + other.make() + AROUND;
    }
    SUBCASE("With other data between it and one of Qualcomm's")
    {
        image = other.make() + AROUND + elfFileWith("data").make();
        count = 1;
    }
    const Parsed parsed(image);
    CHECK(countItems(parsed.model, Types::QualcommImage) == count);
    CHECK(countItems(parsed.model, Types::Volume) >= 1);
}

TEST_CASE("Overlapping segments are one item, and segments can lie in any order")
{
    TestElfFile file = elfFileWith("front");
    const UINT64 place = 0x400;
    TestSegment last(QualcommSegments::Data, std::string(0x40, 'c'), 0x3000);
    last.place = place + 0x100;
    file.add(last);
    TestSegment whole(QualcommSegments::Data, std::string(0x60, 'a'), 0x1000);
    whole.place = place;
    file.add(whole);
    TestSegment part(QualcommSegments::Data, std::string(0x50, 'a'), 0x1020);
    part.place = place + 0x20;
    file.add(part);
    TestSegment same = whole;
    SUBCASE("Two of them") { }
    SUBCASE("Three of them")
    {
        file.add(same);
    }
    const bool three = file.segments.size() == 6;
    const Parsed image(AROUND + file.make());
    const std::string items = itemsBelow(image.model, firstItem(image.model, Types::QualcommImage));
    CAPTURE(items);
    const std::string name = three ? "Segments 4, 5 and 6" : "Segments 4 and 5";
    CHECK(items.find("ELF segment, " + name + ": 400h+70h\n") != std::string::npos);
    CHECK(items.find("ELF segment, Segment 3: 500h+40h\n") != std::string::npos);
}

TEST_CASE("A volume in overlapping segments counts from their address only where they agree on it")
{
    TestElfFile file = elfFileWith(alignedVolume(), 0x80000000);
    file.segments[1].place = 0x410;
    TestSegment other(QualcommSegments::Data, "FV", 0x80000020);
    other.place = 0x430;
    size_t mappings = 1;
    SUBCASE("The same address for the same byte") { }
    SUBCASE("Another one")
    {
        other.address = 0x90000000;
        mappings = 0;
    }
    other.data = alignedVolume().substr(0x20, 2);
    file.add(other);
    const Parsed image(AROUND + file.make());
    const UModelIndex segment = firstItem(image.model, Types::ElfSegment);
    REQUIRE(segment.isValid());
    CHECK(mappingsOf(image.model, segment).size() == mappings);
    CHECK(image.messagesWith("Unaligned volume") == 1 - mappings);
}

TEST_CASE("An empty segment can point behind the end")
{
    TestElfFile file = elfFileWith("data");
    TestSegment empty(QualcommSegments::Data, "", 0x1000);
    empty.place = 0x100000;
    file.add(empty);
    const Parsed image(AROUND + file.make() + AROUND);
    const UModelIndex item = firstItem(image.model, Types::QualcommImage);
    REQUIRE(item.isValid());
    CHECK(image.model.fullSize(item) == file.make().size());
}

TEST_CASE("A volume in a file cut short is found as before")
{
    TestElfFile file = elfFileWith(volumeWithFile());
    file.add(TestSegment(QualcommSegments::Data, std::string(0x100, 'x')));
    const std::string whole = file.make();
    const Parsed image(AROUND + whole.substr(0, whole.size() - 1));
    CHECK(countItems(image.model, Types::QualcommImage) == 0);
    CHECK(countItems(image.model, Types::Volume) == 1);
    CHECK(image.messagesWith("overlaps the end of data") == 0);
}

TEST_CASE("Segments that hold the file many times over make it none")
{
    TestElfFile file = elfFileWith(std::string(0x1000, 'x'));
    const TestSegment again(QualcommSegments::Data, std::string(0x1000, 'x'));
    int count = 1;
    size_t copies = 2;
    SUBCASE("A few times") { }
    SUBCASE("Many times")
    {
        copies = 8;
        count = 0;
    }
    for (size_t i = 0; i < copies; i++) {
        file.add(again);
        file.segments.back().place = 0x1000;
    }
    file.segments[1].place = 0x1000;
    const Parsed image(AROUND + file.make() + volumeWithFile());
    CHECK(countItems(image.model, Types::QualcommImage) == count);
}

TEST_CASE("A header that no real file has makes it none")
{
    std::string file = elfFileWith("data").make();
    const size_t entry = sizeof(ELF64_HEADER);
    SUBCASE("Big-endian numbers")
    {
        file[offsetof(ELF_IDENTIFIER, Encoding)] = 2;
    }
    SUBCASE("An unknown class")
    {
        file[offsetof(ELF_IDENTIFIER, Class)] = 3;
    }
    SUBCASE("Segments of another size")
    {
        put(file, offsetof(ELF64_HEADER, SegmentSize), 0x20, 2);
    }
    SUBCASE("No segments")
    {
        put(file, offsetof(ELF64_HEADER, SegmentCount), 0, 2);
    }
    SUBCASE("Too many segments")
    {
        put(file, offsetof(ELF64_HEADER, SegmentCount), MAX_ELF_SEGMENTS + 1, 2);
    }
    SUBCASE("A list of segments behind the end")
    {
        put(file, offsetof(ELF64_HEADER, SegmentsOffset), 0xFFFFFFFFFFFFFFF0ULL, 8);
    }
    SUBCASE("A segment whose end is past 64 bits")
    {
        put(file, entry + 2 * sizeof(ELF64_SEGMENT) + offsetof(ELF64_SEGMENT, Offset), 0xFFFFFFFFFFFFFFF0ULL, 8);
    }
    SUBCASE("A segment that starts in the headers")
    {
        put(file, entry + 2 * sizeof(ELF64_SEGMENT) + offsetof(ELF64_SEGMENT, Offset), 0x10, 8);
    }
    const Parsed image(AROUND + file + AROUND + volumeWithFile());
    CHECK(countItems(image.model, Types::QualcommImage) == 0);
}

TEST_CASE("A file cut at any byte is none, and nothing is read behind its end")
{
    for (int large = 0; large <= 1; large++) {
        const std::string whole = elfFileWith("data", 0x1000, large != 0).make();
        for (size_t size = 0; size < whole.size(); size++) {
            ElfFile file;
            CAPTURE(size);
            const UByteArray part = toBytes(whole.substr(0, size));
            CHECK_FALSE(readElfFile(ByteReader(part), 0, file));
        }
    }
}

TEST_SUITE_END();

}
