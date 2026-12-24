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

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "../../common/buildoutcome.h"
#include "../../common/buildsession.h"
#include "../../common/bytereader.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/amd/amd_psp_file.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/itemcopies.h"
#include "../../common/third-party/zlib/zlib.h"
#include "../../common/treecomparison.h"
#include "../../common/types.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("compressed BIOS build");

static const UINT32 IMAGE_SIZE = 0x40000;
static const UINT32 IMAGE_ADDRESS = 0xFFFC0000;
static const UINT32 VOLUME_PLACE = 0x30000;
static const UINT32 BINARY_PLACE = 0x23000;    // Of one that lies in no file
static const UINT32 NEIGHBOUR_PLACE = 0x25000; // Of a file behind it that a directory lists as well
static const UINT32 NEIGHBOUR_SIZE = 0x100;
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

static std::string biosEntryFor(const UINT32 place, const UINT32 size, const UINT16 flags)
{
    std::string entry(sizeof(AMD_BIOS_DIRECTORY_ENTRY), '\0');
    entry[offsetof(AMD_BIOS_DIRECTORY_ENTRY, Type)] = (char)AMD_BIOS_BIN;
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Flags), flags, sizeof(UINT16));
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Size), size, sizeof(UINT32));
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, AddressMode), IMAGE_ADDRESS + place, sizeof(UINT64));
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Destination), 0x9000000, sizeof(UINT64));
    return entry;
}

// A directory lists a binary with the size it has when it is unpacked
static std::string binaryEntryFor(const UINT32 place)
{
    static const UINT16 RESET_COPY_COMPRESSED = 0x000B;
    return biosEntryFor(place, BIOS_SIZE, RESET_COPY_COMPRESSED);
}

// The binary lies in a file of a volume, which has another file behind it. With a gap, a file that a directory
// lists too follows it in its section behind so many empty bytes
static std::string imageWithBinaryInFile(const std::string & bios, const size_t gap = 0)
{
    const std::string binary = binaryOf(bios);
    std::string data = binary;
    if (gap > 0)
        data += std::string(gap, '\xFF') + std::string(NEIGHBOUR_SIZE, 'n');
    const std::string files[] = { ffsFile('S', EFI_FV_FILETYPE_FREEFORM, sectionWith(data)), fileWith('N', 0x40) };
    const std::string volume = ffsVolume(std::vector<std::string>(files, files + 2), VOLUME_SIZE);
    std::string image(IMAGE_SIZE, '\xFF');
    image.replace(VOLUME_PLACE, volume.size(), volume);
    const UINT32 place = VOLUME_PLACE + (UINT32)volume.find(binary);
    std::vector<std::string> entries(1, binaryEntryFor(place));
    if (gap > 0)
        entries.push_back(biosEntryFor(place + (UINT32)(binary.size() + gap), NEIGHBOUR_SIZE, 0));
    placeAmdDirectories(image, entries, 0);
    return image;
}

// The binary lies between other items of the image, with empty bytes up to the next one
static std::string imageWithBinary(const std::string & bios, const UINT32 neighbour = NEIGHBOUR_PLACE,
                                   const char empty = '\xFF')
{
    const std::string binary = binaryOf(bios);
    REQUIRE(BINARY_PLACE + binary.size() <= neighbour);
    std::string image(IMAGE_SIZE, '\xFF');
    image.replace(BINARY_PLACE, neighbour - BINARY_PLACE, neighbour - BINARY_PLACE, empty);
    image.replace(BINARY_PLACE, binary.size(), binary);
    image.replace(neighbour, NEIGHBOUR_SIZE, NEIGHBOUR_SIZE, 'n');
    const std::string entries[] = { binaryEntryFor(BINARY_PLACE), biosEntryFor(neighbour, NEIGHBOUR_SIZE, 0) };
    placeAmdDirectories(image, std::vector<std::string>(entries, entries + 2), 0);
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
    UINT32 size() const { return model.fullSize(binary); }
    UINT32 end() const { return model.base(binary) + size(); }
    // The outermost item that begins at a place
    UModelIndex itemAt(const UINT32 place) const
    {
        UModelIndex found = model.findByBase(place);
        REQUIRE(model.base(found) == place);
        while (model.base(model.parent(found)) == place)
            found = model.parent(found);
        return found;
    }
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

static ByteRanges writtenBy(const UModelIndex & index, const UINT8 result, const std::vector<BuildLogEntry> & log)
{
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].index == index && log[i].result == result)
            return log[i].written;
    }
    return ByteRanges();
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

