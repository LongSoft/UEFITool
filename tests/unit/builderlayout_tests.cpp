/* builderlayout_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Images built again from the items of their trees.
 */

#include <string>
#include <vector>

#include "../../common/bytereader.h"
#include "../../common/compression/tiano.h"
#include "../../common/ffsbuilder.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/parserinvariants.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("builder layout");

static std::string textOf(const UByteArray & bytes)
{
    return std::string(bytes.constData(), (size_t)bytes.size());
}

// A file with one raw section of a size, filled with a letter
static std::string fileWith(const char letter, const size_t size, const UINT8 attributes = 0)
{
    return ffsFile((UINT8)letter, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(size, letter)),
                   attributes);
}

static std::string padFile(const size_t size, const UINT8 guidByte = 0xFF)
{
    return ffsFile(guidByte, EFI_FV_FILETYPE_PAD, std::string(size - sizeof(EFI_FFS_FILE_HEADER), '\xFF'));
}

static std::string volumeOf(const std::string & first, const std::string & second, const std::string & third = "",
                            const std::string & fourth = "")
{
    std::vector<std::string> files;
    const std::string all[] = { first, second, third, fourth };
    for (size_t i = 0; i < 4; i++) {
        if (!all[i].empty())
            files.push_back(all[i]);
    }
    return ffsVolume(files);
}

// The same volume with blocks of 100h bytes
static std::string withSmallBlocks(std::string volume)
{
    const size_t count = volume.size() / 0x100;
    put(volume, 0x38, count, 4);
    put(volume, 0x3C, 0x100, 4);
    put(volume, 0x32, 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < 0x48; i += 2)
        sum = (UINT16)(sum + (UINT8)volume[i] + ((UINT8)volume[i + 1] << 8));
    put(volume, 0x32, (UINT16)(0x10000 - sum), 2);
    return volume;
}

// The first file with raw data of a letter, wherever it is
static UModelIndex fileOf(const TreeModel & model, const UModelIndex & index, const char letter)
{
    if (model.type(index) == Types::File && model.header(index).at(0) == letter)
        return index;
    UModelIndex found;
    for (int i = 0; i < model.rowCount(index) && !found.isValid(); i++)
        found = fileOf(model, model.index(i, 0, index), letter);
    return found;
}

struct Parsed {
    TreeModel model;
    std::vector<std::string> messages;
    explicit Parsed(const std::string & image)
    {
        FfsParser parser(&model);
        const UByteArray bytes = toBytes(image);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(bytes).empty());
        const std::vector<Message> found = parser.getMessages();
        for (size_t i = 0; i < found.size(); i++)
            messages.push_back(std::string(messageToUString(&model, found[i]).toLocal8Bit()));
    }
    UModelIndex file(const char letter) const
    {
        const UModelIndex found = fileOf(model, model.index(0, 0), letter);
        REQUIRE(found.isValid());
        return found;
    }
    UModelIndex raw(const char letter) const { return model.index(0, 0, file(letter)); }
    UINT32 place(const char letter) const { return model.offset(file(letter)); }
    size_t dataSize(const char letter) const { return (size_t)model.bodySize(raw(letter)); }
};

static ReplaceResult resized(const Parsed & before, const char letter, const size_t size, std::string & image,
                             std::vector<BuildLogEntry>* log = NULL)
{
    const ItemReplacement change = { before.raw(letter), toBytes(std::string(size, letter)), true };
    FfsBuilder builder(&before.model);
    UByteArray built;
    const ReplaceResult result =
        builder.replace(before.model.index(0, 0), std::vector<ItemReplacement>(1, change), built);
    image = textOf(built);
    if (log)
        *log = builder.log();
    return result;
}

// The image with the data of one file in another size, which has to be possible and leave the image as right as it
// was
static std::string withSize(const Parsed & before, const char letter, const size_t size,
                            std::vector<BuildLogEntry>* log = NULL)
{
    std::string image;
    REQUIRE(resized(before, letter, size, image, log).error == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(after.dataSize(letter) == size);
    CHECK(after.messages == before.messages);
    return image;
}

static size_t countOf(const std::vector<BuildLogEntry> & log, const UINT8 result)
{
    size_t count = 0;
    for (size_t i = 0; i < log.size(); i++)
        count += log[i].result == result ? 1 : 0;
    return count;
}

TEST_CASE("A file that grows takes the next pad file, and nothing else moves")
{
    const std::string image =
        volumeOf(fileWith('A', 0x100), padFile(0x200, 0x77), fileWith('B', 0x100), fileWith('C', 0x100));
    const Parsed before(image);
    std::vector<BuildLogEntry> log;
    const std::string result = withSize(before, 'A', 0x180, &log);
    CHECK(result.size() == image.size());
    CHECK(countOf(log, BuildResults::Moved) == 0);
    const Parsed after(result);
    CHECK(after.place('B') == before.place('B'));
    CHECK(after.place('C') == before.place('C'));
    // The rest of the room is a pad file with the GUID of the others in the volume
    const UModelIndex pad = after.model.index(1, 0, after.model.parent(after.file('A')));
    CHECK(after.model.subtype(pad) == EFI_FV_FILETYPE_PAD);
    CHECK(after.model.fullSize(pad) == 0x180);
    CHECK(after.model.header(pad).at(0) == 0x77);

    // Room that is just right needs none, and what is smaller than a pad file can't be filled
    const Parsed exact(withSize(before, 'A', 0x300));
    CHECK(exact.place('B') == before.place('B'));
    CHECK(exact.model.subtype(exact.model.index(1, 0, exact.model.parent(exact.file('A'))))
          != EFI_FV_FILETYPE_PAD);
    log.clear();
    const Parsed close(withSize(before, 'A', 0x2F0, &log));
    CHECK(countOf(log, BuildResults::Moved) > 0);
}

TEST_CASE("Files behind a larger one move into the free space of the volume")
{
    const std::string image = volumeOf(fileWith('A', 0x100), fileWith('B', 0xFD), fileWith('C', 0x100));
    const Parsed before(image);
    std::vector<BuildLogEntry> log;
    const std::string result = withSize(before, 'A', 0x121, &log);
    CHECK(result.size() == image.size());
    const Parsed after(result);
    CHECK(after.place('B') == before.place('B') + 0x20);
    CHECK(after.place('C') == before.place('C') + 0x20);
    CHECK(after.model.full(after.file('B')) == before.model.full(before.file('B')));
    REQUIRE(countOf(log, BuildResults::Moved) == 2);
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].index == before.file('B'))
            CHECK(log[i].text == UString("Moved from 168h to 188h"));
    }

    // A smaller file leaves a pad file behind
    log.clear();
    const Parsed smaller(withSize(before, 'A', 0x80, &log));
    CHECK(countOf(log, BuildResults::Moved) == 0);
    CHECK(smaller.model.rowCount(smaller.model.parent(smaller.file('A')))
          == before.model.rowCount(before.model.parent(before.file('A'))) + 1);
}

