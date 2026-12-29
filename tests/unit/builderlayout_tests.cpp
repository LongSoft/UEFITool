/* builderlayout_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of builds in which items get another size or place.
 */

#include <string>
#include <vector>

#include "../../common/bytereader.h"
#include "../../common/compression/tiano.h"
#include "../../common/ffsbuilder.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/ami/ami_nvar.h"
#include "../../common/formats/phoenix/phoenix_hash_file.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/parserinvariants.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("builder layout");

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
        // The log tells the new size of the packed section, and only there
        const std::vector<BuildLogEntry> log = builder.log();
        for (size_t k = 0; k < log.size(); k++) {
            const UINT32 expected = log[k].result == BuildResults::Packed ? after.model.fullSize(holder) : 0;
            CHECK(log[k].packedSize == expected);
        }
        const size_t offsets[] = { sizeof(EFI_COMMON_SECTION_HEADER), 0, 0x18 };
        if (offsets[i] == 0)
            continue;
        LE_UINT32 stated = { };
        const UByteArray sectionHeader = after.model.header(holder);
        REQUIRE(ByteReader(sectionHeader).read(offsets[i], stated));
        CHECK(stated == unpackedSize);
    }
}

TEST_CASE("A volume in a file doesn't grow for an item in it that stays in the way")
{
    // One driver can't pass the other, which would start later than now
    const std::string data = ffsSection(EFI_SECTION_RAW, std::string(0x20, 'F'));
    const std::string staying = ffsFile('F', EFI_FV_FILETYPE_DRIVER, data, FFS_ATTRIB_FIXED);
    const std::string inner =
        withSmallBlocks(volumeOf(typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20), staying, fileWith('B', 0x20)));
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner);
    const Parsed before(volumeOf(ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, section), padFile(0x1000)));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ReplaceResult result = resized(before, 'A', 0x40, image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.missing == 0x20);
    CHECK(result.blockedBy == before.file('F'));
    CHECK(countOf(log, BuildResults::Tried) < 8);
}

// These files, an empty pad file of at least this size, and a volume top file that ends with the volume
static std::string volumeWithTop(const std::string & first, const size_t room)
{
    const std::string last = ffsFileWithGuid(textOf(EFI_FFS_VOLUME_TOP_FILE_GUID), EFI_FV_FILETYPE_FREEFORM,
                                             ffsSection(EFI_SECTION_RAW, std::string(0x24, 'V')));
    const size_t used = 0x48 + ALIGN8(first.size()) + ALIGN8(last.size());
    const size_t size = (used + room + 0xFF) & ~(size_t)0xFF;
    const std::string files[] = { first, padFile(size - used), last };
    return withSmallBlocks(ffsVolume(std::vector<std::string>(files, files + 3), size));
}

TEST_CASE("A volume in a file that ends at 4 GB doesn't grow, as its addresses count from its end")
{
    const std::string inner = volumeWithTop(fileWith('A', 0x20), 0x20);
    const std::string holder =
        ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner));
    // The last volume top file of an image ends at 4 GB: that of the inner volume, or that of the one around it
    const struct {
        std::string image;
        UINT8 error;
    } cases[] = { { volumeOf(holder, padFile(0x1000)), ReplaceErrors::NoRoom },
                  { volumeWithTop(holder, 0x1000), ReplaceErrors::None } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed before(cases[i].image);
        const UModelIndex volume = before.model.parent(before.file('A'));
        std::string image;
        std::vector<BuildLogEntry> log;
        const ReplaceResult result = resized(before, 'A', 0x420, image, &log);
        CHECK(result.error == cases[i].error);
        if (result.error == ReplaceErrors::None) {
            CHECK(countOf(log, BuildResults::Grown) == 1);
            continue;
        }
        CHECK(countOf(log, BuildResults::Grown) == 0);
        CHECK(result.index == volume);
        size_t reasons = 0;
        for (size_t k = 0; k < log.size(); k++) {
            if (log[k].text == UString("Can't grow, as it ends at 4 GB, and would begin at another address"))
                reasons++;
        }
        CHECK(reasons == 1);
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
    LE_UINT32 stated = { };
    const UByteArray newHeader = after.model.header(after.raw('P'));
    REQUIRE(ByteReader(newHeader).read(sizeof(EFI_COMMON_SECTION_HEADER), stated));
    CHECK(stated == (UINT32)after.model.bodySize(after.raw('P')));
}

TEST_CASE("A new body of a packed section makes its header state what the body unpacks to")
{
    const UINT64 memory = 0x100000;
    const size_t sizes[] = { 0x800, 0x90, 0x801 };
    std::string images[3][4];
    for (size_t i = 0; i < 3; i++) {
        const std::string data = ffsSection(EFI_SECTION_RAW, std::string(sizes[i], 'a'));
        const UINT32 size = (UINT32)data.size();
        std::string stored = compressedSection(toBytes(data), size);
        stored[sizeof(EFI_COMMON_SECTION_HEADER) + offsetof(EFI_COMPRESSION_SECTION, CompressionType)] =
            EFI_NOT_COMPRESSED;
        images[i][0] = stored;
        images[i][1] = compressedSection(tianoCompress(toBytes(data), COMPRESSION_ALGORITHM_TIANO), size);
        images[i][2] = brotliSection(brotliStream(data), size, memory);
        images[i][3] = zlibSection(data);
    }
    for (size_t kind = 0; kind < 4; kind++) {
        CAPTURE(kind);
        const std::string file = ffsFile('P', EFI_FV_FILETYPE_FREEFORM, images[0][kind]);
        const Parsed before(volumeOf(file, padFile(0x400), fileWith('C', 0x20)));
        const UModelIndex section = before.model.index(0, 0, before.file('P'));
        for (size_t i = 0; i < 3; i++) {
            CAPTURE(i);
            const std::string body = images[i][kind].substr(before.model.headerSize(section));
            std::string image;
            REQUIRE(built(before, replacing(section, body, true), image).error == ReplaceErrors::None);
            const Parsed after(image);
            CHECK(after.messages == before.messages);
            CHECK(textOf(after.model.full(after.model.index(0, 0, after.file('P')))) == images[i][kind]);
        }
    }
}

