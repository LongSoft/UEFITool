/* cbfsbuild_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of builds that change something in a CBFS.
 */

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "../../common/buildoutcome.h"
#include "../../common/builderfields.h"
#include "../../common/compression/lz4.h"
#include "../../common/compression/lz4_pack.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/amd/amd_psp_directory.h"
#include "../../common/formats/coreboot/coreboot_flash_map.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/treecomparison.h"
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
static const UINT32 FILLER = 0x46494C4C; // An attribute that nothing knows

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

static std::string lz4Stream(const std::string & data)
{
    return textOf(lz4Compress(toBytes(data)));
}

typedef std::string (*Packer)(const std::string & data);

static std::string lzmaPacker(const std::string & data)
{
    return lzmaStream(data);
}

static std::string zstdPacker(const std::string & data)
{
    return zstdStream(data);
}

static const Packer packers[] = { &lzmaPacker, &lz4Stream, &zstdPacker };
static const size_t PACKERS = sizeof(packers) / sizeof(packers[0]);

static UINT32 compressionOf(const std::string & stream)
{
    static const std::string LZ4_SIGNATURE("\x04\x22\x4D\x18", 4);
    static const std::string ZSTD_SIGNATURE("\x28\xB5\x2F\xFD", 4);
    static const std::string VOLUME_SIGNATURE = "_FVH";
    static const size_t VOLUME_SIGNATURE_OFFSET = 0x28;
    if (stream.find(VOLUME_SIGNATURE) == VOLUME_SIGNATURE_OFFSET)
        return CBFS_COMPRESSION_NONE;
    if (stream.compare(0, LZ4_SIGNATURE.size(), LZ4_SIGNATURE) == 0)
        return CBFS_COMPRESSION_LZ4;
    if (stream.compare(0, ZSTD_SIGNATURE.size(), ZSTD_SIGNATURE) == 0)
        return CBFS_COMPRESSION_ZSTD;
    return CBFS_COMPRESSION_LZMA;
}

static std::string compression(const std::string & stream, const size_t unpackedSize)
{
    return attribute(CBFS_ATTRIBUTE_COMPRESSION, number(compressionOf(stream)) + number((UINT32)unpackedSize));
}

// A file of one of the kinds that can hold packed code, with a stream in it
static std::string fileOfKind(const UINT32 type, const std::string & stream, const size_t unpackedSize,
                              const std::string & attributes, const UINT32 memorySize = MEMORY_SIZE)
{
    static const UINT32 LIST_SIZE = 3 * sizeof(CBFS_PAYLOAD_SEGMENT);
    const UINT32 size = (UINT32)stream.size();
    if (type == CBFS_FILE_OLD_STAGE)
        return cbfsFile(type, "changed", oldStage(compressionOf(stream), stream, memorySize), attributes);
    if (type == CBFS_FILE_PAYLOAD) {
        const std::string list = segment(CBFS_SEGMENT_CODE, compressionOf(stream), LIST_SIZE, size, memorySize)
            + segment(CBFS_SEGMENT_DATA, CBFS_COMPRESSION_NONE, LIST_SIZE + size + 3, 4, 4)
            + segment(CBFS_SEGMENT_ENTRY, 0, 0, 0, 0);
        return cbfsFile(type, "changed", list + stream + "gap" + "data", attributes);
    }
    std::string all = compression(stream, unpackedSize);
    if (type == CBFS_FILE_STAGE)
        all += attribute(CBFS_ATTRIBUTE_STAGE, number(0) + number(0x100000) + number(0x40) + number(memorySize));
    return cbfsFile(type, "changed", stream, all + attributes);
}

// Attributes that leave so many bytes between such a file and the next one
static std::string attributesFor(const UINT32 type, const std::string & stream, const size_t tail,
                                 const std::string & attributes = "")
{
    for (size_t i = 0; i < CBFS_FILE_ALIGNMENT; i++) {
        const std::string all = attributes + attribute(FILLER, std::string(i, '\0'));
        const std::string file = fileOfKind(type, stream, VOLUME_SIZE, all);
        if (aligned(file).size() - file.size() == tail)
            return all;
    }
    FAIL("no file has this tail");
    return "";
}