TEST_CASE("A volume without room says what is missing")
{
    const Parsed before(volumeOf(fileWith('A', 0x100), fileWith('B', 0x100)));
    std::string image;
    const UModelIndex volume = before.model.parent(before.file('A'));
    const UINT32 free = before.model.bodySize(before.model.index(2, 0, volume));
    const ReplaceResult result = resized(before, 'A', 0x100 + free + 8, image);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.index == volume);
    CHECK(result.missing == 8);
    CHECK_FALSE(result.blockedBy.isValid());
    CHECK(image.empty());
    std::string full;
    CHECK(resized(before, 'A', 0x100 + free, full).error == ReplaceErrors::None);
}

TEST_CASE("A file that has to stay is in the way, and those in front of it make room")
{
    const std::string image = volumeOf(padFile(0x80), fileWith('A', 0x100), fileWith('B', 0x100),
                                       fileWith('C', 0x100, FFS_ATTRIB_FIXED));
    const Parsed before(image);
    const Parsed after(withSize(before, 'B', 0x140));
    CHECK(after.place('C') == before.place('C'));
    CHECK(after.place('A') < before.place('A'));
    std::string none;
    const ReplaceResult result = resized(before, 'B', 0x188, none);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.blockedBy == before.file('C'));
    CHECK(result.missing == 8);
}

TEST_CASE("The data of a file keeps its alignment")
{
    // 2 stands for 128 bytes
    const std::string header(0x100 - 0x48 - sizeof(EFI_FFS_FILE_HEADER), 'A');
    const std::string image =
        volumeOf(ffsFile('A', EFI_FV_FILETYPE_RAW, header.substr(0x18)),
                 fileWith('B', 0x104, 2 << FFS_ATTRIB_DATA_ALIGNMENT_SHIFT), fileWith('C', 0x20));
    const Parsed before(image);
    REQUIRE((before.place('B') + sizeof(EFI_FFS_FILE_HEADER)) % 0x80 == 0);
    const ItemReplacement change = { before.file('A'), toBytes(ffsFile('A', EFI_FV_FILETYPE_RAW, header)), false };
    FfsBuilder builder(&before.model);
    UByteArray built;
    const ReplaceResult result =
        builder.replace(before.model.index(0, 0), std::vector<ItemReplacement>(1, change), built);
    REQUIRE(result.error == ReplaceErrors::None);
    const Parsed after(textOf(built));
    CHECK(after.place('B') == before.place('B') + 0x80);
}

TEST_CASE("Sections behind a larger one move in their file")
{
    const std::string sections = ffsSection(EFI_SECTION_RAW, std::string(5, 'A'))
        + std::string(3, '\0')
        + ffsSection(EFI_SECTION_USER_INTERFACE, std::string("N\0\0\0", 4));
    const std::string image =
        volumeOf(ffsFile('A', EFI_FV_FILETYPE_FREEFORM, sections), padFile(0x100), fileWith('B', 0x100));
    const Parsed before(image);
    const Parsed after(withSize(before, 'A', 0x3D));
    const UModelIndex name = after.model.index(1, 0, after.file('A'));
    CHECK(after.model.subtype(name) == EFI_SECTION_USER_INTERFACE);
    CHECK(after.model.offset(name) % 4 == 0);
    CHECK(after.place('B') == before.place('B'));
    // Nothing follows the last section
    CHECK(after.model.bodySize(after.file('A')) == 0x44 + 8);
}

TEST_CASE("Packed data that grows makes its section, its file and the volumes around it grow")
{
    const std::string inner = withSmallBlocks(volumeOf(fileWith('A', 0x100), fileWith('B', 0x100)));
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner);
    const std::string packed[] = {
        compressedSection(tianoCompress(toBytes(section), COMPRESSION_ALGORITHM_TIANO), (UINT32)section.size()),
        zlibSection(section),
        brotliSection(brotliStream(section), section.size(), 0x100000),
    };
    // Data that packs badly, so that the stream gets longer
    std::string noise;
    UINT32 state = 1;
    while (noise.size() < 0x500) {
        state = state * 1103515245U + 12345U;
        noise += (char)(state >> 16 & 0xFF);
    }
    for (size_t i = 0; i < sizeof(packed) / sizeof(packed[0]); i++) {
        CAPTURE(i);
        const std::string image = volumeOf(ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, packed[i]),
                                           padFile(0x1000), fileWith('C', 0x20));
        const Parsed before(image);
        const ItemReplacement change = { before.raw('A'), toBytes(noise), true };
        FfsBuilder builder(&before.model);
        UByteArray built;
        const ReplaceResult result =
            builder.replace(before.model.index(0, 0), std::vector<ItemReplacement>(1, change), built);
        REQUIRE(result.error == ReplaceErrors::None);
        CHECK(countOf(builder.log(), BuildResults::Grown) == 1);
        CHECK((size_t)built.size() == image.size());

        const Parsed after(textOf(built));
        CHECK(after.messages == before.messages);
        CHECK(textOf(after.model.body(after.raw('A'))) == noise);
        CHECK(after.place('C') == before.place('C'));
        const UModelIndex oldVolume = before.model.parent(before.file('A'));
        const UModelIndex volume = after.model.parent(after.file('A'));
        CHECK(after.model.fullSize(volume) > before.model.fullSize(oldVolume));
        const UByteArray header = after.model.header(volume);
        CHECK((UINT32)(UINT8)header.at(0x38) * 0x100 == after.model.fullSize(volume));

        // The header of the packed section has to say how much there is to unpack
        const UModelIndex holder = after.model.parent(after.model.parent(volume));
        const UINT32 unpackedSize = (UINT32)after.model.uncompressedData(holder).size();
        const size_t offsets[] = { sizeof(EFI_COMMON_SECTION_HEADER), 0, 0x18 };
        if (offsets[i] == 0)
            continue;
        LE_UINT32 stated;
        const UByteArray sectionHeader = after.model.header(holder);
        REQUIRE(ByteReader(sectionHeader).read(offsets[i], stated));
        CHECK(stated == unpackedSize);
    }
}

