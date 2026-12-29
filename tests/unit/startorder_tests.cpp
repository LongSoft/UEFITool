/* startorder_tests.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include <cstddef>
#include <string>
#include <vector>

#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/startorder.h"
#include "../../common/third-party/zlib/zlib.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("start order");

// An a priori file with a list of so many bytes
static std::string aprioriFile(const UByteArray & guid, const std::string & list)
{
    return ffsFileWithGuid(textOf(guid), EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, list));
}

static std::vector<std::string> listedIn(const std::vector<std::string> & files)
{
    const Parsed parsed(ffsVolume(files));
    return aprioriGuids(parsed.model, parsed.model.parent(parsed.file('A')));
}

TEST_CASE("Firmware starts drivers, modules and cores in the order of their volume, and looks into volume images")
{
    const struct {
        UINT8 type;
        bool isStarted;
        bool isMovable;
    } cases[] = {
        { EFI_FV_FILETYPE_RAW, false, false },
        { EFI_FV_FILETYPE_FREEFORM, false, true },
        { EFI_FV_FILETYPE_SECURITY_CORE, true, false },
        { EFI_FV_FILETYPE_PEI_CORE, true, false },
        { EFI_FV_FILETYPE_DXE_CORE, true, false },
        { EFI_FV_FILETYPE_PEIM, true, false },
        { EFI_FV_FILETYPE_DRIVER, true, true },
        { EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER, true, false },
        { EFI_FV_FILETYPE_APPLICATION, false, true },
        { EFI_FV_FILETYPE_MM, true, true },
        { EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, true, false },
        { EFI_FV_FILETYPE_COMBINED_MM_DXE, true, true },
        { EFI_FV_FILETYPE_MM_CORE, true, false },
        { EFI_FV_FILETYPE_MM_STANDALONE, true, true },
        { EFI_FV_FILETYPE_MM_CORE_STANDALONE, true, false },
        { EFI_FV_FILETYPE_OEM_MIN, false, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE((UINT32)cases[i].type);
        const Parsed parsed(volumeOf(typedFile('A', cases[i].type, 0x20), fileWith('B', 0x20)));
        CHECK(isStartedFile(parsed.model, parsed.file('A')) == cases[i].isStarted);
        CHECK(isMovableDriver(parsed.model, parsed.file('A')) == cases[i].isMovable);
        CHECK_FALSE(isStartedFile(parsed.model, parsed.model.parent(parsed.file('A'))));
        CHECK_FALSE(isMovableDriver(parsed.model, parsed.model.parent(parsed.file('A'))));
    }
}

TEST_CASE("Volumes of drivers without a SEC or PEI core can get another order")
{
    const struct {
        UINT8 type;
        bool holdsDrivers;
    } cases[] = {
        { EFI_FV_FILETYPE_DXE_CORE, true },
        { EFI_FV_FILETYPE_DRIVER, true },
        { EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER, true },
        { EFI_FV_FILETYPE_MM, true },
        { EFI_FV_FILETYPE_COMBINED_MM_DXE, true },
        { EFI_FV_FILETYPE_MM_CORE, true },
        { EFI_FV_FILETYPE_MM_STANDALONE, true },
        { EFI_FV_FILETYPE_MM_CORE_STANDALONE, true },
        { EFI_FV_FILETYPE_PEIM, false },
        { EFI_FV_FILETYPE_APPLICATION, false },
        { EFI_FV_FILETYPE_FREEFORM, false },
    };
    const UINT8 cores[] = { EFI_FV_FILETYPE_SECURITY_CORE, EFI_FV_FILETYPE_PEI_CORE };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE((UINT32)cases[i].type);
        const std::string file = typedFile('A', cases[i].type, 0x20);
        const Parsed parsed(volumeOf(fileWith('B', 0x20), file));
        const UModelIndex volume = parsed.model.parent(parsed.file('A'));
        CHECK(holdsDriversOnly(parsed.model, volume) == cases[i].holdsDrivers);
        CHECK_FALSE(holdsDriversOnly(parsed.model, parsed.file('A')));
        for (size_t j = 0; j < sizeof(cores); j++) {
            const Parsed withCore(volumeOf(file, typedFile('C', cores[j], 0x20)));
            CHECK_FALSE(holdsDriversOnly(withCore.model, withCore.model.parent(withCore.file('A'))));
        }
    }
}

TEST_CASE("Whether new files can lie anywhere is known by their bytes")
{
    CHECK(isMovableDriver(toBytes(typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20))));
    CHECK_FALSE(isMovableDriver(toBytes(typedFile('A', EFI_FV_FILETYPE_PEIM, 0x20))));
    CHECK_FALSE(isMovableDriver(toBytes(aprioriFile(EFI_DXE_APRIORI_FILE_GUID, ""))));
    CHECK_FALSE(isMovableDriver(toBytes("short")));
}

// A driver whose code names a protocol, behind a section with its dependencies if it has any
static std::string driverNaming(const UByteArray & protocol, const std::string & dependencies = std::string(),
                                const UINT8 dependencyType = EFI_SECTION_DXE_DEPEX)
{
    // The GUID can lie anywhere in the code
    const std::string code = std::string(0x21, 'x') + textOf(protocol) + std::string(0x13, 'y');
    std::string sections = ffsSection(EFI_SECTION_PE32, code);
    if (!dependencies.empty()) {
        std::string first = ffsSection(dependencyType, dependencies);
        first.resize((first.size() + 3) / 4 * 4);
        sections = first + sections;
    }
    return ffsFile('A', EFI_FV_FILETYPE_DRIVER, sections);
}

static bool canMove(const std::string & driver)
{
    const Parsed parsed(volumeOf(driver, fileWith('B', 0x20)));
    const bool canMoveInModel = isMovableDriver(parsed.model, parsed.file('A'));
    CHECK(canMoveInModel == isMovableDriver(toBytes(driver)));
    return canMoveInModel;
}

TEST_CASE("Drivers that need the CPU, the timer or interrupts and don't state it keep their order")
{
    const UByteArray protocols[] = {
        EFI_CPU_ARCH_PROTOCOL_GUID,         EFI_TIMER_ARCH_PROTOCOL_GUID,  HARDWARE_INTERRUPT_PROTOCOL_GUID,
        HARDWARE_INTERRUPT_2_PROTOCOL_GUID, EFI_LEGACY_8259_PROTOCOL_GUID,
    };
    const std::string other = "\x02" + std::string(16, 'P');
    const std::string end = "\x08";
    for (size_t i = 0; i < sizeof(protocols) / sizeof(protocols[0]); i++) {
        CAPTURE(i);
        CHECK_FALSE(canMove(driverNaming(protocols[i], "\x06" + end)));
        CHECK_FALSE(canMove(driverNaming(protocols[i], other + end)));
        // Firmware starts it behind the one that publishes the protocol
        const std::string stated = "\x02" + textOf(protocols[i]);
        CHECK(canMove(driverNaming(protocols[i], stated + other + "\x03" + end)));
        CHECK(canMove(driverNaming(protocols[i], stated + end, EFI_SECTION_MM_DEPEX)));
        // Without any dependencies it starts when all of these protocols are there
        CHECK(canMove(driverNaming(protocols[i])));
        // One that is stated says nothing about another one
        const UByteArray & next = protocols[(i + 1) % (sizeof(protocols) / sizeof(protocols[0]))];
        CHECK_FALSE(canMove(driverNaming(next, stated + end)));
    }
    CHECK(canMove(driverNaming(toBytes(std::string(16, 'Q')), other + end)));
}

// The sections of a driver in a section with their CRC32, and in a compressed one that isn't packed
static std::string checkedSection(const std::string & sections)
{
    std::string fields = textOf(EFI_GUIDED_SECTION_CRC32) + std::string(8, '\0');
    const size_t dataOffset = sizeof(EFI_COMMON_SECTION_HEADER) + fields.size();
    put(fields, offsetof(EFI_GUID_DEFINED_SECTION, DataOffset), dataOffset, 2);
    put(fields, offsetof(EFI_GUID_DEFINED_SECTION, Attributes), EFI_GUIDED_SECTION_AUTH_STATUS_VALID, 2);
    const UINT8* const data = reinterpret_cast<const UINT8*>(sections.data());
    put(fields, sizeof(EFI_GUID_DEFINED_SECTION), crc32(0, data, (uInt)sections.size()), 4);
    return ffsSection(EFI_SECTION_GUID_DEFINED, fields + sections);
}

static std::string storedSection(const std::string & sections)
{
    std::string header(sizeof(EFI_COMPRESSION_SECTION), '\0');
    put(header, offsetof(EFI_COMPRESSION_SECTION, UncompressedLength), sections.size(), 4);
    return ffsSection(EFI_SECTION_COMPRESSION, header + sections);
}

TEST_CASE("A driver whose sections lie in another one keeps its order for the same reasons")
{
    const std::string always = "\x06\x08";
    const std::string timer = textOf(EFI_TIMER_ARCH_PROTOCOL_GUID);
    std::string (*const wraps[])(const std::string &) = { checkedSection, storedSection, lzmaSectionOf };
    for (size_t i = 0; i < sizeof(wraps) / sizeof(wraps[0]); i++) {
        CAPTURE(i);
        const bool isPacked = wraps[i] == lzmaSectionOf;
        const struct {
            std::string driver;
            bool canMove;
        } cases[] = {
            { driverNaming(EFI_TIMER_ARCH_PROTOCOL_GUID, always), false },
            { driverNaming(EFI_TIMER_ARCH_PROTOCOL_GUID, "\x02" + timer + "\x08"), true },
            { driverNaming(EFI_TIMER_ARCH_PROTOCOL_GUID), true },
            { driverNaming(toBytes(std::string(16, 'Q')), always), true },
        };
        for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
            CAPTURE(k);
            const std::string sections = cases[k].driver.substr(sizeof(EFI_FFS_FILE_HEADER));
            const std::string wrapped = wraps[i](sections);
            const std::string files[] = { ffsFile('A', EFI_FV_FILETYPE_DRIVER, wrapped),
                                          ffsFile('A', EFI_FV_FILETYPE_DRIVER, checkedSection(wrapped)),
                                          ffsFile('A', EFI_FV_FILETYPE_DRIVER,
                                                  lzmaSectionOf(lzmaSectionOf(wrapped))) };
            for (size_t n = 0; n < sizeof(files) / sizeof(files[0]); n++) {
                CAPTURE(n);
                const Parsed parsed(volumeOf(files[n], fileWith('B', 0x20)));
                CHECK(isMovableDriver(parsed.model, parsed.file('A')) == cases[k].canMove);
                // What is packed can't be read in the bytes alone, so nobody knows what the driver needs
                CHECK(isMovableDriver(toBytes(files[n])) == (cases[k].canMove && !isPacked && n < 2));
            }
        }
    }
}

TEST_CASE("The dependencies of a driver can lie beside its packed code")
{
    const std::string code = lzmaSectionOf(ffsSection(EFI_SECTION_PE32, textOf(EFI_CPU_ARCH_PROTOCOL_GUID)));
    const std::string depends = ffsSection(EFI_SECTION_DXE_DEPEX, "\x06\x08") + std::string(2, '\0');
    const Parsed parsed(volumeOf(ffsFile('A', EFI_FV_FILETYPE_DRIVER, depends + code), fileWith('B', 0x20)));
    CHECK_FALSE(isMovableDriver(parsed.model, parsed.file('A')));
}

TEST_CASE("A driver with packed data that can't be unpacked keeps its order")
{
    const std::string file = ffsFile('A', EFI_FV_FILETYPE_DRIVER, lzmaSection(std::string(0x40, 'x')));
    const Parsed parsed(volumeOf(file, fileWith('B', 0x20)));
    CHECK_FALSE(isMovableDriver(parsed.model, parsed.file('A')));
}

TEST_CASE("Sections nested without an end are not read to it")
{
    std::string sections = ffsSection(EFI_SECTION_PE32, std::string(0x20, 'x'));
    for (int i = 0; i < 1000; i++)
        sections = storedSection(sections);
    CHECK_FALSE(isMovableDriver(toBytes(ffsFile('A', EFI_FV_FILETYPE_DRIVER, sections))));
}

TEST_CASE("A driver that names such a protocol keeps its order if its sections can't be read")
{
    std::string driver = driverNaming(EFI_CPU_ARCH_PROTOCOL_GUID);
    REQUIRE(isMovableDriver(toBytes(driver)));
    // A section can't be shorter than its header, or longer than the file
    for (const char size : { '\x03', '\xF0' }) {
        driver[sizeof(EFI_FFS_FILE_HEADER)] = size;
        CHECK_FALSE(isMovableDriver(toBytes(driver)));
    }
}

TEST_CASE("The a priori files of a volume list what firmware starts first")
{
    const std::string a(16, 'A');
    const std::string b(16, 'B');
    const std::string driver = typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20);
    const std::vector<std::string> both = { a, b };
    CHECK(listedIn({ driver }).empty());
    CHECK(listedIn({ driver, aprioriFile(EFI_DXE_APRIORI_FILE_GUID, "") }).empty());
    CHECK(listedIn({ driver, aprioriFile(EFI_DXE_APRIORI_FILE_GUID, a + b) }) == both);
    CHECK(
        listedIn({ driver, aprioriFile(EFI_PEI_APRIORI_FILE_GUID, a), aprioriFile(EFI_DXE_APRIORI_FILE_GUID, b) })
        == both);
    CHECK(listedIn({ driver, aprioriFile(EFI_DXE_APRIORI_FILE_GUID, a + b + a) }) == both);
    // What is left of a list that ends within a GUID is no GUID
    CHECK(listedIn({ driver, aprioriFile(EFI_DXE_APRIORI_FILE_GUID, a + "B") }).size() == 1);
    CHECK(listedIn({ driver, aprioriFile(EFI_DXE_APRIORI_FILE_GUID, "ABC") }).empty());

    const Parsed parsed(volumeOf(driver, aprioriFile(EFI_DXE_APRIORI_FILE_GUID, a)));
    const UModelIndex list = parsed.model.index(1, 0, parsed.model.parent(parsed.file('A')));
    CHECK_FALSE(isMovableDriver(parsed.model, list));
}

TEST_CASE("The fewest files that have to change places make one order of another")
{
    CHECK(changedPlaces({ }) == 0);
    CHECK(changedPlaces({ 0 }) == 0);
    CHECK(changedPlaces({ 0, 1, 2, 3 }) == 0);
    CHECK(changedPlaces({ 3, 0, 1, 2 }) == 1);
    CHECK(changedPlaces({ 1, 2, 3, 0 }) == 1);
    CHECK(changedPlaces({ 1, 0, 3, 2 }) == 2);
    CHECK(changedPlaces({ 3, 2, 1, 0 }) == 3);
    // Those that are gone leave gaps in the numbers
    CHECK(changedPlaces({ 2, 9, 4, 20 }) == 1);
}

TEST_SUITE_END();

} // namespace
