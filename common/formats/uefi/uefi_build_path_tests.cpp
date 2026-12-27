/* uefi_build_path_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the build paths in executable images.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_build_path.h"
#include "uefi_file.h"
#include "uefi_pe.h"
#include "uefi_section.h"

namespace {

TEST_SUITE_BEGIN("uefi_build_path");

// The data of a section, which is at the address 1000h when the image is loaded: a debug directory and the paths
struct DebugData {
    UINT32 address;       // Of the data
    UINT32 fileOffset;    // Of the data in the file it was before it became a TE image
    UINT32 directorySize; // Or 0 for that of all entries
    std::vector<std::pair<UINT32, std::string>> entries; // Type and data
};

static std::string bytesOf(const DebugData & debug)
{
    const size_t entrySize = sizeof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY);
    std::string data(debug.entries.size() * entrySize, '\0');
    for (size_t i = 0; i < debug.entries.size(); i++) {
        const size_t entry = i * entrySize;
        put(data, entry + offsetof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY, Type), debug.entries[i].first, 4);
        put(data, entry + offsetof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY, SizeOfData), debug.entries[i].second.size(),
            4);
        put(data, entry + offsetof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY, RVA), debug.address + data.size(), 4);
        put(data, entry + offsetof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY, FileOffset), debug.fileOffset + data.size(),
            4);
        data += debug.entries[i].second;
    }
    return data;
}

static UINT32 directorySizeOf(const DebugData & debug)
{
    if (debug.directorySize != 0)
        return debug.directorySize;
    return (UINT32)(debug.entries.size() * sizeof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY));
}

// Where the only section is in the test images
#define PE_SECTION_OFFSET 0x200
#define SECTION_ADDRESS   0x1000

static std::string peImage(const bool is64Bit, DebugData debug)
{
    debug.address = SECTION_ADDRESS;
    debug.fileOffset = PE_SECTION_OFFSET;
    const std::string data = bytesOf(debug);
    const size_t fileHeader = 0x44;
    const size_t optionalHeader = fileHeader + sizeof(EFI_IMAGE_FILE_HEADER);
    size_t optionalSize = sizeof(EFI_IMAGE_OPTIONAL_HEADER32);
    size_t directories = offsetof(EFI_IMAGE_OPTIONAL_HEADER32, DataDirectory);
    size_t directoryCount = offsetof(EFI_IMAGE_OPTIONAL_HEADER32, NumberOfRvaAndSizes);
    UINT16 magic = EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC;
    if (is64Bit) {
        optionalSize = sizeof(EFI_IMAGE_OPTIONAL_HEADER64);
        directories = offsetof(EFI_IMAGE_OPTIONAL_HEADER64, DataDirectory);
        directoryCount = offsetof(EFI_IMAGE_OPTIONAL_HEADER64, NumberOfRvaAndSizes);
        magic = EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC;
    }
    std::string pe(PE_SECTION_OFFSET, '\0');
    put(pe, 0, EFI_IMAGE_DOS_SIGNATURE, 2);
    put(pe, offsetof(EFI_IMAGE_DOS_HEADER, e_lfanew), 0x40, 4);
    put(pe, 0x40, EFI_IMAGE_PE_SIGNATURE, 4);
    put(pe, fileHeader + offsetof(EFI_IMAGE_FILE_HEADER, Machine), EFI_IMAGE_FILE_MACHINE_AMD64, 2);
    put(pe, fileHeader + offsetof(EFI_IMAGE_FILE_HEADER, NumberOfSections), 1, 2);
    put(pe, fileHeader + offsetof(EFI_IMAGE_FILE_HEADER, SizeOfOptionalHeader), optionalSize, 2);
    put(pe, optionalHeader, magic, 2);
    put(pe, optionalHeader + directoryCount, EFI_IMAGE_NUMBER_OF_DIRECTORY_ENTRIES, 4);
    const size_t directory =
        optionalHeader + directories + EFI_IMAGE_DIRECTORY_ENTRY_DEBUG * sizeof(EFI_IMAGE_DATA_DIRECTORY);
    put(pe, directory, SECTION_ADDRESS, 4);
    put(pe, directory + 4, directorySizeOf(debug), 4);
    const size_t section = optionalHeader + optionalSize;
    put(pe, section + offsetof(EFI_IMAGE_SECTION_HEADER, VirtualAddress), SECTION_ADDRESS, 4);
    put(pe, section + offsetof(EFI_IMAGE_SECTION_HEADER, SizeOfRawData), data.size(), 4);
    put(pe, section + offsetof(EFI_IMAGE_SECTION_HEADER, PointerToRawData), PE_SECTION_OFFSET, 4);
    return pe + data;
}

static std::string teImage(DebugData debug)
{
    const UINT32 strippedSize = 0x1E0;
    const UINT32 headerSize = sizeof(EFI_IMAGE_TE_HEADER);
    debug.address = strippedSize; // The data follows the header
    debug.fileOffset = 0x10;      // Nothing in a TE image uses it
    std::string te(headerSize, '\0');
    put(te, offsetof(EFI_IMAGE_TE_HEADER, Signature), EFI_IMAGE_TE_SIGNATURE, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, Machine), EFI_IMAGE_FILE_MACHINE_AMD64, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, StrippedSize), strippedSize, 2);
    const size_t directory = offsetof(EFI_IMAGE_TE_HEADER, DataDirectory) + sizeof(EFI_IMAGE_DATA_DIRECTORY);
    put(te, directory, strippedSize, 4);
    put(te, directory + 4, directorySizeOf(debug), 4);
    return te + bytesOf(debug);
}

// The signature, then as many bytes as each kind has in front of the path
static std::string codeView(const std::string & signature, const std::string & path)
{
    size_t size = 24;
    if (signature == "NB10")
        size = 16;
    else if (signature == "MTOC")
        size = 20;
    return signature + std::string(size - 4, '\x01') + path + std::string(1, '\0');
}

static DebugData debugOf(const UINT32 type, const std::string & data)
{
    DebugData debug = { 0, 0, 0, std::vector<std::pair<UINT32, std::string>>() };
    debug.entries.push_back(std::make_pair(type, data));
    return debug;
}

static DebugData debugOfPath(const std::string & path)
{
    return debugOf(EFI_IMAGE_DEBUG_TYPE_CODEVIEW, codeView("RSDS", path));
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

static UByteArray driver(const std::string & sections)
{
    return toBytes(ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_DRIVER, sections) }, 0x1000));
}

// An UI section with a name of two letters, which begins on a multiple of 4 bytes as all sections do
static std::string uiSection()
{
    return ffsSection(EFI_SECTION_USER_INTERFACE, std::string("U\0I\0\0\0", 6));
}

static std::string padded(const std::string & section)
{
    return section + std::string((4 - section.size() % 4) % 4, '\0');
}

// The build path in the info of a driver's PE32 section, or nothing
static std::string shownPath(const std::string & image)
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(driver(ffsSection(EFI_SECTION_PE32, image))) == U_SUCCESS);
    const std::string info = str(model.info(model.index(0, 0, firstItem(model, Types::File))));
    const std::string label = "\nBuild path: ";
    const size_t start = info.find(label);
    if (start == std::string::npos)
        return std::string();
    const size_t path = start + label.size();
    return info.substr(path, info.find('\n', path) - path);
}

TEST_CASE("A module without a name takes the one of its build path")
{
    const std::string path = "c:\\work\\Build\\X64\\SomeDriver.pdb";
    const char* kinds[] = { "PE32", "PE32+", "TE" };
    const char* signatures[] = { "RSDS", "NB10", "MTOC" };
    for (int kind = 0; kind < 3; kind++) {
        for (int i = 0; i < 3; i++) {
            CAPTURE(kinds[kind]);
            CAPTURE(signatures[i]);
            const DebugData debug = debugOf(EFI_IMAGE_DEBUG_TYPE_CODEVIEW, codeView(signatures[i], path));
            const bool isTe = kind == 2;
            const std::string code = isTe ? teImage(debug) : peImage(kind == 1, debug);
            const UINT8 type = isTe ? EFI_SECTION_TE : EFI_SECTION_PE32;
            const UByteArray image = driver(ffsSection(type, code));
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            const UModelIndex file = firstItem(model, Types::File);
            REQUIRE(file.isValid());
            CHECK(str(model.text(file)) == "SomeDriver");
            CHECK(holds(str(model.info(file)), "\nModule name: SomeDriver"));
            const UModelIndex section = model.index(0, 0, file);
            CHECK(holds(str(model.info(section)), "\nBuild path: " + path));
            CHECK(str(model.text(section)).empty());
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
}

TEST_CASE("The name in the UI section goes before that of the build path")
{
    const std::string pe = padded(ffsSection(EFI_SECTION_PE32, peImage(true, debugOfPath("x\\Other.pdb"))));
    const std::string orders[] = { pe + uiSection(), padded(uiSection()) + pe };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(driver(orders[i])) == U_SUCCESS);
        const UModelIndex file = firstItem(model, Types::File);
        CHECK(str(model.text(file)) == "UI");
        CHECK_FALSE(holds(str(model.info(file)), "Module name"));
        CHECK(holds(str(model.info(model.index(i, 0, file))), "\nBuild path: x\\Other.pdb"));
    }
}

TEST_CASE("A file is named for the image that its data or its raw section holds, and the file around it isn't")
{
    const std::string pe = peImage(true, debugOfPath("x\\Some.pdb"));
    std::string cutShort = pe;
    put(cutShort,
        0x44
            + sizeof(EFI_IMAGE_FILE_HEADER)
            + sizeof(EFI_IMAGE_OPTIONAL_HEADER64)
            + offsetof(EFI_IMAGE_SECTION_HEADER, SizeOfRawData),
        0x1000, 4);
    const std::string section = padded(ffsSection(EFI_SECTION_RAW, pe));
    const struct {
        UINT8 type;
        std::string data;
        const char* name;
        bool isItem;
    } cases[] = {
        { EFI_FV_FILETYPE_RAW, pe, "Some", true },
        { EFI_FV_FILETYPE_FREEFORM, section, "Some", true },
        { EFI_FV_FILETYPE_FREEFORM, section + uiSection(), "UI", true },
        { EFI_FV_FILETYPE_RAW, cutShort, "PE32 image", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string inner = ffsVolume({ ffsFile(0x32, cases[i].type, cases[i].data) }, 0x1000);
        const std::string outer = ffsFile(0x31, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                                          ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner));
        const UByteArray image = toBytes(ffsVolume({ outer }, 0x2000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex outerFile = firstItem(model, Types::File);
        CHECK(str(model.text(outerFile)).empty());
        CHECK_FALSE(holds(str(model.info(outerFile)), "Module name"));

        const UModelIndex volume = model.index(0, 0, model.index(0, 0, outerFile));
        REQUIRE(model.type(volume) == Types::Volume);
        const UModelIndex file = model.index(0, 0, volume);
        CHECK(str(model.text(file)) == cases[i].name);
        CHECK(holds(str(model.info(file)), "\nModule name: Some") == (std::string(cases[i].name) == "Some"));
        const UModelIndex executable = firstItem(model, Types::ExecutableImage);
        REQUIRE(executable.isValid() == cases[i].isItem);
        const UModelIndex shown = cases[i].isItem ? executable : file;
        CHECK(holds(str(model.info(shown)), "\nBuild path: x\\Some.pdb"));
        if (cases[i].isItem)
            CHECK(str(model.text(executable)).empty());
    }
}

TEST_CASE("Only a file name that says something becomes the name of a module")
{
    const struct {
        const char* path;
        const char* name;
    } cases[] = {
        { "/src/build/Some.Driver-2.dll", "Some.Driver-2" },
        { "mixed\\and/Both.pdb", "Both" },
        { "NoFolder.pdb", "NoFolder" },
        { "NoExtension", "NoExtension" },
        { "folder.ext\\Name", "Name" },
        { "c:\\b98d1920963c1a38d00fd64439385cd81db31e57.pdb", "" },
        { "7F480A20-7A19-4764-A5CA-4E9B8AECAF1E", "" },
        { "c:\\folder\\", "" },
        { "c:\\1234.pdb", "" },
        { "c:\\.pdb", "" },
        { "c:\\Cafe.pdb", "Cafe" }, // Hexadecimal digits, but too few for a hash
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].path);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(driver(ffsSection(EFI_SECTION_PE32, peImage(true, debugOfPath(cases[i].path)))))
                == U_SUCCESS);
        const UModelIndex file = firstItem(model, Types::File);
        CHECK(str(model.text(file)) == cases[i].name);
        CHECK(holds(str(model.info(file)), "\nModule name: ") == (cases[i].name[0] != '\0'));
        CHECK(holds(str(model.info(model.index(0, 0, file))), std::string("\nBuild path: ") + cases[i].path));
    }
}

TEST_CASE("The build path can follow other debug entries")
{
    DebugData debug = debugOf(13, std::string(8, '\x05'));
    debug.entries.push_back(std::make_pair((UINT32)EFI_IMAGE_DEBUG_TYPE_CODEVIEW, codeView("RSDS", "a\\B.pdb")));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(driver(ffsSection(EFI_SECTION_PE32, peImage(true, debug)))) == U_SUCCESS);
    CHECK(str(model.text(firstItem(model, Types::File))) == "B");
}

TEST_CASE("Debug directories without a build path add nothing")
{
    DebugData debug = debugOfPath("a\\B.pdb");
    std::string image = peImage(true, debug);
    const size_t entry = PE_SECTION_OFFSET;
    const size_t section = image.find(std::string("\0\x10\0\0", 4),
                                      0x44 + sizeof(EFI_IMAGE_FILE_HEADER) + sizeof(EFI_IMAGE_OPTIONAL_HEADER64));
    REQUIRE(section != std::string::npos);
    SUBCASE("Another type")
    {
        put(image, entry + offsetof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY, Type), 13, 4);
    }
    SUBCASE("An unknown signature")
    {
        image.replace(entry + sizeof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY), 4, "XXXX");
    }
    SUBCASE("The path is empty")
    {
        image = peImage(true, debugOfPath(""));
    }
    SUBCASE("The data is outside of the image")
    {
        put(image, entry + offsetof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY, FileOffset), image.size() + 1, 4);
    }
    SUBCASE("The data is at the end of the numbers")
    {
        put(image, entry + offsetof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY, FileOffset), 0xFFFFFFFF, 4);
    }
    SUBCASE("The data has no room for the path")
    {
        put(image, entry + offsetof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY, SizeOfData), 24, 4);
    }
    SUBCASE("The data is smaller than what is in front of the path")
    {
        put(image, entry + offsetof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY, SizeOfData), 20, 4);
    }
    SUBCASE("The directory is smaller than an entry")
    {
        debug.directorySize = sizeof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY) - 1;
        image = peImage(true, debug);
    }
    SUBCASE("The directory is in no section")
    {
        put(image, section, SECTION_ADDRESS + 1, 4);
    }
    SUBCASE("The directory is behind the data of the section")
    {
        put(image, section, 0, 4);
    }
    SUBCASE("There are no sections")
    {
        put(image, 0x44 + offsetof(EFI_IMAGE_FILE_HEADER, NumberOfSections), 0, 2);
    }
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(driver(ffsSection(EFI_SECTION_PE32, image))) == U_SUCCESS);
    const UModelIndex file = firstItem(model, Types::File);
    CHECK(str(model.text(file)).empty());
    CHECK_FALSE(holds(str(model.info(file)), "Module name"));
    CHECK_FALSE(holds(str(model.info(model.index(0, 0, file))), "Build path"));
    CHECK(parser.getMessages().empty());
}

TEST_CASE("A TE image whose debug directory lies in front of its data has no build path")
{
    std::string image = teImage(debugOfPath("a\\B.pdb"));
    put(image, offsetof(EFI_IMAGE_TE_HEADER, DataDirectory) + sizeof(EFI_IMAGE_DATA_DIRECTORY), 0x10, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(driver(ffsSection(EFI_SECTION_TE, image))) == U_SUCCESS);
    CHECK(str(model.text(firstItem(model, Types::File))).empty());
}

TEST_CASE("A build path ends with the first character that can't be shown, and has an upper limit")
{
    const std::string shown(MAX_BUILD_PATH_SIZE, 'p');
    const std::string cases[][2] = {
        { "a\\Bcd\x01more.pdb", "a\\Bcd" },
        { "a\\Bcd\x7Fmore.pdb", "a\\Bcd" },
        { shown + "qqq", shown },
    };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        CHECK(shownPath(peImage(true, debugOfPath(cases[i][0]))) == cases[i][1]);
    }
}

TEST_CASE("A build path ends with the data of its entry")
{
    std::string image = peImage(true, debugOfPath("a\\Bcd.pdb"));
    put(image, PE_SECTION_OFFSET + offsetof(EFI_IMAGE_DEBUG_DIRECTORY_ENTRY, SizeOfData), 24 + 3, 4);
    CHECK(shownPath(image) == "a\\B");
}

TEST_CASE("The debug directory is in the section that holds its address, also behind other data")
{
    std::string image = peImage(true, debugOfPath("a\\B.pdb"));
    // The only section header becomes the second one, behind one whose section ends in front of the directory
    const size_t headers = 0x44 + sizeof(EFI_IMAGE_FILE_HEADER) + sizeof(EFI_IMAGE_OPTIONAL_HEADER64);
    const size_t headerSize = sizeof(EFI_IMAGE_SECTION_HEADER);
    const std::string header = image.substr(headers, headerSize);
    image.replace(headers + headerSize, headerSize, header);
    put(image, 0x44 + offsetof(EFI_IMAGE_FILE_HEADER, NumberOfSections), 2, 2);
    put(image, headers + offsetof(EFI_IMAGE_SECTION_HEADER, VirtualAddress), SECTION_ADDRESS - 0x10, 4);
    put(image, headers + offsetof(EFI_IMAGE_SECTION_HEADER, SizeOfRawData), 0x10, 4);
    // The second section starts 20h bytes earlier
    const size_t second = headers + headerSize;
    put(image, second + offsetof(EFI_IMAGE_SECTION_HEADER, VirtualAddress), SECTION_ADDRESS - 0x20, 4);
    put(image, second + offsetof(EFI_IMAGE_SECTION_HEADER, PointerToRawData), PE_SECTION_OFFSET - 0x20, 4);
    put(image, second + offsetof(EFI_IMAGE_SECTION_HEADER, SizeOfRawData), 0x1000, 4);
    CHECK(shownPath(image) == "a\\B.pdb");
}

TEST_SUITE_END();

}
