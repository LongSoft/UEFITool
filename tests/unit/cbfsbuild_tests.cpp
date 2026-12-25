/* cbfsbuild_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of CBFS.
 */

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "../../common/buildoutcome.h"
#include "../../common/builderfields.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "cbfs_images.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("CBFS build");

static const UINT32 IMAGE_SIZE = 0x20000;
static const size_t VOLUME_SIZE = 0x4000;
static const size_t DATA_SIZE = 0x800; // Of the file that changes
static const UINT32 MEMORY_SIZE = VOLUME_SIZE + 0x1000;

// The more of it is random, the more there is to pack
static std::string dataOf(const size_t randomSize, const UINT32 seed = 7)
{
    std::string text = noiseOf(randomSize, seed);
    for (size_t i = 0; i < text.size(); i++)
        text[i] = (char)('A' + (UINT8)text[i] % 16);
    return text + std::string(DATA_SIZE - randomSize, 'd');
}

static std::string volumeWith(const std::string & data, const size_t size = VOLUME_SIZE)
{
    const std::string changed = ffsFile('Q', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data));
    return ffsVolume({ changed, fileWith('R', 0x100) }, size);
}

static std::string compression(const size_t unpackedSize)
{
    return attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZMA) + number((UINT32)unpackedSize));
}

// A file of one of the kinds that can hold packed code, with a stream in it
static std::string fileOfKind(const UINT32 type, const std::string & stream, const size_t unpackedSize,
                              const std::string & attributes)
{
    static const UINT32 LIST_SIZE = 3 * sizeof(CBFS_PAYLOAD_SEGMENT);
    const UINT32 size = (UINT32)stream.size();
    if (type == CBFS_FILE_OLD_STAGE)
        return cbfsFile(type, "changed", oldStage(CBFS_COMPRESSION_LZMA, stream, MEMORY_SIZE), attributes);
    if (type == CBFS_FILE_PAYLOAD) {
        const std::string list = segment(CBFS_SEGMENT_CODE, CBFS_COMPRESSION_LZMA, LIST_SIZE, size, MEMORY_SIZE)
            + segment(CBFS_SEGMENT_DATA, CBFS_COMPRESSION_NONE, LIST_SIZE + size + 3, 4, 4)
            + segment(CBFS_SEGMENT_ENTRY, 0, 0, 0, 0);
        return cbfsFile(type, "changed", list + stream + "gap" + "data", attributes);
    }
    std::string all = compression(unpackedSize);
    if (type == CBFS_FILE_STAGE)
        all += attribute(CBFS_ATTRIBUTE_STAGE, number(0) + number(0x100000) + number(0x40) + number(MEMORY_SIZE));
    return cbfsFile(type, "changed", stream, all + attributes);
}

// Attributes that leave so many bytes between such a file and the next one
static std::string attributesFor(const UINT32 type, const std::string & stream, const size_t tail,
                                 const std::string & attributes = "")
{
    for (size_t i = 0; i < CBFS_FILE_ALIGNMENT; i++) {
        const std::string all = attributes + attribute(CBFS_ATTRIBUTE_PADDING, std::string(i, '\0'));
        const std::string file = fileOfKind(type, stream, VOLUME_SIZE, all);
        if (aligned(file).size() - file.size() == tail)
            return all;
    }
    FAIL("no file has this tail");
    return "";
}

static std::string emptyFile(const size_t size)
{
    const size_t headerSize = cbfsFile(CBFS_FILE_EMPTY, "", "").size();
    return cbfsFile(CBFS_FILE_EMPTY, "", std::string(size - headerSize, '\xFF'));
}

// An image that is one file system. The file lies between two others, and an empty one fills the rest
static std::string imageWith(const std::string & file)
{
    const std::string files = aligned(cbfsFile(CBFS_FILE_RAW, "first", "1st"))
        + aligned(file)
        + aligned(cbfsFile(CBFS_FILE_RAW, "last", std::string(0x100, 'l')));
    return files + emptyFile(IMAGE_SIZE - files.size());
}

static bool hasText(const std::vector<std::string> & texts, const std::string & wanted)
{
    for (size_t i = 0; i < texts.size(); i++) {
        if (texts[i].find(wanted) != std::string::npos)
            return true;
    }
    return false;
}

