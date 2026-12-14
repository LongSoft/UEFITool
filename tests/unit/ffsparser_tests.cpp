/* ffsparser_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Small FFS images built in the test, parsed with and without the brute-force mode.
 */

#include <string>
#include <vector>

#include "unit_tests.h"
#include "../../common/bytereader.h"
#include "../../common/ffs.h"
#include "../../common/ffsparser.h"
#include "../../common/ffsreport.h"
#include "../../common/parserinvariants.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"

static void put(std::string & bytes, const size_t offset, const UINT64 value, const size_t size)
{
    for (size_t i = 0; i < size; i++)
        bytes[offset + i] = (char)((value >> (8 * i)) & 0xFF);
}

static UByteArray toBytes(const std::string & bytes)
{
    return UByteArray(bytes.data(), (int)bytes.size());
}

static std::string ffsSection(const UINT8 type, const std::string & body)
{
    std::string section(4, '\0');
    put(section, 0, 4 + body.size(), 3);
    section[3] = (char)type;
    return section + body;
}

// A file with the given 16 GUID bytes, a valid header checksum, no data checksum, and the state of a valid
// file for erase polarity 1
static std::string ffsFileWithGuid(const std::string & guid, const UINT8 type, const std::string & body)
{
    std::string header(24, '\0');
    header.replace(0, 16, guid.substr(0, 16));
    header[18] = (char)type;
    put(header, 20, 24 + body.size(), 3);
    UINT8 sum = 0;
    for (size_t i = 0; i < header.size(); i++)
        sum = (UINT8)(sum + (UINT8)header[i]);
    header[16] = (char)(0x100 - sum);
    header[17] = (char)0xAA;
    header[23] = (char)0xF8;
    return header + body;
}

// A file with a GUID of 16 copies of one byte
static std::string ffsFile(const UINT8 guidByte, const UINT8 type, const std::string & body)
{
    return ffsFileWithGuid(std::string(16, (char)guidByte), type, body);
}

// An FFSv2 volume of erase polarity 1 with one block, holding the files at 8-byte steps
static std::string ffsVolume(const std::vector<std::string> & files)
{
    std::string body;
    for (size_t i = 0; i < files.size(); i++)
        body += files[i] + std::string((8 - files[i].size() % 8) % 8, '\xFF');
    const size_t size = (0x48 + body.size() + 0x40 + 0xFF) & ~(size_t)0xFF;

    std::string header(0x48, '\0');
    const UINT8 ffs2Guid[16] = { 0x78, 0xE5, 0x8C, 0x8C, 0x3D, 0x8A, 0x1C, 0x4F,
                                 0x99, 0x35, 0x89, 0x61, 0x85, 0xC3, 0x2D, 0xD3 };
    for (size_t i = 0; i < 16; i++)
        header[0x10 + i] = (char)ffs2Guid[i];
    put(header, 0x20, size, 8);
    header.replace(0x28, 4, "_FVH");
    put(header, 0x2C, 0x0004FEFF, 4);
    put(header, 0x30, 0x48, 2);
    header[0x37] = 2;
    put(header, 0x38, 1, 4);
    put(header, 0x3C, size, 4);
    UINT16 sum = 0;
    for (size_t i = 0; i < header.size(); i += 2)
        sum = (UINT16)(sum + (UINT8)header[i] + ((UINT8)header[i + 1] << 8));
    put(header, 0x32, (UINT16)(0x10000 - sum), 2);
    return header + body + std::string(size - 0x48 - body.size(), '\xFF');
}

static int countItems(const TreeModel & model, const UINT8 type, const UModelIndex & index = UModelIndex())
{
    int count = index.isValid() && model.type(index) == type ? 1 : 0;
    for (int i = 0; i < model.rowCount(index); i++)
        count += countItems(model, type, model.index(i, 0, index));
    return count;
}