TEST_CASE("A section with data that isn't compressed states the new size of the data")
{
    const std::string section = ffsSection(EFI_SECTION_RAW, std::string(0x20, 'a'));
    std::string header(5, '\0');
    put(header, 0, section.size(), 4);
    put(header, 4, EFI_NOT_COMPRESSED, 1);
    const std::string file =
        ffsFile('P', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_COMPRESSION, header + section));
    const Parsed before(volumeOf(file, padFile(0x200), fileWith('C', 0x20)));
    const UModelIndex raw = before.model.index(0, 0, before.raw('P'));
    const ItemReplacement change = { raw, toBytes(std::string(0x31, 'b')), true };
    FfsBuilder builder(&before.model);
    UByteArray built;
    const std::vector<ItemReplacement> changes(1, change);
    REQUIRE(builder.replace(before.model.index(0, 0), changes, built).error == ReplaceErrors::None);
    const Parsed after(textOf(built));
    CHECK(after.messages == before.messages);
    LE_UINT32 stated;
    const UByteArray newHeader = after.model.header(after.raw('P'));
    REQUIRE(ByteReader(newHeader).read(sizeof(EFI_COMMON_SECTION_HEADER), stated));
    CHECK(stated == (UINT32)after.model.bodySize(after.raw('P')));
}

TEST_CASE("The last file of a volume ends with it, and can't get a size that would begin it between two places")
{
    const std::string section = ffsSection(EFI_SECTION_RAW, std::string(0x1C, 'v'));
    const std::string top = std::string(EFI_FFS_VOLUME_TOP_FILE_GUID.constData(), 16);
    std::string file = ffsFile('V', EFI_FV_FILETYPE_FREEFORM, section);
    file.replace(0, top.size(), top);
    const std::string first = fileWith('A', 0x20);
    const std::string pad = padFile(0x200);
    std::string files[] = { first, pad, file };
    const size_t size = 0x48 + ALIGN8(first.size()) + ALIGN8(pad.size()) + file.size();
    REQUIRE(file.size() % 8 == 0);
    const Parsed before(ffsVolume(std::vector<std::string>(files, files + 3), size));
    const char letter = top[0];
    const UModelIndex volume = before.model.parent(before.file(letter));
    const struct {
        size_t bodySize;
        UINT8 error;
    } cases[] = { { 0x24, ReplaceErrors::None },
                  { 0x14, ReplaceErrors::None },
                  { 0x1D, ReplaceErrors::OtherSize },
                  { 0x1B, ReplaceErrors::OtherSize } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ItemReplacement change = { before.raw(letter), toBytes(std::string(cases[i].bodySize, 'w')), true };
        FfsBuilder builder(&before.model);
        UByteArray built;
        const std::vector<ItemReplacement> changes(1, change);
        const ReplaceResult result = builder.replace(before.model.index(0, 0), changes, built);
        CHECK(result.error == cases[i].error);
        if (result.error != ReplaceErrors::None) {
            CHECK(result.index == before.file(letter));
            continue;
        }
        const Parsed after(textOf(built));
        const UModelIndex last = after.file(letter);
        CHECK(after.model.offset(last) + after.model.fullSize(last) == before.model.fullSize(volume));
    }
}

// A TE image linked for its address, and for the address of one of its own bytes. Its relocations name that one
static const UINT32 TE_STRIPPED = 0x100;
static const size_t TE_ADDRESS = 0x40; // In the image
static std::string teLinkedFor(const UINT32 address, const bool hasRelocations = true)
{
    const UINT32 base = address + (UINT32)sizeof(EFI_IMAGE_TE_HEADER) - TE_STRIPPED;
    const UINT32 relocationsSize = hasRelocations ? 12 : 0;
    const UINT32 relocationsAddress = hasRelocations ? 0x200 : 0;
    std::string te = teSection(base, TE_STRIPPED, relocationsSize, relocationsAddress);
    const size_t start = sizeof(EFI_COMMON_SECTION_HEADER);
    te.resize(start + 0x140, '\0');
    put(te, start + TE_ADDRESS, address + 0x123, 4);
    const UINT32 place = (UINT32)(TE_ADDRESS + TE_STRIPPED - sizeof(EFI_IMAGE_TE_HEADER));
    const size_t relocations = start + 0x200 - TE_STRIPPED + sizeof(EFI_IMAGE_TE_HEADER);
    put(te, relocations + 4, 12, 4);
    put(te, relocations + 8, (EFI_IMAGE_REL_BASED_HIGHLOW << 12) | place, 2);
    put(te, 0, te.size(), 3);
    return te;
}

