/* intel_fsp_info_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of FSP info headers.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../resolver.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "intel_fsp_info.h"

namespace {

TEST_SUITE_BEGIN("intel_fsp_info");

static std::string headerOf(const UINT8 revision, const UINT8 specVersion, const UINT16 component,
                            const size_t length)
{
    std::string header(length, '\0');
    header.replace(0, 4, "FSPH");
    put(header, 4, length, 4);
    put(header, 0x0A, specVersion, 1);
    put(header, 0x0B, revision, 1);
    put(header, 0x0C, 0x0C016960, 4);
    header.replace(0x10, 8, "$ABCFSP$");
    put(header, 0x18, 0x10000, 4);
    put(header, 0x1C, 0xFFFF0000, 4);
    put(header, 0x20, 3, 2);
    put(header, 0x22, component, 2);
    put(header, 0x24, 0x300, 4);
    put(header, 0x28, 0x80, 4);
    put(header, 0x30, 0x1234, 4);
    return header;
}

static std::string extendedHeader(const UINT32 dataSize)
{
    std::string header(24 + dataSize, '\0');
    header.replace(0, 4, "FSPE");
    put(header, 4, header.size(), 4);
    put(header, 8, 1, 1);
    header.replace(10, 6, "VENDOR");
    put(header, 16, 7, 4);
    put(header, 20, dataSize, 4);
    return header;
}

// The length covers the patches or only the header, both are used
static std::string patchTable(const UINT32 patches, const bool isWholeLength)
{
    std::string table(12 + 4 * patches, '\0');
    table.replace(0, 4, "FSPP");
    const size_t length = isWholeLength ? table.size() : 12;
    put(table, 4, length, 2);
    put(table, 6, 1, 1);
    put(table, 8, patches, 4);
    return table;
}

static UByteArray imageOf(const std::string & section)
{
    return toBytes(ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_RAW, ffsSection(EFI_SECTION_RAW, section)) }));
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

TEST_CASE("An FSP info header shows its fields with those of the headers behind it")
{
    const std::string section = headerOf(6, 0x23, 0x1003, 0x58) + extendedHeader(20) + patchTable(2, false);
    std::string header = section;
    put(header, 0x4C, 0x0102, 2);
    put(header, 0x50, 0x5678, 4);
    const UByteArray image = imageOf(header);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::FspInfoHeader);
    REQUIRE(item.isValid());
    CHECK(str(model.name(item)) == "FSP info header");
    CHECK(str(model.text(item)) == "$ABCFSP$");
    CHECK(model.subtype(item) == Subtypes::FspTInfoHeader);
    CHECK(str(itemSubtypeToUString(Types::FspInfoHeader, model.subtype(item))) == "FSP-T");
    CHECK(model.headerSize(item) == header.size());
    CHECK(model.bodySize(item) == 0);
    CHECK(holds(str(model.info(item)),
                "\nSpec version: 2.3\nHeader revision: 6\nImage ID: $ABCFSP$\nImage revision: 12.1.361.608\n"
                "Image size: 10000h (65536)\nImage base: FFFF0000h\n"
                "Image attributes: 0003h (graphics, dispatch mode)\n"
                "Component attributes: 1003h (release, official)\n"
                "Configuration offset: 300h\nConfiguration size: 80h (128)\n"
                "TempRamInit offset: 1234h\nFspMultiPhaseMemInit offset: 5678h\n"
                "Producer ID: VENDOR\nProducer revision: 7h\nProducer data size: 14h (20)\nPatches: 2"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An FSP info header that fills its section isn't taken for an ACPI table")
{
    const UByteArray image = imageOf(headerOf(3, 0x20, 0x2003, 0x48));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::AcpiTable) == 0);
    CHECK(countItems(model, Types::FspInfoHeader) == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The component of an FSP is the subtype of its info header")
{
    const struct {
        UINT16 component;
        UINT8 subtype;
        const char* attributes;
    } cases[] = {
        { 0x0000, Subtypes::WholeFspInfoHeader, "0000h (debug, test)" },
        { 0x1001, Subtypes::FspTInfoHeader, "1001h (release, test)" },
        { 0x2002, Subtypes::FspMInfoHeader, "2002h (debug, official)" },
        { 0x3003, Subtypes::FspSInfoHeader, "3003h (release, official)" },
        { 0x8003, Subtypes::FspOInfoHeader, "8003h (release, official)" },
        { 0x9003, Subtypes::UnknownFspInfoHeader, "9003h (release, official)" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageOf(headerOf(3, 0x20, cases[i].component, 0x48) + extendedHeader(0)))
                == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::FspInfoHeader);
        REQUIRE(item.isValid());
        CHECK(model.subtype(item) == cases[i].subtype);
        CHECK(holds(str(model.info(item)), std::string("\nComponent attributes: ") + cases[i].attributes + "\n"));
    }
}

TEST_CASE("Older FSP info headers have no components, and no fields that came later")
{
    std::string header = headerOf(2, 0, 0x1003, 0x48);
    put(header, 0x34, 0x2345, 4);
    header += extendedHeader(0);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(header)) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::FspInfoHeader);
    REQUIRE(item.isValid());
    CHECK(model.subtype(item) == Subtypes::WholeFspInfoHeader);
    const std::string info = str(model.info(item));
    CHECK(holds(info, "\nHeader revision: 2\n"));
    CHECK(holds(info, "\nImage revision: 12.1.105.96\n"));
    CHECK(holds(info, "\nImage attributes: 0003h (graphics, unknown 2h)\n"));
    CHECK(holds(info, "\nTempRamInit offset: 1234h\nFspInit offset: 2345h"));
    CHECK_FALSE(holds(info, "Spec version"));
    CHECK_FALSE(holds(info, "Component attributes"));
    CHECK(holds(info, "\nProducer data size: 0h (0)"));
    CHECK_FALSE(holds(info, "Patches"));
}

TEST_CASE("The revision of an FSP has high bytes only from the header revision that brought them")
{
    const struct {
        UINT8 revision;
        const char* text;
    } cases[] = {
        { 5, "12.1.105.96" },
        { 6, "12.1.361.608" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string header = headerOf(cases[i].revision, 0x22, 0x1003, 0x58);
        put(header, 0x4C, 0x0102, 2);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageOf(header + extendedHeader(0))) == U_SUCCESS);
        CHECK(holds(str(model.info(firstItem(model, Types::FspInfoHeader))),
                    std::string("\nImage revision: ") + cases[i].text + "\n"));
    }
}

TEST_CASE("An FSP info header can be longer than the fields that are known")
{
    std::string header = headerOf(8, 0x25, 0x1003, 0x100);
    for (size_t i = 0x58; i < header.size(); i++)
        header[i] = '\x5A';
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(header + extendedHeader(0))) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::FspInfoHeader);
    REQUIRE(item.isValid());
    CHECK(model.headerSize(item) == header.size() + 24);
    CHECK_FALSE(holds(str(model.info(item)), "5A5A"));
}

TEST_CASE("A field that an FSP info header ends in isn't there")
{
    const struct {
        size_t length;
        const char* last; // The last of the offsets that are there as a whole
        const char* next;
    } cases[] = {
        { 0x49, "FspSiliconInit", "FspMultiPhaseSiInit" },   { 0x4B, "FspSiliconInit", "FspMultiPhaseSiInit" },
        { 0x4C, "FspMultiPhaseSiInit", "FspMultiPhaseMem" }, { 0x52, "FspMultiPhaseSiInit", "FspMultiPhaseMem" },
        { 0x55, "FspMultiPhaseMemInit", "FspSmmInit" },      { 0x57, "FspMultiPhaseMemInit", "FspSmmInit" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].length);
        std::string header = headerOf(6, 0x23, 0x1003, cases[i].length);
        put(header, 0x44, 1, 4);
        for (size_t k = 0x48; k < header.size(); k++)
            header[k] = '\1';
        const UByteArray image = imageOf(header);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::FspInfoHeader);
        REQUIRE(item.isValid());
        CHECK(holds(str(model.info(item)), std::string("\n") + cases[i].last + " offset: "));
        CHECK_FALSE(holds(str(model.info(item)), std::string("\n") + cases[i].next));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The item of an FSP info header ends behind the last header that fits")
{
    const std::string header = headerOf(6, 0x23, 0x2003, 0x58);
    std::string tail;
    size_t size = header.size();
    bool isExtended = true;
    SUBCASE("All headers, the length of the last one covers its patches")
    {
        tail = extendedHeader(0) + patchTable(2, true) + std::string(12, '\0');
        size += 24 + 20;
    }
    SUBCASE("Without an extended header")
    {
        isExtended = false;
        tail = patchTable(1, false) + std::string(16, '\0');
        size += 16;
    }
    SUBCASE("The extended header is longer than the data")
    {
        isExtended = false;
        tail = extendedHeader(8);
        put(tail, 4, 0x1000, 4);
    }
    SUBCASE("The extended header is shorter than its fields")
    {
        isExtended = false;
        tail = extendedHeader(8);
        put(tail, 4, 0x10, 4);
    }
    SUBCASE("There are more patches than data")
    {
        tail = extendedHeader(8) + patchTable(3, false);
        put(tail, 32 + 8, 0x40000000, 4);
        size += 32;
    }
    SUBCASE("The patch table is shorter than its header")
    {
        tail = extendedHeader(8) + patchTable(3, false);
        put(tail, 32 + 4, 8, 2);
        size += 32;
    }
    SUBCASE("Other data with the same fields as an extended header")
    {
        tail = extendedHeader(8);
        tail[3] = 'X';
        isExtended = false;
    }
    SUBCASE("Other data with the same fields as a patch table")
    {
        tail = extendedHeader(8) + patchTable(1, true);
        tail[32 + 3] = 'X';
        size += 32;
    }
    const UByteArray image = imageOf(header + tail);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::FspInfoHeader);
    REQUIRE(item.isValid());
    CHECK(model.headerSize(item) == size);
    CHECK(holds(str(model.info(item)), "\nProducer ID: ") == isExtended);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE(
    "The offsets in an FSP info header lead to items of the component, also in the volume behind and unpacked")
{
    std::string header = headerOf(3, 0x20, 0x2003, 0x48);
    const std::string first =
        ffsFile(0x31, EFI_FV_FILETYPE_RAW, ffsSection(EFI_SECTION_RAW, std::string(0x20, 'a')));
    const std::string second =
        ffsFile(0x33, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, "$ABCUPD$" + std::string(0x18, 'c')));
    const UINT32 headers = 0x18 + 4; // Of a file and its section
    const UINT32 volumeSize = 0x800;
    const UINT32 fileH = 0x48 + (UINT32)ALIGN8(first.size());
    const UINT32 fileC = fileH + (UINT32)ALIGN8(headers + header.size());
    put(header, 0x24, fileC + headers, 4);             // The configuration
    put(header, 0x30, 0x48 + headers + 8, 4);          // Behind the start of the first section
    put(header, 0x3C, volumeSize + 0x48 + headers, 4); // In the volume behind
    put(header, 0x40, 2 * volumeSize + 0x100, 4);      // Outside of everything
    const std::string holder = ffsFile(0x32, EFI_FV_FILETYPE_RAW, ffsSection(EFI_SECTION_RAW, header));
    const std::string volumes =
        ffsVolume({ first, holder, second }, volumeSize) + ffsVolume({ second }, volumeSize);
    // As they are, and in packed data
    const std::string images[] = {
        volumes,
        ffsVolume({ ffsFile(0x40, EFI_FV_FILETYPE_FREEFORM, zlibSection(ffsSection(EFI_SECTION_RAW, volumes))) })
    };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(images[i])) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::FspInfoHeader);
        REQUIRE(index.isValid());
        const std::vector<ItemRecord> records = model.records(index, RecordKinds::Reference);
        REQUIRE(records.size() == 4);
        const struct {
            UINT32 field;
            std::string start; // Of the item that it leads to, none if there is no item
            UINT32 offset;
        } expected[] = {
            { 0x24, "$ABCUPD$", 4 }, { 0x30, "aaaaaaaa", 4 + 8 }, { 0x3C, "$ABCUPD$", 4 }, { 0x40, "", 0 }
        };
        for (size_t k = 0; k < 4; k++) {
            CAPTURE(k);
            REFERENCE_RECORD reference = { };
            REQUIRE(ByteReader(records[k].data).read(0, reference));
            CHECK(reference.field == expected[k].field);
            CHECK(reference.width == 4);
            CHECK(reference.encoding == ReferenceEncodings::VolumeOffset);
            CHECK((reference.notFound != 0) == expected[k].start.empty());
            ReferenceTarget target = { };
            REQUIRE(resolveReference(&model, index, reference, target) == !expected[k].start.empty());
            if (expected[k].start.empty())
                continue;
            CHECK(model.type(target.item) == Types::Section);
            CHECK(model.body(target.item).left(8) == toBytes(expected[k].start));
            CHECK(target.offset == expected[k].offset);
        }
    }
}

TEST_CASE("Other data with the signature of an FSP info header isn't one")
{
    std::string header = headerOf(6, 0x23, 0x1003, 0x58);
    SUBCASE("Shorter than the first headers")
    {
        put(header, 4, 0x44, 4);
    }
    SUBCASE("Longer than the data")
    {
        put(header, 4, 0x74, 4);
    }
    SUBCASE("Longer than any known header")
    {
        header = headerOf(6, 0x23, 0x1003, 0x1004);
    }
    SUBCASE("Reserved bytes are set")
    {
        put(header, 8, 1, 1);
    }
    SUBCASE("The revision is none")
    {
        put(header, 0x0B, 0, 1);
    }
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageOf(header + extendedHeader(0))) == U_SUCCESS);
    CHECK_FALSE(firstItem(model, Types::FspInfoHeader).isValid());
}

TEST_CASE("An FSP info header stays with its file outside a volume, which the brute-force search finds")
{
    const std::string headers = headerOf(3, 0x20, 0x1001, 0x48) + extendedHeader(0);
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, headers));
    // The data of a padding file is a raw area, in which the normal parse finds no files
    const std::string data = std::string(8, '\x3C') + file + std::string(8, '\x3C');
    const UByteArray image = toBytes(topVolume({ ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data) }));
    TreeModel normalModel;
    TreeModel model;
    FfsParser normal(&normalModel);
    FfsParser parser(&model);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(normalModel, Types::FspInfoHeader) == 1);
    // The item of the normal parse is marked for removal, and the one in the file follows it
    CHECK(countItems(model, Types::FspInfoHeader) == 2);
    CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