static std::string emptyFile(const size_t size)
{
    static const UINT32 HEADER_SIZE = 0x1C; // With 4 zeros for a name
    const std::string header = "LARCHIVE"
        + number((UINT32)size - HEADER_SIZE)
        + number(CBFS_FILE_EMPTY)
        + number(0)
        + number(HEADER_SIZE)
        + number(0);
    return header + std::string(size - HEADER_SIZE, '\xFF');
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
        FAIL_CHECK((str(outcome.refusals[i].tried.text) + ": " + str(outcome.refusals[i].inTheWay.text)));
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

static std::string packedFile(const std::string & stream, const std::string & attributes = "")
{
    return cbfsFile(CBFS_FILE_RAW, "changed", stream, compression(stream, VOLUME_SIZE) + attributes);
}

static std::string systemOf(const std::vector<std::string> & files)
{
    std::string system;
    for (size_t i = 0; i < files.size(); i++)
        system += aligned(files[i]);
    return system;
}

static const size_t LARGE_ROOM = 0x2000; // For any of the files here

static std::string firstFile()
{
    return cbfsFile(CBFS_FILE_RAW, "first", "1st");
}
static std::string lastFile()
{
    return cbfsFile(CBFS_FILE_RAW, "last", std::string(0x100, 'l'));
}

// A change that needs a lot more bytes than there were, and one that needs a lot less
static std::string longData()
{
    return noiseOf(DATA_SIZE, 1);
}
static std::string shortData()
{
    return std::string(DATA_SIZE, 's');
}

TEST_CASE("A change in a packed CBFS file is packed again, and its sizes follow")
{
    for (size_t i = 0; i < PACKERS * sizeof(kinds) / sizeof(kinds[0]); i++) {
        const UINT32 kind = kinds[i / PACKERS];
        CAPTURE(kind);
        const std::string stream = packers[i % PACKERS](volumeWith(dataOf(DATA_SIZE / 2)));
        CAPTURE(compressionOf(stream));
        const std::string attributes = attributesFor(kind, stream, CBFS_FILE_ALIGNMENT / 2);
        const Parsed before(imageWith(fileOfKind(kind, stream, VOLUME_SIZE, attributes)));
        REQUIRE(before.messages == Parsed(imageWith("")).messages);
        const std::string data = dataOf(DATA_SIZE / 2, 8);
        std::vector<BuildLogEntry> log;
        const std::string image = cleanlyBuilt(before, replacing(before.raw('Q'), data, true), log);
        const Parsed after(image);
        CHECK(textOf(after.model.body(after.raw('Q'))) == data);
        CHECK(streamIn(after) != stream);
        CHECK(image == imageWith(fileOfKind(kind, streamIn(after), VOLUME_SIZE, attributes)));
        CHECK(textsOf(BuildResults::Packed, log).size() == 1);
    }
}

TEST_CASE("A changed segment of a payload leaves one with another compression alone")
{
    static const UINT32 LIST_SIZE = 3 * sizeof(CBFS_PAYLOAD_SEGMENT);
    const std::string volume = volumeWith(dataOf(DATA_SIZE / 2));
    const std::string other = ffsVolume({ fileWith('S', 0x200) }, VOLUME_SIZE);
    for (size_t i = 0; i < PACKERS; i++) {
        CAPTURE(i);
        const std::string kept = packers[(i + 1) % PACKERS](other);
        const auto payload = [&kept](const std::string & stream) {
            const UINT32 size = (UINT32)stream.size();
            const std::string list =
                segment(CBFS_SEGMENT_CODE, compressionOf(stream), LIST_SIZE, size, MEMORY_SIZE)
                + segment(CBFS_SEGMENT_DATA, compressionOf(kept), LIST_SIZE + size, (UINT32)kept.size(),
                          MEMORY_SIZE)
                + segment(CBFS_SEGMENT_ENTRY, 0, 0, 0, 0);
            return cbfsFile(CBFS_FILE_PAYLOAD, "changed", list + stream + kept);
        };
        const Parsed before(systemOf({ firstFile(), payload(packers[i](volume)), emptyFile(LARGE_ROOM) }));
        std::vector<BuildLogEntry> log;
        const Parsed after(cleanlyBuilt(before, replacing(before.raw('Q'), longData(), true), log));
        const std::string changed = aligned(firstFile()) + aligned(payload(streamIn(after)));
        CHECK(textOf(after.bytes).substr(0, changed.size()) == changed);
    }
}

TEST_CASE("An LZ4 stream that coreboot doesn't take gets one that it takes")
{
    // Its blocks could look into each other
    const std::string old = packedFile(storedLz4Frame(volumeWith(dataOf(DATA_SIZE / 2)), '\x40'));
    const Parsed before(systemOf({ firstFile(), old, lastFile() }));
    std::vector<BuildLogEntry> log;
    const Parsed after(cleanlyBuilt(before, replacing(before.raw('Q'), dataOf(DATA_SIZE / 2, 8), true), log));
    CHECK(streamIn(after).substr(0, 5) == std::string("\x04\x22\x4D\x18\x60", 5));
}

// The ways to give a file another stream
enum { CHANGE_INSIDE, NEW_BODY, NEW_FILE, WAYS };

TEST_CASE("A stage packed with LZ4 isn't built when it would overwrite itself in its memory")
{
    static const UINT32 stages[] = { CBFS_FILE_STAGE, CBFS_FILE_OLD_STAGE };
    static const UINT32 MISSING = 3;
    const std::string old = lz4Stream(volumeWith(dataOf(DATA_SIZE / 2)));
    const std::string data = dataOf(DATA_SIZE / 2, 8);
    const std::string fresh = lz4Stream(volumeWith(data));
    const UINT32 enough = lz4MemoryInPlace(toBytes(fresh));
    REQUIRE(enough > VOLUME_SIZE);
    REQUIRE(lz4MemoryInPlace(toBytes(old)) <= enough + MISSING);
    for (size_t i = 0; i < WAYS * sizeof(stages) / sizeof(stages[0]); i++) {
        const UINT32 type = stages[i / WAYS];
        for (UINT32 missing = 0; missing <= MISSING; missing += MISSING) {
            CAPTURE(i);
            CAPTURE(missing);
            const UINT32 memorySize = enough - missing;
            const std::string attributes = attributesFor(type, old, CBFS_FILE_ALIGNMENT / 2);
            const std::string wanted = fileOfKind(type, fresh, VOLUME_SIZE, attributes, memorySize);
            const Parsed before(imageWith(fileOfKind(type, old, VOLUME_SIZE, attributes, memorySize)));
            const UModelIndex stage = cbfsFileNamed(before, "changed");
            ItemChanges changes = replacing(before.raw('Q'), data, true);
            if (i % WAYS == NEW_BODY)
                changes = replacing(stage, fresh, true);
            else if (i % WAYS == NEW_FILE)
                changes = replacing(stage, wanted, false);
            std::string image;
            std::vector<BuildLogEntry> log;
            const ReplaceResult result = built(before, changes, image, &log);
            if (missing == 0) {
                CHECK(result.error == ReplaceErrors::None);
                CHECK(image == imageWith(wanted));
                continue;
            }
            CHECK(result.error == ReplaceErrors::OverwritesItself);
            const BuildRefusal refusal = refusalOf(before.model, changes, result, log);
            CHECK(str(refusal.tried.text) == "CBFS file changed can't be unpacked in the memory it has");
            CHECK(refusal.inTheWay.index == stage);
            CHECK(str(refusal.inTheWay.text)
                  == str(usprintf("The new stream needs %Xh bytes of memory to be unpacked over itself, "
                                  "3h more than the stage has",
                                  enough)));
            CHECK(str(refusal.waysOut) == "Use new data that is smaller by at least as much");
        }
    }
}

TEST_CASE("A new stream that coreboot doesn't unpack is refused, unless the old one is like that")
{
    static const int MANY_LITERAL_BITS = 4;
    const std::string volume = volumeWith(dataOf(DATA_SIZE / 2));
    const std::string other = volumeWith(dataOf(DATA_SIZE / 2, 8));
    const struct {
        std::string old;
        std::string fresh;
        std::string oldLikeIt;
        const char* reason;
    } cases[] = {
        { lz4Stream(volume), storedLz4Frame(other, '\x40'), storedLz4Frame(volume, '\x40'),
          "The blocks of the new LZ4 stream can refer to each other, which coreboot doesn't support" },
        { lzmaStream(volume), lzmaStream(other, MANY_LITERAL_BITS), lzmaStream(volume, MANY_LITERAL_BITS),
          "The new LZMA stream has lc + lp of 4, and coreboot has memory for 3 at most" },
    };
    static const size_t KINDS = sizeof(kinds) / sizeof(kinds[0]);
    static const size_t CASES = sizeof(cases) / sizeof(cases[0]);
    for (size_t i = 0; i < 2 * CASES * KINDS; i++) {
        const UINT32 type = kinds[i / 2 / CASES];
        const bool isBody = i % 2 == 0;
        for (UINT32 isLikeOld = 0; isLikeOld < 2; isLikeOld++) {
            CAPTURE(i);
            CAPTURE(isLikeOld);
            const size_t number = i / 2 % CASES;
            const std::string old = isLikeOld ? cases[number].oldLikeIt : cases[number].old;
            const Parsed before(
                systemOf({ firstFile(), fileOfKind(type, old, VOLUME_SIZE, ""), emptyFile(LARGE_ROOM * 4) }));
            const UModelIndex packed = before.model.parent(firstItem(before.model, Types::Volume));
            const UModelIndex file = cbfsFileNamed(before, "changed");
            ItemChanges changes = replacing(packed, cases[number].fresh, true);
            if (!isBody)
                changes = replacing(file, fileOfKind(type, cases[number].fresh, VOLUME_SIZE, ""), false);
            std::string image;
            std::vector<BuildLogEntry> log;
            const ReplaceResult result = built(before, changes, image, &log);
            if (isLikeOld) {
                CHECK(result.error == ReplaceErrors::None);
                continue;
            }
            CHECK(result.error == ReplaceErrors::UnusableStream);
            const BuildRefusal refusal = refusalOf(before.model, changes, result, log);
            CHECK(refusal.inTheWay.index == changes.replacements[0].index);
            CHECK(str(refusal.inTheWay.text) == cases[number].reason);
            CHECK(str(refusal.waysOut) == "Pack the new data with settings that coreboot supports");
        }
    }
}

TEST_CASE("A whole new CBFS file with code that is too large for its memory is refused")
{
    static const UINT32 types[] = { CBFS_FILE_STAGE, CBFS_FILE_OLD_STAGE, CBFS_FILE_PAYLOAD };
    static const size_t STREAMS = PACKERS + 1; // And data that isn't packed
    const std::string volume = volumeWith(dataOf(DATA_SIZE / 2));
    for (size_t i = 0; i < STREAMS * sizeof(types) / sizeof(types[0]); i++) {
        const UINT32 type = types[i / STREAMS];
        const bool isPacked = i % STREAMS < PACKERS;
        const std::string stream = isPacked ? packers[i % STREAMS](volume) : volume;
        for (UINT32 missing = 0; missing < 2; missing++) {
            CAPTURE(i);
            CAPTURE(missing);
            const UINT32 spare = missing ? 0 : 0x40; // For a stage that is unpacked over itself
            const std::string fresh = fileOfKind(type, stream, VOLUME_SIZE, "", VOLUME_SIZE + spare - missing);
            const Parsed before(systemOf({ firstFile(), emptyFile(LARGE_ROOM * 4), lastFile() }));
            const UModelIndex system = firstItem(before.model, Types::CbfsFileSystem);
            const UModelIndex empty = before.model.index(1, 0, system);
            const ItemChanges changes = replacing(empty, fresh, false);
            std::string image;
            std::vector<BuildLogEntry> log;
            const ReplaceResult result = built(before, changes, image, &log);
            CHECK((result.error == ReplaceErrors::OtherUnpackedSize) == (missing == 1));
            if (missing == 0) {
                CHECK(result.error == ReplaceErrors::None);
                continue;
            }
            const BuildRefusal refusal = refusalOf(before.model, changes, result, log);
            CHECK(str(refusal.inTheWay.text) == "Has 4000h bytes of code, but memory for 3FFFh");
            CHECK(str(refusal.waysOut) == "Give it more memory in its header, or use less code");
        }
    }
}

TEST_CASE("Only a stage packed with LZ4 needs more memory than its data")
{
    const std::string data = dataOf(DATA_SIZE / 2, 8);
    for (size_t i = 0; i < PACKERS * sizeof(kinds) / sizeof(kinds[0]); i++) {
        const UINT32 kind = kinds[i / PACKERS];
        const Packer packer = packers[i % PACKERS];
        CAPTURE(kind);
        CAPTURE(i % PACKERS);
        const std::string old = packer(volumeWith(dataOf(DATA_SIZE / 2)));
        const std::string attributes = attributesFor(kind, old, CBFS_FILE_ALIGNMENT / 2);
        const Parsed before(imageWith(fileOfKind(kind, old, VOLUME_SIZE, attributes, VOLUME_SIZE)));
        std::string image;
        const ReplaceResult result = built(before, replacing(before.raw('Q'), data, true), image);
        const bool isStage = kind == CBFS_FILE_STAGE || kind == CBFS_FILE_OLD_STAGE;
        const bool isRefused = isStage && packer == &lz4Stream;
        CHECK((result.error == ReplaceErrors::OverwritesItself) == isRefused);
        CHECK((result.error == ReplaceErrors::None) == !isRefused);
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
    static const size_t VARIANTS = 2 * PACKERS; // With a right or a wrong hash
    for (size_t i = 0; i < VARIANTS * sizeof(hashed) / sizeof(hashed[0]); i++) {
        CAPTURE(i);
        const UINT32 type = hashed[i / VARIANTS];
        const bool isRight = i % 2 == 0;
        const std::string stream = packers[i % VARIANTS / 2](volumeWith(dataOf(DATA_SIZE / 2)));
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

TEST_CASE("The log compares each size of a new stream in a CBFS with the old one, as it may be larger")
{
    const std::string stream = lzmaStream(volumeWith(dataOf(DATA_SIZE / 2)));
    const Parsed before(imageWith(fileOfKind(CBFS_FILE_RAW, stream, VOLUME_SIZE, "")));
    const size_t randomSizes[] = { DATA_SIZE / 2 - 0x20, DATA_SIZE / 2 + 0x20 };
    for (size_t i = 0; i < sizeof(randomSizes) / sizeof(randomSizes[0]); i++) {
        CAPTURE(i);
        std::vector<BuildLogEntry> log;
        const std::string image =
            cleanlyBuilt(before, replacing(before.raw('Q'), dataOf(randomSizes[i]), true), log);
        const std::vector<std::string> tried = textsOf(BuildResults::Tried, log);
        REQUIRE(!tried.empty());
        const std::string packed = streamIn(Parsed(image));
        const UINT32 size = (UINT32)packed.size();
        const UINT32 oldSize = (UINT32)stream.size();
        UString expected = usprintf(": %Xh bytes, %Xh less than before", size, oldSize - size);
        if (i == 1)
            expected = usprintf(": %Xh bytes, %Xh more than before", size, size - oldSize);
        CHECK(hasText(tried, str(expected)));
        CHECK_FALSE(hasText(tried, "too many"));
        CHECK_FALSE(hasText(tried, "to spare"));
    }
}

TEST_CASE("An old stage without room for its own header has no limits")
{
    // The bytes in front of the data would be a header without compression and without memory
    const std::string attributes = attribute(FILLER, std::string(sizeof(CBFS_OLD_STAGE_HEADER), '\0'));
    const Parsed before(imageWith(cbfsFile(CBFS_FILE_OLD_STAGE, "changed", "short", attributes)));
    const UModelIndex file = cbfsFileNamed(before, "changed");
    REQUIRE(textOf(before.model.body(file)) == "short");
    CHECK(cbfsMemorySizeOf(&before.model, file) == UINT32_MAX);
    CHECK(cbfsCompressionOf(&before.model, file) == COMPRESSION_ALGORITHM_NONE);
    std::vector<BuildLogEntry> log;
    CHECK(cleanlyBuilt(before, replacing(file, "other", true), log)
          == imageWith(cbfsFile(CBFS_FILE_OLD_STAGE, "changed", "other", attributes)));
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
    CHECK(result.error == ReplaceErrors::None);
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

// A volume with as much noise as it takes to be packed to this length. A byte of noise adds about one byte to the
// stream, so half of what is missing can be added at once
static std::string streamOfLength(const Packer packer, const size_t length, const UINT32 volumeSize)
{
    size_t random = DATA_SIZE / 2 - 0x40;
    std::string stream = packer(volumeWith(dataOf(random, 9), volumeSize));
    while (stream.size() < length && random < DATA_SIZE) {
        random += (length - stream.size() + 1) / 2;
        stream = packer(volumeWith(dataOf(random, 9), volumeSize));
    }
    return stream;
}

TEST_CASE("A new stream for a CBFS file unpacks to what its memory holds")
{
    static const size_t KINDS = sizeof(kinds) / sizeof(kinds[0]);
    // A stage packed with LZ4 needs a little more memory than its data
    static const UINT32 sizes[] = { VOLUME_SIZE - 0x1000, VOLUME_SIZE, MEMORY_SIZE - 0x800, MEMORY_SIZE + 0x1000 };
    static const size_t SIZES = sizeof(sizes) / sizeof(sizes[0]);
    // By whether it is about an FSP
    static const char* const reasons[] = { "Has %Xh bytes of code, but memory for 5000h",
                                           "Has %Xh bytes of code instead of 4000h" };
    static const char* const waysOut[] = { "Use one that unpacks to 5000h bytes at most",
                                           "Use one that unpacks to 4000h bytes" };
    std::string streams[PACKERS];
    // Of the same length as the old one, as there is a volume of any size with a fitting one
    std::string freshStreams[PACKERS][SIZES];
    for (size_t i = 0; i < PACKERS; i++) {
        streams[i] = packers[i](volumeWith(dataOf(DATA_SIZE / 2)));
        for (size_t k = 0; k < SIZES; k++) {
            freshStreams[i][k] = streamOfLength(packers[i], streams[i].size(), sizes[k]);
            REQUIRE(freshStreams[i][k].size() == streams[i].size());
        }
    }
    for (size_t i = 0; i < PACKERS * KINDS; i++) {
        const UINT32 kind = kinds[i / PACKERS];
        const std::string & stream = streams[i % PACKERS];
        for (size_t k = 0; k < SIZES; k++) {
            CAPTURE(i);
            CAPTURE(sizes[k]);
            const std::string & fresh = freshStreams[i % PACKERS][k];
            const std::string attributes = attributesFor(kind, stream, CBFS_FILE_ALIGNMENT / 2);
            const Parsed before(imageWith(fileOfKind(kind, stream, VOLUME_SIZE, attributes)));
            const UModelIndex packed = before.model.parent(firstItem(before.model, Types::Volume));
            std::string image;
            std::vector<BuildLogEntry> log;
            const ReplaceResult result = built(before, replacing(packed, fresh, true), image, &log);
            const bool isTooLarge = kind != CBFS_FILE_RAW && sizes[k] > MEMORY_SIZE;
            const bool isOtherFsp = kind == CBFS_FILE_FSP && sizes[k] != VOLUME_SIZE;
            if (isTooLarge || isOtherFsp) {
                CHECK(result.error == ReplaceErrors::OtherUnpackedSize);
                const BuildRefusal refusal = refusalOf(before.model, replacing(packed, fresh, true), result, log);
                CHECK(refusal.inTheWay.index == packed);
                CHECK(str(refusal.inTheWay.text) == str(usprintf(reasons[isOtherFsp], sizes[k])));
                std::string wayOut = waysOut[isOtherFsp];
                if (i % PACKERS == 1 && (kind == CBFS_FILE_STAGE || kind == CBFS_FILE_OLD_STAGE))
                    wayOut = "Use one that unpacks to 4FF3h bytes at most"; // What no stream does without
                CHECK(str(refusal.waysOut) == wayOut);
                continue;
            }
            REQUIRE(result.error == ReplaceErrors::None);
            CHECK(image == imageWith(fileOfKind(kind, fresh, sizes[k], attributes)));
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
          == ReplaceErrors::NoRoom);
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
    CHECK(str(refusal.tried.text) == "CBFS file changed can't have another size");
    CHECK(refusal.inTheWay.index == payload);
    CHECK(str(refusal.inTheWay.text)
          == str(usprintf("Has %Xh bytes of segments now, but the list of them says %Xh",
                          (UINT32)(body.size() + 4), (UINT32)body.size())));
    CHECK(str(refusal.waysOut) == "Replace its segments instead, as the list of them follows then");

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
        CHECK(built(before, replacing(last, others[i], true), image).error == ReplaceErrors::NoRoom);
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

TEST_CASE("A packed CBFS file takes from the empty file behind it, and gives back to it")
{
    static const size_t ROOM = 0x1000;
    const std::string old = packedFile(lzmaStream(volumeWith(dataOf(DATA_SIZE / 2))));
    const Parsed before(systemOf({ firstFile(), old, emptyFile(ROOM), lastFile() }));
    std::vector<BuildLogEntry> log;
    const Parsed grown(cleanlyBuilt(before, replacing(before.raw('Q'), longData(), true), log));
    const std::string longer = packedFile(streamIn(grown));
    REQUIRE(aligned(longer).size() > aligned(old).size());
    const size_t left = ROOM + aligned(old).size() - aligned(longer).size();
    CHECK(textOf(grown.bytes) == systemOf({ firstFile(), longer, emptyFile(left), lastFile() }));
    CHECK(textsOf(BuildResults::Moved, log).empty());
    const UINT32 offset = (UINT32)(aligned(firstFile()) + aligned(longer)).size();
    CHECK(textsOf(BuildResults::Shrunk, log)
          == std::vector<std::string>(
              1, str(usprintf("Has an empty file of %Xh bytes at %Xh now", (UINT32)left, offset))));

    const Parsed shrunk(cleanlyBuilt(grown, replacing(grown.raw('Q'), shortData(), true), log));
    const std::string shorter = packedFile(streamIn(shrunk));
    const size_t more = ROOM + aligned(old).size() - aligned(shorter).size();
    REQUIRE(more > ROOM);
    CHECK(textOf(shrunk.bytes) == systemOf({ firstFile(), shorter, emptyFile(more), lastFile() }));
}

TEST_CASE("A packed CBFS file that got shorter leaves an empty file in front of the next one")
{
    const std::string old = packedFile(lzmaStream(volumeWith(dataOf(DATA_SIZE / 2))));
    const Parsed before(systemOf({ firstFile(), old, lastFile() }));
    std::vector<BuildLogEntry> log;
    const Parsed after(cleanlyBuilt(before, replacing(before.raw('Q'), shortData(), true), log));
    const std::string shorter = packedFile(streamIn(after));
    const size_t left = aligned(old).size() - aligned(shorter).size();
    CHECK(textOf(after.bytes) == systemOf({ firstFile(), shorter, emptyFile(left), lastFile() }));
}

// The hash in the header follows as well
static std::string hashedFile(const std::string & stream)
{
    return packedFile(stream, hashAttribute(stream));
}

TEST_CASE("A packed CBFS file without room moves into an empty file, and stays there when it gets smaller")
{
    for (size_t i = 0; i < PACKERS; i++) {
        CAPTURE(i);
        const Packer packer = packers[i];
        const std::string old = hashedFile(packer(volumeWith(dataOf(DATA_SIZE / 2))));
        const size_t oldSize = aligned(old).size();
        const std::string other = cbfsFile(CBFS_FILE_RAW, "other", "2nd");
        const std::string front =
            systemOf({ firstFile(), emptyFile(oldSize), lastFile(), emptyFile(0x40), other });
        const Parsed before(
            systemOf({ firstFile(), old, lastFile(), emptyFile(0x40), other, emptyFile(LARGE_ROOM) }));
        std::vector<BuildLogEntry> log;
        const ItemChanges changes = replacing(before.raw('Q'), longData(), true);
        const Parsed moved(cleanlyBuilt(before, changes, log));
        const std::string longer = hashedFile(streamIn(moved));
        CHECK(textOf(moved.bytes) == front + systemOf({ longer, emptyFile(LARGE_ROOM - aligned(longer).size()) }));
        CHECK(textsOf(BuildResults::Moved, log)
              == std::vector<std::string>(1, str(usprintf("Moved from 40h to %Xh", (UINT32)front.size()))));
        const BuildOutcome outcome = judgeBuild(before.image(), moved.image(), changes, log);
        std::vector<std::string> notes;
        for (size_t i = 0; i < outcome.notes.size(); i++)
            notes.push_back(str(outcome.notes[i].text));
        CHECK(hasText(notes, str(usprintf("1 CBFS file moved from 40h to %Xh", (UINT32)front.size()))));
        CHECK(hasText(notes, "1 CBFS file packed again"));

        const Parsed again(cleanlyBuilt(moved, replacing(moved.raw('Q'), dataOf(DATA_SIZE / 2), true), log));
        const std::string shorter = hashedFile(streamIn(again));
        REQUIRE(aligned(shorter).size() <= oldSize);
        CHECK(textOf(again.bytes)
              == front + systemOf({ shorter, emptyFile(LARGE_ROOM - aligned(shorter).size()) }));
    }
}

TEST_CASE("The files of a CBFS follow each other after the first, the last or one between empty ones moves")
{
    const std::string old = packedFile(lzmaStream(volumeWith(dataOf(DATA_SIZE / 2))));
    const size_t oldSize = aligned(old).size();
    const std::vector<std::string> cases[] = {
        { old, lastFile(), emptyFile(LARGE_ROOM) },
        { firstFile(), emptyFile(LARGE_ROOM), lastFile(), old },
        { firstFile(), emptyFile(0x80), old, emptyFile(0x40), lastFile(), emptyFile(LARGE_ROOM) },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const Parsed before(systemOf(cases[i]));
        std::vector<BuildLogEntry> log;
        const Parsed after(cleanlyBuilt(before, replacing(before.raw('Q'), longData(), true), log));
        const std::string file = packedFile(streamIn(after));
        const std::string left = emptyFile(LARGE_ROOM - aligned(file).size());
        const std::vector<std::string> expected[] = {
            { emptyFile(oldSize), lastFile(), file, left },
            { firstFile(), file, left, lastFile(), emptyFile(oldSize) },
            { firstFile(), emptyFile(0x80 + oldSize + 0x40), lastFile(), file, left },
        };
        CHECK(textOf(after.bytes) == systemOf(expected[i]));
    }
}

TEST_CASE("A CBFS file in another place is a difference, unless the build says it moved")
{
    const std::string file = packedFile(lzmaStream(volumeWith(dataOf(DATA_SIZE / 2))));
    const size_t size = aligned(file).size();
    const Parsed before(systemOf({ firstFile(), file, lastFile(), emptyFile(LARGE_ROOM) }));
    const std::string moved =
        systemOf({ firstFile(), emptyFile(size), lastFile(), file, emptyFile(LARGE_ROOM - size) });
    LoggedChanges logged;
    logged.movedCbfsFiles.push_back(cbfsFileNamed(before, "changed"));
    // Another one can take the old place, or its name can be all that is the same
    std::string other = moved;
    other.replace(0x40, size, aligned(cbfsFile(CBFS_FILE_RAW, "other", std::string(size - 0x80, 'o'))));
    std::string changed = moved;
    changed[changed.find("LARCHIVE", 0x40 + size + aligned(lastFile()).size()) + size / 2] ^= 1;
    const std::string images[] = { moved, other, changed };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        const Parsed after(images[i]);
        TreeComparison unexplained(before.model, after.model, ItemChanges());
        const std::vector<TreeDifference> differences = unexplained.find();
        REQUIRE_FALSE(differences.empty());
        if (i == 0) {
            CHECK(differences[0].before == logged.movedCbfsFiles[0]);
            CHECK(str(differences[0].text) == "isn't in its place at 40h");
        }
        TreeComparison explained(before.model, after.model, ItemChanges(), logged);
        CHECK(explained.find().empty() == (i == 0));
    }
}

TEST_CASE("A CBFS file can be replaced by an empty one, which gives room to others")
{
    const std::string old = packedFile(lzmaStream(volumeWith(dataOf(DATA_SIZE / 2))));
    const std::string unused = cbfsFile(CBFS_FILE_RAW, "unused", std::string(LARGE_ROOM - 0x40, 'u'));
    const size_t room = aligned(unused).size();
    const Parsed before(systemOf({ firstFile(), old, unused, lastFile() }));
    const size_t sizes[] = { room, 0x40, 0x1C, room + 0x1000 };
    std::vector<BuildLogEntry> log;
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(sizes[i]);
        const ItemChanges change = replacing(cbfsFileNamed(before, "unused"), emptyFile(sizes[i]), false);
        CHECK(cleanlyBuilt(before, change, log) == systemOf({ firstFile(), old, emptyFile(room), lastFile() }));
    }
    const ItemChanges removal = replacing(cbfsFileNamed(before, "unused"), emptyFile(room), false);

    const Parsed after(cleanlyBuilt(before, together(removal, replacing(before.raw('Q'), longData(), true)), log));
    const std::string longer = packedFile(streamIn(after));
    const size_t left = aligned(old).size() + room - aligned(longer).size();
    CHECK(textOf(after.bytes) == systemOf({ firstFile(), longer, emptyFile(left), lastFile() }));
}

// The last files of an image that ends at 4 GB: the master header, and the boot block whose last bytes lead to it
static std::string endOfImage()
{
    const std::string master = aligned(
        cbfsFile(CBFS_FILE_MASTER_HEADER, "master", number(CBFS_MASTER_HEADER_SIGNATURE) + std::string(28, 'm')));
    std::string block = aligned(cbfsFile(CBFS_FILE_BOOT_BLOCK, "block", std::string(0x100, 'b')));
    // Up to the boundary, so that nothing follows the address
    block = cbfsFile(CBFS_FILE_BOOT_BLOCK, "block", std::string(0x100 + block.size() - block.rfind('b') - 1, 'b'));
    const size_t distance = master.size() - master.find(number(CBFS_MASTER_HEADER_SIGNATURE)) + block.size();
    const UINT32 address = 0U - (UINT32)distance;
    for (size_t i = 0; i < sizeof(address); i++)
        block[block.size() - sizeof(address) + i] = (char)(UINT8)(address >> (8 * i));
    return master + block;
}

TEST_CASE("An empty CBFS file in the place of another one has blank bytes behind it")
{
    // As large as the header and the data of the old one, so that the bytes behind them could stay
    const std::string file = cbfsFile(CBFS_FILE_RAW, "changed", "data");
    REQUIRE(file.size() % CBFS_FILE_ALIGNMENT != 0);
    const std::string rest = emptyFile(LARGE_ROOM);
    const Parsed before(aligned(firstFile()) + aligned(file, 'x') + rest);
    std::vector<BuildLogEntry> log;
    const std::string empty = emptyFile(file.size());
    CHECK(cleanlyBuilt(before, replacing(cbfsFileNamed(before, "changed"), empty, false), log)
          == aligned(firstFile()) + aligned(empty) + rest);
}

// What a build asks about, and its notes, each with its items
static std::vector<std::string> asked(const Parsed & before, const ItemChanges & changes,
                                      std::vector<std::string> & notes)
{
    std::string image;
    std::vector<BuildLogEntry> log;
    REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
    const Parsed after(image);
    const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, log);
    CHECK(outcome.refusals.empty());
    for (size_t i = 0; i < outcome.notes.size(); i++)
        notes.push_back(str(outcome.notes[i].text));
    std::vector<std::string> names;
    for (size_t i = 0; i < outcome.questions.size(); i++)
        names.push_back(str(riskName(outcome.questions[i].risk)));
    return names;
}

TEST_CASE("The hash of a CBFS file goes with it when an empty one takes its place, but not when another does")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "changed", "data", hashAttribute("data"));
    const std::string without = cbfsFile(CBFS_FILE_RAW, "changed", "other data without a hash");
    REQUIRE(aligned(without).size() == aligned(file).size());
    const Parsed before(aligned(firstFile()) + aligned(file) + emptyFile(LARGE_ROOM));
    const UModelIndex index = cbfsFileNamed(before, "changed");
    std::vector<std::string> notes;
    CHECK(asked(before, replacing(index, emptyFile(aligned(file).size()), false), notes).empty());
    CHECK(asked(before, replacing(index, without, false), notes) == std::vector<std::string>(1, "broken-hash"));
}

TEST_CASE("A whole new CBFS file that states too few unpacked bytes asks, and one with too many doesn't")
{
    const std::string stream = lz4Stream(volumeWith(dataOf(DATA_SIZE / 2)));
    const Parsed before(systemOf({ firstFile(), packedFile(stream), lastFile() }));
    const UModelIndex file = cbfsFileNamed(before, "changed");
    // coreboot only makes a buffer of the stated size
    static const size_t sizes[] = { VOLUME_SIZE - 1, VOLUME_SIZE, VOLUME_SIZE + 0x1000 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        const std::string fresh =
            cbfsFile(CBFS_FILE_RAW, "changed", lz4Stream(volumeWith(dataOf(DATA_SIZE / 2, 8))),
                     compression(stream, sizes[i]));
        REQUIRE(aligned(fresh).size() == aligned(packedFile(stream)).size());
        std::vector<std::string> notes;
        const size_t questions = sizes[i] < VOLUME_SIZE ? 1 : 0;
        CHECK(asked(before, replacing(file, fresh, false), notes)
              == std::vector<std::string>(questions, "own-file"));
    }
}

TEST_CASE("The note on new hashes names one under a signature too")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "changed", "data", hashAttribute("data"));
    Parsed before(aligned(firstFile()) + aligned(file) + emptyFile(LARGE_ROOM));
    const UModelIndex index = cbfsFileNamed(before, "changed");
    INTEGRITY_RECORD signature = { };
    signature.offset = before.model.base(index);
    signature.size = before.model.fullSize(index);
    signature.group = 1000;
    signature.mechanism = IntegrityMechanisms::VbootSignature;
    signature.result = IntegrityResults::Valid;
    REQUIRE(before.model.addRecord(index, signature));
    std::vector<std::string> notes;
    CHECK(asked(before, replacing(index, "atad", true), notes) == std::vector<std::string>(1, "broken-hash"));
    CHECK(hasText(notes, "1 hash calculated anew: CBFS file hash"));
}