// A volume that ends at 4 GB, with a file in front of a module that runs in place
static std::string volumeWithModule(const size_t size, const bool hasRelocations = true,
                                    const UINT8 type = EFI_FV_FILETYPE_PEIM)
{
    const std::string first = fileWith('A', size);
    const size_t module = 0x48 + ALIGN8(first.size());
    const UINT32 address =
        0U - 0x10000U + (UINT32)(module + sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER));
    const std::string files[] = { first, ffsFile('M', type, teLinkedFor(address, hasRelocations)) };
    return topVolume(std::vector<std::string>(files, files + 2));
}

TEST_CASE("Code that runs in place is linked for the address it moves to")
{
    const Parsed before(volumeWithModule(0x100));
    REQUIRE(ItemPlaces(&before.model).canBeLinked(before.raw('M')));
    std::vector<BuildLogEntry> log;
    const size_t sizes[] = { 0x180, 0x300 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        // What the module would be if it had been built there
        const std::string image = withSize(before, 'A', sizes[i], &log);
        CHECK(countOf(log, BuildResults::Linked) == 1);
        const Parsed wanted(volumeWithModule(sizes[i]));
        const Parsed after(image);
        CHECK(after.place('M') == wanted.place('M'));
        CHECK(after.model.full(after.file('M')) == wanted.model.full(wanted.file('M')));
        CHECK(ItemPlaces(&after.model).canBeLinked(after.raw('M')));
    }
}

TEST_CASE("Code that can't be linked for another address stays, and so do the cores")
{
    const std::string images[] = {
        volumeWithModule(0x100, false),
        volumeWithModule(0x100, true, EFI_FV_FILETYPE_PEI_CORE),
        volumeWithModule(0x100, true, EFI_FV_FILETYPE_SECURITY_CORE),
    };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        const Parsed before(images[i]);
        std::string image;
        const ReplaceResult result = resized(before, 'A', 0x180, image);
        CHECK(result.error == ReplaceErrors::NoRoom);
        CHECK(result.blockedBy == before.file('M'));
    }
}

TEST_CASE("Code behind a section that grows is linked for its new address in the file")
{
    const std::string text = ffsSection(EFI_SECTION_RAW, std::string(0x20, 'A'));
    const UINT32 address = 0U
        - 0x10000U
        + (UINT32)(0x48 + sizeof(EFI_FFS_FILE_HEADER) + text.size() + sizeof(EFI_COMMON_SECTION_HEADER));
    const std::string file = ffsFile('A', EFI_FV_FILETYPE_PEIM, text + teLinkedFor(address));
    const Parsed before(topVolume(std::vector<std::string>(1, file)));
    std::vector<BuildLogEntry> log;
    const Parsed after(withSize(before, 'A', 0x40, &log));
    CHECK(countOf(log, BuildResults::Linked) == 1);
    const UModelIndex te = after.model.index(1, 0, after.file('A'));
    const std::string wanted = teLinkedFor(address + 0x20);
    CHECK(textOf(after.model.full(te)) == wanted);
}

// Two modules behind a file, linked for a volume at an address. The second one has its base in the header of the
// image it was made from, like modules of older tools
static std::string volumeWithModules(const size_t size, const UINT32 address, const bool hasRelocations = true,
                                     const size_t volumeSize = 0)
{
    const std::string first = fileWith('A', size);
    const size_t headers = sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER);
    const size_t moduleM = 0x48 + ALIGN8(first.size());
    const std::string fileM =
        ffsFile('M', EFI_FV_FILETYPE_PEIM, teLinkedFor(address + (UINT32)(moduleM + headers), hasRelocations));
    const size_t moduleN = moduleM + ALIGN8(fileM.size());
    const std::string fileN =
        ffsFile('N', EFI_FV_FILETYPE_PEIM, teLinkedFor(address + (UINT32)(moduleN + headers)));
    const std::string files[] = { first, fileM, fileN, fileWith('C', 0x20) };
    return ffsVolume(std::vector<std::string>(files, files + 4), volumeSize);
}

// The same volume with free space for more modules
static std::string roomyVolumeWithModules(const UINT32 address)
{
    return volumeWithModules(0x100, address, true, 0x2000);
}

// Checks that the modules of a volume are what they would be if it had been built with a first file of another
// size
static void checkModules(const Parsed & after, const std::string & wantedVolume)
{
    const Parsed wanted(wantedVolume);
    const char names[] = { 'M', 'N' };
    for (size_t i = 0; i < sizeof(names); i++) {
        CAPTURE(names[i]);
        const UModelIndex file = after.file(names[i]);
        CHECK(after.model.offset(file) == wanted.model.offset(wanted.file(names[i])));
        CHECK(after.model.full(file) == wanted.model.full(wanted.file(names[i])));
    }
}

TEST_CASE("Code in a volume without known addresses is linked for its new place in the volume")
{
    const UINT32 addresses[] = { 0x1000, 0x820000, 0xFEF51000 };
    for (size_t i = 0; i < sizeof(addresses) / sizeof(addresses[0]); i++) {
        CAPTURE(i);
        const Parsed before(volumeWithModules(0x100, addresses[i]));
        CHECK(ItemPlaces(&before.model).scopeOf(before.raw('M')) == LinkScopes::Volume);
        std::vector<BuildLogEntry> log;
        const Parsed after(withSize(before, 'A', 0x180, &log));
        CHECK(countOf(log, BuildResults::Linked) == 2);
        checkModules(after, volumeWithModules(0x180, addresses[i]));
    }
}

TEST_CASE("Code in packed data is linked for its new place in the volume it is unpacked to")
{
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volumeWithModules(0x100, 0x820000));
    const std::string packed = ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, zlibSection(section));
    const Parsed before(volumeOf(fileWith('Q', 0x100), packed, padFile(0x1000)));
    std::vector<BuildLogEntry> log;
    const Parsed after(withSize(before, 'A', 0x180, &log));
    CHECK(countOf(log, BuildResults::Linked) == 2);
    checkModules(after, volumeWithModules(0x180, 0x820000));

    // Where the packed data lies doesn't matter
    const Parsed moved(withSize(before, 'Q', 0x200, &log));
    CHECK(countOf(log, BuildResults::Linked) == 0);
    checkModules(moved, volumeWithModules(0x100, 0x820000));
}