static std::string differences(const Parsed & before, const Parsed & after, const ItemChanges & changes)
{
    TreeComparison comparison(before.model, after.model, changes);
    const std::vector<TreeDifference> found = comparison.find();
    std::string text;
    for (size_t i = 0; i < found.size(); i++)
        text += str(found[i].text) + "\n";
    return text;
}

// Builds a change of the data in a binary, which has to fit, and checks what is around the binary
static std::string imageWithData(const WithBinary & before, const std::string & data,
                                 std::vector<BuildLogEntry>* log = NULL)
{
    const ItemChanges changes = replacing(before.raw('Q'), data, true);
    std::string image;
    REQUIRE(built(before, changes, image, log).error == ReplaceErrors::None);
    REQUIRE(image.size() == IMAGE_SIZE);
    const WithBinary after(image);
    CHECK(after.messages == before.messages);
    CHECK(after.data() == data);
    CHECK(after.model.base(after.binary) == before.model.base(before.binary));
    CHECK(differences(before, after, changes) == "");
    // Only the binary and the empty bytes behind it are others
    const UINT32 end = std::max(before.end(), after.end());
    CHECK(image.substr(0, BINARY_PLACE) == textOf(before.bytes).substr(0, BINARY_PLACE));
    CHECK(image.substr(end) == textOf(before.bytes).substr(end));
    return image;
}

TEST_CASE("A compressed BIOS binary grows into the empty padding behind it")
{
    const char empty[] = { '\xFF', '\0' };
    for (size_t i = 0; i < sizeof(empty); i++) {
        CAPTURE(i);
        const WithBinary before(imageWithBinary(biosWith(dataOf(0)), NEIGHBOUR_PLACE, empty[i]));
        const UINT32 room = NEIGHBOUR_PLACE - before.end();
        std::vector<BuildLogEntry> log;
        const std::string image = imageWithData(before, dataOf(DATA_SIZE), &log);
        const WithBinary after(image);
        REQUIRE(after.size() > before.size());
        const UINT32 grown = after.size() - before.size();
        CHECK(image.substr(after.end(), room - grown) == std::string(room - grown, empty[i]));
        CHECK(after.model.type(after.itemAt(after.end())) == Types::Padding);
        CHECK(after.model.type(after.itemAt(NEIGHBOUR_PLACE)) == Types::PspFile);

        const std::vector<std::string> texts = textsAbout(before.binary, BuildResults::Grown, log);
        REQUIRE(texts.size() == 1);
        CHECK(texts[0]
              == str(usprintf("Grown into the empty padding behind it, %Xh of its %Xh bytes", grown, room)));
        const ByteRanges written = writtenBy(before.binary, BuildResults::Grown, log);
        REQUIRE(written.size() == 1);
        CHECK(written[0].first == before.end());
        CHECK(written[0].second == after.end());
    }
}

TEST_CASE("A compressed BIOS binary gives the bytes back that it doesn't need")
{
    const char empty[] = { '\xFF', '\0' };
    for (size_t i = 0; i < sizeof(empty); i++) {
        CAPTURE(i);
        const WithBinary before(imageWithBinary(biosWith(dataOf(DATA_SIZE)), NEIGHBOUR_PLACE, empty[i]));
        std::vector<BuildLogEntry> log;
        const std::string image = imageWithData(before, dataOf(0), &log);
        const WithBinary after(image);
        REQUIRE(after.size() < before.size());
        const UINT32 room = NEIGHBOUR_PLACE - after.end();
        CHECK(image.substr(after.end(), room) == std::string(room, empty[i]));
        const std::vector<std::string> texts = textsAbout(before.binary, BuildResults::Shrunk, log);
        REQUIRE(texts.size() == 1);
        CHECK(texts[0] == str(usprintf("Leaves %Xh more empty bytes behind it", before.size() - after.size())));
        const ByteRanges written = writtenBy(before.binary, BuildResults::Shrunk, log);
        REQUIRE(written.size() == 1);
        CHECK(written[0].first == after.end());
        CHECK(written[0].second == before.end());
    }
}