TEST_CASE("Nothing moves into an empty CBFS file with other bytes in it, or one that has to stay")
{
    const std::string old = packedFile(lzmaStream(volumeWith(dataOf(DATA_SIZE / 2))));
    std::string used = emptyFile(LARGE_ROOM);
    used[LARGE_ROOM / 2] = 'u';
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const std::string empty = i == 0 ? used : emptyFile(LARGE_ROOM);
        Parsed before(systemOf({ firstFile(), old, empty, endOfImage() }));
        const UModelIndex system = firstItem(before.model, Types::CbfsFileSystem);
        const UModelIndex emptyItem = before.model.index(2, 0, system);
        ItemChanges changes = replacing(before.raw('Q'), longData(), true);
        if (i == 1)
            changes.kept.push_back(emptyItem);
        if (i == 2) {
            REFERENCE_RECORD reference = { };
            reference.value = topAddress((UINT32)before.bytes.size(), before.model.base(emptyItem) + 0x100);
            reference.width = sizeof(UINT32);
            reference.encoding = ReferenceEncodings::PhysicalAddress;
            REQUIRE(before.model.addRecord(cbfsFileNamed(before, "first"), reference));
        }
        std::string image;
        const ReplaceResult result = built(before, changes, image);
        CHECK(result.error == ReplaceErrors::NoRoom);
        CHECK(result.index == cbfsFileNamed(before, "changed"));
        CHECK(result.blockedBy == emptyItem);
        CHECK(image.empty());
    }
}

