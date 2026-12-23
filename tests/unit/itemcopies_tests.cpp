/* itemcopies_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of finding the copies of an item in an image.
 */

#include <string>
#include <vector>

#include "../../common/compression/tiano.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/itemcopies.h"
#include "../../common/types.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("item copies");

static void collectFiles(const TreeModel & model, const UModelIndex & index, const char letter,
                         std::vector<UModelIndex> & files)
{
    if (model.type(index) == Types::File && model.header(index).at(0) == letter)
        files.push_back(index);
    for (int i = 0; i < model.rowCount(index); i++)
        collectFiles(model, model.index(i, 0, index), letter, files);
}

// All files of a letter in the order of the tree
static std::vector<UModelIndex> filesOf(const Parsed & image, const char letter)
{
    std::vector<UModelIndex> files;
    collectFiles(image.model, image.model.index(0, 0), letter, files);
    return files;
}

static std::string packedFile(const std::string & volume)
{
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volume);
    const UByteArray stream = tianoCompress(toBytes(section), COMPRESSION_ALGORITHM_TIANO);
    return ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, compressedSection(stream, (UINT32)section.size()));
}

static std::string module(const std::string & te)
{
    return ffsFile('M', EFI_FV_FILETYPE_PEIM, te);
}

TEST_CASE("Files with one GUID are copies when they hold the same, also in packed data")
{
    const std::string a = fileWith('A', 0x20);
    const Parsed image(volumeOf(a, fileWith('B', 0x20))
                       + volumeOf(packedFile(volumeOf(a, fileWith('C', 0x20))), fileWith('A', 0x30))
                       + volumeOf(fileWith('D', 0x20), a));
    const std::vector<UModelIndex> files = filesOf(image, 'A');
    REQUIRE(files.size() == 4);
    REQUIRE(image.model.compressed(files[1]));
    const ItemCopies first = copiesOf(image.model, files[0]);
    REQUIRE(first.same.size() == 2);
    CHECK(first.same[0] == files[1]);
    CHECK(first.same[1] == files[3]);
    REQUIRE(first.others.size() == 1);
    CHECK(first.others[0] == files[2]);
    const ItemCopies packed = copiesOf(image.model, files[1]);
    REQUIRE(packed.same.size() == 2);
    CHECK(packed.same[0] == files[0]);
    const ItemCopies other = copiesOf(image.model, files[2]);
    CHECK(other.same.empty());
    CHECK(other.others.size() == 3);
    CHECK(copiesOf(image.model, image.file('B')).same.empty());

    // The sections at the same place in those files
    const ItemCopies sections = copiesOf(image.model, image.model.index(0, 0, files[0]));
    REQUIRE(sections.same.size() == 2);
    CHECK(sections.same[0] == image.model.index(0, 0, files[1]));
    CHECK(sections.same[1] == image.model.index(0, 0, files[3]));
    CHECK(sections.others == first.others);
}

TEST_CASE("Code linked for another address is a copy, and other code isn't")
{
    const std::string te = teLinkedFor(0x10000);
    const std::string moved = teLinkedFor(0x20000);
    std::string changed = moved;
    changed[changed.size() - 0x20] = 'X';
    const std::string fixed = teLinkedFor(0x20000, false);
    const std::string end = fileWith('Z', 0x20);
    const Parsed image(volumeOf(module(te), end)
                       + volumeOf(module(moved), end)
                       + volumeOf(module(changed), end)
                       + volumeOf(module(fixed), end));
    const std::vector<UModelIndex> files = filesOf(image, 'M');
    REQUIRE(files.size() == 4);
    const ItemCopies copies = copiesOf(image.model, files[0]);
    REQUIRE(copies.same.size() == 1);
    CHECK(copies.same[0] == files[1]);
    REQUIRE(copies.others.size() == 2);
    CHECK(copies.others[0] == files[2]);
    CHECK(copies.others[1] == files[3]);
}

