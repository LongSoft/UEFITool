/* resumemodules_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the search for PEI modules that run during the resume from S3.
 */

#include <string>
#include <vector>

#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/messages.h"
#include "../../common/parsercontext.h"
#include "../../common/resumemodules.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("resumemodules");

static std::string guidOf(const char letter)
{
    return std::string(sizeof(EFI_GUID) - 1, letter) + "!";
}

// A tree with volumes and files, whose GUIDs are made of a letter
struct ResumeImage {
    TreeModel model;
    ParserContext context;
    UModelIndex image;

    ResumeImage() : context(&model)
    {
        context.hashingBudget = 0x10000;
        image = model.addItem(0, Types::Image, 0, UString("image"), UString(), UString(), UByteArray(),
                              UByteArray(0x1000, '\x5A'), UByteArray(), Fixed, UModelIndex());
    }

    UModelIndex addVolume(const UINT32 base)
    {
        return model.addItem(base, Types::Volume, 0, UString("volume"), UString(), UString(), UByteArray(),
                             UByteArray(0x400, '\x5A'), UByteArray(), Fixed, image);
    }

    // A file whose executable has these bytes
    void addFile(const UModelIndex & volume, const UINT8 type, const char letter,
                 const std::string & bytes = "code", const char* text = "")
    {
        const UModelIndex file = model.addItem(
            0, Types::File, type, UString("name ") + UString(std::string(1, letter).c_str()), UString(text),
            UString(), toBytes(guidOf(letter) + "more"), UByteArray(0x80, '\x5A'), UByteArray(), Fixed, volume);
        const UModelIndex section =
            model.addItem(0, Types::Section, 0, UString("PE32 image section"), UString(), UString(), UByteArray(),
                          toBytes(bytes), UByteArray(), Fixed, file);
        context.verifyLater(ItemLists::EfiExecutables, section);
    }

    std::vector<Message> report()
    {
        const size_t before = context.messageCount();
        reportResumeModules(context);
        const std::vector<Message> messages = context.getMessages();
        return std::vector<Message>(messages.begin() + before, messages.end());
    }
};

TEST_CASE("A PEI module in a DXE volume is reported when a driver has its GUID")
{
    const struct {
        std::string name;
        UINT8 driver;
        std::string bytes; // Of the driver
        UINT8 neighbor;    // Another file next to the module
        bool isReported;
    } cases[] = {
        { "driver", EFI_FV_FILETYPE_DRIVER, "abc" + guidOf('M'), EFI_FV_FILETYPE_DRIVER, true },
        { "MM driver", EFI_FV_FILETYPE_MM, guidOf('M') + "abc", EFI_FV_FILETYPE_DRIVER, true },
        { "MM driver next to it", EFI_FV_FILETYPE_DRIVER, guidOf('M'), EFI_FV_FILETYPE_MM, true },
        { "another GUID", EFI_FV_FILETYPE_DRIVER, guidOf('N'), EFI_FV_FILETYPE_DRIVER, false },
        { "cut GUID", EFI_FV_FILETYPE_DRIVER, guidOf('M').substr(0, 15), EFI_FV_FILETYPE_DRIVER, false },
        { "another PEI module", EFI_FV_FILETYPE_PEIM, guidOf('M'), EFI_FV_FILETYPE_DRIVER, false },
        { "volume of PEI modules", EFI_FV_FILETYPE_DRIVER, guidOf('M'), EFI_FV_FILETYPE_PEIM, false },
        { "volume with the PEI core", EFI_FV_FILETYPE_DRIVER, guidOf('M'), EFI_FV_FILETYPE_PEI_CORE, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        ResumeImage test;
        const UModelIndex volume = test.addVolume(0x400);
        test.addFile(volume, EFI_FV_FILETYPE_PEIM, 'M', "code", "ResumePeim");
        test.addFile(volume, cases[i].neighbor, 'P');
        if (cases[i].neighbor == EFI_FV_FILETYPE_PEI_CORE)
            test.addFile(volume, EFI_FV_FILETYPE_DRIVER, 'Q');
        // The one that has the GUID is in another volume
        test.addFile(test.addVolume(0x800), cases[i].driver, 'D', cases[i].bytes);
        const std::vector<Message> messages = test.report();
        const size_t count = cases[i].isReported ? 1 : 0;
        REQUIRE(messages.size() == count);
        if (!cases[i].isReported)
            continue;
        CHECK(messages[0].level == MessageLevels::Warning);
        CHECK(messages[0].number == ImageMessages::ResumeModules);
        CHECK(messages[0].index == volume);
        CHECK(str(messages[0].text)
              == "DXE volume has a PEI module that a driver refers to, so S3 resume may run it: ResumePeim");
    }
}

TEST_CASE("The PEI modules of a DXE volume share one message, which names the first of them")
{
    ResumeImage test;
    const UModelIndex volume = test.addVolume(0);
    std::string guids;
    for (char letter = 'A'; letter < 'G'; letter++) {
        test.addFile(volume, EFI_FV_FILETYPE_PEIM, letter);
        guids += guidOf(letter);
    }
    test.addFile(volume, EFI_FV_FILETYPE_PEIM, 'Z');
    test.addFile(volume, EFI_FV_FILETYPE_DRIVER, 'X', guids);
    const std::vector<Message> messages = test.report();
    REQUIRE(messages.size() == 1);
    CHECK(str(messages[0].text)
          == "DXE volume has PEI modules that a driver refers to, so S3 resume may run them: "
             "name A, name B, name C, name D and 2 more");
}

TEST_CASE("Drivers aren't searched for PEI modules when the image had too much data already")
{
    ResumeImage test;
    const UModelIndex volume = test.addVolume(0);
    test.addFile(volume, EFI_FV_FILETYPE_PEIM, 'M');
    test.addFile(volume, EFI_FV_FILETYPE_DRIVER, 'D', guidOf('M'));
    test.context.hashingBudget = sizeof(EFI_GUID) - 1;
    CHECK(test.report().empty());
}

TEST_SUITE_END();

}