static bool hasMessage(const FfsParser & parser, const std::string & text)
{
    const std::vector<std::pair<UString, UModelIndex>> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        if (str(messages[i].first).find(text) != std::string::npos)
            return true;
    return false;
}

// The first item of a type in tree order, or an invalid index
static UModelIndex firstItem(const TreeModel & model, const UINT8 type, const UModelIndex & index = UModelIndex())
{
    if (index.isValid() && model.type(index) == type)
        return index;
    for (int i = 0; i < model.rowCount(index); i++) {
        const UModelIndex found = firstItem(model, type, model.index(i, 0, index));
        if (found.isValid())
            return found;
    }
    return UModelIndex();
}

TEST_CASE("A raw file holding a TE image keeps its file facts beside the TE facts")
{
    std::string te(40, '\0');
    put(te, 0, 0x5A56, 2);
    put(te, 2, 0x8664, 2);
    te[4] = 1;
    te[5] = 0x0B;
    put(te, 6, 0x200, 2);
    put(te, 8, 0x1000, 4);
    put(te, 12, 0x1000, 4);
    put(te, 16, 0xFFF00000, 8);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x31, EFI_FV_FILETYPE_RAW, te + std::string(32, 'c')));
    files.push_back(ffsFile(0x32, EFI_FV_FILETYPE_RAW, std::string(32, '\x11')));
    const UByteArray image = toBytes(ffsVolume(files));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 2);
    const UModelIndex teFile = model.index(0, 0, volume);
    const UModelIndex plainFile = model.index(1, 0, volume);

    FILE_RECORD fileRecord;
    REQUIRE(model.record(teFile, fileRecord));
    CHECK(fileRecord.guid.Data1 == 0x31313131);
    TE_IMAGE_SECTION_RECORD teRecord;
    REQUIRE(model.record(teFile, teRecord));
    CHECK(teRecord.originalImageBase == 0xFFF00000);
    // A raw file whose body is no TE image keeps no TE record from the probe
    CHECK(model.records(plainFile).size() == 1);
    CHECK(model.records(plainFile, RecordKinds::File).size() == 1);
}

TEST_CASE("A volume cut short by the end of the image holds one cut record")
{
    const std::string volume = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(16, 'r')))));
    const UByteArray image = toBytes(volume.substr(0, volume.size() - 0x20));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volumeIndex = firstItem(model, Types::Volume);
    REQUIRE(volumeIndex.isValid());
    CHECK(model.records(volumeIndex, RecordKinds::VolumeCut).size() == 1);
    VOLUME_CUT_RECORD cutRecord;
    REQUIRE(model.record(volumeIndex, cutRecord));
    CHECK(cutRecord.cutSize == 0x20);
}