TEST_CASE("Files of another type or with other sections aren't copies")
{
    const std::string raw = ffsSection(EFI_SECTION_RAW, std::string(0x20, 'A'));
    const std::string end = fileWith('Z', 0x20);
    const Parsed image(volumeOf(ffsFile('A', EFI_FV_FILETYPE_FREEFORM, raw), end)
                       + volumeOf(ffsFile('A', EFI_FV_FILETYPE_DRIVER, raw), end)
                       + volumeOf(ffsFile('A', EFI_FV_FILETYPE_FREEFORM, raw + raw), end));
    const ItemCopies copies = copiesOf(image.model, filesOf(image, 'A')[0]);
    CHECK(copies.same.empty());
    CHECK(copies.others.size() == 2);
}

TEST_CASE("Volumes with a copy lead to it")
{
    const std::string volume = volumeOf(fileWith('A', 0x20), fileWith('B', 0x20));
    const Parsed image(volume + volumeOf(fileWith('C', 0x20), fileWith('D', 0x20)) + volume);
    const UModelIndex root = image.model.index(0, 0);
    const UModelIndex first = image.model.index(0, 0, root);
    const UModelIndex last = image.model.index(image.model.rowCount(root) - 1, 0, root);
    REQUIRE(image.model.type(last) == Types::Volume);
    const ItemCopies copies = copiesOf(image.model, first);
    REQUIRE(copies.same.size() == 1);
    CHECK(copies.same[0] == last);
    CHECK(copies.others.empty());
    CHECK(copiesOf(image.model, image.model.parent(image.file('C'))).same.empty());
}

static void collectItems(const TreeModel & model, const UModelIndex & index, std::vector<UModelIndex> & items)
{
    items.push_back(index);
    for (int i = 0; i < model.rowCount(index); i++)
        collectItems(model, model.index(i, 0, index), items);
}

TEST_CASE("Two items are copies when each is one of the other")
{
    const std::string a = fileWith('A', 0x20);
    const std::string pad = ffsFile('\xFF', EFI_FV_FILETYPE_PAD, std::string(0x20, '\xFF'));
    const std::string volume = volumeOf(a + module(teLinkedFor(0x10000)), pad);
    const Parsed image(volume
                       + volumeOf(packedFile(volumeOf(a, pad)), module(teLinkedFor(0x20000)))
                       + volumeOf(fileWith('A', 0x30), a + a)
                       + volume);
    std::vector<UModelIndex> items;
    collectItems(image.model, image.model.index(0, 0), items);
    size_t count = 0;
    for (size_t i = 0; i < items.size(); i++) {
        const std::vector<UModelIndex> same = copiesOf(image.model, items[i]).same;
        for (size_t k = 0; k < items.size(); k++) {
            CAPTURE(i);
            CAPTURE(k);
            const bool isOne = std::find(same.begin(), same.end(), items[k]) != same.end();
            CHECK(areCopies(image.model, items[i], items[k]) == isOne);
            count += isOne;
        }
    }
    CHECK(count > 40);
}

TEST_CASE("Pad files, items of other types and items that aren't built have no part in it")
{
    const std::string a = fileWith('A', 0x20);
    Parsed image(volumeOf(a, padFile(0x100), a, padFile(0x100)) + volumeOf(a, fileWith('Z', 0x20)));
    const std::vector<UModelIndex> files = filesOf(image, 'A');
    REQUIRE(files.size() == 3);
    CHECK(copiesOf(image.model, files[0]).same.size() == 2);
    image.model.setAction(image.model.parent(files[2]), Actions::Remove);
    CHECK(copiesOf(image.model, files[0]).same.size() == 1);
    const std::vector<UModelIndex> pads = filesOf(image, '\xFF');
    REQUIRE(pads.size() == 2);
    CHECK(copiesOf(image.model, pads[0]).same.empty());
    CHECK(copiesOf(image.model, image.model.index(0, 0)).same.empty());
    CHECK(copiesOf(image.model, UModelIndex()).same.empty());
}

TEST_SUITE_END();

}
