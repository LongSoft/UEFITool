/* volumeversion_tests.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include <string>
#include <vector>

#include "../../common/compression/tiano.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/volumeversion.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("volume version");

static std::string packedSectionOf(const std::string & sections)
{
    const UByteArray stream = tianoCompress(toBytes(sections), COMPRESSION_ALGORITHM_EFI11);
    return compressedSection(stream, (UINT32)sections.size());
}

static std::string peiCore(const bool knowsVersion3)
{
    return coreFile('P', EFI_FV_FILETYPE_PEI_CORE, knowsVersion3);
}

static std::string dxeCore(const bool knowsVersion3)
{
    return coreFile('D', EFI_FV_FILETYPE_DXE_CORE, knowsVersion3);
}

// What is in the way in an image of a volume with these files and one with the file A: the letter of that item,
// and why. Empty if nothing is
static std::string problemIn(const std::vector<std::string> & files, const std::string & volume)
{
    const Parsed parsed(ffsVolume(files) + volume);
    const UModelIndex index = parsed.model.parent(parsed.file('A'));
    const VersionProblem problem = problemOfVersion3(parsed.model, index);
    if (problem.text.isEmpty())
        return problem.item.isValid() ? "an item without a text" : "";
    std::string item = "volume";
    if (problem.item != index)
        item = std::string(1, parsed.model.header(problem.item).at(0));
    return item + ": " + str(problem.text);
}

static std::string problemWith(const std::string & firstCore, const std::string & secondCore,
                               const std::string & thirdCore = "")
{
    std::vector<std::string> files;
    const std::string cores[] = { firstCore, secondCore, thirdCore };
    for (size_t i = 0; i < sizeof(cores) / sizeof(cores[0]); i++) {
        if (!cores[i].empty())
            files.push_back(cores[i]);
    }
    return problemIn(files, volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
}

TEST_CASE("A volume can become one of version 3 when all cores hold the GUID of that")
{
    CHECK(problemWith(peiCore(true), dxeCore(true)) == "");
    CHECK(problemWith(peiCore(false), dxeCore(true)) == "P: The PEI core can't read FFSv3");
    CHECK(problemWith(peiCore(true), dxeCore(false)) == "D: The DXE core can't read FFSv3");
    const std::string second = coreFile('Q', EFI_FV_FILETYPE_PEI_CORE, false);
    CHECK(problemWith(peiCore(true), second, dxeCore(true)) == "Q: The PEI core can't read FFSv3");
}

TEST_CASE("Without a core, nothing tells which versions firmware can read")
{
    CHECK(problemWith("", dxeCore(true))
          == "volume: The image has no PEI core, so nothing tells whether its firmware can read FFSv3");
    CHECK(problemWith(peiCore(true), "")
          == "volume: The image has no DXE core, so nothing tells whether its firmware can read FFSv3");
}

TEST_CASE("Only the code of a core tells which versions it can read")
{
    const std::string code = ffsSection(EFI_SECTION_PE32, coreCode(true));
    const std::string packed = ffsFile('D', EFI_FV_FILETYPE_DXE_CORE, packedSectionOf(code));
    CHECK(problemWith(peiCore(true), packed) == "");
    const std::string other = ffsSection(EFI_SECTION_PE32, coreCode(false));
    const std::string packedOther = ffsFile('D', EFI_FV_FILETYPE_DXE_CORE, packedSectionOf(other));
    CHECK(problemWith(peiCore(true), packedOther) == "D: The DXE core can't read FFSv3");

    // A volume in its file has drivers of its own, and here one of version 3 besides
    std::string volume = volumeOf(coreFile('E', EFI_FV_FILETYPE_DRIVER), fileWith('F', 0x20));
    std::string sections = other + std::string((4 - other.size() % 4) % 4, '\0');
    sections += ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volume);
    CHECK(problemWith(peiCore(true), ffsFile('D', EFI_FV_FILETYPE_DXE_CORE, sections))
          == "D: The DXE core can't read FFSv3");
}

TEST_CASE("A volume with a SEC or PEI core keeps its version, and so does one with such a core in packed data")
{
    const std::string cores[] = { peiCore(true), dxeCore(true) };
    const std::vector<std::string> files(cores, cores + 2);
    const UINT8 types[] = { EFI_FV_FILETYPE_SECURITY_CORE, EFI_FV_FILETYPE_PEI_CORE };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string core = coreFile('C', types[i]);
        CHECK(problemIn(files, volumeOf(fileWith('A', 0x20), core))
              == "C: The volume has a SEC or PEI core, which firmware finds in ways of its own");
        const std::string packed =
            packedSectionOf(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volumeOf(core, fileWith('B', 0x20))));
        CHECK(problemIn(files, volumeOf(fileWith('A', 0x20), ffsFile('V', EFI_FV_FILETYPE_FREEFORM, packed)))
              == "C: The volume has a SEC or PEI core, which firmware finds in ways of its own");
    }
    const std::string another = volumeOf(fileWith('A', 0x20), coreFile('E', EFI_FV_FILETYPE_DXE_CORE));
    CHECK(problemIn(files, another) == "");
}

TEST_CASE("Only a plain volume of version 2 can become one of version 3")
{
    const std::string cores[] = { peiCore(true), dxeCore(true) };
    const std::vector<std::string> files(cores, cores + 2);
    const std::string plain = volumeOf(fileWith('A', 0x20), fileWith('B', 0x20));
    const std::string wrongKind = "volume: The volume isn't a standard FFSv2 one, and only those can become FFSv3";
    CHECK(problemIn(files, withFileSystem(plain, EFI_FIRMWARE_FILE_SYSTEM3_GUID)) == wrongKind);
    CHECK(problemIn(files, withFileSystem(plain, EFI_FIRMWARE_FILE_SYSTEM_GUID)) == wrongKind);
    std::string volume = plain;
    volume[0x37] = 1;
    CHECK(problemIn(files, volume) == wrongKind);

    const std::string file = oldLargeFile('L', std::string(0x20, 'l'));
    CHECK(problemIn(files, volumeOf(fileWith('A', 0x20), file))
          == "L: The volume has a large file of a form that only FFSv2 has");
}

TEST_CASE("A volume with a section whose size is the mark of the longer header keeps its version")
{
    static const size_t MARK = 0xFFFFFF;
    const std::string cores[] = { peiCore(true), dxeCore(true) };
    const std::vector<std::string> files(cores, cores + 2);
    const struct {
        size_t size;
        const char* problem;
    } cases[] = { { MARK - 1, "" },
                  { MARK, "\xFF: The volume has a section of FFFFFFh bytes, which marks a larger one in FFSv3" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string section =
            ffsSection(EFI_SECTION_RAW, std::string(cases[i].size - sizeof(EFI_COMMON_SECTION_HEADER), 's'));
        const std::string file = ffsFile('S', EFI_FV_FILETYPE_FREEFORM, packedSectionOf(section));
        CHECK(problemIn(files, volumeOf(fileWith('A', 0x20), file)) == cases[i].problem);
        // One in a volume of its own doesn't count
        const std::string inner =
            ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volumeOf(file, fileWith('B', 0x20)));
        const std::string holder = ffsFile('V', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, inner);
        CHECK(problemIn(files, volumeOf(fileWith('A', 0x20), holder)) == "");
    }
}

TEST_CASE("A volume becomes one of version 3 by its GUID alone")
{
    const std::string plain = volumeOf(fileWith('A', 0x20), fileWith('B', 0x20));
    std::string wanted = plain;
    wanted.replace(0x10, 16, textOf(EFI_FIRMWARE_FILE_SYSTEM3_GUID));
    CHECK(textOf(withVersion3(toBytes(plain))) == wanted);
    CHECK(textOf(withVersion3(toBytes(plain.substr(0, 0x1F)))) == plain.substr(0, 0x1F));
}

TEST_SUITE_END();

} // namespace