TEST_CASE("A new body of a Brotli section makes its header state more memory when its unpacker needs more")
{
    const std::string data = ffsSection(EFI_SECTION_RAW, std::string(0x4000, 'a'));
    const std::string stream = brotliStream(data);
    UByteArray unpacked;
    UINT64 needed = 0;
    REQUIRE(brotliDecompress(toBytes(stream), unpacked, &needed) == U_SUCCESS);
    const UINT64 memories[] = { 0x10, 0x100000 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string small = ffsSection(EFI_SECTION_RAW, "a");
        const std::string old = brotliSection(brotliStream(small), small.size(), memories[i]);
        const std::string file = ffsFile('P', EFI_FV_FILETYPE_FREEFORM, old);
        const Parsed before(volumeOf(file, padFile(0x400), fileWith('C', 0x20)));
        const UModelIndex section = before.model.index(0, 0, before.file('P'));
        std::string image;
        REQUIRE(built(before, replacing(section, stream, true), image).error == ReplaceErrors::None);
        const Parsed after(image);
        const UINT64 stated = statedUnpackerMemory(&after.model, after.model.index(0, 0, after.file('P')));
        CHECK(stated >= needed);
        CHECK((stated == memories[i]) == (memories[i] > needed));
    }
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

TEST_CASE("The last file of a volume keeps its size when it has to stay, or when another one breaks its alignment")
{
    const std::string section = ffsSection(EFI_SECTION_RAW, std::string(0x1C, 'v'));
    const std::string top = std::string(EFI_FFS_VOLUME_TOP_FILE_GUID.constData(), 16);
    const UINT8 aligned16 = 0x08; // Its data begins at a multiple of 10h
    const struct {
        UINT8 attributes;
        size_t bodySize;
        UINT8 error;
    } cases[] = { { aligned16, 0x1C, ReplaceErrors::None },
                  { aligned16, 0x2C, ReplaceErrors::None },
                  { aligned16, 0x0C, ReplaceErrors::None },
                  { aligned16, 0x24, ReplaceErrors::OtherSize },
                  { aligned16, 0x14, ReplaceErrors::OtherSize },
                  { FFS_ATTRIB_FIXED, 0x1C, ReplaceErrors::None },
                  { FFS_ATTRIB_FIXED, 0x24, ReplaceErrors::OtherSize } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string file = ffsFileWithGuid(top, EFI_FV_FILETYPE_FREEFORM, section, cases[i].attributes);
        std::string files[] = { fileWith('A', 0x20), padFile(0x200), file };
        const size_t size = 0x48 + 0x40 + 0x200 + file.size();
        const Parsed before(ffsVolume(std::vector<std::string>(files, files + 3), size));
        const char letter = top[0];
        std::string image;
        const ReplaceResult result = resized(before, letter, cases[i].bodySize, image);
        CHECK(result.error == cases[i].error);
        if (result.error != ReplaceErrors::None) {
            CHECK(result.index == before.file(letter));
            continue;
        }
        CHECK(Parsed(image).messages == before.messages);
    }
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

TEST_CASE("A TE image for a 64-bit processor that isn't aligned to 10h any more is told")
{
    const size_t headers = sizeof(EFI_FFS_FILE_HEADER) + 2 * sizeof(EFI_COMMON_SECTION_HEADER);
    const UINT16 machines[] = { EFI_IMAGE_FILE_MACHINE_AMD64, EFI_IMAGE_FILE_MACHINE_I386 };
    const size_t sizes[] = { 0x108, 0x110, 0x118 };
    for (size_t i = 0; i < 2; i++) {
        for (size_t k = 0; k < 3; k++) {
            CAPTURE(i);
            CAPTURE(k);
            // The base is aligned with a first file of 100h bytes, and not with one of 108h
            const std::string first = fileWith('A', 0x100);
            const size_t module = 0x48 + ALIGN8(first.size());
            std::string te = teLinkedFor(0U - 0x10000U + (UINT32)(module + headers));
            put(te, sizeof(EFI_COMMON_SECTION_HEADER) + offsetof(EFI_IMAGE_TE_HEADER, Machine), machines[i], 2);
            const std::string sections = ffsSection(EFI_SECTION_RAW, std::string()) + te;
            const Parsed before(topVolume({ first, ffsFile('M', EFI_FV_FILETYPE_PEIM, sections) }));
            std::vector<BuildLogEntry> log;
            (void)withSize(before, 'A', sizes[k], &log);
            CHECK(countOf(log, BuildResults::Linked) == 1);
            const bool isTold = i == 0 && k != 1;
            CHECK((countOf(log, BuildResults::Unaligned) == 1) == isTold);
            const std::string text =
                "Was aligned to 10h and isn't any more, which code for a 64-bit processor can count on";
            for (size_t n = 0; n < log.size(); n++) {
                if (log[n].result == BuildResults::Unaligned)
                    CHECK(str(log[n].text) == text);
            }
        }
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

// Sections one after the other, each at a multiple of 4
static std::string joinSections(const std::vector<std::string> & sections)
{
    std::string joined;
    for (size_t i = 0; i < sections.size(); i++) {
        joined.resize(ALIGN4(joined.size()), '\0');
        joined += sections[i];
    }
    return joined;
}

TEST_CASE("A volume in a section doesn't lose its alignment when a section in front of it grows")
{
    // The volume asks for an alignment of 10h, and an empty raw section in front of it gives it that
    const std::string inner = ffsVolume(std::vector<std::string>(1, fileWith('V', 0x20)), 0x100);
    const std::string sections[] = { ffsSection(EFI_SECTION_RAW, std::string(0x1C, 'F')),
                                     ffsSection(EFI_SECTION_RAW, std::string(8, '\0')),
                                     ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner) };
    const std::string file = ffsFile('F', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                                     joinSections(std::vector<std::string>(sections, sections + 3)));
    const Parsed before(volumeOf(file, padFile(0x200)));
    const UModelIndex volume = before.model.index(0, 0, before.model.index(2, 0, before.file('F')));
    REQUIRE(before.model.type(volume) == Types::Volume);
    REQUIRE(before.model.base(volume) % 0x10 == 0);
    const struct {
        size_t bodySize;
        UINT8 error;
    } cases[] = { { 0x2C, ReplaceErrors::None },
                  { 0x0C, ReplaceErrors::None },
                  { 0x24, ReplaceErrors::HasToStay },
                  { 0x20, ReplaceErrors::HasToStay } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string image;
        const ReplaceResult result = resized(before, 'F', cases[i].bodySize, image);
        CHECK(result.error == cases[i].error);
        if (result.error != ReplaceErrors::None) {
            CHECK(result.index == volume);
            continue;
        }
        CHECK(Parsed(image).messages == before.messages);
    }
}

// A volume section with a new volume that asks for an alignment, or can lie anywhere
static std::string newVolumeSection(const UINT8 alignmentPower, const bool isWeak)
{
    std::string volume = ffsVolume(std::vector<std::string>(1, fileWith('N', 0x20)), 0x100);
    volume[0x2E] = (char)alignmentPower;
    if (isWeak)
        volume[0x2F] = (char)0x80;
    return ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volume);
}

TEST_CASE("A new volume in a section doesn't lose the alignment that the old one had")
{
    const std::string inner = ffsVolume(std::vector<std::string>(1, fileWith('V', 0x20)), 0x100);
    const std::string sections[] = { ffsSection(EFI_SECTION_RAW, std::string(8, '\0')),
                                     ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner) };
    const std::string joined = joinSections(std::vector<std::string>(sections, sections + 2));
    const std::string code = ffsSection(EFI_SECTION_RAW, "other data");
    const struct {
        size_t fillerSize;
        std::string section;
        UINT8 error;
    } cases[] = { { 0x18, newVolumeSection(4, false), ReplaceErrors::None },
                  { 4, newVolumeSection(4, false), ReplaceErrors::HasToStay },
                  { 0x10, newVolumeSection(4, false), ReplaceErrors::HasToStay },
                  { 0x10, newVolumeSection(5, false), ReplaceErrors::HasToStay },
                  { 0x10, newVolumeSection(3, false), ReplaceErrors::None },
                  { 4, newVolumeSection(4, true), ReplaceErrors::None },
                  { 4, code, ReplaceErrors::None } };
    for (size_t isPacked = 0; isPacked < 2; isPacked++) {
        CAPTURE(isPacked);
        std::string body = joined;
        if (isPacked == 1)
            body = zlibSection(joined);
        const std::string file = ffsFile('F', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, body, 0x08);
        const Parsed before(volumeOf(padFile(0x20), file, padFile(0x200)));
        const UModelIndex volume = before.model.parent(before.file('V'));
        const UModelIndex section = before.model.parent(volume);
        const UModelIndex filler = before.model.index(0, 0, before.model.parent(section));
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            CAPTURE(i);
            const std::string newBody = cases[i].section.substr(sizeof(EFI_COMMON_SECTION_HEADER));
            const ItemChanges newFiller = replacing(filler, std::string(cases[i].fillerSize, '\0'), true);
            const ItemChanges volumes[] = { replacing(section, cases[i].section, false),
                                            replacing(section, newBody, true) };
            for (size_t k = 0; k < 2; k++) {
                CAPTURE(k);
                std::string image;
                const ReplaceResult result = built(before, together(newFiller, volumes[k]), image);
                CHECK(result.error == cases[i].error);
                CHECK(image.empty() == (cases[i].error != ReplaceErrors::None));
                if (result.error != ReplaceErrors::None)
                    CHECK(result.index == volume);
            }
        }
    }
}