// A packed file that needs more room than it has, and what a refusal says about it
struct RefusedFile {
    std::string attributes;
    std::string extra; // A file at the end
    const char* inTheWay;
};

TEST_CASE("A CBFS file that has to stay says why, and how many bytes it lacks")
{
    const RefusedFile cases[] = {
        { attribute(CBFS_ATTRIBUTE_POSITION, number(0x40)), "",
          "CBFS file changed stays, as its header gives it a place" },
        { attribute(CBFS_ATTRIBUTE_ALIGNMENT, number(0x40)), "",
          "CBFS file changed stays, as its header gives it a place" },
        { attribute(CBFS_ATTRIBUTE_PADDING, "1234"), "",
          "CBFS file changed stays, as its header gives it a place" },
        { "", cbfsFile(CBFS_FILE_RAW, "changed", "2nd"),
          "CBFS file changed stays, as another file has the same name" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string old = packedFile(lzmaStream(volumeWith(dataOf(DATA_SIZE / 2))), cases[i].attributes);
        std::vector<std::string> files = { firstFile(), old, lastFile(), emptyFile(LARGE_ROOM) };
        if (!cases[i].extra.empty())
            files.push_back(cases[i].extra);
        const Parsed before(systemOf(files));
        const ItemChanges changes = replacing(before.raw('Q'), longData(), true);
        std::string image;
        std::vector<BuildLogEntry> log;
        const ReplaceResult result = built(before, changes, image, &log);
        CHECK(result.error == ReplaceErrors::NoRoom);
        CHECK(result.missing > 0);
        CHECK(result.missing % CBFS_FILE_ALIGNMENT == 0);
        const BuildRefusal refusal = refusalOf(before.model, changes, result, log);
        CHECK(str(refusal.tried.text) == str(usprintf("CBFS file changed lacks %Xh bytes", result.missing)));
        CHECK(str(refusal.inTheWay.text) == cases[i].inTheWay);
        CHECK(refusal.inTheWay.index == result.index);
        CHECK(str(refusal.waysOut)
              == str(usprintf("Use new data that needs %Xh bytes less when it is packed", result.missing)));
    }
}

TEST_CASE("A CBFS file whose data isn't packed stays, and grows only where it is")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "changed", std::string(0x60, 'c'));
    const std::string newData(0xA0, 'n');
    const std::string larger = cbfsFile(CBFS_FILE_RAW, "changed", newData);
    const size_t growth = aligned(larger).size() - aligned(file).size();
    REQUIRE(growth == CBFS_FILE_ALIGNMENT);
    const Parsed blocked(systemOf({ firstFile(), file, lastFile(), emptyFile(LARGE_ROOM) }));
    const ItemChanges changes = replacing(cbfsFileNamed(blocked, "changed"), newData, true);
    std::string image;
    std::vector<BuildLogEntry> log;
    const ReplaceResult result = built(blocked, changes, image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.missing == growth);
    CHECK(result.blockedBy == cbfsFileNamed(blocked, "last"));
    const BuildRefusal refusal = refusalOf(blocked.model, changes, result, log);
    CHECK(str(refusal.inTheWay.text) == "CBFS file changed stays, as its data isn't packed and can be used there");
    CHECK(str(refusal.waysOut) == "Use new data that needs 40h bytes less");

    const Parsed before(systemOf({ firstFile(), file, emptyFile(LARGE_ROOM), lastFile() }));
    CHECK(cleanlyBuilt(before, replacing(cbfsFileNamed(before, "changed"), newData, true), log)
          == systemOf({ firstFile(), larger, emptyFile(LARGE_ROOM - growth), lastFile() }));
}

