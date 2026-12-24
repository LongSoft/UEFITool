/* compressedbiosbuild_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of builds that change something in AMD's compressed BIOS binary, which the PSP unpacks.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../common/bytereader.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/amd/amd_psp_file.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/third-party/zlib/zlib.h"
#include "../../common/types.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("compressed BIOS build");

static const UINT32 IMAGE_SIZE = 0x40000;
static const UINT32 IMAGE_ADDRESS = 0xFFFC0000;
static const UINT32 VOLUME_PLACE = 0x30000;
static const size_t VOLUME_SIZE = 0x4000;
static const size_t BIOS_SIZE = 0x4000;
static const size_t DATA_SIZE = 0x800; // Of the file that changes
static const UINT32 HEADER_SIZE = sizeof(AMD_COMPRESSED_BIOS_HEADER);

// The more of it is random, the more there is to pack. It is text, as bytes that can't be packed at all would be
// stored as they are, and with them the header of the volume in front, which the parser would find there
static std::string dataOf(const size_t randomSize, const UINT32 seed = 7)
{
    std::string text = noiseOf(randomSize, seed);
    for (size_t i = 0; i < text.size(); i++)
        text[i] = (char)('A' + (UINT8)text[i] % 16);
    return text + std::string(DATA_SIZE - randomSize, 'd');
}

static std::string rawFile(const char letter, const std::string & data)
{
    return ffsFile((UINT8)letter, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data));
}

static std::string biosWith(const std::string & data)
{
    const std::string files[] = { rawFile('Q', data), fileWith('R', 0x100) };
    return ffsVolume(std::vector<std::string>(files, files + 2), BIOS_SIZE);
}

static std::string binaryOf(const std::string & bios)
{
    std::vector<Bytef> stream(compressBound((uLong)bios.size()));
    uLongf size = (uLongf)stream.size();
    const Bytef* const data = reinterpret_cast<const Bytef*>(bios.data());
    REQUIRE(compress2(stream.data(), &size, data, (uLong)bios.size(), Z_BEST_COMPRESSION) == Z_OK);
    std::string binary(HEADER_SIZE, '\0');
    put(binary, offsetof(AMD_COMPRESSED_BIOS_HEADER, CompressedSize), size, sizeof(UINT32));
    return binary + std::string(reinterpret_cast<const char*>(stream.data()), size);
}

// A section of an unknown GUID with a binary in it, as volumes have them
static std::string sectionWith(const std::string & binary)
{
    std::string fields(16, 'G');
    fields += std::string(sizeof(EFI_GUID_DEFINED_SECTION) - fields.size(), '\0');
    put(fields, offsetof(EFI_GUID_DEFINED_SECTION, DataOffset),
        sizeof(EFI_COMMON_SECTION_HEADER) + sizeof(EFI_GUID_DEFINED_SECTION), sizeof(UINT16));
    return ffsSection(EFI_SECTION_GUID_DEFINED, fields + binary);
}

// An image whose BIOS directory lists the binary at a place, with the size it has when it is unpacked
static void listBinary(std::string & image, const UINT32 place)
{
    static const UINT16 RESET_COPY_COMPRESSED = 0x000B;
    std::string entry(sizeof(AMD_BIOS_DIRECTORY_ENTRY), '\0');
    entry[offsetof(AMD_BIOS_DIRECTORY_ENTRY, Type)] = (char)AMD_BIOS_BIN;
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Flags), RESET_COPY_COMPRESSED, sizeof(UINT16));
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Size), BIOS_SIZE, sizeof(UINT32));
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, AddressMode), IMAGE_ADDRESS + place, sizeof(UINT64));
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Destination), 0x9000000, sizeof(UINT64));
    placeAmdDirectories(image, std::vector<std::string>(1, entry), 0);
}

// The binary lies in a file of a volume, which has another file behind it
static std::string imageWithBinaryInFile(const std::string & bios)
{
    const std::string binary = binaryOf(bios);
    const std::string files[] = { ffsFile('S', EFI_FV_FILETYPE_FREEFORM, sectionWith(binary)),
                                  fileWith('N', 0x40) };
    const std::string volume = ffsVolume(std::vector<std::string>(files, files + 2), VOLUME_SIZE);
    std::string image(IMAGE_SIZE, '\xFF');
    image.replace(VOLUME_PLACE, volume.size(), volume);
    listBinary(image, VOLUME_PLACE + (UINT32)volume.find(binary));
    return image;
}

// An image and the binary in it, whose header has to state the size of the stream behind it
struct WithBinary : public Parsed {
    UModelIndex binary;
    explicit WithBinary(const std::string & image) : Parsed(image), binary(firstItem(model, Types::PspFile))
    {
        REQUIRE(binary.isValid());
        REQUIRE_FALSE(model.hasEmptyUncompressedData(binary));
        const UByteArray body = model.body(binary);
        AMD_COMPRESSED_BIOS_HEADER header;
        REQUIRE(ByteReader(body).read(0, header));
        CHECK((UINT32)body.size() == HEADER_SIZE + header.CompressedSize);
        CHECK(streamSizeIn(body.mid((int)HEADER_SIZE)) == header.CompressedSize);
    }
    // How much of the bytes zlib takes to unpack them
    static UINT32 streamSizeIn(const UByteArray & bytes)
    {
        std::vector<Bytef> data(BIOS_SIZE);
        z_stream stream = { };
        REQUIRE(inflateInit(&stream) == Z_OK);
        stream.next_in = reinterpret_cast<z_const Bytef*>(const_cast<char*>(bytes.constData()));
        stream.avail_in = (uInt)bytes.size();
        stream.next_out = data.data();
        stream.avail_out = (uInt)data.size();
        CHECK(inflate(&stream, Z_FINISH) == Z_STREAM_END);
        const UINT32 size = (UINT32)stream.total_in;
        inflateEnd(&stream);
        return size;
    }
    std::string data() const { return textOf(model.body(raw('Q'))); }
};

// The log's lines of one kind about an item
static std::vector<std::string> textsAbout(const UModelIndex & index, const UINT8 result,
                                           const std::vector<BuildLogEntry> & log)
{
    std::vector<std::string> texts;
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].index == index && log[i].result == result)
            texts.push_back(str(log[i].text));
    }
    return texts;
}

TEST_CASE("A change in a compressed BIOS binary is packed again, and the size in its header follows")
{
    const WithBinary before(imageWithBinaryInFile(biosWith(dataOf(DATA_SIZE / 2))));
    const UINT32 oldSize = before.model.fullSize(before.binary);
    const struct {
        std::string description;
        std::string data;
    } cases[] = {
        { "less to pack", dataOf(0) },
        { "more to pack", dataOf(DATA_SIZE) },
        { "as much to pack", dataOf(DATA_SIZE / 2, 8) },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].description);
        std::string image;
        std::vector<BuildLogEntry> log;
        const ReplaceResult result = built(before, replacing(before.raw('Q'), cases[i].data, true), image, &log);
        REQUIRE(result.error == ReplaceErrors::None);
        REQUIRE(image.size() == IMAGE_SIZE);
        const WithBinary after(image);
        CHECK(after.messages == before.messages);
        CHECK(after.data() == cases[i].data);
        CHECK(after.model.base(after.binary) == before.model.base(before.binary));
        CHECK(after.model.body(after.raw('N')) == before.model.body(before.raw('N')));

        // The section and the file around it have the size of the binary
        const UINT32 grown = after.model.fullSize(after.binary) - oldSize;
        const UModelIndex section = after.model.parent(after.binary);
        CHECK(after.model.fullSize(section) == before.model.fullSize(before.model.parent(before.binary)) + grown);
        CHECK(after.model.fullSize(after.file('S')) == before.model.fullSize(before.file('S')) + grown);

        const bool isStatedAnew = !textsAbout(before.binary, BuildResults::Changed, log).empty();
        CHECK(isStatedAnew == (grown != 0));
        CHECK(textsAbout(before.binary, BuildResults::Packed, log).size() == 1);
    }
}

TEST_CASE("A compressed BIOS binary whose data comes out as it was keeps its stream")
{
    const std::string data = dataOf(DATA_SIZE / 2);
    const WithBinary before(imageWithBinaryInFile(biosWith(data)));
    std::string image;
    CHECK(built(before, replacing(before.raw('Q'), data, true), image).error == ReplaceErrors::None);
    CHECK(image == textOf(before.bytes));

    // A rebuild calculates the size, and finds the one that is there
    FfsBuilder builder(&before.model);
    UByteArray rebuilt;
    CHECK(builder.rebuildAll(before.model.index(0, 0), rebuilt) == U_SUCCESS);
    CHECK(rebuilt == before.bytes);
    CHECK(textsAbout(before.binary, BuildResults::Changed, builder.log()).empty());
    CHECK(textsAbout(before.binary, BuildResults::Copied, builder.log()).empty());
}

TEST_CASE("The size in the header of a compressed BIOS binary is that of all that is behind it")
{
    const WithBinary before(imageWithBinaryInFile(biosWith(dataOf(DATA_SIZE / 2))));
    FieldFacts facts = { };
    DerivedField field = { };
    const std::vector<FieldCalculator> fields = compressedBiosFields();
    REQUIRE(fields.size() == 1);
    const UByteArray item = before.model.full(before.binary);
    REQUIRE(fields[0](item, facts, field));
    CHECK(std::string(field.name) == "Compressed size");
    CHECK(field.offset == 0x14);
    CHECK(field.width == sizeof(UINT32));
    CHECK(field.value == (UINT32)item.size() - HEADER_SIZE);
    CHECK(storedValue(item, field) == field.value);
    CHECK(fields[0](item + UByteArray("more"), facts, field));
    CHECK(field.value == (UINT32)item.size() - HEADER_SIZE + 4);
    CHECK_FALSE(fields[0](item.left((int)HEADER_SIZE - 1), facts, field));
    CHECK_FALSE(fields[0](UByteArray(), facts, field));
}

TEST_CASE("The unpacked data of a compressed BIOS binary keeps its size")
{
    const WithBinary before(imageWithBinaryInFile(biosWith(dataOf(DATA_SIZE / 2))));
    const UModelIndex volume = before.model.parent(before.file('Q'));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ItemChanges changes = inserting(before.file('R'), InsertPlaces::Behind, fileWith('X', BIOS_SIZE));
    const ReplaceResult result = built(before, changes, image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.index == volume);
    CHECK(result.missing > 0);
    CHECK(image.empty());
}

TEST_SUITE_END();

} // namespace