TEST_CASE("A file that has to stay doesn't move with the volume in a section around it")
{
    const std::string inner = ffsVolume(std::vector<std::string>(1, fileWith('V', 0x20, FFS_ATTRIB_FIXED)), 0x100);
    const std::string sections[] = { ffsSection(EFI_SECTION_RAW, std::string(0x1C, 'F')),
                                     ffsSection(EFI_SECTION_RAW, std::string(8, '\0')),
                                     ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner) };
    const std::string file = ffsFile('F', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                                     joinSections(std::vector<std::string>(sections, sections + 3)));
    const Parsed before(volumeOf(file, padFile(0x200)));
    REQUIRE(!before.model.records(before.file('V'), RecordKinds::Pin).empty());
    // The volume keeps its alignment of 10h, and moves with the raw section in front of it
    std::string image;
    const ReplaceResult result = resized(before, 'F', 0x2C, image);
    CHECK(result.error == ReplaceErrors::HasToStay);
    CHECK(result.index == before.file('V'));
}

// A top volume with a PEI module of a raw section of the size given and a PE32 image that asks for an alignment of
// 20h and is linked for its place
static std::string volumeWithAlignedCode(const size_t rawSize)
{
    const size_t optional =
        sizeof(EFI_COMMON_SECTION_HEADER) + 0x40 + sizeof(EFI_IMAGE_PE_HEADER) + sizeof(EFI_IMAGE_FILE_HEADER);
    std::vector<std::string> sections(1, ffsSection(EFI_SECTION_RAW, std::string(rawSize, 'A')));
    sections.push_back(pe32Section(0, 0, 0));
    const Parsed probe(
        topVolume(std::vector<std::string>(1, ffsFile('A', EFI_FV_FILETYPE_PEIM, joinSections(sections)))));
    const UModelIndex code = probe.model.index(1, 0, probe.file('A'));
    const UINT32 address = 0U - 0x10000U + probe.model.base(code) + (UINT32)sizeof(EFI_COMMON_SECTION_HEADER);
    sections[1] = pe32Section(address, 0, 0);
    put(sections[1], optional + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, SectionAlignment), 0x20, 4);
    return topVolume(std::vector<std::string>(1, ffsFile('A', EFI_FV_FILETYPE_PEIM, joinSections(sections))));
}

TEST_CASE("Code that runs in place doesn't move to an address its section alignment doesn't allow")
{
    const struct {
        size_t rawSize;
        size_t newSize;
        UINT8 error;
    } cases[] = { { 0x18, 0x1C, ReplaceErrors::HasToStay },
                  { 0x18, 0x38, ReplaceErrors::None },
                  // Where it didn't have the alignment before, it has nothing to lose
                  { 0x14, 0x18, ReplaceErrors::None } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed before(volumeWithAlignedCode(cases[i].rawSize));
        const UModelIndex code = before.model.index(1, 0, before.file('A'));
        REQUIRE(before.model.subtype(code) == EFI_SECTION_PE32);
        std::string image;
        std::vector<BuildLogEntry> log;
        const ReplaceResult result = resized(before, 'A', cases[i].newSize, image, &log);
        CHECK(result.error == cases[i].error);
        if (result.error != ReplaceErrors::None) {
            CHECK(result.index == code);
            continue;
        }
        CHECK(countOf(log, BuildResults::Linked) == 1);
    }
}

// A volume that ends at 4 GB with a file whose code lies between two sections without any
static std::string volumeWithLastFile(const size_t before, const size_t behind, const bool hasRelocations,
                                      const UINT8 type)
{
    const std::string first = ffsSection(EFI_SECTION_RAW, std::string(before, 'a'));
    const std::string last = ffsSection(EFI_SECTION_RAW, std::string(behind, 'b'));
    const size_t teSize = teLinkedFor(0, hasRelocations).size();
    const size_t start = ALIGN4(first.size()) + sizeof(EFI_COMMON_SECTION_HEADER);
    const size_t size = start - sizeof(EFI_COMMON_SECTION_HEADER) + ALIGN4(teSize) + last.size();
    const UINT32 address = 0U - (UINT32)(size - start);
    const std::string sections[] = { first, teLinkedFor(address, hasRelocations), last };
    std::string file = ffsFile('V', type, joinSections(std::vector<std::string>(sections, sections + 3)));
    file.replace(0, EFI_FFS_VOLUME_TOP_FILE_GUID.size(),
                 std::string(EFI_FFS_VOLUME_TOP_FILE_GUID.constData(), EFI_FFS_VOLUME_TOP_FILE_GUID.size()));
    const std::string files[] = { padFile(0x400), file };
    const size_t volumeSize = 0x48 + ALIGN8(files[0].size()) + file.size();
    return ffsVolume(std::vector<std::string>(files, files + 2), volumeSize);
}

TEST_CASE("Code that has to stay isn't moved by another section of its file")
{
    const struct {
        int section;
        bool hasRelocations;
        UINT8 type;
        UINT8 error;
    } cases[] = {
        { 0, false, EFI_FV_FILETYPE_PEIM,
          ReplaceErrors::None }, // The file ends where it did, and so does its code
        { 2, false, EFI_FV_FILETYPE_PEIM, ReplaceErrors::HasToStay },
        { 2, true, EFI_FV_FILETYPE_PEIM, ReplaceErrors::None },
        { 0, true, EFI_FV_FILETYPE_SECURITY_CORE, ReplaceErrors::None },
        { 2, true, EFI_FV_FILETYPE_SECURITY_CORE, ReplaceErrors::HasToStay },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed before(volumeWithLastFile(0x20, 0x24, cases[i].hasRelocations, cases[i].type));
        const UModelIndex file = before.file(EFI_FFS_VOLUME_TOP_FILE_GUID.constData()[0]);
        REQUIRE(before.model.rowCount(file) == 3);
        const UModelIndex code = before.model.index(1, 0, file);
        const UModelIndex section = before.model.index(cases[i].section, 0, file);
        const int size = before.model.body(section).size() + 0x10;
        const ItemReplacement change = { section, UByteArray(size, 'n'), true };
        FfsBuilder builder(&before.model);
        UByteArray built;
        const ReplaceResult result =
            builder.replace(before.model.index(0, 0), std::vector<ItemReplacement>(1, change), built);
        CHECK(result.error == cases[i].error);
        if (cases[i].error != ReplaceErrors::None) {
            CHECK(result.index == code);
            continue;
        }
        const Parsed after(textOf(built));
        const UModelIndex newFile = after.file(EFI_FFS_VOLUME_TOP_FILE_GUID.constData()[0]);
        const size_t sizes[] = { (size_t)after.model.body(after.model.index(0, 0, newFile)).size(),
                                 (size_t)after.model.body(after.model.index(2, 0, newFile)).size() };
        const Parsed wanted(volumeWithLastFile(sizes[0], sizes[1], cases[i].hasRelocations, cases[i].type));
        const UModelIndex wantedFile = wanted.file(EFI_FFS_VOLUME_TOP_FILE_GUID.constData()[0]);
        CHECK(after.model.full(after.model.index(1, 0, newFile))
              == wanted.model.full(wanted.model.index(1, 0, wantedFile)));
    }
}