TEST_CASE("A volume records the GUIDs its pad files use, with their counts")
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x22, EFI_FV_FILETYPE_PAD, std::string()));
    files.push_back(ffsFile(0x33, EFI_FV_FILETYPE_RAW, std::string(8, 'r')));
    files.push_back(ffsFile(0x11, EFI_FV_FILETYPE_PAD, std::string()));
    files.push_back(ffsFile(0x22, EFI_FV_FILETYPE_PAD, std::string()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    const std::vector<ItemRecord> pads = model.records(firstItem(model, Types::Volume), RecordKinds::PadFileGuid);
    REQUIRE(pads.size() == 2);
    PAD_FILE_GUID_RECORD first, second;
    REQUIRE(ByteReader(pads[0].data).read(0, first));
    REQUIRE(ByteReader(pads[1].data).read(0, second));
    CHECK(first.guid.Data1 == 0x22222222);
    CHECK(first.count == 2);
    CHECK(second.guid.Data1 == 0x11111111);
    CHECK(second.count == 1);

    TreeModel plainModel;
    FfsParser plainParser(&plainModel);
    const UByteArray plain = toBytes(ffsVolume(std::vector<std::string>(1, files[1])));
    REQUIRE(plainParser.parse(plain) == U_SUCCESS);
    CHECK(plainModel.records(firstItem(plainModel, Types::Volume), RecordKinds::PadFileGuid).empty());
}

TEST_CASE("A volume with more pad file GUIDs than it keeps records the first ones in order and says so")
{
    std::vector<std::string> files;
    for (UINT32 i = 0; i < MAX_PAD_FILE_GUID_RECORDS + 10; i++) {
        std::string guid(16, '\x5A');
        put(guid, 0, i, 4);
        files.push_back(ffsFileWithGuid(guid, EFI_FV_FILETYPE_PAD, std::string()));
    }
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    const std::vector<ItemRecord> kept = model.records(firstItem(model, Types::Volume), RecordKinds::PadFileGuid);
    REQUIRE(kept.size() == MAX_PAD_FILE_GUID_RECORDS);
    for (size_t i = 0; i < kept.size(); i++) {
        PAD_FILE_GUID_RECORD padFileGuidRecord;
        REQUIRE(ByteReader(kept[i].data).read(0, padFileGuidRecord));
        CHECK(padFileGuidRecord.guid.Data1 == (UINT32)i);
        CHECK(padFileGuidRecord.count == 1);
    }
    CHECK(hasMessage(parser, "pad file GUIDs"));
}

TEST_CASE("A file whose last section is padded to 4 bytes says so")
{
    const std::string fiveBytes = ffsSection(EFI_SECTION_RAW, std::string(1, 'p'));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, fiveBytes + std::string(3, '\0')));
    files.push_back(ffsFile(0x52, EFI_FV_FILETYPE_FREEFORM, fiveBytes));
    files.push_back(ffsFile(0x53, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(4, 'q'))));
    files.push_back(ffsFile(0x54, EFI_FV_FILETYPE_FREEFORM, fiveBytes + std::string(2, '\0')));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 4);

    const UModelIndex padded = model.index(0, 0, volume);
    CHECK(model.records(padded, RecordKinds::LastSectionPadding).size() == 1);
    LAST_SECTION_PADDING_RECORD padding = { };
    REQUIRE(model.record(padded, padding));
    CHECK(padding.alignment == 4);
    // A last section that ends its file, or ends on a 4-byte boundary, shows nothing about padding
    CHECK(model.records(model.index(1, 0, volume), RecordKinds::LastSectionPadding).empty());
    CHECK(model.records(model.index(2, 0, volume), RecordKinds::LastSectionPadding).empty());
    // Bytes after the last section that the end of the file cuts short of a 4-byte boundary aren't that padding
    CHECK(model.records(model.index(3, 0, volume), RecordKinds::LastSectionPadding).empty());
}

TEST_CASE("The brute-force search finds a volume inside an unknown section, and only with the mode on")
{
    // Section type 30h is unknown, so the section is a leaf the normal parse leaves alone
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel normalModel;
    FfsParser normal(&normalModel);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    CHECK(countItems(normalModel, Types::Volume) == 1);
    CHECK_FALSE(hasMessage(normal, "brute-force search found"));

    TreeModel bfModel;
    FfsParser bf(&bfModel);
    bf.setBruteForce(true);
    REQUIRE(bf.parse(image) == U_SUCCESS);
    CHECK(countItems(bfModel, Types::Volume) == 2);
    CHECK(countItems(bfModel, Types::File) == 2);
    CHECK(hasMessage(bf, "brute-force search found"));
    CHECK(ParserInvariants(&bfModel).verify(image).empty());

    // The volume found was parsed over once, in hundredths of the leaf's size, and no detector ran out
    CHECK(normal.getBruteForceWork().empty());
    const std::vector<std::pair<UString, UINT32>> work = bf.getBruteForceWork();
    REQUIRE(work.size() == 10);
    CHECK(str(work[0].first) == "volumes and stores");
    CHECK(work[0].second == 100 * inner.size() / (16 + inner.size()));
    for (size_t i = 0; i < work.size(); i++)
        CHECK(work[i].second < 6400);
}