TEST_CASE("A CBFS without an empty file for one that got too large names what is behind it")
{
    const std::string old = packedFile(lzmaStream(volumeWith(dataOf(DATA_SIZE / 2))));
    const Parsed before(systemOf({ firstFile(), old, lastFile(), emptyFile(aligned(old).size() + 0x40) }));
    ItemChanges changes = replacing(before.raw('Q'), longData(), true);
    std::string image;
    std::vector<BuildLogEntry> log;
    const ReplaceResult result = built(before, changes, image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(result.blockedBy == cbfsFileNamed(before, "last"));
    const BuildRefusal refusal = refusalOf(before.model, changes, result, log);
    CHECK(refusal.inTheWay.index == result.blockedBy);
    CHECK(str(refusal.inTheWay.text) == "CBFS file last is behind it, and no empty file has room for all of it");

    // With the user's own reason, there is another way out
    const Parsed roomy(systemOf({ firstFile(), old, lastFile(), emptyFile(LARGE_ROOM) }));
    changes = replacing(roomy.raw('Q'), longData(), true);
    changes.kept.push_back(cbfsFileNamed(roomy, "changed"));
    log.clear();
    const ReplaceResult kept = built(roomy, changes, image, &log);
    CHECK(kept.error == ReplaceErrors::NoRoom);
    const BuildRefusal ownRefusal = refusalOf(roomy.model, changes, kept, log);
    CHECK(str(ownRefusal.inTheWay.text) == "CBFS file changed stays, as it is to be kept in place");
    CHECK(str(ownRefusal.waysOut)
          == str(usprintf("Let go of the item that is kept in place, or use new data that needs %Xh bytes less "
                          "when it is packed",
                          kept.missing)));
}

static const size_t FRONT_START = 0x10000;
static const size_t AMD_START = 0x20000;
static const size_t BEHIND_START = 0x30000;
static const size_t CUT_IMAGE_SIZE = 0x40000;
static const size_t AMD_FILE_HEADER_SIZE = 0x40;

// These files, and one more that fills the rest up to a size
static std::string filledUp(const std::vector<std::string> & files, const size_t size)
{
    const std::string system = systemOf(files);
    const size_t headerSize = cbfsFile(CBFS_FILE_RAW, "filler", "").size();
    REQUIRE(system.size() + headerSize <= size);
    return system + cbfsFile(CBFS_FILE_RAW, "filler", std::string(size - system.size() - headerSize, 'f'));
}

// An AMD image. A file of the CBFS has the attribute given, and in its data the directory of the PSP and what that
// leads to. The bytes behind the data fill the file up to the next one
static std::string imageAround(std::string image, const std::string & attributes, const size_t bytesBehindData,
                               const std::vector<std::string> & front, const std::vector<std::string> & behind)
{
    const std::string data = image.substr(AMD_START, BEHIND_START - AMD_START - bytesBehindData);
    const std::string amdFile =
        cbfsFile(CBFS_FILE_AMD_FIRMWARE, "apu/amdfw", data, attributes) + std::string(bytesBehindData, '\xFF');
    const size_t amdFileStart = BEHIND_START - amdFile.size();
    REQUIRE(amdFileStart % CBFS_FILE_ALIGNMENT == 0);
    image.replace(FRONT_START, amdFileStart - FRONT_START, filledUp(front, amdFileStart - FRONT_START));
    image.replace(amdFileStart, amdFile.size(), amdFile);
    image.replace(BEHIND_START, CUT_IMAGE_SIZE - BEHIND_START, filledUp(behind, CUT_IMAGE_SIZE - BEHIND_START));
    REQUIRE(image.size() == CUT_IMAGE_SIZE);
    return image;
}

static const size_t PSP_FILE_START = 0x24000;
static const std::string PSP_FILE_DATA(0x100, 's');

static std::string pspImage(const std::string & data)
{
    return amdImageWithPspFile(pspFileWithHeader(data, true, true), 0x300);
}

static std::string wholeImage(const std::vector<std::string> & front, const std::vector<std::string> & behind)
{
    return imageAround(pspImage(PSP_FILE_DATA), attribute(FILLER, std::string(0x10, '\0')), 0, front, behind);
}

// The PSP file ends with the bytes behind the data of its CBFS file, so the parser can't keep the file system in
// one piece, and finds the files in front of that one and those behind it as two items
static std::string cutImage(const std::vector<std::string> & front, const std::vector<std::string> & behind)
{
    const std::string pspFile = pspFileWithHeader(PSP_FILE_DATA, false, true);
    return imageAround(amdImageWithPspFile(pspFile, (UINT32)(BEHIND_START - PSP_FILE_START)),
                       attribute(FILLER, std::string(0x10, '\0')), 0x10, front, behind);
}

static std::vector<UModelIndex> systemsIn(const TreeModel & model, const UModelIndex & index)
{
    std::vector<UModelIndex> systems;
    if (model.type(index) == Types::CbfsFileSystem)
        systems.push_back(index);
    for (int i = 0; i < model.rowCount(index); i++) {
        const std::vector<UModelIndex> inside = systemsIn(model, model.index(i, 0, index));
        systems.insert(systems.end(), inside.begin(), inside.end());
    }
    return systems;
}

// A file that packs volumes, with one of its own in it
static std::string packedFileNamed(const std::string & name, const char letter)
{
    const std::string inside =
        ffsFile(letter, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, dataOf(DATA_SIZE / 2)));
    const std::string volume = ffsVolume({ inside }, VOLUME_SIZE);
    const std::string stream = lzmaStream(volume);
    return cbfsFile(CBFS_FILE_RAW, name, stream, compression(stream, VOLUME_SIZE));
}

