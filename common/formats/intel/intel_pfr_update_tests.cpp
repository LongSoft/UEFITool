/* intel_pfr_update_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the update capsules of Intel's platform firmware resilience.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../buildoutcome.h"
#include "../../ffsbuilder.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../rawarea.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "intel_fpt.h"
#include "intel_me_manifest.h"
#include "intel_pfr.h"

namespace {

TEST_SUITE_BEGIN("intel_pfr_update");

// A manifest of the platform without definitions, padded to a page as a block
static std::string manifestBlock()
{
    return pfrBlock(1, std::string("\x1D\xCE\xB3\x02\x03\x00\x02\x21", 8) + std::string(0xF8, '\xFF'));
}

static std::string updateCapsule(const std::string & pages)
{
    return pfrBlock(2, padTo(manifestBlock(), 0x1000, '\xFF') + manifestBlock() + pages);
}

TEST_CASE("An update capsule of Intel's firmware resilience shows its manifests and its pages")
{
    const std::string flash = std::string(0x1000, 'a') + std::string(0x1000, 'b') + std::string(0x6000, 'c');
    const std::string pages = pfrUpdatePages(flash, "ww.e.eee") + std::string(0x80, '\xFF');
    const UByteArray image = toBytes(updateCapsule(pages));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(!hasMessage(parser, "Pages of the Intel PFR update capsule can't be read"));

    const UModelIndex capsule = firstItem(model, Types::PfrBlock);
    REQUIRE(capsule.isValid());
    REQUIRE(model.rowCount(capsule) == 5);
    const UINT8 types[] = { Types::PfrBlock, Types::Padding, Types::PfrBlock, Types::PfrBlockEntry,
                            Types::Padding };
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const bool sameType = model.type(model.index(i, 0, capsule)) == types[i];
        CHECK(sameType);
    }
    const UModelIndex item = model.index(3, 0, capsule);
    CHECK(str(model.name(item)) == "Update pages");
    CHECK(str(itemSubtypeToUString(Types::PfrBlockEntry, model.subtype(item))) == "Update pages");
    CHECK(model.headerSize(item) == 0x82);
    CHECK(model.bodySize(item) == 0x2000);
    CHECK(str(model.info(item))
              .find("Version: 2\nPage size: 1000h (4096)\nFlash size: 8000h (32768)\n"
                    "Pages written: 2\nPages erased: 4\nPages left alone: 2")
          != std::string::npos);
}

TEST_CASE("Pages of an update capsule that don't follow the known layout stay whole")
{
    const std::string flash(0x8000, 'a');
    const std::string known = pfrUpdatePages(flash, "ww.e.eee");
    // The page size, the size and the value of the blank pattern, the number of pages, and the size of the data
    const struct {
        size_t offset;
        UINT32 value;
        UINT32 size;
    } changes[] = { { 0x08, 0x2000, 4 }, { 0x0C, 2, 4 },       { 0x10, 0, 4 },          { 0x14, 0, 4 },
                    { 0x14, 7, 4 },      { 0x14, 0x10008, 4 }, { 0x14, 0x80000008, 4 }, { 0x18, 0x1000, 4 },
                    { 0x18, 0x3000, 4 }, { 0x1C, 1, 1 },       { 0x81, 0xE0, 1 } };
    std::vector<std::string> cases;
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        cases.push_back(known);
        put(cases.back(), changes[i].offset, changes[i].value, changes[i].size);
    }
    cases.push_back(known.substr(0, known.size() - 1));
    cases.push_back(known.substr(0, 0x81));
    cases.push_back(known.substr(0, 0x20));
    cases.push_back(ffsVolume(std::vector<std::string>(), 0x1000));
    for (size_t i = 0; i < cases.size(); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(updateCapsule(cases[i]));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex capsule = firstItem(model, Types::PfrBlock);
        REQUIRE(capsule.isValid());
        CHECK(model.rowCount(capsule) == 0);
        CHECK(hasMessage(parser, "Pages of the Intel PFR update capsule can't be read"));
    }
}

// The items below one, each with its type, name, text and size
static void listItems(const TreeModel & model, const UModelIndex & index, const std::string & indent,
                      std::vector<std::string> & lines)
{
    for (int i = 0; i < model.rowCount(index); i++) {
        const UModelIndex child = model.index(i, 0, index);
        const UString type = itemTypeToUString(model.type(child));
        const UString subtype = itemSubtypeToUString(model.type(child), model.subtype(child));
        lines.push_back(indent
                        + str(type)
                        + " | "
                        + str(subtype)
                        + " | "
                        + str(model.name(child))
                        + " | "
                        + str(model.text(child))
                        + " | "
                        + std::to_string(model.fullSize(child)));
        listItems(model, child, indent + "  ", lines);
    }
}

static UModelIndex updatePages(const TreeModel & model)
{
    return firstOfSubtype(model, Types::PfrBlockEntry, Subtypes::UpdatePagesPfrBlockEntry);
}

TEST_CASE("The flash image that an update capsule writes is shown as if it was opened itself")
{
    // Three pages of the flash are erased, and the others are written
    const std::string flash = padTo(intelImage(true), 0x8000, '\xFF');
    TreeModel flashModel;
    FfsParser flashParser(&flashModel);
    REQUIRE(flashParser.parse(toBytes(flash)) == U_SUCCESS);
    const UModelIndex flashImage = flashModel.index(0, 0);
    REQUIRE(flashModel.subtype(flashImage) == Subtypes::IntelImage);
    std::vector<std::string> expected;
    listItems(flashModel, flashImage, "", expected);
    REQUIRE(expected.size() > 5);

    const UByteArray image = toBytes(updateCapsule(pfrUpdatePages(flash, "wwwwweee")));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex pages = updatePages(model);
    REQUIRE(pages.isValid());
    CHECK(model.compressed(pages));
    CHECK(model.uncompressedData(pages) == toBytes(flash));
    CHECK(model.packing(pages) == COMPRESSION_ALGORITHM_CHUNKS);
    REQUIRE(model.rowCount(pages) == 1);
    const UModelIndex inner = model.index(0, 0, pages);
    CHECK(model.type(inner) == Types::Image);
    CHECK(model.subtype(inner) == Subtypes::IntelImage);
    CHECK(str(model.text(inner)) == "");
    std::vector<std::string> found;
    listItems(model, inner, "", found);
    CHECK(found == expected);
    CHECK(str(model.info(inner)).find("Not in the update") == std::string::npos);
}

TEST_CASE("What an update capsule leaves out of the flash is said, and gives no errors")
{
    // A volume in pages 2 and 3 with a file that goes on from the one to the other
    const UINT8 checked = FFS_ATTRIB_CHECKSUM;
    std::string file = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, std::string(0x1800, 'a'), checked);
    file[offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck) + 1] = (char)(0x100 - (0x1800 * 'a') % 0x100);
    std::string flash = padTo(intelImage(true), 0x8000, '\xFF');
    flash.replace(0x1000, 4, "code");
    flash.replace(0x2000, 0x2000, ffsVolume(std::vector<std::string>(1, file), 0x2000));
    const char* const checksumError = "Invalid file data checksum";
    const char* const emptyError = "ME region is empty";

    // Both pages of the volume are there, then one is missing, and with it the ME region
    const char* const cases[] = { "wwwwweee", "w.w.weee" };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(updateCapsule(pfrUpdatePages(flash, cases[i])));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(!hasMessage(parser, checksumError));
        CHECK(!hasMessage(parser, emptyError));
        const UModelIndex pages = updatePages(model);
        const UModelIndex inner = model.index(0, 0, pages);
        const UModelIndex meRegion = model.index(1, 0, inner);
        const UModelIndex fileItem = firstItem(model, Types::File);
        REQUIRE(fileItem.isValid());
        REQUIRE(model.subtype(meRegion) == Subtypes::MeRegion);
        const std::string fileInfo = str(model.info(fileItem));
        const bool isWhole = i == 0;
        CHECK((str(model.text(meRegion)) == "") == isWhole);
        CHECK((fileInfo.find("Data checksum: 00h, valid") != std::string::npos) == isWhole);
        if (isWhole)
            continue;
        CHECK(str(model.text(meRegion)) == "Not in the update");
        CHECK(str(model.info(meRegion)).find("Not in the update: 1000h (4096)") != std::string::npos);
        CHECK(str(model.info(inner)).find("Not in the update: 2000h (8192)") != std::string::npos);
        CHECK(fileInfo.find("Data checksum: 00h, not verified") != std::string::npos);
        CHECK(fileInfo.find("invalid") == std::string::npos);
        CHECK(fileInfo.find("Not in the update: 8") != std::string::npos);
        CHECK(str(model.text(fileItem)) == "");
    }

    // The same file with a wrong checksum is still reported where the update has all of it
    char & checksum = flash[0x2000 + 0x48 + offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck) + 1];
    checksum++;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(updateCapsule(pfrUpdatePages(flash, "w.ww.eee")))) == U_SUCCESS);
    CHECK(hasMessage(parser, checksumError));
}

TEST_CASE("An update capsule without the flash descriptor shows the volumes it has")
{
    const std::string flash = padTo(intelImage(true), 0x8000, '\xFF');
    const UByteArray image = toBytes(updateCapsule(pfrUpdatePages(flash, "..ww....")));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::Volume) == 1);
    const UModelIndex padding = model.index(0, 0, model.index(0, 0, updatePages(model)));
    CHECK(model.type(padding) == Types::Padding);
    CHECK(str(model.text(padding)) == "Not in the update");
}

TEST_CASE("An update capsule whose flash is far larger than its pages isn't put together")
{
    std::string pages(0x10000, 'e');
    pages[0] = 'w';
    const UByteArray image = toBytes(updateCapsule(pfrUpdatePages(std::string(0x1000, 'a'), pages)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex item = updatePages(model);
    REQUIRE(item.isValid());
    CHECK(model.rowCount(item) == 0);
    CHECK(!model.compressed(item));
    CHECK(str(model.info(item))
              .find("\nFlash image: not put together, it is more than 16 times as large as the opened "
                    "image")
          != std::string::npos);
    // That says nothing about other packed data of the image
    CHECK_FALSE(hasMessage(parser, "Packed data unpacks to too much"));
}

TEST_CASE("The flash image of an update capsule has the limits of the opened image")
{
    // The flash of the capsule holds an ME manifest, whose signature is verified
    std::string flash = padTo(intelImage(true), 0x8000, '\xFF');
    std::string region = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000);
    const size_t entry = ME_ROM_BYPASS_VECTOR_SIZE + sizeof(FPT_HEADER);
    put(region, entry + offsetof(FPT_HEADER_ENTRY, Offset), 0x800, 4);
    put(region, entry + offsetof(FPT_HEADER_ENTRY, Size), 0x800, 4);
    std::string manifest = meManifest("FTPR", std::string());
    put(manifest, offsetof(CPD_MANIFEST_HEADER, ModulusSize), 0x40, 4);
    put(manifest, offsetof(CPD_MANIFEST_HEADER, ExponentSize), 1, 4);
    manifest[sizeof(CPD_MANIFEST_HEADER)] = 1; // In the key
    region.replace(0x800, manifest.size(), manifest);
    flash.replace(0x1000, 0x1000, region);
    const UByteArray image = toBytes(updateCapsule(pfrUpdatePages(flash, "wwwwwwww")));
    const UINT32 limits[] = { 0, MAX_VERIFIED_ME_MANIFESTS };
    UINT32 used[2];
    size_t items[2];
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        ParserContext context(&model);
        context.reset(image);
        context.verifiedManifests = limits[i];
        context.maxItems = i == 0 ? MAX_ITEMS : 12;
        UModelIndex root;
        REQUIRE(parseImage(context, image, 0, UModelIndex(), root) == U_SUCCESS);
        used[i] = context.verifiedManifests;
        items[i] = model.itemCount();
    }
    CHECK(used[0] > 0);
    CHECK(used[1] == MAX_VERIFIED_ME_MANIFESTS);
    CHECK(items[1] < items[0]);
}

TEST_CASE("Nothing in the flash image of an update capsule can be changed")
{
    const std::string flash = padTo(intelImage(true), 0x8000, '\xFF');
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(updateCapsule(pfrUpdatePages(flash, "wwwwweee")))) == U_SUCCESS);
    const UModelIndex capsule = firstItem(model, Types::PfrBlock);
    const UModelIndex items[] = { firstItem(model, Types::Volume), updatePages(model),
                                  model.index(0, 0, updatePages(model)) };
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        CAPTURE(i);
        REQUIRE(items[i].isValid());
        ItemChanges changes;
        changes.removals.push_back(items[i]);
        const std::vector<BuildRefusal> refusals = refusalsBefore(model, changes);
        REQUIRE(refusals.size() == 1);
        CHECK(refusals[0].kind == RefusalKinds::PfrCapsule);
        CHECK(refusals[0].inTheWay.index == capsule);
    }
}

TEST_CASE("The pages of a BMC's update capsule are counted, but not put together")
{
    const std::string flash(0x8000, 'a');
    const UByteArray image = toBytes(pfrBlock(4, manifestBlock() + pfrUpdatePages(flash, "wwwwwwww")));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex item = firstItem(model, Types::PfrBlockEntry);
    REQUIRE(item.isValid());
    CHECK(model.subtype(item) == Subtypes::UpdatePagesPfrBlockEntry);
    CHECK(model.rowCount(item) == 0);
    CHECK(model.uncompressedData(item).isEmpty());
}

TEST_SUITE_END();
}