// The brute-force search only adds items below leaves, so the items of the normal parse keep their rows
static bool sameFixedFlags(const TreeModel & normalModel, const UModelIndex & normalIndex,
                           const TreeModel & bfModel, const UModelIndex & bfIndex)
{
    if (normalIndex.isValid() && normalModel.fixed(normalIndex) != bfModel.fixed(bfIndex))
        return false;
    for (int i = 0; i < normalModel.rowCount(normalIndex); i++)
        if (!sameFixedFlags(normalModel, normalModel.index(i, 0, normalIndex), bfModel,
                            bfModel.index(i, 0, bfIndex)))
            return false;
    return true;
}

TEST_CASE("The brute-force search leaves the fixed flags of the normal items alone")
{
    // The padding before the find is fixed, which would fix the section and everything above it
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel normalModel;
    FfsParser normal(&normalModel);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    TreeModel bfModel;
    FfsParser bf(&bfModel);
    bf.setBruteForce(true);
    REQUIRE(bf.parse(image) == U_SUCCESS);
    REQUIRE(countItems(bfModel, Types::Volume) == 2);
    CHECK(sameFixedFlags(normalModel, UModelIndex(), bfModel, UModelIndex()));
}

TEST_CASE("The brute-force search skips a volume header whose checksum is wrong")
{
    // Drivers carry volume header templates they fill in at run time, with a checksum that doesn't match
    std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    inner[0x32] = (char)(inner[0x32] ^ 0x01);
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel bfModel;
    FfsParser bf(&bfModel);
    bf.setBruteForce(true);
    REQUIRE(bf.parse(image) == U_SUCCESS);
    CHECK(countItems(bfModel, Types::Volume) == 1);
    // The file in the skipped volume is found on its own, as files outside volumes are
    CHECK(countItems(bfModel, Types::File) == 2);
}

struct ProgressCall {
    UINT8 phase;
    UINT64 done;
    UINT64 total;
};

struct ProgressLog {
    std::vector<ProgressCall> calls;
    bool stopInBruteForce;
};

static bool recordProgress(void* context, const UINT8 phase, const UINT64 done, const UINT64 total)
{
    ProgressLog* log = static_cast<ProgressLog*>(context);
    const ProgressCall call = { phase, done, total };
    log->calls.push_back(call);
    return !(log->stopInBruteForce && phase == FfsParser::ParsePhaseBruteForce);
}

static int countPhase(const ProgressLog & log, const UINT8 phase)
{
    int count = 0;
    for (size_t i = 0; i < log.calls.size(); i++)
        count += log.calls[i].phase == phase ? 1 : 0;
    return count;
}

TEST_CASE("Progress phases come in order and done never exceeds total")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    ProgressLog log = { std::vector<ProgressCall>(), false };
    parser.setProgressCallback(recordProgress, &log);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE_FALSE(log.calls.empty());
    CHECK(log.calls.front().phase == FfsParser::ParsePhaseFirstPass);
    CHECK(log.calls.back().phase == FfsParser::ParsePhaseTreeCheck);
    CHECK(countPhase(log, FfsParser::ParsePhaseBruteForce) > 0);
    for (size_t i = 0; i < log.calls.size(); i++) {
        CHECK(log.calls[i].done <= log.calls[i].total);
        if (i > 0)
            CHECK(log.calls[i - 1].phase <= log.calls[i].phase);
    }
}