// The file of the only CBFS that has the data of the PSP in it
static UModelIndex amdFileOf(const Parsed & parsed)
{
    const std::vector<UModelIndex> systems = systemsIn(parsed.model, parsed.model.index(0, 0));
    REQUIRE(systems.size() == 1);
    for (int i = 0; i < parsed.model.rowCount(systems[0]); i++) {
        const UModelIndex file = parsed.model.index(i, 0, systems[0]);
        if (str(parsed.model.text(file)) == "apu/amdfw")
            return file;
    }
    return UModelIndex();
}

TEST_CASE("A CBFS stays in one piece around the file that has all data of the PSP")
{
    const Parsed parsed(wholeImage({ firstFile() }, { lastFile(), emptyFile(LARGE_ROOM) }));
    const UModelIndex file = amdFileOf(parsed);
    REQUIRE(file.isValid());
    CHECK(parsed.model.base(file) == AMD_START - AMD_FILE_HEADER_SIZE);
    CHECK(parsed.model.rowCount(parsed.model.parent(file)) == 6); // With one that fills each side
    std::vector<UINT8> types;
    for (int i = 0; i < parsed.model.rowCount(file); i++)
        types.push_back(parsed.model.type(parsed.model.index(i, 0, file)));
    const std::vector<UINT8> expected = { Types::DirectoryTable, Types::Padding, Types::DirectoryTable,
                                          Types::Padding,        Types::PspFile, Types::Padding };
    CHECK(types == expected);
}

TEST_CASE("A CBFS is cut when the file with the data of the PSP is a packed one")
{
    const std::string packed =
        attribute(CBFS_ATTRIBUTE_COMPRESSION, number(CBFS_COMPRESSION_LZMA) + number(0x20000));
    const Parsed parsed(
        imageAround(pspImage(PSP_FILE_DATA), packed + attribute(FILLER, ""), 0, { firstFile() }, { lastFile() }));
    CHECK(systemsIn(parsed.model, parsed.model.index(0, 0)).size() == 2);
}

TEST_CASE("A CBFS is cut when a directory that no other table names reaches past the data of the file")
{
    static const size_t UNNAMED_START = BEHIND_START - 0x1000;
    static const UINT32 ONE_PAGE = 1; // The size of its region
    std::string image = pspImage(PSP_FILE_DATA);
    const std::string directory =
        amdDirectory(AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>(), ONE_PAGE);
    image.replace(UNNAMED_START, directory.size(), directory);
    const std::string filler = attribute(FILLER, std::string(0x10, '\0'));
    const Parsed whole(imageAround(image, filler, 0, { firstFile() }, { lastFile() }));
    CHECK(systemsIn(whole.model, whole.model.index(0, 0)).size() == 1);
    const Parsed cut(imageAround(image, filler, 0x10, { firstFile() }, { lastFile() }));
    CHECK(systemsIn(cut.model, cut.model.index(0, 0)).size() == 2);
}

// The CBFS file with the data of the PSP has their hash. The PSP file is of a kind without a signature
static std::string hashedPspImage(const char letter)
{
    const std::string image = amdImageWithPspFile(std::string(0x300, letter), 0x300);
    const std::string hash = hashAttribute(image.substr(AMD_START, BEHIND_START - AMD_START));
    return imageAround(image, hash + attribute(FILLER, std::string(0x24, '\0')), 0, { firstFile() },
                       { lastFile() });
}

