/* lenovo_obb_digest_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the files with the digest of the main volume.
 */

#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../intel/intel_boot_guard.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "lenovo_obb_digest.h"

namespace {

TEST_SUITE_BEGIN("lenovo_obb_digest");

static const size_t VOLUME_SIZE = 0x1000;

static std::string volumeWith(const char data)
{
    return ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_RAW, std::string(0x100, data)) }, VOLUME_SIZE);
}

static std::string digestOf(const std::string & data)
{
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.data(), (unsigned long)data.size(), hash);
    return std::string(reinterpret_cast<const char*>(hash), sizeof(hash));
}

static std::string withRange(const std::string & digest)
{
    std::string data = digest + std::string(sizeof(LENOVO_OBB_DIGEST_RANGE) - digest.size(), '\xFF');
    put(data, offsetof(LENOVO_OBB_DIGEST_RANGE, Address), 0xFE800000, 4);
    put(data, offsetof(LENOVO_OBB_DIGEST_RANGE, Size), VOLUME_SIZE, 4);
    return data;
}

static std::string digestFile(const UByteArray & guid, const std::string & data)
{
    return ffsFileWithGuid(std::string(guid.constData(), sizeof(EFI_GUID)), EFI_FV_FILETYPE_FREEFORM,
                           ffsSection(EFI_SECTION_RAW, data));
}

TEST_CASE("An OBB digest covers every volume of the image that has it")
{
    const std::string first = volumeWith('a');
    const std::string second = volumeWith('b');
    const std::string fits = "Volume hash: valid\n";
    const std::string blank(SHA256_HASH_SIZE, '\xFF');
    const struct {
        std::string name;
        UByteArray guid;
        std::string data;
        std::string volumes;
        std::string result; // What the info of the section holds
        std::vector<UINT32> bases;
    } cases[] = {
        { "one volume",
          LENOVO_OBB_DIGEST_FILE_GUID,
          digestOf(second),
          first + second,
          fits + "Base of the volume: 1000h",
          { 0x1000 } },
        { "two copies",
          LENOVO_OBB_DIGEST_FILE_GUID,
          digestOf(first),
          first + second + first,
          fits + "Base of the volume: 0h\nBase of the volume: 2000h",
          { 0, 0x2000 } },
        { "with a range",
          LENOVO_OBB_DIGEST_RANGE_FILE_GUID,
          withRange(digestOf(first)),
          first,
          "Volume address: FE800000h\nVolume size: 1000h (4096)\n" + fits,
          { 0 } },
        { "other volume",
          LENOVO_OBB_DIGEST_FILE_GUID,
          digestOf(second),
          first,
          "Volume hash: not verified, no volume of the image has it",
          { } },
        { "not filled in", LENOVO_OBB_DIGEST_FILE_GUID, blank, first, "Volume hash: not set", { } },
        { "other size", LENOVO_OBB_DIGEST_FILE_GUID, digestOf(first) + "x", first, "", { } },
        { "other file", UByteArray(16, 0x11), digestOf(first), first, "", { } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const std::string files = digestFile(cases[i].guid, cases[i].data);
        const UByteArray image = toBytes(cases[i].volumes + ffsVolume({ files }, VOLUME_SIZE));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex root = model.index(0, 0);
        const UModelIndex last = model.index(model.rowCount(root) - 1, 0, root);
        const UModelIndex section = model.index(0, 0, model.index(0, 0, last));
        REQUIRE(model.type(section) == Types::Section);
        const std::string info = str(model.info(section));
        CAPTURE(info);
        CHECK(info.find(cases[i].result) != std::string::npos);
        CHECK((info.find("Volume hash") == std::string::npos) == cases[i].result.empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
        if (cases[i].result.find("no volume of the image has it") != std::string::npos) {
            CHECK(hasUnplacedHash(model, section, IntegrityMechanisms::LenovoObbDigest));
            continue;
        }
        const std::vector<INTEGRITY_RECORD> records = integrityOf(model, section);
        REQUIRE(records.size() == cases[i].bases.size());
        std::string stored;
        for (size_t r = 0; r < records.size(); r++)
            stored += str(usprintf("SHA-256 at 4h over %Xh+1000h: right\n", cases[i].bases[r]));
        CHECK(storedHashes(model, section, image) == stored);
        for (size_t r = 0; r < records.size(); r++) {
            CHECK(records[r].mechanism == IntegrityMechanisms::LenovoObbDigest);
            CHECK(records[r].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
            CHECK(records[r].result == IntegrityResults::Valid);
            CHECK(records[r].offset == cases[i].bases[r]);
            CHECK(records[r].size == VOLUME_SIZE);
        }
        if (records.size() == 2)
            CHECK(records[0].group != records[1].group);
    }
}

TEST_CASE("The volumes in a volume aren't tried for an OBB digest")
{
    const std::string nested = volumeWith('a');
    const std::string outer = ffsVolume({ ffsFile(0x32, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                                                  ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, nested)) });
    const std::string files = digestFile(LENOVO_OBB_DIGEST_FILE_GUID, digestOf(nested));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(outer + ffsVolume({ files }, VOLUME_SIZE))) == U_SUCCESS);
    CHECK(countIntegrity(model, model.index(0, 0)) == 1);
    const UModelIndex last = model.index(model.rowCount(model.index(0, 0)) - 1, 0, model.index(0, 0));
    CHECK(hasUnplacedHash(model, firstItem(model, Types::Section, last), IntegrityMechanisms::LenovoObbDigest));
}

TEST_CASE("A volume that the PSP of an AMD image unpacks isn't tried for an OBB digest")
{
    const std::string packed =
        ffsVolume({ ffsFile(0x51, EFI_FV_FILETYPE_RAW, std::string(0x1000, 'x'), FFS_ATTRIB_FIXED) });
    const std::string volume = ffsVolume({ digestFile(LENOVO_OBB_DIGEST_FILE_GUID, digestOf(packed)) });
    std::string image = amdImageWithCompressedBios(0x9BFFFE0, false);
    image.replace(0x30000, volume.size(), volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    REQUIRE(countItems(model, Types::Volume) == 2);
    const UModelIndex section = firstItem(model, Types::Section);
    CHECK(countIntegrity(model, model.index(0, 0)) == 1);
    CHECK(hasUnplacedHash(model, section, IntegrityMechanisms::LenovoObbDigest));
    CHECK(str(model.info(section)).find("Volume hash: not verified, no volume of the image has it")
          != std::string::npos);
}

TEST_CASE("An OBB digest isn't verified when there is too much to hash")
{
    TreeModel model;
    ParserContext context(&model);
    const UString empty;
    const UModelIndex image = model.addItem(0, Types::Image, 0, UString("image"), empty, empty, UByteArray(),
                                            UByteArray(0x200, 'a'), UByteArray());
    (void)model.addItem(0, Types::Volume, 0, UString("volume"), empty, empty, UByteArray(), UByteArray(0x100, 'a'),
                        UByteArray(), image);
    const UModelIndex section =
        model.addItem(0x100, Types::Section, 0, UString("section"), empty, empty, UByteArray(),
                      toBytes(digestOf(std::string(0x100, 'a'))), UByteArray(), image);
    context.verifyLater(ItemLists::LenovoObbDigests, section);
    context.hashingBudget = 0xFF;
    verifyLenovoObbDigests(context);
    CHECK(str(model.info(section)) == "Volume hash: not verified, there is too much to hash\n");
}

TEST_SUITE_END();

}