static UModelIndex cbfsFileNamed(const Parsed & parsed, const std::string & name)
{
    const UModelIndex system = firstItem(parsed.model, Types::CbfsFileSystem);
    for (int i = 0; i < parsed.model.rowCount(system); i++) {
        const UModelIndex file = parsed.model.index(i, 0, system);
        if (str(parsed.model.text(file)) == name)
            return file;
    }
    FAIL("no file has this name");
    return UModelIndex();
}

static std::vector<std::string> textsOf(const UINT8 result, const std::vector<BuildLogEntry> & log)
{
    std::vector<std::string> texts;
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].result == result)
            texts.push_back(str(log[i].text));
    }
    return texts;
}

// Builds a change that has to work without a question, and compares both trees
static std::string cleanlyBuilt(const Parsed & before, const ItemChanges & changes,
                                std::vector<BuildLogEntry> & log)
{
    std::string image;
    const ReplaceResult result = built(before, changes, image, &log);
    for (size_t i = 0; i < log.size() && result.error != ReplaceErrors::None; i++)
        MESSAGE(str(log[i].text));
    REQUIRE(result.error == ReplaceErrors::None);
    REQUIRE(image.size() == before.bytes.size());
    const Parsed after(image);
    CHECK(after.messages == before.messages);
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, log);
    CHECK(outcome.isChanged);
    for (size_t i = 0; i < outcome.refusals.size(); i++)
        FAIL_CHECK(str(outcome.refusals[i].inTheWay.text));
    for (size_t i = 0; i < outcome.questions.size(); i++)
        FAIL_CHECK(str(outcome.questions[i].text));
    return image;
}

static const UINT32 kinds[] = { CBFS_FILE_RAW, CBFS_FILE_FSP, CBFS_FILE_STAGE, CBFS_FILE_OLD_STAGE,
                                CBFS_FILE_PAYLOAD };

// The packed bytes of the volume
static std::string streamIn(const Parsed & parsed)
{
    return textOf(parsed.model.body(parsed.model.parent(firstItem(parsed.model, Types::Volume))));
}

TEST_CASE("A change in a packed CBFS file is packed again, and its sizes follow")
{
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        CAPTURE(kinds[i]);
        const std::string stream = lzmaStream(volumeWith(dataOf(DATA_SIZE / 2)));
        const std::string attributes = attributesFor(kinds[i], stream, CBFS_FILE_ALIGNMENT / 2);
        const Parsed before(imageWith(fileOfKind(kinds[i], stream, VOLUME_SIZE, attributes)));
        REQUIRE(before.messages == Parsed(imageWith("")).messages);
        const std::string data = dataOf(DATA_SIZE / 2, 8);
        std::vector<BuildLogEntry> log;
        const std::string image = cleanlyBuilt(before, replacing(before.raw('Q'), data, true), log);
        const Parsed after(image);
        CHECK(textOf(after.model.body(after.raw('Q'))) == data);
        CHECK(streamIn(after) != stream);
        CHECK(image == imageWith(fileOfKind(kinds[i], streamIn(after), VOLUME_SIZE, attributes)));
        CHECK(textsOf(BuildResults::Packed, log).size() == 1);
    }
}

TEST_CASE("The segments behind one with another size move with what lies between them")
{
    const std::string stream = lzmaStream(volumeWith(dataOf(DATA_SIZE / 2)));
    const std::string attributes = attributesFor(CBFS_FILE_PAYLOAD, stream, CBFS_FILE_ALIGNMENT / 2);
    const Parsed before(imageWith(fileOfKind(CBFS_FILE_PAYLOAD, stream, VOLUME_SIZE, attributes)));
    for (UINT32 more = 0; more < 2; more++) {
        CAPTURE(more);
        // A few random bytes more or less make a stream that is a little longer or shorter
        const size_t randomSize = more ? DATA_SIZE / 2 + 0x20 : DATA_SIZE / 2 - 0x20;
        std::vector<BuildLogEntry> log;
        const ItemChanges changes = replacing(before.raw('Q'), dataOf(randomSize), true);
        const std::string image = cleanlyBuilt(before, changes, log);
        const std::string found = streamIn(Parsed(image));
        CHECK((found.size() > stream.size()) == (more == 1));
        CHECK(image == imageWith(fileOfKind(CBFS_FILE_PAYLOAD, found, VOLUME_SIZE, attributes)));
        const UINT32 oldSize = (UINT32)stream.size();
        const UINT32 size = (UINT32)found.size();
        const UINT32 list = 3 * sizeof(CBFS_PAYLOAD_SEGMENT);
        const std::vector<std::string> expected = {
            str(usprintf("Segment: %Xh bytes at %Xh, was %Xh at %Xh", size, list, oldSize, list)),
            str(usprintf("Segment: 4h bytes at %Xh, was 4h at %Xh", list + size + 3, list + oldSize + 3)),
        };
        std::vector<std::string> segments = textsOf(BuildResults::Changed, log);
        segments.erase(std::remove_if(segments.begin(), segments.end(),
                                      [](const std::string & text) { return text.find("Segment") != 0; }),
                       segments.end());
        CHECK(segments == expected);
    }
}

