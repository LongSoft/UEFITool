/* amd_microcode_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of AMD microcode updates.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../bytereader.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "amd_microcode.h"

namespace {

TEST_SUITE_BEGIN("amd_microcode");

// An AMD microcode of 200h bytes
static std::string amdMicrocode()
{
    std::string microcode(0x200, '\x5A');
    microcode.replace(0, sizeof(AMD_MICROCODE_HEADER), sizeof(AMD_MICROCODE_HEADER), '\0');
    put(microcode, offsetof(AMD_MICROCODE_HEADER, DateYear), 0x2014, 2);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, DateDay), 0x09, 1);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, DateMonth), 0x12, 1);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, UpdateRevision), 0x05000119, 4);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, LoaderID), 0x8002, 2);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, DataSize), 0x10, 1);
    put(microcode, offsetof(AMD_MICROCODE_HEADER, ProcessorSignature), 0x5020, 2);
    return microcode;
}

// A padding, a microcode with a tag and one without, and a padding that holds a tag with nothing behind it
static void checkTaggedMicrocode(const TreeModel & model, const UModelIndex & parent, const std::string & tag)
{
    REQUIRE(model.rowCount(parent) == 4);
    CHECK(model.type(model.index(0, 0, parent)) == Types::Padding);
    const UModelIndex tagged = model.index(1, 0, parent);
    CHECK(model.type(tagged) == Types::AmdMicrocode);
    CHECK((model.header(tagged) == toBytes(tag)));
    CHECK((model.body(tagged) == toBytes(amdMicrocode())));
    CHECK(str(model.info(tagged)).find("\nTag: $UCODEVS") != std::string::npos);
    const UModelIndex plain = model.index(2, 0, parent);
    CHECK(model.type(plain) == Types::AmdMicrocode);
    CHECK(model.header(plain).isEmpty());
    CHECK(str(model.info(plain)).find("Tag") == std::string::npos);
    CHECK(str(model.info(plain)).find("Date: 2014-12-09\n") != std::string::npos);
    CHECK(model.type(model.index(3, 0, parent)) == Types::Padding);
}

TEST_CASE("The tag in front of an AMD microcode is the header of its item")
{
    const std::string tag("$UCODEVS");
    const std::string data =
        std::string(12, 'x') + tag + amdMicrocode() + amdMicrocode() + tag + std::string(60, 'x');
    const std::string executable = pe32Section(0, 0, 0).substr(4);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    // The microcode of an executable is only searched for in the file with this GUID
    files.push_back(ffsFileWithGuid(std::string(AMD_MICROCODE_FILE_GUID.constData(), 16), EFI_FV_FILETYPE_DRIVER,
                                    ffsSection(EFI_SECTION_PE32, executable + data)));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    checkTaggedMicrocode(model, model.index(0, 0, volume), tag);
    checkTaggedMicrocode(model, model.index(0, 0, model.index(1, 0, volume)), tag);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The reserved bytes of an AMD microcode's header are all 00h or all AAh")
{
    const struct {
        UINT8 loadControl;
        UINT8 reserved[2];
        bool isValid;
    } cases[] = {
        { 0x00, { 0x00, 0x00 }, true },  { 0xAA, { 0xAA, 0xAA }, true },  { 0x03, { 0x00, 0x00 }, true },
        { 0x00, { 0xA9, 0xA9 }, false }, { 0x00, { 0x20, 0x20 }, false }, { 0x00, { 0x00, 0xAA }, false },
        { 0x00, { 0xAA, 0x00 }, false }, { 0xA9, { 0x00, 0x00 }, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string microcode = amdMicrocode();
        put(microcode, offsetof(AMD_MICROCODE_HEADER, LoadControl), cases[i].loadControl, 1);
        put(microcode, offsetof(AMD_MICROCODE_HEADER, Reserved_1E), cases[i].reserved[0], 1);
        put(microcode, offsetof(AMD_MICROCODE_HEADER, Reserved_1F), cases[i].reserved[1], 1);
        AMD_MICROCODE_HEADER header = { };
        const UByteArray data = toBytes(microcode);
        REQUIRE(ByteReader(data).read(0, header));
        CHECK(amdMicrocodeHeaderValid(&header) == cases[i].isValid);
    }
}

TEST_CASE("The microcode of an executable is found in a raw file or section too")
{
    const std::string tag("$UCODEVS");
    const std::string data =
        std::string(12, 'x') + tag + amdMicrocode() + amdMicrocode() + tag + std::string(60, 'x');
    const std::string executable = peWithSection(data);
    const std::string guid(AMD_MICROCODE_FILE_GUID.constData(), sizeof(EFI_GUID));
    const std::string files[] = {
        ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, executable),
        ffsFileWithGuid(guid, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, executable)),
        ffsFile(0x41, EFI_FV_FILETYPE_RAW, executable),
    };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume({ files[i] }, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::ExecutableImage);
        REQUIRE(item.isValid());
        if (i < 2)
            checkTaggedMicrocode(model, item, tag);
        else
            CHECK(model.rowCount(item) == 0);
    }
}

TEST_SUITE_END();

}