TEST_CASE("Stopping in the brute-force phase keeps a valid tree")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    ProgressLog log = { std::vector<ProgressCall>(), true };
    parser.setProgressCallback(recordProgress, &log);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    // The search stops at its first report, and the tree check still runs
    CHECK(countPhase(log, FfsParser::ParsePhaseBruteForce) == 1);
    CHECK(countPhase(log, FfsParser::ParsePhaseTreeCheck) > 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Stopping in the middle of a leaf keeps the finds before it and a valid tree")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    // A leaf reports progress every 10000h bytes searched, so the first report, which stops the search, comes
    // after the first volume and before the second, which a search that went on would find too
    const std::string data = std::string(16, 'j') + inner + std::string(0x10000, 'j') + inner;
    const UByteArray image = toBytes(
        ffsVolume(std::vector<std::string>(1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, data)))));

    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    ProgressLog log = { std::vector<ProgressCall>(), true };
    parser.setProgressCallback(recordProgress, &log);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Volume) == 2);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A parse without a callback is the same as one with it")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel plainModel;
    FfsParser plain(&plainModel);
    plain.setBruteForce(true);
    REQUIRE(plain.parse(image) == U_SUCCESS);
    TreeModel reportedModel;
    FfsParser reported(&reportedModel);
    reported.setBruteForce(true);
    ProgressLog log = { std::vector<ProgressCall>(), false };
    reported.setProgressCallback(recordProgress, &log);
    REQUIRE(reported.parse(image) == U_SUCCESS);
    CHECK(countItems(plainModel, Types::Volume) == countItems(reportedModel, Types::Volume));
    CHECK(countItems(plainModel, Types::File) == countItems(reportedModel, Types::File));
}

TEST_CASE("The brute-force search lists each find once, and only the item a search found")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel normalModel;
    FfsParser normal(&normalModel);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    CHECK(normal.getBruteForceFinds().empty());

    // The volume is listed, and the file in it is not, as it opens from the volume
    TreeModel bfModel;
    FfsParser bf(&bfModel);
    bf.setBruteForce(true);
    REQUIRE(bf.parse(image) == U_SUCCESS);
    const std::vector<UModelIndex> finds = bf.getBruteForceFinds();
    REQUIRE(finds.size() == 1);
    CHECK(bfModel.type(finds[0]) == Types::Volume);
}

static bool reportHas(const std::vector<UString> & report, const std::string & text)
{
    for (size_t i = 0; i < report.size(); i++)
        if (str(report[i]).find(text) != std::string::npos)
            return true;
    return false;
}

TEST_CASE("The report lists brute-force finds after the tree, with the item each was found in")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    FfsReport report(&model);
    CHECK_FALSE(reportHas(report.generate(), "Items found by brute-force search"));
    const std::vector<UString> lines = report.generate(parser.getBruteForceFinds());
    CHECK(reportHas(lines, "Items found by brute-force search"));
    // The found volume sits in the unknown section of the outer file
    const std::vector<UModelIndex> finds = parser.getBruteForceFinds();
    REQUIRE(finds.size() == 1);
    CHECK(reportHas(lines, " | found in " + str(model.name(finds[0].parent()))));
}

// A brute-force search on an unknown section that holds two files after three bytes, the second one at the given
// offset past the end of the first
static void bruteForceTwoFiles(const size_t gap, FfsParser & parser, UByteArray & image)
{
    const std::string first =
        ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(36, 'x')));
    const std::string second =
        ffsFile(0x33, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(36, 'y')));
    const std::string body = std::string(3, 'j') + first + std::string(gap, 'k') + second + std::string(5, 'z');
    image = toBytes(
        ffsVolume(std::vector<std::string>(1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, body)))));
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
}

TEST_CASE("The brute-force search counts the steps between files from the first file of a run")
{
    // The first file is 40h bytes long, at an offset that is not a multiple of 4. The next one right after it is
    // on its run's 8-byte step, and the one a byte further is only on a step counted from the start of the data
    for (size_t gap = 0; gap < 2; gap++) {
        TreeModel model;
        FfsParser parser(&model);
        UByteArray image;
        bruteForceTwoFiles(gap, parser, image);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::File) == 3);
        CHECK(parser.getBruteForceFinds().size() == 2);
    }
}