TEST_CASE("Code in a file isn't moved by a section in front of it when it can't be linked")
{
    const std::string text = ffsSection(EFI_SECTION_RAW, std::string(0x20, 'A'));
    const UINT32 address = 0U
        - 0x10000U
        + (UINT32)(0x48 + sizeof(EFI_FFS_FILE_HEADER) + text.size() + sizeof(EFI_COMMON_SECTION_HEADER));
    const std::string file = ffsFile('A', EFI_FV_FILETYPE_PEIM, text + teLinkedFor(address, false));
    const Parsed before(topVolume(std::vector<std::string>(1, file)));
    std::string image;
    const ReplaceResult result = resized(before, 'A', 0x40, image);
    CHECK(result.error == ReplaceErrors::HasToStay);
    CHECK(result.index == before.model.index(1, 0, before.file('A')));
    CHECK(image.empty());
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
        text += std::string(log[i].text.toLocal8Bit());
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
          == "Step 1, files pass those that stay: lacks 8h bytes, 8h before\n"
             "Step 3, a larger window: nothing here gains from it\n"
             "Laid out anew: items 5, staying 1, room in empty pad files 80h\n"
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

TEST_CASE("The info header of an FSP stays, and so does what its offsets lead to")
{
    std::string header(0x48, '\0');
    header.replace(0, 4, "FSPH");
    put(header, 4, header.size(), 4);
    put(header, 0x0B, 3, 1);
    // The header is in the first file, and the configuration is the data of file C
    const UINT32 headers = (UINT32)(sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER));
    const std::string first = fileWith('A', 0x100);
    const UINT32 place = 0x48 + (UINT32)(ALIGN8(headers + header.size()) + ALIGN8(first.size()));
    put(header, 0x24, place + sizeof(EFI_FFS_FILE_HEADER), 4);
    const std::string holder = ffsFile('H', EFI_FV_FILETYPE_RAW, ffsSection(EFI_SECTION_RAW, header));
    const Parsed before(volumeOf(holder, first, fileWith('C', 0x40), fileWith('D', 0x40)));
    REQUIRE(before.place('C') == place);
    const UModelIndex info = firstItem(before.model, Types::FspInfoHeader);
    REQUIRE(info.isValid());
    std::string image;
    const ReplaceResult larger = resized(before, 'A', 0x140, image);
    CHECK(larger.error == ReplaceErrors::NoRoom);
    CHECK(larger.blockedBy == before.file('C'));
    const UModelIndex holderFile = before.model.findParentOfType(info, Types::File);
    const std::string added = fileWith('N', 0x20);
    CHECK(built(before, inserting(holderFile, InsertPlaces::Before, added), image).error != ReplaceErrors::None);

    // A smaller file leaves its room to a pad file, and nothing leads to what is behind file C
    REQUIRE(resized(before, 'A', 0xC0, image).error == ReplaceErrors::None);
    CHECK(Parsed(image).place('C') == place);
    REQUIRE(resized(before, 'C', 0x60, image).error == ReplaceErrors::None);
    CHECK(Parsed(image).place('C') == place);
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

TEST_CASE("A new file that needs a longer header isn't inserted where nothing tells that firmware can read it")
{
    const Parsed before(ffsVolume(std::vector<std::string>(1, fileWith('A', 0x20)), 0x1100000));
    // 1000028h bytes with the header, which 24 bits can't hold
    const std::string file = ffsFile('X', EFI_FV_FILETYPE_RAW, std::string(0x1000010, 'x'));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ReplaceResult result =
        built(before, inserting(before.file('A'), InsertPlaces::Behind, file), image, &log);
    CHECK(result.error == ReplaceErrors::NeedsVersion3);
    CHECK(result.index == before.file('A'));
    CHECK(result.blockedBy == before.model.parent(before.file('A')));
    std::string failed;
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].result == BuildResults::Failed)
            failed = str(log[i].text);
    }
    CHECK(failed == "The image has no PEI core, so nothing tells whether its firmware can read FFSv3");
}

TEST_CASE("A pad file without data has the data checksum that firmware asks of every file")
{
    const Parsed before(volumeOf(fileWith('A', 0x100), fileWith('B', 0x100)));
    const Parsed after(withSize(before, 'A', 0x100 - sizeof(EFI_FFS_FILE_HEADER)));
    CHECK(after.place('B') == before.place('B'));
    const UModelIndex pad = after.model.index(1, 0, after.model.parent(after.file('A')));
    REQUIRE(after.model.subtype(pad) == EFI_FV_FILETYPE_PAD);
    REQUIRE(after.model.fullSize(pad) == sizeof(EFI_FFS_FILE_HEADER));
    CHECK((UINT8)after.model.header(pad).at(0x11) == FFS_FIXED_CHECKSUM2);
}

TEST_CASE("A file that replaces another one gets the state that the volume needs")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    std::string file = fileWith('N', 0x20);
    const char state = file[0x17];
    // As in a volume whose empty bytes are 00h, right already, and those of files that firmware doesn't use: one
    // that was never written, one without valid data, one with a wrong header, a deleted one, and no state at all
    const char states[] = { (char)~state, state, '\xFF', '\xFC', '\xD8', '\xE8', '\x55' };
    for (size_t i = 0; i < sizeof(states); i++) {
        CAPTURE(i);
        file[0x17] = states[i];
        const ItemChanges cases[] = { replacing(before.file('A'), file, false),
                                      inserting(before.file('A'), InsertPlaces::Behind, file) };
        for (size_t k = 0; k < 2; k++) {
            CAPTURE(k);
            std::string image;
            std::vector<BuildLogEntry> log;
            REQUIRE(built(before, cases[k], image, &log).error == ReplaceErrors::None);
            const Parsed after(image);
            CHECK(after.model.header(after.file('N')).at(0x17) == state);
            CHECK(after.messages == before.messages);
            const std::string text = str(usprintf("State: %02Xh, was %02Xh", (UINT8)state, (UINT8)states[i]));
            size_t count = 0;
            for (size_t n = 0; n < log.size(); n++)
                count += str(log[n].text).find(text) != std::string::npos;
            CHECK(count == (size_t)(i >= 2));
        }
    }

    // A file that nobody uses can be changed and stay so
    file[0x17] = '\xE8';
    const Parsed deleted(volumeOf(file, fileWith('B', 0x20)));
    std::string other = file;
    other[other.size() - 1] = 'x';
    std::string image;
    REQUIRE(built(deleted, replacing(deleted.file('N'), other, false), image).error == ReplaceErrors::None);
    CHECK(image.substr(0x48, other.size()) == other);
}

TEST_CASE("A file that replaces another one goes to a place with the alignment it asks for")
{
    const Parsed before(volumeOf(fileWith('A', 0x21), fileWith('B', 0x20), fileWith('C', 0x20)));
    const UINT8 alignment128 = 0x10; // The attribute for data at a multiple of 80h
    const size_t sizes[] = { 0x20, 0x10, 0x90 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        const std::string file = ffsFile('N', EFI_FV_FILETYPE_RAW, std::string(sizes[i], 'N'), alignment128);
        std::string image;
        REQUIRE(built(before, replacing(before.file('B'), file, false), image).error == ReplaceErrors::None);
        const Parsed after(image);
        const UModelIndex found = after.file('N');
        CHECK((after.model.offset(found) + after.model.headerSize(found)) % 0x80 == 0);
        CHECK(after.place('A') == before.place('A'));
        CHECK(after.messages == before.messages);
    }
    // One that asks for nothing new stays, though its data was never where it asks
    const std::string unaligned = ffsFile('B', EFI_FV_FILETYPE_RAW, std::string(0x20, 'B'), alignment128);
    const Parsed wrong(volumeOf(fileWith('A', 0x21), unaligned, fileWith('C', 0x20)));
    std::string other = unaligned;
    other[other.size() - 1] = 'b';
    std::string image;
    REQUIRE(built(wrong, replacing(wrong.file('B'), other, false), image).error == ReplaceErrors::None);
    CHECK(Parsed(image).place('B') == wrong.place('B'));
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

TEST_CASE("Free space of FFh keeps its byte in a volume whose erase polarity asks for zeros")
{
    // Files of these sizes need no bytes that align them
    std::string files[] = { fileWith('A', 0x104), fileWith('B', 0x104) };
    for (size_t i = 0; i < 2; i++)
        files[i][offsetof(EFI_FFS_FILE_HEADER, State)] = '\x07';
    std::string volume = volumeOf(files[0], files[1]);
    stateErasePolarity0(volume);
    const Parsed before(volume);
    REQUIRE(letters(before, firstItem(before.model, Types::Volume)) == "AB.");

    // The warning about the byte names the place of the free space, so the messages aren't the same text
    const char* warning = "Volume free space is filled with FFh";
    REQUIRE(before.messagesWith(warning) == 1);
    std::string images[3];
    REQUIRE(resized(before, 'B', 0x144, images[0]).error == ReplaceErrors::None);
    REQUIRE(resized(before, 'B', 0x84, images[1]).error == ReplaceErrors::None);
    REQUIRE(built(before, removing(before.file('B')), images[2]).error == ReplaceErrors::None);
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        const Parsed after(images[i]);
        CHECK(images[i].size() == volume.size());
        CHECK(after.messages.size() == before.messages.size());
        CHECK(after.messagesWith(warning) == 1);
        const UModelIndex parent = firstItem(after.model, Types::Volume);
        const UModelIndex last = after.model.index(after.model.rowCount(parent) - 1, 0, parent);
        CHECK(after.model.type(last) == Types::FreeSpace);
        CHECK(isUniformByte(after.model.body(last), ERASED_BYTE));
    }
}