TEST_CASE("Code that can't be linked stays in a volume without known addresses")
{
    const Parsed before(volumeWithModules(0x100, 0x820000, false));
    std::string image;
    const ReplaceResult result = resized(before, 'A', 0x180, image);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.blockedBy == before.file('M'));
}

TEST_CASE("Code that is linked for no place keeps its addresses when it moves")
{
    // Every image has the base that linkers give, or none
    const UINT32 strip = TE_STRIPPED - (UINT32)sizeof(EFI_IMAGE_TE_HEADER);
    const UINT32 bases[] = { 0x10000000, 0 };
    for (size_t i = 0; i < sizeof(bases) / sizeof(bases[0]); i++) {
        CAPTURE(i);
        const std::string module = teLinkedFor(bases[i] + strip);
        const Parsed before(volumeOf(fileWith('A', 0x100), ffsFile('M', EFI_FV_FILETYPE_PEIM, module),
                                     ffsFile('N', EFI_FV_FILETYPE_PEIM, module)));
        CHECK(ItemPlaces(&before.model).scopeOf(before.raw('M')) == LinkScopes::Nothing);
        std::vector<BuildLogEntry> log;
        const Parsed after(withSize(before, 'A', 0x180, &log));
        CHECK(countOf(log, BuildResults::Linked) == 0);
        CHECK(after.model.full(after.file('M')) == before.model.full(before.file('M')));
    }
}

// What a build decided about an item, one line for each entry, with the files and other items that are the cause
static std::string decisionsOn(const TreeModel & model, const std::vector<BuildLogEntry> & log,
                               const UModelIndex & index)
{
    std::string text;
    for (size_t i = 0; i < log.size(); i++) {
        if (!isDecision(log[i].result) || log[i].index != index)
            continue;
        text += log[i].text.toLocal8Bit();
        for (size_t k = 0; k < log[i].causes.size(); k++) {
            const UModelIndex & cause = log[i].causes[k];
            text += k == 0 ? ": " : ", ";
            if (model.type(cause) == Types::File)
                text += std::string(1, model.header(cause).at(0));
            else
                text += std::string(model.name(cause).toLocal8Bit());
        }
        text += "\n";
    }
    return text;
}

TEST_CASE("The log of a build that fails says what was tried, what stays and what is missing")
{
    const Parsed before(volumeOf(padFile(0x80), fileWith('A', 0x100), fileWith('B', 0x100),
                                 fileWith('C', 0x100, FFS_ATTRIB_FIXED)));
    const UModelIndex volume = before.model.parent(before.file('A'));
    std::string image;
    std::vector<BuildLogEntry> log;
    REQUIRE(resized(before, 'B', 0x188, image, &log).error == ReplaceErrors::NoRoom);
    CHECK(decisionsOn(before.model, log, before.file('A')).empty());
    CHECK(decisionsOn(before.model, log, before.file('C')) == "Stays, as its file attributes say so\n");
    CHECK(decisionsOn(before.model, log, volume)
          == "Laid out anew: items 5, staying 1, room in empty pad files 80h\n"
             "Lacks 8h bytes in front of an item that stays: C\n");
    REQUIRE_FALSE(log.empty());
    CHECK(log.back().result == BuildResults::Failed);

    log.clear();
    REQUIRE(resized(before, 'B', 0x180, image, &log).error == ReplaceErrors::None);
    CHECK(decisionsOn(before.model, log, volume)
          == "Laid out anew: items 5, staying 1, room in empty pad files 80h\n"
             "Fits, 0h bytes between items are empty now\n"
             "Volume length: 500h is still right\n"
             "Volume header checksum: ECCEh is still right\n");
}

TEST_CASE("An item that a reference leads to stays, and the log names what points at it")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    std::vector<std::string> files(1, fileWith('A', 0x2C));
    files.push_back(ffsFile('U', EFI_FV_FILETYPE_RAW, update));
    const UINT32 updateAt = 0x48 + (UINT32)ALIGN8(files[0].size()) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair((UINT64)topAddress(0x10000, updateAt), (UINT8)INTEL_FIT_TYPE_MICROCODE));
    files.push_back(ffsFile('F', EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const Parsed before(topVolume(files, topAddress(0x10000, updateAt + 0x400 + 0x18)));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ReplaceResult result = resized(before, 'A', 0x80, image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.blockedBy == before.file('U'));
    const std::string microcode(before.model.name(before.raw('U')).toLocal8Bit());
    CHECK(decisionsOn(before.model, log, before.file('U'))
          == "Stays, as something points at it: " + microcode + ", Microcode\n");
}

TEST_CASE("The log tells which items stay for a reason that the parser has no pin for")
{
    const struct {
        std::string image;
        std::string text;
    } cases[] = {
        { volumeWithModule(0x100, false), "Stays, as its code can't be linked for another address: " },
        { volumeWithModule(0x100, true, EFI_FV_FILETYPE_PEI_CORE),
          "Stays, as its address may be kept where nobody looks, which the parser has no pin for\n" },
        { volumeWithModules(0x100, 0x820000, false),
          "Stays, as its code can't be linked for another address, which the parser has no pin for: " },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed before(cases[i].image);
        std::string image;
        std::vector<BuildLogEntry> log;
        (void)resized(before, 'A', 0x180, image, &log);
        CHECK(decisionsOn(before.model, log, before.file('M')).find(cases[i].text) == 0);
    }
}

TEST_CASE("The log names the fields over a change that keep their value, right or wrong")
{
    std::string volume = volumeOf(fileWith('A', 0x100), fileWith('B', 0x100));
    put(volume, 0x32, 0x1234, 2);
    const Parsed before(volume);
    std::string image;
    std::vector<BuildLogEntry> log;
    REQUIRE(resized(before, 'A', 0x120, image, &log).error == ReplaceErrors::None);
    const std::string decisions = decisionsOn(before.model, log, before.model.parent(before.file('A')));
    CHECK(decisions.find("hecksum: left at 1234h, as wrong as it was, ") != std::string::npos);
}

TEST_CASE("The log tells how a volume grew, and how well its data was packed")
{
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE,
                                           withSmallBlocks(volumeOf(fileWith('A', 0x100), fileWith('B', 0x100))));
    const std::string packed = ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, zlibSection(section));
    const Parsed before(volumeOf(packed, padFile(0x1000)));
    std::vector<BuildLogEntry> log;
    const UModelIndex volume = before.model.parent(before.file('A'));
    const UINT32 free = before.model.bodySize(before.model.index(2, 0, volume));
    const Parsed after(withSize(before, 'A', 0x100 + free + 8, &log));
    const std::string size(usprintf("%X", before.model.bodySize(volume)).toLocal8Bit());
    const std::string decisions = decisionsOn(before.model, log, volume);
    CHECK(decisions.find("Body of " + size + "h bytes: lacks 8h\n") != std::string::npos);
    const UModelIndex zlib = before.model.index(0, 0, before.file('P'));
    const std::string packing = decisionsOn(before.model, log, zlib);
    CHECK(packing.find("Packing with ") == 0);
    CHECK(packing.find("h bytes, ") != std::string::npos);
}