TEST_CASE("The hash of a packed CBFS file follows its data, and a wrong one stays")
{
    static const UINT32 hashed[] = { CBFS_FILE_RAW, CBFS_FILE_OLD_STAGE, CBFS_FILE_PAYLOAD };
    for (size_t i = 0; i < 2 * sizeof(hashed) / sizeof(hashed[0]); i++) {
        CAPTURE(i);
        const UINT32 type = hashed[i / 2];
        const bool isRight = i % 2 == 0;
        const std::string stream = lzmaStream(volumeWith(dataOf(DATA_SIZE / 2)));
        const std::string attributes = attributesFor(type, stream, CBFS_FILE_ALIGNMENT / 2, hashAttribute(""));
        // The hash is over the data without the header, which begin with the list or the header of the stage
        const std::string withoutHash = fileOfKind(type, stream, VOLUME_SIZE, attributes);
        const std::string rest = attributes.substr(hashAttribute("").size());
        std::string wanted = hashAttribute(withoutHash.substr(cbfsDataOffset(toBytes(withoutHash))));
        if (!isRight)
            wanted = hashAttribute("something else");
        const Parsed before(imageWith(fileOfKind(type, stream, VOLUME_SIZE, wanted + rest)));
        REQUIRE(hasText(before.messages, "Hash of the CBFS file is invalid") != isRight);
        std::vector<BuildLogEntry> log;
        const ItemChanges changes = replacing(before.raw('Q'), dataOf(DATA_SIZE / 2, 8), true);
        const std::string image = cleanlyBuilt(before, changes, log);
        CHECK(textsOf(BuildResults::Renewed, log).empty() != isRight);

        const std::string file = fileOfKind(type, streamIn(Parsed(image)), VOLUME_SIZE, attributes);
        if (isRight)
            wanted = hashAttribute(file.substr(cbfsDataOffset(toBytes(file))));
        CHECK(image == imageWith(fileOfKind(type, streamIn(Parsed(image)), VOLUME_SIZE, wanted + rest)));
    }
}

TEST_CASE("The settings for a packed CBFS file never need more memory than coreboot has")
{
    const std::string stream = lzmaStream(volumeWith(dataOf(DATA_SIZE / 2)));
    const std::string attributes = attributesFor(CBFS_FILE_FSP, stream, 0);
    const Parsed before(imageWith(fileOfKind(CBFS_FILE_FSP, stream, VOLUME_SIZE, attributes)));
    std::string image;
    std::vector<BuildLogEntry> log;
    // Too much new data, so that all settings are tried
    const ReplaceResult result =
        built(before, replacing(before.raw('Q'), noiseOf(DATA_SIZE, 1), true), image, &log);
    CHECK(result.error == ReplaceErrors::OtherSize);
    CHECK(image.empty());
    const std::vector<std::string> tried = textsOf(BuildResults::Tried, log);
    REQUIRE(tried.size() > 1);
    CHECK(tried[0].find("lc1 lp0 pb0") != std::string::npos);
    bool hasMore = false;
    for (size_t i = 0; i < tried.size(); i++) {
        CAPTURE(tried[i]);
        const size_t place = tried[i].find("lc");
        REQUIRE(place != std::string::npos);
        const int bits = tried[i][place + 2] - '0' + tried[i][place + 6] - '0';
        CHECK(bits <= 3);
        hasMore = hasMore || bits == 3;
    }
    CHECK(hasMore);
}