// The last two items of the volume of an image: its free space, and the data the parser found behind it
static void checkDataBehindFreeSpace(const Parsed & parsed, const std::string & data)
{
    const UModelIndex volume = firstItem(parsed.model, Types::Volume);
    const int count = parsed.model.rowCount(volume);
    REQUIRE(count >= 2);
    CHECK(parsed.model.type(parsed.model.index(count - 2, 0, volume)) == Types::FreeSpace);
    const UModelIndex padding = parsed.model.index(count - 1, 0, volume);
    CHECK(parsed.model.type(padding) == Types::Padding);
    CHECK(textOf(parsed.model.body(padding)) == data);
}

TEST_CASE("Data behind the free space of a volume keeps free space in front of it")
{
    const std::string data = "TAILDATA";
    std::string volume = volumeOf(fileWith('A', 0x100), fileWith('B', 0x100));
    volume.replace(volume.size() - data.size(), data.size(), data);
    const Parsed before(volume);
    checkDataBehindFreeSpace(before, data);
    const UModelIndex parent = firstItem(before.model, Types::Volume);
    const UINT32 free = before.model.bodySize(before.model.index(before.model.rowCount(parent) - 2, 0, parent));

    // The parser takes free space for the end of the files only when a whole file header of it is empty
    checkDataBehindFreeSpace(Parsed(withSize(before, 'A', 0x120)), data);
    checkDataBehindFreeSpace(Parsed(withSize(before, 'A', 0x100 + free - sizeof(EFI_FFS_FILE_HEADER))), data);
    std::string image;
    REQUIRE(built(before, removing(before.file('B')), image).error == ReplaceErrors::None);
    const Parsed removed(image);
    CHECK(removed.messages == before.messages);
    checkDataBehindFreeSpace(removed, data);
    const ReplaceResult result = resized(before, 'A', 0x100 + free, image);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.missing == sizeof(EFI_FFS_FILE_HEADER));
}

// The volume with the used space given in its zero vector, as Apple's volumes state it, and a right checksum
static std::string withUsedSpace(std::string volume, const UINT32 usedSpace)
{
    const size_t headerSize = 0x48;
    put(volume, 12, usedSpace, 4);
    put(volume, 0x32, 0, 2);
    const UByteArray header = toBytes(volume.substr(0, headerSize));
    put(volume, 0x32, calculateChecksum16(reinterpret_cast<const UINT16*>(header.constData()), headerSize), 2);
    return volume;
}

// Where the free space of the volume of an image begins
static UINT32 freeSpaceIn(const Parsed & parsed)
{
    const UModelIndex volume = firstItem(parsed.model, Types::Volume);
    const UModelIndex free = firstItem(parsed.model, Types::FreeSpace, volume);
    REQUIRE(free.isValid());
    return parsed.model.offset(free);
}

TEST_CASE("A volume with data behind its free space states the used space up to that free space")
{
    const std::string data = "TAILDATA";
    std::string volume = volumeOf(fileWith('A', 0x100), fileWith('B', 0x100));
    volume.replace(volume.size() - data.size(), data.size(), data);
    const Parsed before(withUsedSpace(volume, freeSpaceIn(Parsed(volume))));
    REQUIRE(!before.model.records(firstItem(before.model, Types::Volume), RecordKinds::VolumeUsedSpace).empty());
    std::string image;
    REQUIRE(resized(before, 'A', 0x120, image).error == ReplaceErrors::None);
    const Parsed after(image);
    const UModelIndex newVolume = firstItem(after.model, Types::Volume);
    const UByteArray header = after.model.header(newVolume);
    UINT32 stated = 0;
    REQUIRE(ByteReader(header).read(12, stated));
    CHECK(stated == freeSpaceIn(after));
    CHECK(!after.model.records(newVolume, RecordKinds::VolumeUsedSpace).empty());
    CHECK(after.messages == before.messages);
}

TEST_CASE("A file that states less than its size keeps its size")
{
    // A Phoenix hash file of one entry, which states the size of its table, with zeros up to the free space
    std::string table = std::string("$HASHTBL") + std::string(4, '\0');
    put(table, 8, 1, 4);
    table += hashEntry(std::string(SHA256_HASH_SIZE, 'h'), 0, 0x10);
    const std::string guid(PHOENIX_HASH_FILE_GUID.constData(), sizeof(EFI_GUID));
    std::string file = ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, table + std::string(0x20, '\0'));
    put(file, 0x14, table.size(), 3);
    file[0x10] = 0;
    UINT8 sum = 0;
    for (size_t i = 0; i < 0x17; i++) {
        const int summedByte = i == 0x11 ? 0 : (UINT8)file[i];
        sum = (UINT8)(sum + summedByte);
    }
    file[0x10] = (char)(0x100 - sum);
    const Parsed before(volumeOf(fileWith('A', 0x100), file));
    const UModelIndex hashFile = before.model.index(1, 0, firstItem(before.model, Types::Volume));
    REQUIRE(before.model.bodySize(hashFile) == table.size() + 0x20);

    const std::string body = textOf(before.model.body(hashFile));
    std::string image;
    const ReplaceResult result = built(before, replacing(hashFile, body + "Z", true), image);
    CHECK(result.error == ReplaceErrors::OtherSize);
    CHECK(result.index == hashFile);
    // With its size it is built as it was
    REQUIRE(built(before, replacing(hashFile, body, true), image).error == ReplaceErrors::None);
    CHECK(Parsed(image).messages == before.messages);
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

// A volume with the modules K, L, M and N, of which K is linked for another address of the volume than the others
static std::string volumeLinkedTwoWays(const UINT32 addressForK, const UINT32 address)
{
    const size_t headers = sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER);
    const char names[] = { 'K', 'L', 'M', 'N' };
    std::vector<std::string> files;
    UINT32 place = 0x48;
    for (size_t i = 0; i < sizeof(names); i++) {
        const UINT32 volumeAddress = i == 0 ? addressForK : address;
        const std::string te = teLinkedFor(volumeAddress + place + (UINT32)headers);
        files.push_back(ffsFile(names[i], EFI_FV_FILETYPE_PEIM, te));
        place += (UINT32)ALIGN8(files.back().size());
    }
    files.push_back(padFile(0x800));
    return ffsVolume(files);
}