// Builds the image with items inserted and removed
static ReplaceResult built(const Parsed & before, const ItemChanges & changes, std::string & image,
                           std::vector<BuildLogEntry>* log = NULL)
{
    FfsBuilder builder(&before.model);
    UByteArray bytes;
    const ReplaceResult result = builder.build(before.model.index(0, 0), changes, bytes);
    image = textOf(bytes);
    if (log)
        *log = builder.log();
    return result;
}

static ItemChanges inserting(const UModelIndex & index, const UINT8 place, const std::string & bytes)
{
    const ItemInsertion insertion = { index, place, toBytes(bytes) };
    ItemChanges changes;
    changes.insertions.push_back(insertion);
    return changes;
}

static ItemChanges replacing(const UModelIndex & index, const std::string & bytes, const bool isBody)
{
    const ItemReplacement replacement = { index, toBytes(bytes), isBody };
    ItemChanges changes;
    changes.replacements.push_back(replacement);
    return changes;
}

static ItemChanges removing(const UModelIndex & index)
{
    ItemChanges changes;
    changes.removals.push_back(index);
    return changes;
}

static std::string letters(const Parsed & parsed, const UModelIndex & volume)
{
    std::string names;
    for (int i = 0; i < parsed.model.rowCount(volume); i++) {
        const UModelIndex item = parsed.model.index(i, 0, volume);
        if (parsed.model.type(item) == Types::FreeSpace)
            names += '.';
        else if (parsed.model.subtype(item) == EFI_FV_FILETYPE_PAD)
            names += '_';
        else
            names += parsed.model.header(item).at(0);
    }
    return names;
}

TEST_CASE("A new file goes in front of or behind another one, or into the volume")
{
    const Parsed before(volumeOf(fileWith('A', 0x21), padFile(0x200), fileWith('B', 0x20), fileWith('C', 0x20)));
    const UModelIndex volume = before.model.parent(before.file('A'));
    const struct {
        UModelIndex index;
        UINT8 place;
        std::string letters;
    } cases[] = {
        { before.file('A'), InsertPlaces::Before, "NA_BC." }, { before.file('A'), InsertPlaces::Behind, "AN_BC." },
        { before.file('B'), InsertPlaces::Before, "AN_BC." }, { before.file('B'), InsertPlaces::Behind, "ABN_C." },
        { before.file('C'), InsertPlaces::Behind, "A_BCN." }, { volume, InsertPlaces::Into, "A_BCN." },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string image;
        std::vector<BuildLogEntry> log;
        const ItemChanges changes = inserting(cases[i].index, cases[i].place, fileWith('N', 0x21));
        REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
        const Parsed after(image);
        CHECK(after.messages == before.messages);
        CHECK(letters(after, after.model.parent(after.file('N'))) == cases[i].letters);
        CHECK(after.dataSize('N') == 0x21);
        CHECK(after.dataSize('A') == 0x21);
        CHECK(countOf(log, BuildResults::Inserted) == 1);
    }
}

TEST_CASE("A new file gets the sizes, checksums and the state that the volume needs")
{
    std::string file = fileWith('N', 0x20);
    file[0x10] = '\x11'; // Both checksums
    file[0x11] = '\x22';
    file[0x17] = (char)~file[0x17]; // As in a volume whose empty bytes are 00h
    put(file, 0x14, 0x123456, 3);   // The size
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    std::string image;
    REQUIRE(built(before, inserting(before.file('A'), InsertPlaces::Behind, file), image).error
            == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(after.messages == before.messages);
    CHECK(after.model.fullSize(after.file('N')) == file.size());
}

TEST_CASE("A file that is removed leaves a pad file or free space")
{
    const Parsed before(volumeOf(fileWith('A', 0x100), fileWith('B', 0x100), fileWith('C', 0x100)));
    const struct {
        char file;
        std::string letters;
    } cases[] = { { 'A', "_BC." }, { 'B', "A_C." }, { 'C', "AB." } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string image;
        std::vector<BuildLogEntry> log;
        REQUIRE(built(before, removing(before.file(cases[i].file)), image, &log).error == ReplaceErrors::None);
        const Parsed after(image);
        CHECK(after.messages == before.messages);
        CHECK(letters(after, firstItem(after.model, Types::Volume)) == cases[i].letters);
        CHECK(countOf(log, BuildResults::Removed) == 1);
        CHECK(countOf(log, BuildResults::Moved) == 0);
    }

    // All of them at once leave an empty volume, and a new one can go into it
    ItemChanges all = removing(before.file('A'));
    all.removals.push_back(before.file('B'));
    all.removals.push_back(before.file('C'));
    std::string image;
    REQUIRE(built(before, all, image).error == ReplaceErrors::None);
    const Parsed empty(image);
    const UModelIndex volume = firstItem(empty.model, Types::Volume);
    CHECK(letters(empty, volume) == ".");
    REQUIRE(built(empty, inserting(volume, InsertPlaces::Into, fileWith('N', 0x20)), image).error
            == ReplaceErrors::None);
    const Parsed refilled(image);
    CHECK(letters(refilled, firstItem(refilled.model, Types::Volume)) == "N.");
}

// The address a module of a volume lies at, when the volume lies at one
static UINT32 addressOf(const Parsed & parsed, const char file, const UINT32 volumeAddress)
{
    const UModelIndex index = parsed.file(file);
    const size_t headers = sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER);
    return volumeAddress + parsed.model.offset(index) + (UINT32)headers;
}