TEST_CASE("The hash of the CBFS file with the data of the PSP follows a change in them")
{
    const Parsed before(hashedPspImage('s'));
    const UModelIndex file = amdFileOf(before);
    CHECK_FALSE(hasText(before.messages, "Hash of the CBFS file is invalid"));
    std::vector<BuildLogEntry> log;
    const ItemChanges changes = replacing(before.model.index(4, 0, file), std::string(0x300, 'S'), true);
    CHECK(cleanlyBuilt(before, changes, log) == hashedPspImage('S'));
}

TEST_CASE("A packed CBFS file without room moves past the file with the data of the PSP")
{
    const std::string old = packedFileNamed("changed", 'Q');
    const Parsed before(wholeImage({ firstFile(), old }, { lastFile(), emptyFile(LARGE_ROOM) }));
    std::vector<BuildLogEntry> log;
    const ItemChanges changes = replacing(before.raw('Q'), longData(), true);
    const Parsed after(cleanlyBuilt(before, changes, log));
    const std::string file = packedFile(streamIn(after));
    CHECK(textOf(after.bytes)
          == wholeImage({ firstFile(), emptyFile(aligned(old).size()) },
                        { lastFile(), file, emptyFile(LARGE_ROOM - aligned(file).size()) }));
    CHECK(textsOf(BuildResults::Moved, log).size() == 1);
}

TEST_CASE("The parts of a CBFS that other items cut are those that its files lead to")
{
    const Parsed parsed(cutImage({ firstFile() }, { lastFile(), emptyFile(LARGE_ROOM) }));
    const std::vector<UModelIndex> systems = systemsIn(parsed.model, parsed.model.index(0, 0));
    REQUIRE(systems.size() == 2);
    for (size_t i = 0; i < systems.size(); i++)
        CHECK(cbfsPartsOf(&parsed.model, systems[i]) == systems);

    // Without the file between them, they are two file systems
    std::string image = textOf(parsed.bytes);
    image[AMD_START - AMD_FILE_HEADER_SIZE] = 'X';
    const Parsed separate(image);
    const std::vector<UModelIndex> alone = systemsIn(separate.model, separate.model.index(0, 0));
    REQUIRE(alone.size() == 2);
    for (size_t i = 0; i < alone.size(); i++)
        CHECK(cbfsPartsOf(&separate.model, alone[i]) == std::vector<UModelIndex>(1, alone[i]));
}

TEST_CASE("A packed CBFS file without room moves past the items that cut its file system")
{
    const std::string old = packedFileNamed("changed", 'Q');
    const size_t oldSize = aligned(old).size();
    const std::vector<std::string> full = { firstFile(), old };
    const std::vector<std::string> roomy = { lastFile(), emptyFile(LARGE_ROOM) };
    static const char* const targets[] = { "30000h", "10000h" };
    // In both directions
    const std::string images[] = { cutImage(full, roomy), cutImage(roomy, full) };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        const Parsed before(images[i]);
        std::vector<BuildLogEntry> log;
        const ItemChanges changes = replacing(before.raw('Q'), longData(), true);
        const Parsed after(cleanlyBuilt(before, changes, log));
        const std::string file = packedFile(streamIn(after));
        const std::vector<std::string> left = { firstFile(), emptyFile(oldSize) };
        const std::vector<std::string> taken = { lastFile(), file, emptyFile(LARGE_ROOM - aligned(file).size()) };
        const std::string expected[] = { cutImage(left, taken), cutImage(taken, left) };
        CHECK(textOf(after.bytes) == expected[i]);
        const UINT32 offset = (UINT32)aligned(lastFile()).size();
        CHECK(textsOf(BuildResults::Moved, log)
              == std::vector<std::string>(
                  1, str(usprintf("Moved from 40h to %Xh of the part at %s", offset, targets[i]))));
    }
}

static const UINT32 MAP_START = 0x1000;

// With a flash map that has COREBOOT from the first file up to this place, and another area behind it
static std::string withAreas(std::string image, const UINT32 end)
{
    const std::vector<FlashArea> areas = { { MAP_START, 0x1000, "FMAP" },
                                           { FRONT_START, end - (UINT32)FRONT_START, "COREBOOT" },
                                           { end, (UINT32)CUT_IMAGE_SIZE - end, "RW_LEGACY" } };
    const std::string map = flashMapOf(areas, (UINT32)CUT_IMAGE_SIZE);
    return image.replace(MAP_START, map.size(), map);
}