TEST_CASE(
    "New code is refused where the code of a volume is linked in two ways, as nothing tells which one it needs")
{
    const UINT32 volumeAddress = 0x820000;
    // One module that states its base in another way than the other one
    std::string otherBase = roomyVolumeWithModules(volumeAddress);
    const Parsed sameBase(otherBase);
    const std::string stating = teStatingPlace(addressOf(sameBase, 'M', volumeAddress));
    otherBase.replace(sameBase.model.base(sameBase.raw('M')), stating.size(), stating);
    const std::string volumes[] = {
        roomyVolumeWithModules(volumeAddress),
        volumeLinkedTwoWays(volumeAddress + 0x10000, volumeAddress),
        otherBase,
    };
    const char otherWay[] = { '\0', 'K', 'M' };
    for (size_t i = 0; i < sizeof(otherWay); i++) {
        CAPTURE(i);
        const Parsed before(volumes[i]);
        const UModelIndex last = before.file('N');
        const std::string module = ffsFile('X', EFI_FV_FILETYPE_PEIM, teLinkedFor(0x1000));
        std::string image;
        std::vector<BuildLogEntry> log;
        const ReplaceResult result = built(before, inserting(last, InsertPlaces::Behind, module), image, &log);
        if (otherWay[i] == '\0') {
            CHECK(result.error == ReplaceErrors::None);
        }
        else {
            CHECK(result.error == ReplaceErrors::LinkedTwoWays);
            CHECK(result.index == last);
            CHECK(result.blockedBy == before.raw(otherWay[i]));
            CHECK(image.empty());
            CHECK(countOf(log, BuildResults::Failed) == 1);
        }
        // Code that isn't linked anyway doesn't need to know
        const std::string others[] = {
            ffsFile('X', EFI_FV_FILETYPE_PEIM, teLinkedFor(0x1000, false)),
            ffsFile('X', EFI_FV_FILETYPE_DRIVER, teLinkedFor(0x1000)),
            fileWith('X', 0x20),
        };
        for (size_t k = 0; k < sizeof(others) / sizeof(others[0]); k++) {
            CAPTURE(k);
            CHECK(built(before, inserting(last, InsertPlaces::Behind, others[k]), image).error
                  == ReplaceErrors::None);
        }
    }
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

TEST_CASE("New code without relocations is taken where it is linked for its place already")
{
    const UINT32 volumeAddress = 0x820000;
    const Parsed before(roomyVolumeWithModules(volumeAddress));
    const UModelIndex place = before.file('A');
    std::string image;
    const std::string movable = ffsFile('X', EFI_FV_FILETYPE_PEIM, teLinkedFor(0x1000));
    REQUIRE(built(before, inserting(place, InsertPlaces::Behind, movable), image).error == ReplaceErrors::None);
    const UINT32 address = addressOf(Parsed(image), 'X', volumeAddress);
    const UINT32 distances[] = { 0, 0x10 };
    for (size_t i = 0; i < sizeof(distances) / sizeof(distances[0]); i++) {
        CAPTURE(i);
        const std::string file = ffsFile('X', EFI_FV_FILETYPE_PEIM, teLinkedFor(address + distances[i], false));
        std::vector<BuildLogEntry> log;
        REQUIRE(built(before, inserting(place, InsertPlaces::Behind, file), image, &log).error
                == ReplaceErrors::None);
        const Parsed after(image);
        CHECK(addressOf(after, 'X', volumeAddress) == address);
        CHECK(textOf(after.model.full(after.file('X'))) == file);
        CHECK(countOf(log, BuildResults::NotLinked) == i);
    }
}

TEST_CASE("A module that takes the place of another one is linked like that one, whatever most of the others are")
{
    const UINT32 volumeAddress = 0x820000;
    const UINT32 otherAddress = volumeAddress + 0x10000;
    const char names[] = { 'K', 'L' };
    const Parsed before(volumeLinkedTwoWays(otherAddress, volumeAddress));
    const UINT32 addresses[] = { otherAddress, volumeAddress };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string file = ffsFile(names[i], EFI_FV_FILETYPE_PEIM, teLinkedFor(0x1000));
        ItemChanges changes;
        const ItemReplacement change = { before.file(names[i]), toBytes(file), false };
        changes.replacements.push_back(change);
        std::string image;
        REQUIRE(built(before, changes, image).error == ReplaceErrors::None);
        const Parsed after(image);
        CHECK(textOf(after.model.full(after.raw(names[i])))
              == teLinkedFor(addressOf(after, names[i], addresses[i])));
    }
}

// A volume with the section given as module M, which has to be linked for the address of the image in it, and a
// module N behind it that is linked for its own
static std::string volumeWithModuleM(const UINT32 volumeAddress, const std::string & moduleM)
{
    const std::string first = fileWith('A', 0x100);
    const std::string fileM = ffsFile('M', EFI_FV_FILETYPE_PEIM, moduleM);
    const size_t headers = sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER);
    const size_t moduleN = 0x48 + ALIGN8(first.size()) + ALIGN8(fileM.size());
    const std::string fileN =
        ffsFile('N', EFI_FV_FILETYPE_PEIM, teLinkedFor(volumeAddress + (UINT32)(moduleN + headers)));
    const std::string files[] = { first, fileM, fileN, fileWith('C', 0x20) };
    return ffsVolume(std::vector<std::string>(files, files + 4), 0x2000);
}

TEST_CASE("Code that states the base of the code it replaces is left as it is")
{
    const UINT32 volumeAddress = 0x820000;
    const size_t headers = sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER);
    const UINT32 address = volumeAddress + 0x48 + (UINT32)(ALIGN8(fileWith('A', 0x100).size()) + headers);
    // A PE32 image that asks for more alignment than its place has, as many in firmware do
    std::string pe = pe32Section(address, 0, 0);
    const size_t optional =
        sizeof(EFI_COMMON_SECTION_HEADER) + 0x40 + sizeof(EFI_IMAGE_PE_HEADER) + sizeof(EFI_IMAGE_FILE_HEADER);
    put(pe, optional + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, SectionAlignment), 0x1000, 4);
    // One that states its base the other way than module N, one without relocations, and one too short to state
    // a base, as the old one was
    const std::string broken = ffsSection(EFI_SECTION_TE, "VZ" + std::string(0x10, 'x'));
    const std::string modules[] = { teStatingPlace(address), teLinkedFor(address, false), pe, broken };
    for (size_t i = 0; i < sizeof(modules) / sizeof(modules[0]); i++) {
        CAPTURE(i);
        const Parsed before(volumeWithModuleM(volumeAddress, modules[i]));
        REQUIRE(textOf(before.model.full(before.raw('M'))) == modules[i]);
        std::string body = modules[i].substr(sizeof(EFI_COMMON_SECTION_HEADER));
        body[body.size() - 1] = 'z';
        std::string image;
        std::vector<BuildLogEntry> log;
        REQUIRE(built(before, replacing(before.raw('M'), body, true), image, &log).error == ReplaceErrors::None);
        CHECK(countOf(log, BuildResults::Linked) == 0);
        CHECK(countOf(log, BuildResults::NotLinked) == 0);
        const Parsed after(image);
        CHECK(textOf(after.model.body(after.raw('M'))) == body);
        CHECK(after.messages == before.messages);
    }
}

TEST_CASE("Code that replaces the body of a section is linked for its place, whatever its size")
{
    const UINT32 volumeAddress = 0x820000;
    const size_t headers = sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER);
    const UINT32 address = volumeAddress + 0x48 + (UINT32)(ALIGN8(fileWith('A', 0x100).size()) + headers);
    const size_t start = sizeof(EFI_COMMON_SECTION_HEADER);
    const std::string more(0x40, '\0');
    const std::string bodies[] = { teLinkedFor(address).substr(start), teLinkedFor(address).substr(start) + more };
    const std::string otherBodies[] = { teLinkedFor(0x1000).substr(start),
                                        teLinkedFor(0x1000).substr(start) + more };
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(i);
        const Parsed before(volumeWithModuleM(volumeAddress, ffsSection(EFI_SECTION_TE, bodies[i / 2])));
        std::string image;
        std::vector<BuildLogEntry> log;
        const ItemChanges changes = replacing(before.raw('M'), otherBodies[i % 2], true);
        REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
        CHECK(countOf(log, BuildResults::NotLinked) == 0);
        const Parsed after(image);
        CHECK(textOf(after.model.body(after.raw('M'))) == bodies[i % 2]);
        CHECK(after.messages == before.messages);
    }
}

// An entry of an NVAR store with a name and data, whose GUID is the first one of the store
static std::string nvarEntry(const std::string & name, const std::string & data)
{
    std::string entry("NVAR\0\0\xFF\xFF\xFF\0", sizeof(NVAR_ENTRY_HEADER));
    entry[9] = (char)(NVRAM_NVAR_ENTRY_ASCII_NAME | NVRAM_NVAR_ENTRY_VALID);
    entry += std::string(1, '\0') + name + std::string(1, '\0') + data;
    put(entry, offsetof(NVAR_ENTRY_HEADER, Size), entry.size(), 2);
    return entry;
}