// A module whose header states the address of its first byte as the base, as those of older tools do
static std::string teStatingPlace(const UINT32 address)
{
    std::string te = teLinkedFor(address);
    put(te, sizeof(EFI_COMMON_SECTION_HEADER) + offsetof(EFI_IMAGE_TE_HEADER, ImageBase), address, 8);
    return te;
}

TEST_CASE("A new module is linked for its place like the other modules of the volume")
{
    const UINT32 strip = TE_STRIPPED - (UINT32)sizeof(EFI_IMAGE_TE_HEADER);
    const UINT32 oldAddresses[] = { strip, 0x10000000 + strip, 0x820000 };
    const UINT32 volumeAddress = 0x820000;
    for (size_t i = 0; i < sizeof(oldAddresses) / sizeof(oldAddresses[0]); i++) {
        CAPTURE(i);
        const Parsed modules(roomyVolumeWithModules(volumeAddress));
        const std::string file = ffsFile('X', EFI_FV_FILETYPE_PEIM, teLinkedFor(oldAddresses[i]));
        const struct {
            ItemChanges changes;
            char name;
            UINT32 linked; // With the ones that move
        } cases[] = {
            { inserting(modules.file('A'), InsertPlaces::Before, file), 'X', 3 },
            { inserting(modules.file('M'), InsertPlaces::Behind, file), 'X', 2 },
            { inserting(modules.file('N'), InsertPlaces::Behind, file), 'X', 1 },
            { replacing(modules.file('M'), file, false), 'X', 1 },
            { replacing(modules.raw('M'), file.substr(sizeof(EFI_FFS_FILE_HEADER)), false), 'M', 1 },
            { replacing(modules.raw('M'), file.substr(sizeof(EFI_FFS_FILE_HEADER) + 4), true), 'M', 1 },
        };
        for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
            CAPTURE(k);
            std::string image;
            std::vector<BuildLogEntry> log;
            REQUIRE(built(modules, cases[k].changes, image, &log).error == ReplaceErrors::None);
            const Parsed after(image);
            CHECK(after.messages == modules.messages);
            CHECK(countOf(log, BuildResults::Linked) == cases[k].linked);
            const std::string names = std::string("MN") + cases[k].name;
            for (size_t n = 0; n < names.size(); n++) {
                CAPTURE(names[n]);
                if (names[n] != cases[k].name && !fileOf(after.model, UModelIndex(), names[n]).isValid())
                    continue; // Replaced
                const std::string te = teLinkedFor(addressOf(after, names[n], volumeAddress));
                CHECK(textOf(after.model.full(after.raw(names[n]))) == te);
            }
        }
    }
}