TEST_CASE("A packed CBFS file never moves into the area behind its own")
{
    static const UINT32 AREA_END = 0x38000;
    const std::string old = packedFileNamed("changed", 'Q');
    const std::string rest = filledUp({ lastFile() }, AREA_END - BEHIND_START);
    const std::string next = systemOf({ emptyFile(LARGE_ROOM), lastFile() });
    const std::string cut = cutImage({ firstFile(), old }, { rest, next });
    const std::string whole = withAreas(cut, AREA_END);
    const Parsed before(whole);
    const std::vector<UModelIndex> systems = systemsIn(before.model, before.model.index(0, 0));
    REQUIRE(systems.size() == 3);
    CHECK(str(before.model.text(systems[1])) == "COREBOOT");
    CHECK(str(before.model.text(systems[2])) == "RW_LEGACY");
    CHECK(cbfsPartsOf(&before.model, systems[0]) == std::vector<UModelIndex>(systems.begin(), systems.end() - 1));
    CHECK(cbfsPartsOf(&before.model, systems[2]) == std::vector<UModelIndex>(1, systems[2]));

    std::string image;
    std::vector<BuildLogEntry> log;
    const ItemChanges changes = replacing(before.raw('Q'), longData(), true);
    const ReplaceResult result = built(before, changes, image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(image.empty());
    const std::string reason = str(refusalOf(before.model, changes, result, log).inTheWay.text);
    CHECK(reason.find("no empty file has room for all of it") != std::string::npos);

    // Without the map, all of it is one file system
    const Parsed together(cut);
    CHECK(built(together, replacing(together.raw('Q'), longData(), true), image).error == ReplaceErrors::None);
}

TEST_CASE("A CBFS file has no namesake in another area")
{
    static const UINT32 AREA_END = 0x38000;
    const std::string old = packedFileNamed("changed", 'Q');
    const std::string rest = filledUp({ emptyFile(LARGE_ROOM) }, AREA_END - BEHIND_START);
    const Parsed before(withAreas(
        cutImage({ firstFile(), old }, { rest, cbfsFile(CBFS_FILE_RAW, "changed", "other") }), AREA_END));
    std::vector<BuildLogEntry> log;
    const Parsed after(cleanlyBuilt(before, replacing(before.raw('Q'), longData(), true), log));
    CHECK(textOf(after.model.body(after.raw('Q'))) == longData());
    CHECK(textsOf(BuildResults::Moved, log).size() == 1);
}

TEST_CASE("Two CBFS files can move into one empty file of another part, as long as both have room")
{
    const std::vector<std::string> front = { packedFileNamed("one", 'Q'), firstFile(), packedFileNamed("two", 'R'),
                                             lastFile() };
    const size_t rooms[] = { 2 * LARGE_ROOM, 0xC00 };
    for (size_t i = 0; i < sizeof(rooms) / sizeof(rooms[0]); i++) {
        CAPTURE(rooms[i]);
        const Parsed before(cutImage(front, { emptyFile(rooms[i]) }));
        const ItemChanges changes =
            together(replacing(before.raw('Q'), longData(), true), replacing(before.raw('R'), longData(), true));
        if (i == 0) {
            std::vector<BuildLogEntry> log;
            const Parsed after(cleanlyBuilt(before, changes, log));
            CHECK(after.model.base(cbfsFileNamed(after, "first"))
                  == before.model.base(cbfsFileNamed(before, "first")));
            CHECK(textsOf(BuildResults::Moved, log).size() == 2);
            CHECK(textOf(after.model.body(after.raw('Q'))) == longData());
            CHECK(textOf(after.model.body(after.raw('R'))) == longData());
            continue;
        }
        std::string image;
        const ReplaceResult result = built(before, changes, image);
        CHECK(result.error == ReplaceErrors::NoRoom);
        CHECK(result.missing > 0);
        CHECK(image.empty());
    }
}

TEST_CASE("A part of a CBFS with a change of its own keeps its room, and the other file goes on or is refused")
{
    // The file behind the cut grows into the empty file that the first one would take
    const std::vector<std::string> front = { packedFileNamed("one", 'Q'), firstFile() };
    const std::vector<std::string> behind = { packedFileNamed("two", 'R'), emptyFile(0xA00), lastFile() };
    const Parsed before(cutImage(front, behind));
    const ItemChanges changes =
        together(replacing(before.raw('Q'), longData(), true), replacing(before.raw('R'), longData(), true));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ReplaceResult result = built(before, changes, image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    const Parsed alone(cleanlyBuilt(before, replacing(before.raw('Q'), longData(), true), log));
    CHECK(textOf(alone.model.body(alone.raw('Q'))) == longData());
}

TEST_CASE("A CBFS file whose name comes twice stays, also when the other one is in another part")
{
    const Parsed before(cutImage({ packedFileNamed("twice", 'Q'), firstFile() },
                                 { cbfsFile(CBFS_FILE_RAW, "twice", "2nd"), emptyFile(LARGE_ROOM) }));
    std::string image;
    std::vector<BuildLogEntry> log;
    const ItemChanges changes = replacing(before.raw('Q'), longData(), true);
    const ReplaceResult result = built(before, changes, image, &log);
    CHECK(result.error == ReplaceErrors::NoRoom);
    CHECK(str(refusalOf(before.model, changes, result, log).inTheWay.text)
          == "CBFS file twice stays, as another file has the same name");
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

static size_t numberAt(const std::string & bytes, const size_t offset)
{
    size_t value = 0;
    for (size_t i = 0; i < sizeof(UINT32); i++)
        value = (value << 8) | (UINT8)bytes[offset + i];
    return value;
}

// The headers that coreboot goes through from a place in the image on, without those of empty files
static std::string headersFrom(const std::string & image, const size_t start)
{
    std::string headers;
    size_t offset = start;
    while (image.compare(offset, 8, "LARCHIVE") == 0) {
        const size_t dataSize = numberAt(image, offset + 8);
        const size_t type = numberAt(image, offset + 12);
        const size_t headerSize = numberAt(image, offset + 20);
        if (type != CBFS_FILE_EMPTY && type != CBFS_FILE_DELETED)
            headers += image.substr(offset, headerSize);
        const size_t size = headerSize + dataSize;
        offset += (size + CBFS_FILE_ALIGNMENT - 1) / CBFS_FILE_ALIGNMENT * CBFS_FILE_ALIGNMENT;
    }
    return headers;
}

// A file with the hash over the headers of all, whatever it is so far
static std::string holderOfHash()
{
    return cbfsFile(CBFS_FILE_BOOT_BLOCK, "holder", std::string(0x40, 'h') + headersHash(""));
}

static size_t placeOfHash(const std::string & image)
{
    const std::string signature = headersHash("").substr(0, sizeof(CBFS_HEADERS_HASH().Signature));
    const size_t place = image.find(signature);
    REQUIRE(place != std::string::npos);
    return place;
}

// The same image with the hash that it needs
static std::string withRightHash(std::string image, const size_t start = 0)
{
    const std::string hash = headersHash(headersFrom(image, start));
    return image.replace(placeOfHash(image), hash.size(), hash);
}

TEST_CASE("The hash over the headers of CBFS files goes over those of the new image")
{
    const std::string old = hashedFile(lzmaStream(volumeWith(dataOf(DATA_SIZE / 2))));
    const size_t oldSize = aligned(old).size();
    const Parsed before(
        withRightHash(systemOf({ old, firstFile(), lastFile(), emptyFile(LARGE_ROOM), holderOfHash() })));
    REQUIRE(before.messages.empty());
    std::vector<BuildLogEntry> log;
    const Parsed after(cleanlyBuilt(before, replacing(before.raw('Q'), longData(), true), log));
    const std::string file = hashedFile(streamIn(after));
    CHECK(textOf(after.bytes)
          == withRightHash(systemOf({ emptyFile(oldSize), firstFile(), lastFile(), file,
                                      emptyFile(LARGE_ROOM - aligned(file).size()), holderOfHash() })));
    CHECK(textsOf(BuildResults::Renewed, log).size() >= 1);
}

TEST_CASE("The hash over the headers follows a CBFS file that leaves, and one that comes")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "changed", "data");
    const std::string empty = emptyFile(aligned(file).size());
    const std::string with = withRightHash(systemOf({ firstFile(), file, lastFile(), holderOfHash() }));
    const std::string without = withRightHash(systemOf({ firstFile(), empty, lastFile(), holderOfHash() }));
    std::vector<BuildLogEntry> log;
    const Parsed first(with);
    CHECK(cleanlyBuilt(first, replacing(cbfsFileNamed(first, "changed"), empty, false), log) == without);
    const Parsed second(without);
    const UModelIndex emptyItem = second.model.index(1, 0, firstItem(second.model, Types::CbfsFileSystem));
    CHECK(cleanlyBuilt(second, replacing(emptyItem, aligned(file), false), log) == with);
}

TEST_CASE("The hash over the headers follows a CBFS file into another part")
{
    const std::string old = packedFileNamed("changed", 'Q');
    const Parsed before(withRightHash(
        cutImage({ emptyFile(0x40), old, firstFile() }, { lastFile(), emptyFile(LARGE_ROOM), holderOfHash() }),
        FRONT_START));
    REQUIRE(before.messages.empty());
    std::vector<BuildLogEntry> log;
    const std::string image = cleanlyBuilt(before, replacing(before.raw('Q'), longData(), true), log);
    CHECK(image == withRightHash(image, FRONT_START));
    CHECK(image.substr(placeOfHash(image)) != textOf(before.bytes).substr(placeOfHash(textOf(before.bytes))));
    CHECK(textsOf(BuildResults::Moved, log).size() == 1);
}

TEST_CASE("The hash of the flash map follows a change in the map")
{
    static const size_t FILES_START = 0x200;
    const std::vector<FlashArea> areas = { { 0, FILES_START, "FMAP" }, { FILES_START, 0x1000, "COREBOOT" } };
    const std::string map = flashMapOf(areas, 0x2000);
    std::string newMap = map;
    newMap[map.size() - 2] = COREBOOT_FLASH_AREA_STATIC;
    std::string images[2];
    for (size_t i = 0; i < 2; i++) {
        const std::string & held = i == 0 ? map : newMap;
        const std::string holder = cbfsFile(CBFS_FILE_BOOT_BLOCK, "holder", headersHash("") + sha256Of(held));
        const std::string files = systemOf({ firstFile(), holder, emptyFile(0x1E00) });
        images[i] = withRightHash(padTo(held, FILES_START, '\xFF') + files, FILES_START);
    }
    const Parsed before(images[0]);
    REQUIRE(before.messages.empty());
    const UModelIndex mapItem = firstItem(before.model, Types::CorebootFlashMap);
    REQUIRE(mapItem.isValid());
    std::vector<BuildLogEntry> log;
    CHECK(cleanlyBuilt(before, replacing(mapItem, newMap, false), log) == images[1]);
    CHECK(textsOf(BuildResults::Renewed, log).size() == 1);
}

TEST_CASE("A wrong hash over the headers of CBFS files stays, and one under a signature asks")
{
    const std::string old = packedFileNamed("changed", 'Q');
    const std::string files = systemOf({ firstFile(), old, lastFile(), emptyFile(LARGE_ROOM), holderOfHash() });
    const size_t hashSize = headersHash("").size();
    std::vector<BuildLogEntry> log;
    const Parsed wrong(files);
    REQUIRE(wrong.messages.size() == 1);
    const std::string stillWrong = cleanlyBuilt(wrong, replacing(wrong.raw('Q'), longData(), true), log);
    CHECK(stillWrong.substr(placeOfHash(stillWrong), hashSize) == headersHash(""));

    // Signed bytes that end behind the hash, and others that end in front of it
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        Parsed before(withRightHash(files));
        const UModelIndex holder = cbfsFileNamed(before, "holder");
        const UINT32 start = before.model.base(holder);
        const std::string oldImage = textOf(before.bytes);
        INTEGRITY_RECORD signature = { };
        signature.offset = start;
        signature.size = (UINT32)placeOfHash(oldImage) - start;
        if (i == 0)
            signature.size += (UINT32)hashSize;
        signature.group = 1000;
        signature.mechanism = IntegrityMechanisms::AcmSignature;
        signature.result = IntegrityResults::Valid;
        REQUIRE(before.model.addRecord(holder, signature));
        const ItemChanges changes = replacing(before.raw('Q'), longData(), true);
        std::string image;
        REQUIRE(built(before, changes, image, &log).error == ReplaceErrors::None);
        if (i == 1) {
            CHECK(image == withRightHash(image));
            continue;
        }
        CHECK(image.substr(placeOfHash(image), hashSize) == oldImage.substr(placeOfHash(oldImage), hashSize));
        const Parsed after(image);
        const BuildOutcome outcome = judgeBuild(before.image(), after.image(), changes, log);
        bool asksForHash = false;
        for (size_t k = 0; k < outcome.questions.size(); k++) {
            const std::vector<OutcomeLine> & items = outcome.questions[k].items;
            for (size_t j = 0; j < items.size(); j++)
                asksForHash = asksForHash || str(items[j].text).find("CBFS headers hash") != std::string::npos;
        }
        CHECK(asksForHash);
    }
}

TEST_SUITE_END();

}