TEST_CASE("The padding behind a compressed BIOS binary is just enough, or one byte too small")
{
    const std::string data = dataOf(DATA_SIZE);
    const WithBinary roomy(imageWithBinary(biosWith(dataOf(0))));
    const UINT32 end = WithBinary(imageWithData(roomy, data)).end();

    const WithBinary before(imageWithBinary(biosWith(dataOf(0)), end));
    const WithBinary full(imageWithData(before, data));
    CHECK(full.end() == end);
    CHECK(full.model.type(full.itemAt(end)) == Types::PspFile);
    // Without a padding behind it, the bytes it gives back are those of erased flash
    CHECK(imageWithData(full, dataOf(0)) == textOf(before.bytes));

    const WithBinary small(imageWithBinary(biosWith(dataOf(0)), end - 1));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ReplaceResult result = built(small, replacing(small.raw('Q'), data, true), image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.index == small.binary);
    CHECK(result.missing == 1);
    CHECK(result.blockedBy == small.itemAt(end - 1));
    CHECK(image.empty());
    const std::vector<std::string> texts = textsAbout(small.binary, BuildResults::Failed, log);
    REQUIRE(texts.size() == 1);
    CHECK(texts[0] == "Lacks 1h bytes behind it");
}

TEST_CASE("The room behind a compressed BIOS binary ends where something points")
{
    static const UINT32 PLACE = 0x34000; // The first instruction of the processor jumps over 64 KB at most
    static const UINT32 TOP_PLACE = 0x3C000;
    const std::string binary = binaryOf(biosWith(dataOf(0)));
    const std::string top = topVolume(std::vector<std::string>(), 0, IMAGE_SIZE - TOP_PLACE);
    std::string bytes(IMAGE_SIZE, '\xFF');
    bytes.replace(PLACE, binary.size(), binary);
    bytes.replace(TOP_PLACE, top.size(), top);
    placeAmdDirectories(bytes, std::vector<std::string>(1, binaryEntryFor(PLACE)), 0);
    const std::string data = dataOf(DATA_SIZE);
    const WithBinary roomy(imageWithBinary(biosWith(dataOf(0))));
    const UINT32 needed = WithBinary(imageWithData(roomy, data)).size() - roomy.size();

    const UINT32 lacking[] = { 0, 1 };
    for (size_t i = 0; i < sizeof(lacking) / sizeof(lacking[0]); i++) {
        CAPTURE(lacking[i]);
        const UINT32 target = PLACE + (UINT32)binary.size() + needed - lacking[i];
        const UINT32 behindJump = IMAGE_SIZE - 0x10 + 3;
        bytes[IMAGE_SIZE - 0x10] = (char)X86_JMP_NEAR_OPCODE;
        put(bytes, IMAGE_SIZE - 0x10 + 1, (target - behindJump) & UINT16_MAX, sizeof(UINT16));
        const WithBinary before(bytes);
        std::string image;
        std::vector<BuildLogEntry> log;
        const ReplaceResult result = built(before, replacing(before.raw('Q'), data, true), image, &log);
        const bool fits = lacking[i] == 0;
        CHECK((result.error == ReplaceErrors::None) == fits);
        CHECK(result.missing == lacking[i]);
        CHECK(image.empty() != fits);
        if (fits)
            continue;
        CHECK(result.error == ReplaceErrors::NoRoom);
        CHECK(before.model.type(result.blockedBy) == Types::File);
        CHECK(before.model.base(result.blockedBy) == IMAGE_SIZE - 0x100);
        const std::vector<std::string> texts = textsAbout(result.blockedBy, BuildResults::Stays, log);
        REQUIRE(texts.size() == 1);
        CHECK(texts[0] == str(usprintf("Stays, and leads to the empty bytes at %Xh", target)));
    }
}

TEST_CASE("A padding that is to be kept gives a compressed BIOS binary no room")
{
    const WithBinary before(imageWithBinary(biosWith(dataOf(0))));
    ItemChanges changes = replacing(before.raw('Q'), dataOf(DATA_SIZE), true);
    changes.kept.push_back(before.itemAt(before.end()));
    std::string image;
    const ReplaceResult result = built(before, changes, image);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.blockedBy == before.itemAt(before.end()));
    CHECK(result.missing > 0);
    CHECK(image.empty());
}