TEST_CASE("A variable of an NVAR store keeps its size, also the last one")
{
    std::string store = nvarEntry("First", "one") + nvarEntry("Last", "0123456789");
    store += std::string(0x200 - store.size(), '\xFF') + std::string(sizeof(EFI_GUID), 'G');
    const std::string guid(NVRAM_NVAR_STORE_FILE_GUID.constData(), sizeof(EFI_GUID));
    const std::string files[] = { ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, store), fileWith('B', 0x40) };
    const Parsed before(ffsVolume(std::vector<std::string>(files, files + 2), 0x1000));
    const UModelIndex first = firstItem(before.model, Types::NvarEntry);
    const UModelIndex entries[] = { first, before.model.index(1, 0, before.model.parent(first)) };
    REQUIRE(before.model.type(entries[1]) == Types::NvarEntry);
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string body = textOf(before.model.body(entries[i]));
        std::string image;
        const std::string others[] = { body.substr(1), body + "x" };
        for (size_t k = 0; k < 2; k++) {
            CAPTURE(k);
            const ReplaceResult result = built(before, replacing(entries[i], others[k], true), image);
            CHECK(result.error == ReplaceErrors::OtherSize);
            CHECK(result.index == entries[i]);
        }
        const std::string same(body.size(), 's');
        REQUIRE(built(before, replacing(entries[i], same, true), image).error == ReplaceErrors::None);
        std::string expected = textOf(before.bytes);
        expected.replace(expected.find(body), body.size(), same);
        CHECK((image == expected));
    }
}

// Sections around others that firmware reads without unpacking them somewhere else
static std::string inPlainSections(const size_t kind, const std::string & section)
{
    std::string notCompressed(sizeof(EFI_COMPRESSION_SECTION), '\0');
    put(notCompressed, offsetof(EFI_COMPRESSION_SECTION, UncompressedLength), section.size(), 4);
    if (kind == 0)
        return section;
    if (kind == 1)
        return crc32Section(section);
    if (kind == 2)
        return ffsSection(EFI_SECTION_COMPRESSION, notCompressed + section);
    if (kind == 3)
        return crc32Section(crc32Section(section));
    std::string nested = section;
    for (size_t i = 0; i < 20; i++)
        nested = crc32Section(nested);
    return nested;
}

TEST_CASE("New code is linked for its place in sections that hold it without packing it")
{
    const UINT32 volumeAddress = 0x820000;
    const UINT32 file = volumeAddress + 0x48 + (UINT32)ALIGN8(fileWith('A', 0x100).size());
    for (size_t kind = 0; kind < 5; kind++) {
        CAPTURE(kind);
        const std::string module = inPlainSections(kind, teLinkedFor(0x1000));
        const size_t inner = module.size() - teLinkedFor(0x1000).size() + sizeof(EFI_COMMON_SECTION_HEADER);
        const UINT32 address = file + (UINT32)(sizeof(EFI_FFS_FILE_HEADER) + inner);
        const std::string expected = inPlainSections(kind, teLinkedFor(address));
        const std::string oldSection = inPlainSections(kind, teLinkedFor(address));
        const std::string otherOld = ffsSection(EFI_SECTION_RAW, std::string(module.size() - 4, 'o'));
        const std::string newFile = ffsFile('M', EFI_FV_FILETYPE_PEIM, module);
        for (size_t old = 0; old < 2; old++) {
            CAPTURE(old);
            const std::string firstSection = old == 0 ? oldSection : otherOld;
            const Parsed before(volumeWithModuleM(volumeAddress, firstSection));
            const UModelIndex section = before.raw('M');
            const UModelIndex wholeFile = before.file('M');
            for (size_t way = 0; way < 2; way++) {
                CAPTURE(way);
                std::string image;
                std::vector<BuildLogEntry> log;
                ItemChanges changes = replacing(wholeFile, newFile, false);
                if (way == 1)
                    changes = replacing(before.model.index(0, 0, wholeFile), module, false);
                REQUIRE(section.isValid());
                REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
                CHECK(countOf(log, BuildResults::NotLinked) == 0);
                CHECK(countOf(log, BuildResults::Linked) == 1);
                const Parsed after(image);
                CHECK(textOf(after.model.body(after.file('M'))) == expected);
                CHECK(after.messages == before.messages);
            }
        }
    }
}

// A PE32 module linked for the address given that asks for an alignment of 1000h, as many in firmware do
static std::string peAskingForPage(const UINT32 address)
{
    std::string pe = pe32Section(address, 0, 0);
    const size_t optional =
        sizeof(EFI_COMMON_SECTION_HEADER) + 0x40 + sizeof(EFI_IMAGE_PE_HEADER) + sizeof(EFI_IMAGE_FILE_HEADER);
    put(pe, optional + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, SectionAlignment), 0x1000, 4);
    return pe;
}

TEST_CASE("Code that states the base of the code it replaces is linked for the place it moves to")
{
    const UINT32 volumeAddress = 0x820000;
    const size_t headers = sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER);
    const UINT32 address = volumeAddress + 0x48 + (UINT32)(ALIGN8(fileWith('A', 0x100).size()) + headers);
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string module = teLinkedFor(address);
        if (i == 1)
            module = peAskingForPage(address);
        const Parsed before(volumeWithModuleM(volumeAddress, module));
        REQUIRE(textOf(before.model.full(before.raw('M'))) == module);
        std::string body = module.substr(sizeof(EFI_COMMON_SECTION_HEADER));
        body[body.size() - 1] = 'z';
        // A file in front of it grows, so the module moves
        ItemChanges changes = replacing(before.raw('M'), body, true);
        const ItemReplacement grow = { before.raw('A'), toBytes(std::string(0x180, 'A')), true };
        changes.replacements.push_back(grow);
        std::string image;
        std::vector<BuildLogEntry> log;
        REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
        const Parsed after(image);
        const UINT32 newAddress = addressOf(after, 'M', volumeAddress);
        REQUIRE(newAddress != address);
        std::string wanted = teLinkedFor(newAddress);
        if (i == 1)
            wanted = peAskingForPage(newAddress);
        wanted[wanted.size() - 1] = 'z';
        CHECK(textOf(after.model.full(after.raw('M'))) == wanted);
        // It didn't have the alignment it asks for before either
        CHECK(countOf(log, BuildResults::NotLinked) == 0);
    }
}

TEST_CASE("The log names new code that asks for more alignment than its place has")
{
    const Parsed before(roomyVolumeWithModules(0x820000));
    const size_t optional =
        sizeof(EFI_COMMON_SECTION_HEADER) + 0x40 + sizeof(EFI_IMAGE_PE_HEADER) + sizeof(EFI_IMAGE_FILE_HEADER);
    const UINT32 alignments[] = { 4, 0x1000 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string pe = pe32Section(0x1000, 0, 0);
        put(pe, optional + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, SectionAlignment), alignments[i], 4);
        std::string image;
        std::vector<BuildLogEntry> log;
        const ItemChanges changes =
            inserting(before.file('N'), InsertPlaces::Behind, ffsFile('X', EFI_FV_FILETYPE_PEIM, pe));
        REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
        size_t count = 0;
        for (size_t k = 0; k < log.size(); k++) {
            if (str(log[k].text).find("alignment of 1000h") != std::string::npos)
                count += 1;
        }
        CHECK(count == i);
        // It is linked all the same, and has one line that says both
        CHECK(countOf(log, BuildResults::Unaligned) == i);
        CHECK(countOf(log, BuildResults::Linked) == 1 - i);
        CHECK(countOf(log, BuildResults::NotLinked) == 0);
    }
}