TEST_CASE("A new stream for a CBFS file unpacks to what its memory holds")
{
    const std::string stream = lzmaStream(volumeWith(dataOf(DATA_SIZE / 2)));
    const UINT32 sizes[] = { VOLUME_SIZE - 0x1000, VOLUME_SIZE, MEMORY_SIZE, MEMORY_SIZE + 0x1000 };
    // By whether it is about an FSP
    static const char* const reasons[] = { "Has %Xh bytes of code, but memory for 5000h",
                                           "Has %Xh bytes of code instead of 4000h" };
    static const char* const waysOut[] = { "Use one that unpacks to 5000h bytes at most",
                                           "Use one that unpacks to 4000h bytes" };
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        for (size_t k = 0; k < sizeof(sizes) / sizeof(sizes[0]); k++) {
            CAPTURE(kinds[i]);
            CAPTURE(sizes[k]);
            const std::string attributes = attributesFor(kinds[i], stream, CBFS_FILE_ALIGNMENT / 2);
            const Parsed before(imageWith(fileOfKind(kinds[i], stream, VOLUME_SIZE, attributes)));
            // Of the same length as the old one, as there is a volume of any size with a fitting one
            std::string fresh;
            for (size_t random = DATA_SIZE / 2 - 0x40; random < DATA_SIZE && fresh.size() < stream.size();
                 random++)
                fresh = lzmaStream(volumeWith(dataOf(random, 9), sizes[k]));
            const UModelIndex packed = before.model.parent(firstItem(before.model, Types::Volume));
            std::string image;
            std::vector<BuildLogEntry> log;
            const ReplaceResult result = built(before, replacing(packed, fresh, true), image, &log);
            const bool isTooLarge = kinds[i] != CBFS_FILE_RAW && sizes[k] > MEMORY_SIZE;
            const bool isOtherFsp = kinds[i] == CBFS_FILE_FSP && sizes[k] != VOLUME_SIZE;
            if (isTooLarge || isOtherFsp) {
                CHECK(result.error == ReplaceErrors::OtherUnpackedSize);
                const BuildRefusal refusal = refusalOf(before.model, replacing(packed, fresh, true), result, log);
                CHECK(refusal.inTheWay.index == packed);
                CHECK(str(refusal.inTheWay.text) == str(usprintf(reasons[isOtherFsp], sizes[k])));
                CHECK(str(refusal.waysOut) == waysOut[isOtherFsp]);
                continue;
            }
            REQUIRE(result.error == ReplaceErrors::None);
            CHECK(image == imageWith(fileOfKind(kinds[i], fresh, sizes[k], attributes)));
        }
    }
}

TEST_CASE("A new CBFS file keeps its header but for a size that is wrong, and is filled up to the next one")
{
    const Parsed before(imageWith(cbfsFile(CBFS_FILE_RAW, "changed", std::string(0x60, 'c'))));
    const std::string fresh = cbfsFile(CBFS_FILE_SPD, "other", std::string(0xA0, 'n'));
    const std::string right = cbfsFile(CBFS_FILE_SPD, "other", std::string(0x55, 'n'), attribute(1, "x"));
    std::string wrong = right;
    wrong.replace(offsetof(CBFS_FILE_HEADER, DataSize), sizeof(UINT32), number(0x1000));
    const std::string cases[] = { right, aligned(right), wrong };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::vector<BuildLogEntry> log;
        const ItemChanges changes = replacing(cbfsFileNamed(before, "changed"), cases[i], false);
        CHECK(cleanlyBuilt(before, changes, log) == imageWith(right));
    }
    std::string image;
    CHECK(built(before, replacing(cbfsFileNamed(before, "changed"), fresh, false), image).error
          == ReplaceErrors::OtherSize);
}