TEST_CASE("Other data behind a compressed BIOS binary stays where it is")
{
    std::string bytes = imageWithBinary(biosWith(dataOf(DATA_SIZE / 2)));
    const WithBinary empty(bytes);
    bytes[empty.end()] = 'x';
    const WithBinary before(bytes);
    std::string image;
    std::vector<BuildLogEntry> log;
    const ReplaceResult result = built(before, replacing(before.raw('Q'), dataOf(DATA_SIZE), true), image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.index == before.binary);
    CHECK(result.blockedBy == before.itemAt(before.end()));
    CHECK(image.empty());
    // It can get smaller all the same
    const std::string smaller = imageWithData(before, dataOf(0));
    CHECK(smaller[before.end()] == 'x');
    CHECK(smaller[before.end() - 1] == '\xFF');
}

TEST_CASE("A compressed BIOS binary that is changed there and back is the one it was")
{
    const std::string small = dataOf(DATA_SIZE / 4);
    const std::string large = dataOf(DATA_SIZE);
    const WithBinary before(imageWithBinary(biosWith(small)));
    const WithBinary grown(imageWithData(before, large));
    CHECK(imageWithData(grown, small) == textOf(before.bytes));
}

TEST_CASE("Each of two equal compressed BIOS binaries takes the padding behind it")
{
    static const UINT32 SECOND_PLACE = 0x28000;
    std::string bytes = imageWithBinary(biosWith(dataOf(0)));
    const std::string binary = binaryOf(biosWith(dataOf(0)));
    bytes.replace(SECOND_PLACE, binary.size(), binary);
    const std::string entries[] = { binaryEntryFor(BINARY_PLACE), binaryEntryFor(SECOND_PLACE),
                                    biosEntryFor(NEIGHBOUR_PLACE, NEIGHBOUR_SIZE, 0) };
    placeAmdDirectories(bytes, std::vector<std::string>(entries, entries + 3), 0);
    const WithBinary before(bytes);
    const UModelIndex first = before.raw('Q');
    const std::vector<UModelIndex> copies = copiesOf(before.model, before.model.parent(first)).same;
    REQUIRE(copies.size() == 1);
    const UModelIndex second = before.model.index(0, 0, copies[0]);
    const std::string data = dataOf(DATA_SIZE);
    std::string image;
    std::vector<BuildLogEntry> log;
    const ItemChanges changes = together(replacing(first, data, true), replacing(second, data, true));
    REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
    std::vector<UModelIndex> causes; // Each grew for the change in it
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].result == BuildResults::Grown)
            causes.insert(causes.end(), log[i].causes.begin(), log[i].causes.end());
    }
    REQUIRE(causes.size() == 2);
    CHECK(causes[0] == first);
    CHECK(causes[1] == second);
    const WithBinary after(image);
    CHECK(after.messages == before.messages);
    CHECK(differences(before, after, changes) == "");
    CHECK(after.size() > binary.size());
    const UModelIndex other = after.itemAt(SECOND_PLACE);
    CHECK(after.model.full(other) == after.model.full(after.binary));
    CHECK(after.model.type(after.itemAt(SECOND_PLACE + after.size())) == Types::Padding);
    CHECK(after.model.type(after.itemAt(NEIGHBOUR_PLACE)) == Types::PspFile);
}

TEST_CASE("Only empty bytes behind a changed compressed BIOS binary come and go without a difference")
{
    const std::string data = dataOf(DATA_SIZE);
    const WithBinary before(imageWithBinary(biosWith(dataOf(0))));
    const ItemChanges changes = replacing(before.raw('Q'), data, true);
    const std::string image = imageWithData(before, data);
    std::string withData = image;
    withData[NEIGHBOUR_PLACE - 1] = 'x';
    CHECK(differences(before, Parsed(withData), changes) != "");
    // The binary has no change, so nothing explains the other bytes behind it
    const std::string zeros = imageWithBinary(biosWith(dataOf(0)), NEIGHBOUR_PLACE, '\0');
    CHECK(differences(before, Parsed(zeros), ItemChanges()) != "");
    CHECK(differences(before, Parsed(zeros), replacing(before.itemAt(NEIGHBOUR_PLACE), "", true)) != "");
}