TEST_CASE("New code in a packed section keeps its addresses, as firmware unpacks it elsewhere")
{
    const std::string section = zlibSection(ffsSection(EFI_SECTION_RAW, std::string(0x200, 'p')));
    const UINT32 volumeAddress = 0x820000;
    const size_t module = sizeof(EFI_FFS_FILE_HEADER) + sizeof(EFI_COMMON_SECTION_HEADER);
    const size_t first = ALIGN8(sizeof(EFI_FFS_FILE_HEADER) + section.size());
    const size_t second = first + ALIGN8(module - 4 + teLinkedFor(0).size());
    const std::string files[] = {
        ffsFile('A', EFI_FV_FILETYPE_PEIM, section),
        ffsFile('M', EFI_FV_FILETYPE_PEIM, teLinkedFor(volumeAddress + 0x48 + (UINT32)(first + module))),
        ffsFile('N', EFI_FV_FILETYPE_PEIM, teLinkedFor(volumeAddress + 0x48 + (UINT32)(second + module))),
        padFile(0x800),
    };
    const Parsed before(ffsVolume(std::vector<std::string>(files, files + 4)));
    const UModelIndex raw = before.model.index(0, 0, before.model.index(0, 0, before.file('A')));
    REQUIRE(before.model.compressed(raw));
    const std::string te = teLinkedFor(0x1000);
    const UINT8 places[] = { InsertPlaces::Before, InsertPlaces::Behind };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string image;
        std::vector<BuildLogEntry> log;
        REQUIRE(built(before, inserting(raw, places[i], te), image, &log).error == ReplaceErrors::None);
        const Parsed after(image);
        const UModelIndex added = after.model.index((int)i, 0, after.model.index(0, 0, after.file('A')));
        CHECK(textOf(after.model.full(added)) == te);
        CHECK(countOf(log, BuildResults::NotLinked) == 0);
    }
    // The same code in a file of the volume is linked
    std::string image;
    REQUIRE(built(before,
                  inserting(before.file('N'), InsertPlaces::Behind, ffsFile('X', EFI_FV_FILETYPE_PEIM, te)), image)
                .error
            == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(textOf(after.model.full(after.raw('X'))) != te);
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

TEST_CASE("The last section of a file is followed by alignment bytes only where the old one was")
{
    const std::string first = ffsSection(EFI_SECTION_RAW, "abcde");
    const std::string gap(3, '\0');
    const std::string second = ffsSection(EFI_SECTION_RAW, "fghijk");
    const std::string added = ffsSection(EFI_SECTION_RAW, "NEW");
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool isPadded = i == 1;
        std::string sections = first + gap + second;
        if (isPadded)
            sections += std::string(2, '\0');
        const Parsed before(
            volumeOf(ffsFile('A', EFI_FV_FILETYPE_FREEFORM, sections), padFile(0x200), fileWith('B', 0x20)));
        const UModelIndex file = before.file('A');
        const UModelIndex last = before.model.index(1, 0, file);
        std::string shorter = first;
        std::string longer = first + gap + second + std::string(2, '\0') + added;
        if (isPadded) {
            shorter += gap;
            longer += std::string(1, '\0');
        }
        std::string image;
        REQUIRE(built(before, removing(last), image).error == ReplaceErrors::None);
        const Parsed removed(image);
        CHECK(textOf(removed.model.body(removed.file('A'))) == shorter);
        REQUIRE(built(before, inserting(last, InsertPlaces::Behind, added), image).error == ReplaceErrors::None);
        const Parsed inserted(image);
        CHECK(textOf(inserted.model.body(inserted.file('A'))) == longer);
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

// The changes with an item that is to be kept in place as well
static ItemChanges keeping(ItemChanges changes, const UModelIndex & index)
{
    changes.kept.push_back(index);
    return changes;
}

TEST_CASE("An item that is to be kept in place stays there, and what follows it in the way is refused")
{
    // Without room in front of the kept file, the build fails and names it
    const Parsed tight(volumeOf(typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20),
                                typedFile('B', EFI_FV_FILETYPE_DRIVER, 0x20), padFile(0x400),
                                fileWith('C', 0x20)));
    const ItemChanges larger = replacing(tight.raw('A'), std::string(0x40, 'A'), true);
    std::string image;
    REQUIRE(built(tight, larger, image).error == ReplaceErrors::None);
    CHECK(Parsed(image).place('B') != tight.place('B'));
    std::vector<BuildLogEntry> log;
    const ReplaceResult result = built(tight, keeping(larger, tight.file('B')), image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.blockedBy == tight.file('B'));
    CHECK(decisionsOn(tight.model, log, tight.file('B')) == "Stays, as it is to be kept in place\n");

    // With room there, the build uses it
    const Parsed roomy(volumeOf(fileWith('A', 0x20), padFile(0x400), fileWith('B', 0x20), fileWith('C', 0x20)));
    const ItemChanges change = replacing(roomy.raw('A'), std::string(0x40, 'A'), true);
    REQUIRE(built(roomy, keeping(change, roomy.file('B')), image).error == ReplaceErrors::None);
    const Parsed after(image);
    CHECK(after.place('B') == roomy.place('B'));
    CHECK(after.dataSize('A') == 0x40);
}

TEST_CASE("A section that is to be kept in place keeps its file there, and its own place in the file")
{
    std::vector<std::string> sections(1, ffsSection(EFI_SECTION_RAW, std::string(0x20, 'B')));
    sections.push_back(ffsSection(EFI_SECTION_USER_INTERFACE, std::string("n\0\0\0", 4)));
    const std::string file = ffsFile('B', EFI_FV_FILETYPE_DRIVER, joinSections(sections));
    const Parsed before(
        volumeOf(typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20), file, padFile(0x400), fileWith('C', 0x20)));
    const UModelIndex name = before.model.index(1, 0, before.file('B'));
    std::string image;
    const ReplaceResult moved =
        built(before, keeping(replacing(before.raw('A'), std::string(0x40, 'A'), true), name), image);
    CHECK(moved.error == ReplaceErrors::NoRoom);
    CHECK(moved.blockedBy == before.file('B'));
    const ReplaceResult inFile =
        built(before, keeping(replacing(before.raw('B'), std::string(0x40, 'B'), true), name), image);
    CHECK(inFile.error == ReplaceErrors::HasToStay);
    CHECK(inFile.index == name);
}

TEST_CASE("A section that gets other data stays where it is to be kept, though one in front of it grows")
{
    const std::string data = ffsSection(EFI_SECTION_RAW, std::string(0x20, 'B'));
    const std::string file = ffsFile('B', EFI_FV_FILETYPE_FREEFORM, data + data);
    const Parsed before(volumeOf(fileWith('A', 0x20), file, padFile(0x400)));
    const UModelIndex second = before.model.index(1, 0, before.file('B'));
    ItemChanges changes = keeping(replacing(second, std::string(0x20, 'X'), true), second);
    std::string image;
    CHECK(built(before, changes, image).error == ReplaceErrors::None);
    const ItemReplacement larger = { before.raw('B'), toBytes(std::string(0x40, 'Y')), true };
    changes.replacements.push_back(larger);
    const ReplaceResult result = built(before, changes, image);
    CHECK(result.error == ReplaceErrors::HasToStay);
    CHECK(result.index == second);
}

TEST_CASE("An item that is to be kept in place can get other data, but can't go")
{
    const Parsed before(volumeOf(typedFile('A', EFI_FV_FILETYPE_DRIVER, 0x20),
                                 typedFile('B', EFI_FV_FILETYPE_DRIVER, 0x20), fileWith('C', 0x20)));
    std::string image;
    const ItemChanges other = replacing(before.raw('B'), std::string(0x20, 'X'), true);
    REQUIRE(built(before, keeping(other, before.file('B')), image).error == ReplaceErrors::None);
    CHECK(Parsed(image).place('B') == before.place('B'));

    const ReplaceResult removed = built(before, keeping(removing(before.file('B')), before.file('B')), image);
    CHECK(removed.error == ReplaceErrors::Overlapping);
    CHECK(removed.index == before.file('B'));
    CHECK(built(before, keeping(removing(before.file('B')), before.raw('B')), image).error
          == ReplaceErrors::Overlapping);
    CHECK(built(before, keeping(ItemChanges(), UModelIndex()), image).error == ReplaceErrors::NoSuchItem);

    // The next build of the same builder knows nothing of it
    FfsBuilder builder(&before.model);
    UByteArray bytes;
    const ItemChanges larger = replacing(before.raw('A'), std::string(0x40, 'A'), true);
    const UModelIndex root = before.model.index(0, 0);
    CHECK(builder.build(root, keeping(larger, before.file('B')), bytes).error == ReplaceErrors::NoRoom);
    CHECK(builder.build(root, larger, bytes).error == ReplaceErrors::None);
}

TEST_SUITE_END();

}