TEST_CASE("New data for all segments of a payload have the size that the list of them states")
{
    const std::string stream = lzmaStream(volumeWith(dataOf(DATA_SIZE / 2)));
    const std::string attributes = attributesFor(CBFS_FILE_PAYLOAD, stream, CBFS_FILE_ALIGNMENT / 2);
    const Parsed before(imageWith(fileOfKind(CBFS_FILE_PAYLOAD, stream, VOLUME_SIZE, attributes)));
    const UModelIndex payload = cbfsFileNamed(before, "changed");
    std::string body = textOf(before.model.body(payload));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ItemChanges longer = replacing(payload, body + "more", true);
    const ReplaceResult result = built(before, longer, image, &log);
    CHECK(result.error == ReplaceErrors::OtherSize);
    const BuildRefusal refusal = refusalOf(before.model, longer, result, log);
    CHECK(str(refusal.tried.text) == "CBFS file can't have another size");
    CHECK(refusal.inTheWay.index == payload);
    CHECK(str(refusal.inTheWay.text)
          == str(usprintf("Has %Xh bytes of segments now, but the list of them says %Xh",
                          (UINT32)(body.size() + 4), (UINT32)body.size())));
    CHECK(str(refusal.waysOut) == "Replace its segments instead, as the list of them follows then");

    // A change in a segment has another reason
    const ItemChanges inside = replacing(before.raw('Q'), noiseOf(DATA_SIZE, 1), true);
    log.clear();
    const ReplaceResult tooLong = built(before, inside, image, &log);
    CHECK(tooLong.index == payload);
    CHECK(str(refusalOf(before.model, inside, tooLong, log).waysOut) != str(refusal.waysOut));

    body.replace(body.size() - 4, 4, "DATA");
    image = cleanlyBuilt(before, replacing(payload, body, true), log);
    CHECK(textOf(Parsed(image).model.body(cbfsFileNamed(Parsed(image), "changed"))) == body);
}

TEST_CASE("The last file of a CBFS can't get another size where other data follow it")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "last", "0123456789");
    const Parsed before(file + std::string(0x100 - file.size(), 'r'));
    const UModelIndex last = cbfsFileNamed(before, "last");
    REQUIRE(before.model.tailSize(last) == 0);
    const std::string others[] = { "012", "0123456789A" };
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        CAPTURE(i);
        std::string image;
        CHECK(built(before, replacing(last, others[i], true), image).error == ReplaceErrors::OtherSize);
    }
    std::vector<BuildLogEntry> log;
    const std::string image = cleanlyBuilt(before, replacing(last, "abcdefghij", true), log);
    CHECK(image.substr(0, file.size()) == cbfsFile(CBFS_FILE_RAW, "last", "abcdefghij"));
}

TEST_CASE("An image with packed CBFS files is the same when all of it is built anew")
{
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        CAPTURE(kinds[i]);
        const std::string stream = lzmaStream(volumeWith(dataOf(DATA_SIZE / 2)));
        const std::string attributes =
            attributesFor(kinds[i], stream, CBFS_FILE_ALIGNMENT / 2, hashAttribute("x"));
        const Parsed parsed(imageWith(fileOfKind(kinds[i], stream, VOLUME_SIZE, attributes)));
        FfsBuilder builder(&parsed.model);
        UByteArray image;
        REQUIRE(builder.rebuildAll(parsed.model.index(0, 0), image) == U_SUCCESS);
        CHECK(image == parsed.bytes);
        CHECK(builder.counts().changed == 0);
        CHECK(builder.counts().same > 0);
    }
}

// Two files, whose headers are in the hash that the second one holds
static std::string imageWithHashes(const std::string & data)
{
    const std::string first = cbfsFile(CBFS_FILE_RAW, "changed", data, hashAttribute(data));
    const std::string last =
        headerOf(cbfsFile(CBFS_FILE_BOOT_BLOCK, "last", std::string(HEADERS_HASH_SIZE, 'x')), HEADERS_HASH_SIZE);
    return aligned(first) + aligned(last + headersHash(headerOf(first, data.size()) + last));
}

TEST_CASE("The hash of a changed CBFS file is calculated anew, and so is the one over the headers")
{
    const Parsed before(imageWithHashes("data"));
    std::vector<BuildLogEntry> log;
    const ItemChanges changes = replacing(cbfsFileNamed(before, "changed"), "DATA", true);
    CHECK(cleanlyBuilt(before, changes, log) == imageWithHashes("DATA"));
}

TEST_SUITE_END();

}