TEST_CASE("The outcome of a change in a compressed BIOS binary says what became of its size")
{
    const WithBinary before(imageWithBinary(biosWith(dataOf(DATA_SIZE / 2))));
    const struct {
        std::string data;
        std::string note;
    } cases[] = {
        { dataOf(DATA_SIZE), "Compressed BIOS packed again and grown into the empty padding behind it, " },
        { dataOf(0), "Compressed BIOS packed again, leaves " },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ImageChange change = { ChangeKinds::ReplaceBody, before.raw('Q'), toBytes(cases[i].data),
                                     UString() };
        const BuildOutcome outcome = tryChanges(before.image(), std::vector<ImageChange>(1, change));
        CHECK(outcome.canBeSaved());
        REQUIRE(outcome.notes.size() == 1);
        CHECK(outcome.notes[0].index == before.binary);
        CHECK(str(outcome.notes[0].text).substr(0, cases[i].note.size()) == cases[i].note);
    }

    const WithBinary full(imageWithBinary(biosWith(dataOf(0)), before.end()));
    const ImageChange change = { ChangeKinds::ReplaceBody, full.raw('Q'), toBytes(dataOf(DATA_SIZE)), UString() };
    const BuildOutcome outcome = tryChanges(full.image(), std::vector<ImageChange>(1, change));
    CHECK(outcome.image.isEmpty());
    REQUIRE(outcome.refusals.size() == 1);
    CHECK(outcome.refusals[0].error == ReplaceErrors::NoRoom);
    const UModelIndex neighbour = full.itemAt(before.end());
    CHECK(outcome.refusals[0].inTheWay.index == neighbour);
    CHECK(str(outcome.refusals[0].inTheWay.text) == str(nameOf(full.model, neighbour) + UString(" stays")));
    CHECK(str(outcome.refusals[0].waysOut) == "Remove a file from it, or use a smaller one");
}

static BuildOutcome outcomeOf(const Parsed & before, const UINT8 kind, const UModelIndex & index,
                              const std::string & bytes)
{
    const ImageChange change = { kind, index, toBytes(bytes), UString() };
    return tryChanges(before.image(), std::vector<ImageChange>(1, change));
}

TEST_CASE("A whole new compressed BIOS binary has to unpack to as much data as the old one")
{
    const std::string small = biosWith(dataOf(0));
    const std::string large = biosWith(dataOf(DATA_SIZE));
    const std::string images[] = { imageWithBinary(biosWith(dataOf(DATA_SIZE / 2))),
                                   imageWithBinaryInFile(biosWith(dataOf(DATA_SIZE / 2))) };
    const std::string others[] = { small + std::string(0x1000, '\xFF'), large + std::string(0x1000, '\xFF'),
                                   small.substr(0, BIOS_SIZE - 0x1000) };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        const WithBinary before(images[i]);
        for (size_t k = 0; k < sizeof(others) / sizeof(others[0]); k++) {
            CAPTURE(i);
            CAPTURE(k);
            const BuildOutcome outcome =
                outcomeOf(before, ChangeKinds::Replace, before.binary, binaryOf(others[k]));
            CHECK(outcome.image.isEmpty());
            REQUIRE(outcome.refusals.size() == 1);
            const BuildRefusal & refusal = outcome.refusals[0];
            CHECK(refusal.error == ReplaceErrors::OtherUnpackedSize);
            CHECK(refusal.tried.index == before.binary);
            CHECK(str(refusal.tried.text) == "BIOS binary can't hold data of another size");
            CHECK(refusal.inTheWay.index == before.binary);
            const UString sizes =
                usprintf("Unpacks to %Xh bytes instead of %Xh", (UINT32)others[k].size(), (UINT32)BIOS_SIZE);
            CHECK(str(refusal.inTheWay.text) == str(sizes));
            CHECK(str(refusal.waysOut) == "Use one that unpacks to 4000h bytes");
        }
    }
}

