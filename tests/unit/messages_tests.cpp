/* messages_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The numbers of messages and the lines of UEFIExtract's output. Programs read both, so the letters and numbers
 here change only together with a new major version.
 */

#include "unit_tests.h"
#include "../../common/messages.h"
#include "../../common/formats/intel/intel_pfr.h"
#include "../../common/formats/lenovo/lenovo_tcpa_block.h"
#include "../../common/formats/uefi/uefi_section.h"

namespace {

TEST_CASE("A message number is shown as the letters of its format and three digits")
{
    CHECK(str(messageNumberToUString(PfrMessages::ContentHashInvalid)) == "PFR-001");
    CHECK(str(messageNumberToUString(ImageMessages::NestedTooDeep)) == "IMG-001");
    CHECK(str(messageNumberToUString(SectionMessages::Crc32Invalid)) == "SEC-011");
    CHECK(str(messageNumberToUString(TcpaMessages::VersionHashInvalid)) == "TCPA-001");
}

TEST_CASE("A number outside of the blocks of the formats is still shown")
{
    CHECK(str(messageNumberToUString(0)) == "?-0");
    CHECK(str(messageNumberToUString(999999)) == "?-999999");
}

TEST_CASE("A message line holds the level, the number and the place of the item in the image")
{
    TreeModel model;
    const UModelIndex image = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("Image"), UString(),
                                            UString(), UByteArray(), UByteArray(0x200, '\0'), UByteArray());
    const UModelIndex section = model.addItem(0x100, Types::Section, 0, UString("Section"), UString(), UString(),
                                              UByteArray(), UByteArray(0x80, '\0'), UByteArray(), image);
    const UModelIndex unpacked = model.addItem(0x40, Types::Section, 0, UString("Unpacked"), UString(), UString(),
                                               UByteArray(), UByteArray(4, '\0'), UByteArray(), section);
    const UINT32 number = SectionMessages::Crc32Invalid;

    const Message inImage = { MessageLevels::Error, number, UString("Wrong"), section };
    CHECK(str(messageToUString(&model, inImage)) == "error SEC-011 at 100h: Wrong");

    // A message about the whole image has no place
    const Message withoutItem = { MessageLevels::Warning, number, UString("Odd"), UModelIndex() };
    CHECK(str(messageToUString(&model, withoutItem)) == "warning SEC-011: Odd");

    // A name from the image that a message quotes can't start a line of its own
    const Message quoting = { MessageLevels::Info, number, UString("Fact about a\nerror SEC-011: b"),
                              UModelIndex() };
    CHECK(str(messageToUString(&model, quoting)) == "info SEC-011: Fact about a?error SEC-011: b");

    // The offset of an item in unpacked data isn't one of the image, the packed section's is
    model.setCompressed(section, true);
    model.setCompressed(unpacked, true);
    const Message inUnpackedData = { MessageLevels::Info, number, UString("Fact"), unpacked };
    CHECK(str(messageToUString(&model, inUnpackedData)) == "info SEC-011 inside 100h: Fact");
}

}