TEST_CASE("A new module is linked for the address its place in the image has")
{
    const Parsed before(volumeWithModule(0x100));
    const UINT32 volumeAddress = 0U - 0x10000U;
    const std::string file = ffsFile('X', EFI_FV_FILETYPE_PEIM, teLinkedFor(0x1000));
    std::string image;
    REQUIRE(built(before, inserting(before.file('A'), InsertPlaces::Before, file), image).error
            == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(after.messages == before.messages);
    CHECK(textOf(after.model.full(after.raw('X'))) == teLinkedFor(addressOf(after, 'X', volumeAddress)));
    CHECK(textOf(after.model.full(after.raw('M'))) == teLinkedFor(addressOf(after, 'M', volumeAddress)));
    CHECK(ItemPlaces(&after.model).canBeLinked(after.raw('X')));
}

TEST_CASE("A new module states its base like the other modules of the volume")
{
    const UINT32 volumeAddress = 0x820000;
    std::string volume = roomyVolumeWithModules(volumeAddress);
    const Parsed parsed(volume);
    const char names[] = { 'M', 'N' };
    for (size_t i = 0; i < sizeof(names); i++) {
        const UModelIndex te = parsed.raw(names[i]);
        const std::string section = teStatingPlace(addressOf(parsed, names[i], volumeAddress));
        volume.replace(parsed.model.base(te), section.size(), section);
    }
    const Parsed before(volume);
    const std::string file = ffsFile('X', EFI_FV_FILETYPE_PEIM, teStatingPlace(0x10000));
    std::string image;
    REQUIRE(built(before, inserting(before.file('N'), InsertPlaces::Behind, file), image).error
            == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(textOf(after.model.full(after.raw('X'))) == teStatingPlace(addressOf(after, 'X', volumeAddress)));
}

TEST_CASE("A module in a new section is linked where the file around it lies in the end")
{
    const UINT32 volumeAddress = 0x820000;
    const Parsed before(roomyVolumeWithModules(volumeAddress));
    const std::string te = teLinkedFor(0x1000);
    ItemChanges changes = inserting(before.raw('N'), InsertPlaces::Behind, te);
    changes.insertions.push_back(
        inserting(before.file('A'), InsertPlaces::Before, fileWith('X', 0x100)).insertions[0]);
    std::string image;
    REQUIRE(built(before, changes, image).error == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(after.messages == before.messages);
    const UModelIndex added = after.model.index(1, 0, after.file('N'));
    const UINT32 address = volumeAddress
        + after.model.offset(after.file('N'))
        + after.model.offset(added)
        + (UINT32)sizeof(EFI_COMMON_SECTION_HEADER);
    CHECK(textOf(after.model.full(added)) == teLinkedFor(address));
}

TEST_CASE("New code is left as it is where nothing runs in place, and reported where it can't be linked")
{
    const std::string te = teLinkedFor(0x1000);
    const Parsed modules(roomyVolumeWithModules(0x820000));
    const Parsed others(volumeOf(fileWith('A', 0x20), padFile(0x400), fileWith('B', 0x20)));
    const struct {
        const Parsed* before;
        std::string file;
        size_t notLinked;
    } cases[] = {
        { &modules, ffsFile('X', EFI_FV_FILETYPE_DRIVER, te), 0 },
        { &others, ffsFile('X', EFI_FV_FILETYPE_PEIM, te), 0 },
        { &modules, ffsFile('X', EFI_FV_FILETYPE_PEIM, teLinkedFor(0x1000, false)), 1 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string image;
        std::vector<BuildLogEntry> log;
        const Parsed & before = *cases[i].before;
        REQUIRE(built(before, inserting(before.file('A'), InsertPlaces::Behind, cases[i].file), image, &log).error
                == ReplaceErrors::None);
        const Parsed after(image);
        CHECK(textOf(after.model.full(after.file('X'))) == cases[i].file);
        CHECK(countOf(log, BuildResults::NotLinked) == cases[i].notLinked);
    }
}

TEST_CASE("Sections are inserted into and removed from files and packed sections")
{
    const std::string sections =
        ffsSection(EFI_SECTION_RAW, "abcde") + std::string(3, '\0') + ffsSection(EFI_SECTION_RAW, "fghijk");
    const std::string files[] = { ffsFile('A', EFI_FV_FILETYPE_FREEFORM, sections),
                                  ffsFile('A', EFI_FV_FILETYPE_FREEFORM, zlibSection(sections)) };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const Parsed before(volumeOf(files[i], padFile(0x200), fileWith('B', 0x20)));
        UModelIndex holder = before.file('A');
        if (i == 1)
            holder = before.model.index(0, 0, holder);
        const std::string section = ffsSection(EFI_SECTION_RAW, "NEW");
        const struct {
            ItemChanges changes;
            std::string bodies;
        } cases[] = {
            { inserting(before.model.index(0, 0, holder), InsertPlaces::Before, section), "NEW abcde fghijk " },
            { inserting(before.model.index(0, 0, holder), InsertPlaces::Behind, section), "abcde NEW fghijk " },
            { inserting(before.model.index(1, 0, holder), InsertPlaces::Behind, section), "abcde fghijk NEW " },
            { inserting(holder, InsertPlaces::Into, section), "abcde fghijk NEW " },
            { removing(before.model.index(0, 0, holder)), "fghijk " },
            { removing(before.model.index(1, 0, holder)), "abcde " },
        };
        for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
            CAPTURE(k);
            std::string image;
            REQUIRE(built(before, cases[k].changes, image).error == ReplaceErrors::None);
            const Parsed after(image);
            CHECK(after.messages == before.messages);
            CHECK(after.place('B') == before.place('B'));
            UModelIndex found = after.file('A');
            if (i == 1)
                found = after.model.index(0, 0, found);
            std::string bodies;
            for (int row = 0; row < after.model.rowCount(found); row++)
                bodies += textOf(after.model.body(after.model.index(row, 0, found))) + " ";
            CHECK(bodies == cases[k].bodies);
        }
    }
}

TEST_CASE("Items are inserted and removed only where files and sections follow each other")
{
    const std::string volume = volumeOf(fileWith('A', 0x20), fileWith('B', 0x20));
    const Parsed before(std::string(0x1000, '\x5A') + volume);
    const UModelIndex file = before.file('A');
    const UModelIndex inVolume = before.model.parent(file);
    const UModelIndex image = before.model.index(0, 0);
    ItemChanges twice = removing(file);
    twice.removals.push_back(file);
    ItemChanges within = removing(file);
    within.removals.push_back(before.raw('A'));
    const struct {
        ItemChanges changes;
        UINT8 error;
    } cases[] = {
        { removing(inVolume), ReplaceErrors::NotPlaceable },
        { inserting(inVolume, InsertPlaces::Behind, fileWith('N', 0x20)), ReplaceErrors::NotPlaceable },
        { inserting(before.raw('A'), InsertPlaces::Into, ffsSection(EFI_SECTION_RAW, "a")),
          ReplaceErrors::NotPlaceable },
        { inserting(file, InsertPlaces::Behind, "too short"), ReplaceErrors::NotPlaceable },
        { removing(image), ReplaceErrors::NotPlaceable },
        { removing(UModelIndex()), ReplaceErrors::NoSuchItem },
        { twice, ReplaceErrors::Overlapping },
        { within, ReplaceErrors::Overlapping },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes;
        CHECK(built(before, cases[i].changes, bytes).error == cases[i].error);
        CHECK(bytes.empty());
    }
}

TEST_CASE("An item that nothing can move for keeps its size")
{
    const Parsed before(volumeOf(fileWith('A', 0x100), fileWith('B', 0x100)) + std::string(0x100, '\xFF'));
    const UModelIndex volume = before.model.parent(before.file('A'));
    const ItemReplacement change = { volume, before.model.full(volume) + toBytes(std::string(8, '\xFF')), false };
    FfsBuilder builder(&before.model);
    UByteArray built;
    const ReplaceResult result =
        builder.replace(before.model.index(0, 0), std::vector<ItemReplacement>(1, change), built);
    CHECK(result.error == ReplaceErrors::OtherSize);
    CHECK(result.index == volume);
    CHECK(built.isEmpty());
}

TEST_SUITE_END();

}