TEST_CASE("A whole new compressed BIOS binary takes the room behind it and gives bytes back too")
{
    const WithBinary before(imageWithBinary(biosWith(dataOf(DATA_SIZE / 2))));
    const struct {
        std::string binary;
        UINT8 result;
        std::string note;
    } cases[] = {
        { binaryOf(biosWith(dataOf(DATA_SIZE))), BuildResults::Grown,
          "New compressed BIOS grown into the empty padding behind it, " },
        { binaryOf(biosWith(dataOf(0))), BuildResults::Shrunk, "New compressed BIOS leaves " },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const BuildOutcome outcome = outcomeOf(before, ChangeKinds::Replace, before.binary, cases[i].binary);
        CHECK(outcome.refusals.empty());
        REQUIRE(outcome.canBeSaved());
        const WithBinary after(textOf(outcome.image));
        CHECK(textOf(after.model.full(after.binary)) == cases[i].binary);
        CHECK(after.model.type(after.itemAt(after.end())) == Types::Padding);
        const size_t end = std::max(before.end(), after.end());
        CHECK(textOf(after.bytes).substr(end) == textOf(before.bytes).substr(end));
        REQUIRE(outcome.notes.size() == 1);
        CHECK(outcome.notes[0].index == before.binary);
        CHECK(str(outcome.notes[0].text).substr(0, cases[i].note.size()) == cases[i].note);
        for (size_t k = 0; k < outcome.log.size(); k++) {
            if (outcome.log[k].result == cases[i].result)
                CHECK(outcome.log[k].causes == std::vector<UModelIndex>(1, before.binary));
        }
    }
    // One of the same size says nothing about it
    std::string same = textOf(before.model.full(before.binary));
    same[0] = 'h';
    const BuildOutcome outcome = outcomeOf(before, ChangeKinds::Replace, before.binary, same);
    CHECK(outcome.canBeSaved());
    CHECK(outcome.notes.empty());
}

TEST_CASE("A listed file behind a compressed BIOS binary in its section stays in its place")
{
    static const size_t GAP = 0x400;
    const WithBinary before(imageWithBinaryInFile(biosWith(dataOf(DATA_SIZE / 2)), GAP));
    const UINT32 neighbour = before.end() + (UINT32)GAP;
    REQUIRE(before.model.type(before.itemAt(neighbour)) == Types::PspFile);
    const std::string data[] = { dataOf(DATA_SIZE), dataOf(0) };
    for (size_t i = 0; i < sizeof(data) / sizeof(data[0]); i++) {
        CAPTURE(i);
        const BuildOutcome outcome = outcomeOf(before, ChangeKinds::ReplaceBody, before.raw('Q'), data[i]);
        CHECK(outcome.refusals.empty());
        REQUIRE(outcome.canBeSaved());
        const WithBinary after(textOf(outcome.image));
        CHECK(after.data() == data[i]);
        CHECK((after.size() > before.size()) == (i == 0));
        CHECK(after.model.type(after.itemAt(after.end())) == Types::Padding);
        CHECK(textOf(after.bytes).substr(neighbour) == textOf(before.bytes).substr(neighbour));
    }

    // Too little room behind it
    const WithBinary full(imageWithBinaryInFile(biosWith(dataOf(0)), 8));
    const BuildOutcome outcome = outcomeOf(full, ChangeKinds::ReplaceBody, full.raw('Q'), dataOf(DATA_SIZE));
    CHECK(outcome.image.isEmpty());
    REQUIRE(outcome.refusals.size() == 1);
    CHECK(outcome.refusals[0].error == ReplaceErrors::NoRoom);
    CHECK(outcome.refusals[0].inTheWay.index == full.itemAt(full.end() + 8));
}

TEST_CASE("The item that keeps a compressed BIOS binary from getting another size is the one that is named")
{
    const WithBinary before(imageWithBinary(biosWith(dataOf(0))));
    const UModelIndex neighbour = before.itemAt(NEIGHBOUR_PLACE);
    std::vector<ImageChange> changes;
    const ImageChange data = { ChangeKinds::ReplaceBody, before.raw('Q'), toBytes(dataOf(DATA_SIZE)), UString() };
    const ImageChange smaller = { ChangeKinds::Replace, neighbour, toBytes(std::string(NEIGHBOUR_SIZE - 8, 'm')),
                                  UString() };
    changes.push_back(data);
    changes.push_back(smaller);
    const BuildOutcome outcome = tryChanges(before.image(), changes);
    CHECK(outcome.image.isEmpty());
    REQUIRE(outcome.refusals.size() == 1);
    CHECK(outcome.refusals[0].error == ReplaceErrors::OtherSize);
    CHECK(outcome.refusals[0].tried.index == neighbour);
    CHECK(str(outcome.refusals[0].waysOut) == "Use data of the same size, which is 100h bytes");
}

TEST_SUITE_END();

} // namespace
