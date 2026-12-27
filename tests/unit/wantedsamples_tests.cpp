/* wantedsamples_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Unit tests for the message that asks the user for an image.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../common/ffsparser.h"
#include "../../common/formats/amd/amd_microcode.h"
#include "../../common/formats/ami/ami_nvar.h"
#include "../../common/formats/intel/intel_microcode.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/knownprocessors.h"
#include "../../common/messages.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("wantedsamples");

static const char request[] =
    "Nothing is wrong with it, but it would help as a sample. A dump of your own machine "
    "holds private data, such as serial numbers, network addresses and a Windows product "
    "key, and issues are public. If that is fine with you, and no issue has such an "
    "image yet, please attach it as a zip file, or a link to the vendor's file: "
    "https://github.com/LongSoft/UEFITool/issues";
static const UINT32 KNOWN = 0x000906A3;
static const UINT32 UNKNOWN = 0x00400F10; // Made up, family 13h, model 1
static const UINT32 OTHER_UNKNOWN = 0x00500F20;
static const UINT32 XEON_6 = 0x000A06D1;
static const UINT32 UPDATE_SIZE = 0x800;
static const UINT8 UNKNOWN_SECTION_TYPE = 0x30;

// The item and the text of the only message that asks for the image, or an empty text
static std::string requestFor(const std::string & bytes, UINT8* type = NULL, const bool bruteForce = false)
{
    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(bruteForce);
    REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
    const std::vector<Message> messages = parser.getMessages();
    std::string text;
    for (size_t i = 0; i < messages.size(); i++) {
        if (messages[i].number != ImageMessages::SampleWanted)
            continue;
        CHECK(text.empty());
        CHECK(messages[i].level == MessageLevels::Info);
        text = str(messages[i].text);
        if (type)
            *type = model.type(messages[i].index);
    }
    return text;
}

static std::string imageWith(const std::vector<std::string> & updates)
{
    std::string image;
    for (size_t i = 0; i < updates.size(); i++)
        image += updates[i];
    return ffsVolume(std::vector<std::string>()) + image;
}

static std::string imageWith(const std::string & update)
{
    return imageWith(std::vector<std::string>(1, update));
}

// An update whose table names one more processor
static std::string microcodeForTwo(const UINT32 cpuId, const UINT32 other)
{
    const UINT32 tableSize =
        sizeof(INTEL_MICROCODE_EXTENDED_HEADER) + sizeof(INTEL_MICROCODE_EXTENDED_HEADER_ENTRY);
    std::string update = microcodeFor(cpuId, UPDATE_SIZE);
    put(update, offsetof(INTEL_MICROCODE_HEADER, DataSize),
        UPDATE_SIZE - sizeof(INTEL_MICROCODE_HEADER) - tableSize, 4);
    const size_t table = update.size() - tableSize;
    update.replace(table, tableSize, std::string(tableSize, '\0'));
    put(update, table + offsetof(INTEL_MICROCODE_EXTENDED_HEADER, EntryCount), 1, 4);
    put(update,
        table
            + sizeof(INTEL_MICROCODE_EXTENDED_HEADER)
            + offsetof(INTEL_MICROCODE_EXTENDED_HEADER_ENTRY, ProcessorSignature),
        other, 4);
    put(update, offsetof(INTEL_MICROCODE_HEADER, Checksum), 0, 4);
    const UByteArray bytes = toBytes(update);
    put(update, offsetof(INTEL_MICROCODE_HEADER, Checksum),
        calculateChecksum32(reinterpret_cast<const UINT32*>(bytes.constData()), (UINT32)bytes.size()), 4);
    return update;
}

TEST_CASE("An image with microcode for an unknown processor is asked for once")
{
    UINT8 type = 0;
    std::vector<std::string> updates;
    updates.push_back(microcodeFor(KNOWN, UPDATE_SIZE));
    updates.push_back(microcodeFor(UNKNOWN, UPDATE_SIZE));
    updates.push_back(microcodeFor(OTHER_UNKNOWN, UPDATE_SIZE));
    CHECK(
        requestFor(imageWith(updates), &type)
        == std::string("This image has microcode for a processor that UEFITool doesn't know yet (CPUID 400F10h). ")
            + request);
    CHECK(type == Types::IntelMicrocode);

    CHECK(requestFor(imageWith(microcodeFor(KNOWN, UPDATE_SIZE))) == "");
    CHECK(requestFor(imageWith(microcodeFor(KNOWN + 5, UPDATE_SIZE))) == ""); // Another stepping
    CHECK(requestFor(imageWith(microcodeFor(0, UPDATE_SIZE))) == "");
    std::string damaged = microcodeFor(UNKNOWN, UPDATE_SIZE);
    damaged[UPDATE_SIZE - 1]++;
    CHECK(requestFor(imageWith(damaged)) == "");
}

TEST_CASE("The other processors of an update count as well")
{
    CHECK(requestFor(imageWith(microcodeForTwo(KNOWN, KNOWN + 1))) == "");
    CHECK(requestFor(imageWith(microcodeForTwo(KNOWN, UNKNOWN))).find("(CPUID 400F10h)") != std::string::npos);
    CHECK(requestFor(imageWith(microcodeForTwo(OTHER_UNKNOWN, UNKNOWN))).find("(CPUID 500F20h)")
          != std::string::npos);
}

static std::string amdMicrocodeFor(const UINT16 processorId)
{
    std::string microcode(0x200, '\x5A');
    microcode.replace(0, sizeof(AMD_MICROCODE_HEADER), sizeof(AMD_MICROCODE_HEADER), '\0');
    put(microcode, offsetof(AMD_MICROCODE_HEADER, DateYear), 0x2024, 2);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, DateDay), 0x09, 1);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, DateMonth), 0x12, 1);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, LoaderID), 0x8002, 2);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, DataSize), 0x10, 1);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, ProcessorSignature), processorId, 2);
    return microcode;
}

TEST_CASE("An unknown processor of AMD is asked for as well")
{
    const struct {
        UINT16 processorId;
        const char* expected;
    } cases[] = {
        { 0x5020, "" },
        { 0x502F, "" }, // Another stepping
        { 0xC312, "(CPUID C30F12h)" },
        { 0x5030, "(CPUID 500F30h)" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_RAW, amdMicrocodeFor(cases[i].processorId));
        UINT8 type = 0;
        const std::string text = requestFor(ffsVolume(std::vector<std::string>(1, file)), &type);
        CHECK(text.empty() == std::string(cases[i].expected).empty());
        CHECK(text.find(cases[i].expected) != std::string::npos);
        if (!text.empty())
            CHECK(type == Types::AmdMicrocode);
    }
}

// An image with microcode for one processor and a store with one variable
static std::string imageWithVariable(const UINT32 cpuId, const std::string & name)
{
    NVAR_ENTRY_HEADER header = { };
    header.Signature = NVRAM_NVAR_ENTRY_SIGNATURE;
    header.Next = NVRAM_NVAR_NO_NEXT_ENTRY;
    header.Attributes = NVRAM_NVAR_ENTRY_VALID | NVRAM_NVAR_ENTRY_ASCII_NAME;
    const std::string content = std::string(1, '\0') + name + std::string(1, '\0') + "data";
    header.Size = (UINT16)(sizeof(header) + content.size());
    const std::string store =
        std::string(reinterpret_cast<const char*>(&header), sizeof(header)) + content + std::string(0x20, '\xFF');
    const std::string file =
        ffsFileWithGuid(std::string(NVRAM_NVAR_STORE_FILE_GUID.constData(), 16), EFI_FV_FILETYPE_RAW, store);
    return ffsVolume(std::vector<std::string>(1, file)) + microcodeFor(cpuId, UPDATE_SIZE);
}

TEST_CASE("A used Xeon 6 board is asked for, which has boot options")
{
    UINT8 type = 0;
    CHECK(requestFor(imageWithVariable(XEON_6, "Boot0001"), &type)
          == std::string("This looks like a dump of a Xeon 6 board that has been in use, and UEFITool hasn't been "
                         "tested with one yet. ")
              + request);
    CHECK(type == Types::IntelMicrocode);
    CHECK(requestFor(imageWithVariable(XEON_6, "Boot00aF")) != "");
    CHECK(requestFor(imageWithVariable(0x000A06E0, "Boot0001")) != "");
    CHECK(requestFor(imageWithVariable(0x000A06F3, "Boot0001")) != "");

    const char* const otherNames[] = { "BootOrder", "Boot000G", "Boot001", "Boot00001", "Loot0001", "PBoot0001" };
    for (size_t i = 0; i < sizeof(otherNames) / sizeof(otherNames[0]); i++) {
        CAPTURE(i);
        CHECK(requestFor(imageWithVariable(XEON_6, otherNames[i])) == "");
    }
    CHECK(requestFor(imageWith(microcodeFor(XEON_6, UPDATE_SIZE))) == "");
    CHECK(requestFor(imageWithVariable(KNOWN, "Boot0001")) == "");
    CHECK(requestFor(imageWithVariable(0x000A06C1, "Boot0001")) == "");

    // The unknown processor counts more
    CHECK(requestFor(imageWithVariable(XEON_6, "Boot0001") + microcodeFor(UNKNOWN, UPDATE_SIZE)).find("CPUID")
          != std::string::npos);
}

TEST_CASE("Microcode that only the brute-force search finds doesn't count")
{
    // The normal parse leaves the body of a section of an unknown type whole
    const std::string section = ffsSection(UNKNOWN_SECTION_TYPE, microcodeFor(UNKNOWN, UPDATE_SIZE));
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section);
    const std::string image = ffsVolume(std::vector<std::string>(1, file));
    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    REQUIRE(countItems(model, Types::IntelMicrocode) == 1);
    CHECK(requestFor(image, NULL, true) == "");
}

TEST_CASE("Processors that are not rare are known")
{
    const UINT32 intel[] = { 0x000006D8, 0x000206F2, 0x000406A9, 0x00050654, 0x000506F0,
                             0x000606C1, 0x00080665, 0x00090661, 0x000B0664 };
    for (size_t i = 0; i < sizeof(intel) / sizeof(intel[0]); i++) {
        CAPTURE(i);
        CHECK(isKnownIntelProcessor(intel[i]));
    }
    const UINT16 amd[] = { 0x0048, 0x0F00, 0x6012, 0x8900, 0xA101, 0xB400, 0xB500, 0xB50B };
    for (size_t i = 0; i < sizeof(amd) / sizeof(amd[0]); i++) {
        CAPTURE(i);
        CHECK(isKnownAmdProcessor(amd[i]));
    }
}

TEST_CASE("The lists of processors leave out the stepping")
{
    CHECK(isKnownIntelProcessor(0x000006F6)); // Family 6, model 0Fh
    CHECK(isKnownIntelProcessor(0x000B06F2));
    CHECK(isKnownIntelProcessor(0x00000F4A)); // Family 0Fh, model 4
    CHECK_FALSE(isKnownIntelProcessor(0x00100F4A));
    CHECK_FALSE(isKnownIntelProcessor(0x00010680));
    CHECK_FALSE(isKnownIntelProcessor(0x00000580)); // Family 5
    CHECK(isKnownAmdProcessor(0x0413));             // An old one
    CHECK(isKnownAmdProcessor(0xB700));
    CHECK(isKnownAmdProcessor(0xB70F));
    CHECK_FALSE(isKnownAmdProcessor(0xB710));
    CHECK(isXeon6(0x000A06DF));
    CHECK_FALSE(isXeon6(0x000B0600));
    CHECK_FALSE(isXeon6(0x000A06C0));
}

TEST_SUITE_END();

}
