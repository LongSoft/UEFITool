/* lenovo_tpm_firmware_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the firmware for the TPM chip in the flash of ThinkPads.
 */

#include <cstddef>
#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_file.h"
#include "lenovo_tpm_firmware.h"

namespace {

TEST_SUITE_BEGIN("lenovo_tpm_firmware");

static std::string block(const std::string & vendor, const UINT64 version, const std::string & data)
{
    std::string header = "TPMD" + std::string(8, '\0') + vendor + '\0' + std::string(8, '\0');
    put(header, offsetof(LENOVO_TPM_FIRMWARE_HEADER, Revision), LENOVO_TPM_FIRMWARE_REVISION, 4);
    put(header, offsetof(LENOVO_TPM_FIRMWARE_HEADER, DataSize), data.size(), 4);
    put(header, offsetof(LENOVO_TPM_FIRMWARE_HEADER, VersionMinor), version, 8);
    header.resize(LENOVO_TPM_FIRMWARE_HEADER_SIZE, '\xFF');
    return header + data;
}

TEST_CASE("TPM firmware in the flash of ThinkPads has the name of its vendor and its version")
{
    const struct {
        std::string vendor;
        UINT64 version; // As in the header
        std::string text;
        std::string lines;
    } cases[] = {
        { "NTC", 0x0003000100070002ULL, "Nuvoton 7.2.3.1", "TPM vendor: Nuvoton\nFirmware version: 7.2.3.1" },
        { "IFX", 0x0041C005000F0016ULL, "Infineon 15.22.16832.5",
          "TPM vendor: Infineon\nFirmware version: 15.22.16832.5" },
        { "ABC", 0x0003000100070002ULL, "ABC 7.2", "TPM vendor: ABC\nFirmware version: 7.2\nBuild: 30001h" },
    };
    const std::string volume = ffsVolume({ ffsFile(0x51, EFI_FV_FILETYPE_RAW, "content") }, 0x1000);
    const std::string last = ffsVolume({ ffsFile(0x52, EFI_FV_FILETYPE_RAW, "other") }, 0x1000);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string firmware = block(cases[i].vendor, cases[i].version, "firmware for the chip");
        std::string rest = firmware;
        rest.resize(0x2000, '\xFF');
        const UByteArray image = toBytes(volume + rest + last);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(parser.getMessages().empty());
        REQUIRE(countItems(model, Types::LenovoTpmFirmware) == 1);
        const UModelIndex index = firstItem(model, Types::LenovoTpmFirmware);
        CHECK(str(model.name(index)) == "Lenovo TPM firmware");
        CHECK(str(model.text(index)) == cases[i].text);
        CHECK(str(model.info(index)).find(cases[i].lines) != std::string::npos);
        CHECK(model.base(index) == volume.size());
        CHECK(model.header(index).size() == LENOVO_TPM_FIRMWARE_HEADER_SIZE);
        CHECK(byteString(model.body(index)) == "firmware for the chip");
    }
}

TEST_CASE("The size of TPM firmware in ThinkPads needs a sound header and all of the data")
{
    const std::string good = block("NTC", 0, "data");
    const auto changed = [&good](const size_t offset, const char value) {
        std::string data = good;
        data[offset] = value;
        return data;
    };
    const struct {
        std::string data;
        size_t size;
    } cases[] = {
        { good, good.size() },
        { good + "behind it", good.size() },
        { good.substr(0, good.size() - 1), 0 },
        { good.substr(0, sizeof(LENOVO_TPM_FIRMWARE_HEADER) - 1), 0 },
        { block("NTC", 0, ""), 0 },
        { changed(offsetof(LENOVO_TPM_FIRMWARE_HEADER, Signature), 't'), 0 },
        { changed(offsetof(LENOVO_TPM_FIRMWARE_HEADER, Revision), 2), 0 },
        { changed(offsetof(LENOVO_TPM_FIRMWARE_HEADER, DataSize) + 3, '\xFF'), 0 },
        { changed(offsetof(LENOVO_TPM_FIRMWARE_HEADER, Vendor), 'n'), 0 },
        { changed(offsetof(LENOVO_TPM_FIRMWARE_HEADER, Vendor) + 3, 'C'), 0 },
        { changed(sizeof(LENOVO_TPM_FIRMWARE_HEADER), '\0'), 0 },
        { changed(LENOVO_TPM_FIRMWARE_HEADER_SIZE - 1, '\0'), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray data = toBytes(cases[i].data);
        TreeModel model;
        ParserContext context(&model);
        RawAreaSearch search(context, data);
        CHECK(lenovoTpmFirmwareSize(search, 0) == cases[i].size);
    }
}

TEST_SUITE_END();

}
