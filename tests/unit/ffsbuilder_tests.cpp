/* ffsbuilder_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Images built again from the items of their trees.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "image_helpers.h"
#include "unit_tests.h"
#include "../../common/compression/tiano.h"
#include "../../common/ffsbuilder.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/parserinvariants.h"
#include "../../common/records.h"
#include "../../common/third-party/zlib/zlib.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"
#include "../../common/utility.h"

namespace {

// Where the first file of a volume starts, right behind the header
static const UINT32 FIRST_FILE = 0x48;

// An item with a header of 4 bytes 'H' and the body given, of a type whose fields the builder doesn't know
static UModelIndex addItem(TreeModel & model, const UINT8 type, const UINT32 offset, const std::string & body,
                           const UModelIndex & parent = UModelIndex())
{
    return model.addItem(offset, type, 0, UString("item"), UString(), UString(), toBytes("HHHH"), toBytes(body),
                         UByteArray(), parent);
}

// A file or section as it stands in an image, with the bytes behind it that align the next one
static UModelIndex addBytes(TreeModel & model, const UINT8 type, const UINT32 offset, const std::string & bytes,
                            const std::string & alignmentBytes, const UModelIndex & parent)
{
    size_t headerSize = 4;
    if (type == Types::File)
        headerSize = 24;
    const UModelIndex index =
        model.addItem(offset, type, 0, UString("item"), UString(), UString(), toBytes(bytes.substr(0, headerSize)),
                      toBytes(bytes.substr(headerSize)), UByteArray(), parent);
    model.setAlignmentBytes(index, toBytes(alignmentBytes));
    return index;
}

static std::string built(const TreeModel & model, std::vector<BuildLogEntry>* log = NULL)
{
    FfsBuilder builder(&model);
    UByteArray image;
    REQUIRE(builder.rebuildAll(model.index(0, 0), image) == U_SUCCESS);
    if (log)
        *log = builder.log();
    return std::string(image.constData(), (size_t)image.size());
}

// A volume of the body given. Its header, which comes first in the image, has the right size and checksum
static UModelIndex addVolume(TreeModel & model, const std::string & body, std::string & header,
                             const UINT8 emptyByte, const UINT8 ffsVersion, const UINT8 revision)
{
    header = ffsVolume(std::vector<std::string>(), FIRST_FILE + body.size()).substr(0, FIRST_FILE);
    const UModelIndex volume = model.addItem(0, Types::Volume, 0, UString("volume"), UString(), UString(),
                                             toBytes(header), toBytes(body), UByteArray());
    VOLUME_RECORD volumeRecord = { };
    volumeRecord.emptyByte = emptyByte;
    volumeRecord.ffsVersion = ffsVersion;
    volumeRecord.revision = revision;
    REQUIRE(model.addRecord(volume, volumeRecord));
    return volume;
}

TEST_CASE("An item without items in it is built from its own bytes")
{
    TreeModel model;
    const UModelIndex root = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(),
                                           UString(), toBytes("head"), toBytes("body"), toBytes("tail"));
    REQUIRE(root.isValid());
    CHECK(built(model) == "headbodytail");
}

TEST_CASE("No item to build is an error")
{
    TreeModel model;
    FfsBuilder builder(&model);
    UByteArray image = toBytes("old");
    CHECK(builder.rebuildAll(UModelIndex(), image) == U_INVALID_PARAMETER);
    CHECK(image.isEmpty());
}

TEST_CASE("An image is built from the items the parser found in it")
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, "abcde")));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, "xyz")));
    const UByteArray image = toBytes(std::string(0x40, '\x11') + topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    FfsBuilder builder(&model);
    UByteArray result;
    REQUIRE(builder.rebuildAll(model.index(0, 0), result) == U_SUCCESS);
    CHECK(result == image);
    CHECK(builder.log().empty());
    const BuildCounts counts = builder.counts();
    CHECK(counts.volumes == 1);
    // The volume top file and the padding file hold no sections, and count as files all the same
    CHECK(counts.files == 4);
    CHECK(counts.sections == 2);
    // The image. The padding in front of the volume has no items in it
    CHECK(counts.others == 1);
}

TEST_CASE("An item is built from the items in it, not from its own body")
{
    TreeModel model;
    const UModelIndex root = addItem(model, Types::Image, 0, "????????");
    (void)addItem(model, Types::Padding, 4, "abcd", root);
    CHECK(built(model) == "HHHHHHHHabcd");
}

TEST_CASE("The bytes that align a file are built from the empty byte of its volume")
{
    const UINT8 emptyBytes[] = { 0xFF, 0 };
    for (size_t i = 0; i < 2; i++) {
        // Files of 1Dh bytes. The volume ends before the last one is aligned to 8 bytes
        const std::string blank(3, (char)emptyBytes[i]);
        std::string file = ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde");
        file[23] = (char)(emptyBytes[i] ^ 7);
        const std::string body = file + blank + file + blank.substr(1);
        TreeModel model;
        std::string header;
        const UModelIndex volume = addVolume(model, body, header, emptyBytes[i], 2, 2);
        (void)addBytes(model, Types::File, FIRST_FILE, file, blank, volume);
        (void)addBytes(model, Types::File, FIRST_FILE + 32, file, blank.substr(1), volume);
        std::vector<BuildLogEntry> log;
        CAPTURE(i);
        CHECK(built(model, &log) == header + body);
        CHECK(log.empty());
    }
}

TEST_CASE("The bytes that align a section are built as zeros, to 4 bytes")
{
    // The first section ends at Ch with its zeros, which 8 bytes don't divide
    const std::string zeros(3, '\0');
    const std::string first = ffsSection(EFI_SECTION_RAW, "abcde");
    const std::string last = ffsSection(EFI_SECTION_RAW, "b");
    const std::string body = first + zeros + last + zeros.substr(1);
    TreeModel model;
    const UModelIndex parent = addItem(model, Types::Image, 0, body);
    (void)addBytes(model, Types::Section, 4, first, zeros, parent);
    (void)addBytes(model, Types::Section, 16, last, zeros.substr(1), parent);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == "HHHH" + body);
    CHECK(log.empty());
}

TEST_CASE("A wrong number of bytes to align an item is found when its image is built")
{
    // Two zeros align a section of 6 bytes, and three times FFh a file of 1Dh bytes
    const std::string section = ffsSection(EFI_SECTION_RAW, "ab");
    const std::string sections = section + std::string(1, '\0') + section;
    TreeModel sectionModel;
    const UModelIndex image = addItem(sectionModel, Types::Image, 0, sections);
    (void)addBytes(sectionModel, Types::Section, 4, section, std::string(1, '\0'), image);
    (void)addBytes(sectionModel, Types::Section, 11, section, "", image);
    std::vector<BuildLogEntry> log;
    CHECK(built(sectionModel, &log) == "HHHH" + sections);
    REQUIRE(log.size() == 1);
    CHECK(log[0].result == BuildResults::Copied);

    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde");
    const std::string files = file + "\xFF" + file;
    TreeModel fileModel;
    std::string header;
    const UModelIndex volume = addVolume(fileModel, files, header, 0xFF, 2, 2);
    (void)addBytes(fileModel, Types::File, FIRST_FILE, file, "\xFF", volume);
    (void)addBytes(fileModel, Types::File, FIRST_FILE + 30, file, "", volume);
    CHECK(built(fileModel, &log) == header + files);
    REQUIRE(log.size() == 1);
    CHECK(log[0].result == BuildResults::Copied);
}

TEST_CASE("Unexpected alignment bytes, and those of other items, are kept when an image is built")
{
    // Neither item has a pin, as nothing in unpacked data has
    const std::string section = ffsSection(EFI_SECTION_RAW, "ab");
    TreeModel model;
    const UModelIndex image = addItem(model, Types::Image, 0, section + "??HHHHcd??");
    (void)addBytes(model, Types::Section, 4, section, "??", image);
    const UModelIndex store = addItem(model, Types::NsdbStore, 12, "cd", image);
    model.setAlignmentBytes(store, toBytes("??"));
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == "HHHH" + section + "??HHHHcd??");
    CHECK(log.empty());
}

TEST_CASE("Unpacked data that is built differently is logged, and the packed bytes stay")
{
    TreeModel model;
    const UModelIndex root = addItem(model, Types::Image, 0, "HHHHpacked");
    const UModelIndex packed = addItem(model, Types::Padding, 4, "packed", root);
    model.setCompressed(packed, true);
    model.setUncompressedData(packed, toBytes("HHHHab??"));
    (void)addItem(model, Types::Padding, 4, "abcd", packed);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == "HHHHHHHHpacked");
    REQUIRE(log.size() == 1);
    CHECK(log[0].index == packed);
    CHECK(log[0].result == BuildResults::NotPacked);
    CHECK(log[0].text == UString("Unpacked data: changed at 6h, packed data kept"));
}

TEST_CASE("Unpacked data that is built the same leaves the packed bytes and no word in the log")
{
    TreeModel model;
    const UModelIndex packed = addItem(model, Types::Padding, 0, "packed");
    model.setCompressed(packed, true);
    model.setUncompressedData(packed, toBytes("HHHHabcd"));
    (void)addItem(model, Types::Padding, 4, "abcd", packed);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == "HHHHpacked");
    CHECK(log.empty());
}

// An image of 4 header bytes and data that is split over two places of 8 bytes, at 4h and Ch. The two items
// that fill it have other bytes than the two places. The item with the whole data is the second one when the rest
// lies in front
static void addSplitItems(TreeModel & model, const bool restFirst)
{
    const UByteArray first = toBytes("HHHH????");
    const UByteArray rest = toBytes("HHHH....");
    const UINT32 firstBase = restFirst ? 12 : 4;
    const UINT32 restBase = restFirst ? 4 : 12;
    const UByteArray body = restFirst ? rest + first : first + rest;
    const UString name("part");
    const UString none;
    const UModelIndex root =
        model.addItem(0, Types::Image, 0, name, none, none, toBytes("HHHH"), body, UByteArray());
    const UModelIndex restItem =
        model.addItem(restBase, Types::CpdPartition, 0, name, none, none, UByteArray(), rest, UByteArray(), root);
    SPLIT_ITEM_REST_RECORD restRecord = { };
    restRecord.itemBase = firstBase;
    REQUIRE(model.addRecord(restItem, restRecord));
    if (!restFirst)
        model.setInsertionPoint(restItem);
    const UModelIndex item = model.addItem(firstBase, Types::CpdPartition, 0, name, none, none, UByteArray(),
                                           first, UByteArray(), root);
    model.setInsertionPoint(UModelIndex());
    SPLIT_ITEM_RECORD splitRecord = { };
    splitRecord.firstSize = 8;
    splitRecord.restBase = restBase;
    REQUIRE(model.addRecord(item, splitRecord));
    model.setUncompressedData(item, first + rest);
    (void)addItem(model, Types::Padding, 0, "abcd", item);
    (void)addItem(model, Types::Padding, 8, "efgh", item);
}

TEST_CASE("Split data is built once and goes back to both of its places")
{
    TreeModel inOrder;
    addSplitItems(inOrder, false);
    CHECK(built(inOrder) == "HHHHHHHHabcdHHHHefgh");
    TreeModel turnedAround;
    addSplitItems(turnedAround, true);
    CHECK(built(turnedAround) == "HHHHHHHHefghHHHHabcd");
}

// A file of revision 1 with its tail, the inverse of the two checksums in its header
static std::string fileWithTail()
{
    std::string file = ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcdef", FFS_ATTRIB_TAIL_PRESENT);
    file[file.size() - 2] = (char)~file[16];
    file[file.size() - 1] = (char)~file[17];
    return file;
}

// Parses the image, builds it again and returns the bytes of the result
static std::string rebuilt(const std::string & image, std::vector<BuildLogEntry> & log, BuildCounts & counts)
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    FfsBuilder builder(&model);
    UByteArray result;
    REQUIRE(builder.rebuildAll(model.index(0, 0), result) == U_SUCCESS);
    log = builder.log();
    counts = builder.counts();
    for (size_t i = 0; i < log.size(); i++) {
        // The tree is gone when the caller looks at the log, so the items go as their paths
        log[i].text = ParserInvariants::itemPath(log[i].index) + UString(" ") + log[i].text;
        for (size_t j = 0; j < log[i].causes.size(); j++)
            log[i].text += UString(" as ") + ParserInvariants::itemPath(log[i].causes[j]);
    }
    return std::string(result.constData(), (size_t)result.size());
}

// The FFh in the header checksum of the first file of a volume makes a wrong one of a right one
static std::string withWrongFileChecksum(std::string volume)
{
    volume[FIRST_FILE + 16] = '\xFF';
    return volume;
}

// An image of a volume with a file whose header checksum is wrong, for hashes over some of its bytes
struct ProtectedFile {
    ProtectedFile()
        : right(ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde")), 0x1000)),
          wrong(withWrongFileChecksum(right))
    {
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(wrong)) == U_SUCCESS);
        file = model.findByBase(FIRST_FILE);
        REQUIRE(model.type(file) == Types::File);
    }
    std::string right;
    std::string wrong;
    TreeModel model;
    UModelIndex file;
};

// Adds a hash over a range of the image to an item, as a parser does for the item that holds it
static void addHash(TreeModel & model, const UModelIndex & holder, const UINT32 offset, const UINT32 size,
                    const UINT8 result)
{
    INTEGRITY_RECORD integrityRecord = { };
    integrityRecord.offset = offset;
    integrityRecord.size = size;
    integrityRecord.group = 7;
    integrityRecord.result = result;
    REQUIRE(model.addRecord(holder, integrityRecord));
}

TEST_CASE("The wrong checksums of a file are put right when its image is built")
{
    const std::string section = ffsSection(EFI_SECTION_RAW, "abcde");
    const std::string right =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section)));
    std::string wrong = withWrongFileChecksum(right);
    wrong[FIRST_FILE + 17] = '\x11';
    std::vector<BuildLogEntry> log;
    BuildCounts counts = { };
    CHECK(rebuilt(wrong, log, counts) == right);
    REQUIRE(log.size() == 2);
    CHECK(log[0].text == UString("0.0.0 File data checksum: AAh, was 11h"));
    CHECK(log[1].text == usprintf("0.0.0 File header checksum: %02Xh, was FFh", (UINT8)right[FIRST_FILE + 16]));
    CHECK(log[0].result == BuildResults::Changed);
    CHECK(counts.changed == 2);
    // The sizes of the section, the file and the volume, and the checksum of the volume
    CHECK(counts.same == 4);
    CHECK(rebuilt(right, log, counts) == right);
    CHECK(log.empty());
    CHECK(counts.changed == 0);
    CHECK(counts.same == 6);
}

// A volume with a file whose data is summed, holding the section
static std::string volumeWithSummedFile(const std::string & section)
{
    std::string file = ffsFile(0x42, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, section, FFS_ATTRIB_CHECKSUM);
    UINT8 sum = 0;
    for (size_t i = 0; i < section.size(); i++)
        sum = (UINT8)(sum + (UINT8)section[i]);
    file[17] = (char)(0x100 - sum);
    return ffsVolume(std::vector<std::string>(1, file));
}

TEST_CASE("A field put right changes the checksums over it when an image is built, and the log says why")
{
    const std::string section = ffsSection(EFI_SECTION_RAW, "abcde");
    const std::string inner =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section)));
    const std::string innerSection = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner);
    const std::string wrongSection = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, withWrongFileChecksum(inner));
    const std::string right = volumeWithSummedFile(innerSection);
    std::string wrong = volumeWithSummedFile(wrongSection);
    std::vector<BuildLogEntry> log;
    BuildCounts counts = { };
    CHECK(rebuilt(wrong, log, counts) == right);
    REQUIRE(log.size() == 2);
    const UINT8 innerChecksum = (UINT8)inner[FIRST_FILE + 16];
    const UINT8 wrongData = (UINT8)wrong[FIRST_FILE + 17];
    const UINT8 rightData = (UINT8)right[FIRST_FILE + 17];
    CHECK(log[0].text == usprintf("0.0.0.0.0.0 File header checksum: %02Xh, was FFh", innerChecksum));
    CHECK(log[1].text
          == usprintf("0.0.0 File data checksum: %02Xh, was %02Xh as 0.0.0.0.0.0", rightData, wrongData));

    // The outer checksum was wrong by itself, whatever changed below it
    wrong[FIRST_FILE + 17] = (char)(wrongData + 1);
    CHECK(rebuilt(wrong, log, counts) == right);
    REQUIRE(log.size() == 2);
    CHECK(log[1].causes.empty());
}

TEST_CASE("The innermost item is the reason for all that changes over it when an image is built")
{
    const std::string inner = ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde")));
    const std::string right =
        volumeWithSummedFile(crc32Section(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner)));
    const std::string wrong = volumeWithSummedFile(
        crc32Section(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, withWrongFileChecksum(inner))));
    std::vector<BuildLogEntry> log;
    BuildCounts counts = { };
    CHECK(rebuilt(wrong, log, counts) == right);
    REQUIRE(log.size() == 3);
    CHECK(log[1].index != log[2].index);
    CHECK(log[1].causes == std::vector<UModelIndex>(1, log[0].index));
    CHECK(log[2].causes == std::vector<UModelIndex>(1, log[0].index));
}

TEST_CASE("A wrong checksum that a change below makes right is in the log of a rebuild")
{
    // The file was summed over the section with its right CRC32, which was damaged later
    const std::string section = crc32Section(ffsSection(EFI_SECTION_RAW, "abcde"));
    const std::string right = volumeWithSummedFile(section);
    std::string wrong = right;
    wrong[FIRST_FILE + 24 + 24] = (char)(wrong[FIRST_FILE + 24 + 24] + 1);
    std::vector<BuildLogEntry> log;
    BuildCounts counts = { };
    CHECK(rebuilt(wrong, log, counts) == right);
    REQUIRE(log.size() == 2);
    CHECK(log[0].result == BuildResults::Changed);
    CHECK(log[1].result == BuildResults::RightNow);
    CHECK(log[1].text
          == usprintf("0.0.0 File data checksum: %02Xh is right now as 0.0.0.0", (UINT8)right[FIRST_FILE + 17]));
    CHECK(log[1].written.empty());
    CHECK(counts.changed == 1);
}

TEST_CASE("The log of a rebuild tells where the bytes of a changed field lie in the image")
{
    ProtectedFile image;
    std::vector<BuildLogEntry> log;
    (void)built(image.model, &log);
    REQUIRE(log.size() == 1);
    REQUIRE(log[0].written.size() == 1);
    CHECK(log[0].written[0].first == FIRST_FILE + 16);
    CHECK(log[0].written[0].second == FIRST_FILE + 17);
    // Not for one that is kept
    addHash(image.model, image.file, 0, 0x1000, IntegrityResults::Valid);
    (void)built(image.model, &log);
    REQUIRE(log.size() == 1);
    CHECK(log[0].written.empty());
}

TEST_CASE("A field over another one of the same item that was wrong names that item when an image is built")
{
    // The header checksum is right for the header with the wrong size
    TreeModel model;
    std::string file = ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde");
    file[20] = (char)(file[20] + 1);
    file[16] = (char)(file[16] - 1);
    const UModelIndex index =
        model.addItem(0, Types::File, EFI_FV_FILETYPE_RAW, UString("file"), UString(), UString(),
                      toBytes(file.substr(0, 24)), toBytes("abcde"), UByteArray());
    FILE_RECORD fileRecord = { };
    fileRecord.emptyByte = 0xFF;
    REQUIRE(model.addRecord(index, fileRecord));
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde"));
    REQUIRE(log.size() == 2);
    CHECK(log[0].text == UString("File size: 1Dh, was 1Eh"));
    CHECK(log[0].causes.empty());
    CHECK(log[1].causes == std::vector<UModelIndex>(1, index));
}

TEST_CASE("The wrong checksum of a volume is put right when its image is built")
{
    const std::string right = ffsVolume(std::vector<std::string>(), 0x1000);
    std::string wrong = right;
    put(wrong, 0x32, 0x1234, 2);
    const unsigned checksum = (UINT8)right[0x32] + ((unsigned)(UINT8)right[0x33] << 8);
    std::vector<BuildLogEntry> log;
    BuildCounts counts = { };
    CHECK(rebuilt(wrong, log, counts) == right);
    REQUIRE(log.size() == 1);
    CHECK(log[0].text == usprintf("0.0 Volume header checksum: %04Xh, was 1234h", checksum));
    CHECK(log[0].causes.empty());
    CHECK(rebuilt(right, log, counts) == right);
    CHECK(log.empty());
}

TEST_CASE("The wrong checksum of a FIT is put right when its image is built")
{
    std::string image = microcodeImage(std::vector<std::string>(1, microcodeFor(0x906EA, 0x400)), 0, false, { 0 });
    const size_t fit = image.find("_FIT_   ");
    image[fit + offsetof(INTEL_FIT_ENTRY, Type)] = (char)INTEL_FIT_CHECKSUM_VALID_BIT;
    const UByteArray wrong = toBytes(image);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(wrong) == U_SUCCESS);
    REQUIRE(hasMessage(parser, "Invalid FIT table checksum 00h"));

    std::vector<BuildLogEntry> log;
    const std::string right = built(model, &log);
    REQUIRE(log.size() == 1);
    CHECK(model.type(log[0].index) == Types::IntelFit);
    CHECK(log[0].result == BuildResults::Changed);
    CHECK(str(log[0].text).find("FIT checksum: ") == 0);
    CHECK(sumOfBytes(right, fit, 2 * sizeof(INTEL_FIT_ENTRY)) % 0x100 == 0);
    image[fit + offsetof(INTEL_FIT_ENTRY, Checksum)] = right[fit + offsetof(INTEL_FIT_ENTRY, Checksum)];
    CHECK(right == image);
}

TEST_CASE("A volume with the size of a flash map keeps its header when its image is built")
{
    const bool checksums[] = { true, false };
    for (const bool isChecksumRight : checksums) {
        CAPTURE(isChecksumRight);
        // The header states 2000h bytes, and a range of the map goes from 1800h to 2800h
        std::string image = nvramVolume(std::string());
        image.resize(0x5000, '\xFF');
        if (!isChecksumRight)
            image[offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum)] ^= 1;
        const std::string map = phoenixFlashMap(0x3000, 0, 0x4000, 0x1800, 0x1000);
        image.replace(0x3000, map.size(), map);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        const UModelIndex volume = firstItem(model, Types::Volume);
        REQUIRE(model.fullSize(volume) == 0x4000);
        std::vector<BuildLogEntry> log;
        CHECK(built(model, &log) == image);
        REQUIRE(log.size() == 1);
        CHECK(log[0].index == volume);
        CHECK(log[0].result == BuildResults::Copied);
        CHECK(log[0].text == UString("Header copied, it states 2000h bytes of a volume of 4000h"));
    }
}

TEST_CASE("A volume that runs into the next one keeps its header when its image is built")
{
    // Its checksum is wrong, too. With a right one the parser would believe the length, and the first volume would
    // take the second one in
    std::string image =
        ffsVolume(std::vector<std::string>(), 0x1000) + ffsVolume(std::vector<std::string>(), 0x2000);
    put(image, 0x20, 0x2000, 8);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex firstVolume = model.findByBase(0);
    REQUIRE(model.type(firstVolume) == Types::Volume);
    REQUIRE(model.fullSize(firstVolume) == 0x1000);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == image);
    REQUIRE(log.size() == 1);
    CHECK(log[0].index == firstVolume);
    CHECK(log[0].result == BuildResults::Copied);
    CHECK(log[0].text == UString("Header copied, it states 2000h bytes of a volume of 1000h"));
    CHECK(log[0].causes.empty());
}

TEST_CASE("A volume cut short keeps its header when its image is built")
{
    // The image ends in the free space of the volume
    std::string image = ffsVolume(std::vector<std::string>(), 0x10000).substr(0, 0x8000);
    put(image, 0x32, 0x1234, 2);
    std::vector<BuildLogEntry> log;
    BuildCounts counts = { };
    CHECK(rebuilt(image, log, counts) == image);
    REQUIRE(log.size() == 1);
    CHECK(log[0].text == UString("0.0 Header copied, it states 10000h bytes of a volume of 8000h"));
    CHECK(counts.volumes == 1);
    CHECK(counts.same + counts.changed == 0);
}

// Sets the two fields in the zero vector of a volume without other wrong fields, and its header checksum
static std::string withZeroVector(std::string volume, const UINT32 crc, const UINT32 usedSpace)
{
    put(volume, 8, crc, 4);
    put(volume, 12, usedSpace, 4);
    put(volume, 0x32, 0, 2);
    const UByteArray header = toBytes(volume.substr(0, FIRST_FILE));
    put(volume, 0x32, calculateChecksum16(reinterpret_cast<const UINT16*>(header.constData()), FIRST_FILE), 2);
    return volume;
}

static UINT32 bodyCrc32(const std::string & volume)
{
    const UINT8* const data = reinterpret_cast<const UINT8*>(volume.data()) + FIRST_FILE;
    return (UINT32)crc32(0, data, (uInt)(volume.size() - FIRST_FILE));
}

TEST_CASE("The CRC32 of a volume is put right after what changed in it when its image is built")
{
    const std::string plain =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde")), 0x1000);
    const std::string right = withZeroVector(plain, bodyCrc32(plain), 0x68);
    const std::string wrongFile = withWrongFileChecksum(plain);
    const std::string wrong = withZeroVector(wrongFile, bodyCrc32(wrongFile), 0x68);
    std::vector<BuildLogEntry> log;
    BuildCounts counts = { };
    CHECK(rebuilt(wrong, log, counts) == right);
    REQUIRE(log.size() == 3);
    CHECK(log[1].causes == std::vector<UModelIndex>(1, log[0].index));
    CHECK(log[2].causes == std::vector<UModelIndex>(1, log[0].index));
    // The file has three fields and the volume four
    CHECK(counts.same + counts.changed == 7);
    CHECK(rebuilt(right, log, counts) == right);
    CHECK(log.empty());
}

TEST_CASE("The used space of a volume without files is its header when its image is built")
{
    const std::string empty = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string image = withZeroVector(empty, 0, FIRST_FILE);
    std::vector<BuildLogEntry> log;
    BuildCounts counts = { };
    CHECK(rebuilt(image, log, counts) == image);
    CHECK(log.empty());
    CHECK(counts.same == 3);
}

TEST_CASE("The used space of a volume reaches to its free space, behind a file the parser refuses")
{
    // A large file has a header of 20h bytes, and this one states 1Bh for all of it
    std::string refused = ffsFile(0x42, EFI_FV_FILETYPE_RAW, std::string("\x1B\0\0", 3), FFS_ATTRIB_LARGE_FILE);
    put(refused, 20, 0, 3);
    std::vector<std::string> files(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde"));
    files.push_back(refused + std::string(5, '\0'));
    std::string volume = ffsVolume(files, 0x1000);
    volume.replace(0x10, 16, std::string(EFI_FIRMWARE_FILE_SYSTEM3_GUID.constData(), 16));
    const std::string image = withZeroVector(volume, 0, 0x88);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex index = model.index(0, 0, model.index(0, 0));
    VOLUME_USED_SPACE_RECORD usedSpaceRecord = { };
    REQUIRE(model.record(index, usedSpaceRecord));
    REQUIRE(model.type(model.index(1, 0, index)) == Types::Padding);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == image);
    CHECK(log.empty());
}

TEST_CASE("Other data in the zero vector of a volume stays as it is when its image is built")
{
    // Neither the CRC32 of the volume, nor the end of its files at 68h
    const std::string volume =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde")), 0x1000);
    const std::string image = withZeroVector(volume, 0x12345678, 0x70);
    std::vector<BuildLogEntry> log;
    BuildCounts counts = { };
    CHECK(rebuilt(image, log, counts) == image);
    CHECK(log.empty());
    CHECK(counts.same == 5);
}

TEST_CASE("A file whose state isn't valid is copied when an image is built")
{
    const std::string section = ffsSection(EFI_SECTION_RAW, "abcde");
    const std::string volume =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section)));
    std::string deleted = withWrongFileChecksum(volume);
    deleted[FIRST_FILE + 23] = '\xE8';
    std::vector<BuildLogEntry> log;
    BuildCounts counts = { };
    CHECK(rebuilt(deleted, log, counts) == deleted);
    REQUIRE(log.size() == 1);
    CHECK(log[0].result == BuildResults::Copied);
    CHECK(log[0].text == UString("0.0.0 Copied, its state isn't valid"));
    CHECK(counts.files == 1);
    CHECK(counts.sections == 0);
}

TEST_CASE("The version and revision of the volume decide on the fields of what is built in it")
{
    // Version 3 has large sections, and the checksum of data that isn't summed is 5Ah in revision 1
    TreeModel model;
    const std::string section = std::string("\xFF\xFF\xFF\x19\xEE\xEE\xEE\xEE", 8) + "abcd";
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section);
    std::string header;
    const UModelIndex volume = addVolume(model, file, header, 0xFF, 3, 1);
    const UModelIndex fileIndex =
        model.addItem(FIRST_FILE, Types::File, EFI_FV_FILETYPE_FREEFORM, UString("file"), UString(), UString(),
                      toBytes(file.substr(0, 24)), toBytes(section), UByteArray(), volume);
    (void)model.addItem(24, Types::Section, EFI_SECTION_RAW, UString("section"), UString(), UString(),
                        toBytes(section.substr(0, 8)), toBytes("abcd"), UByteArray(), fileIndex);
    const std::string result = built(model);
    CHECK(result.substr(FIRST_FILE + 24, 12)
          == std::string("\xFF\xFF\xFF\x19\x0C\x00\x00\x00"
                         "abcd",
                         12));
    CHECK(result[FIRST_FILE + 17] == '\x5A');
}

TEST_CASE("The file of a Phoenix volume, whose header is another one, has its own checksums corrected")
{
    // The header adds up to 0 without the first and the fourth byte, and the 16 bytes of data with the fourth
    std::string file("\xF8\x00\x00\x00\x28\x00\x00\x02", 8);
    file += std::string(16, '\x21') + std::string(16, 'p');
    file[2] = '\xC6';
    for (int isWrong = 0; isWrong < 2; isWrong++) {
        CAPTURE(isWrong);
        std::string stored = file;
        if (isWrong) {
            stored[2] = '\x11';
            stored[3] = '\x22';
        }
        TreeModel model;
        const UModelIndex volume =
            model.addItem(0, Types::Volume, Subtypes::PhoenixVolume, UString("volume"), UString(), UString(),
                          UByteArray(), toBytes(stored), UByteArray());
        (void)addBytes(model, Types::File, 0, stored, "", volume);
        std::vector<BuildLogEntry> log;
        CHECK(built(model, &log) == file);
        CHECK(log.size() == 2 * (size_t)isWrong);
    }
}

TEST_CASE("A wrong field that a hash covers is kept when an image is built, unless the hash is wrong too")
{
    const struct {
        UINT32 offset;
        UINT32 size;
        UINT8 result;
        bool isKept;
    } cases[] = {
        { 0, 0x1000, IntegrityResults::Valid, true },
        { 0, 0x1000, IntegrityResults::NotVerified, true },
        { 0, 0x1000, IntegrityResults::Invalid, false },
        // The byte of the checksum alone, and all up to it and behind it
        { FIRST_FILE + 16, 1, IntegrityResults::Valid, true },
        { 0, FIRST_FILE + 16, IntegrityResults::Valid, false },
        { FIRST_FILE + 17, 0x100, IntegrityResults::Valid, false },
        // A hash that names no range
        { FIRST_FILE + 16, 0, IntegrityResults::Valid, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        ProtectedFile image;
        const UModelIndex root = image.model.index(0, 0);
        addHash(image.model, root, cases[i].offset, cases[i].size, cases[i].result);
        std::vector<BuildLogEntry> log;
        const std::string result = built(image.model, &log);
        REQUIRE(log.size() == 1);
        if (!cases[i].isKept) {
            CHECK(result == image.right);
            CHECK(log[0].result == BuildResults::Changed);
            continue;
        }
        CHECK(result == image.wrong);
        CHECK(log[0].index == image.file);
        CHECK(log[0].result == BuildResults::Kept);
        const unsigned checksum = (UINT8)image.right[FIRST_FILE + 16];
        CHECK(log[0].text == usprintf("File header checksum: kept FFh, calculated %02Xh", checksum));
        CHECK(log[0].causes == std::vector<UModelIndex>(1, root));
    }
}

TEST_CASE("A field that is partly covered is kept when an image is built, and every hash over it is named once")
{
    std::string wrong = ffsVolume(std::vector<std::string>(), 0x1000);
    put(wrong, 0x32, 0x1234, 2);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(wrong)) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    const UModelIndex volume = model.index(0, 0, root);
    // The second byte of the checksum
    addHash(model, root, 0x33, 0x100, IntegrityResults::Valid);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == wrong);
    REQUIRE(log.size() == 1);
    CHECK(log[0].causes == std::vector<UModelIndex>(1, root));
    // The first one
    addHash(model, root, 0, 0x33, IntegrityResults::Valid);
    addHash(model, volume, 0x20, 0x13, IntegrityResults::NotVerified);
    CHECK(built(model, &log) == wrong);
    REQUIRE(log.size() == 1);
    REQUIRE(log[0].causes.size() == 2);
    CHECK(log[0].causes[0] == root);
    CHECK(log[0].causes[1] == volume);
}

TEST_CASE("Every wrong field is kept when an image is built while an item has hashes nobody knows of")
{
    const UINT8 causes[] = { NotUnderstoodCauses::RecordsDropped, NotUnderstoodCauses::UnknownRegion };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        ProtectedFile image;
        // What the parser adds to an item in place of the records that don't fit
        PIN_RECORD pinRecord = { };
        pinRecord.reason = PinReasons::NotUnderstood;
        pinRecord.detail = causes[i];
        REQUIRE(image.model.addRecord(image.file, pinRecord));
        std::vector<BuildLogEntry> log;
        const std::string result = built(image.model, &log);
        REQUIRE(log.size() == 1);
        if (causes[i] == NotUnderstoodCauses::UnknownRegion) {
            CHECK(result == image.right);
            continue;
        }
        CHECK(result == image.wrong);
        CHECK(log[0].result == BuildResults::Kept);
        CHECK(log[0].causes == std::vector<UModelIndex>(1, image.file));
    }
}

TEST_CASE("The hashes over a field are found among many, whatever their order and size")
{
    // Each file holds a hash, and both the volume and the last file have a wrong checksum
    const size_t count = 12;
    std::vector<std::string> files;
    for (size_t i = 0; i < count; i++)
        files.push_back(ffsFile((UINT8)(0x41 + i), EFI_FV_FILETYPE_RAW, "abcde"));
    files.back()[16] = '\xFF';
    std::string image = ffsVolume(files, 0x1000);
    put(image, 0x32, 0x1234, 2);
    const UINT32 fields[] = { FIRST_FILE + 0x20 * (UINT32)(count - 1) + 16, 0x32 };
    const UINT32 widths[] = { 1, 2 };
    for (UINT32 seed = 1; seed < 60; seed++) {
        CAPTURE(seed);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        const UModelIndex volume = model.index(0, 0, model.index(0, 0));
        UINT32 largestSize = 0x1C0;
        if (seed % 4 == 0)
            largestSize = 0x10;
        std::vector<UModelIndex> expected[2];
        for (UINT32 i = 0; i < count; i++) {
            UINT32 start = (seed * 7919 + i * 104729) % 0x1B0;
            UINT32 size = 1 + (seed * 31 + i * i * 1299709) % largestSize;
            // Two of them end right in front of a field
            if (i < 2) {
                start = 0x10;
                size = fields[i] - start;
            }
            const UModelIndex holder = model.index((int)i, 0, volume);
            addHash(model, holder, start, size, IntegrityResults::Valid);
            for (size_t j = 0; j < 2; j++) {
                if (start < fields[j] + widths[j] && fields[j] < start + size)
                    expected[j].push_back(holder);
            }
        }
        std::vector<BuildLogEntry> log;
        (void)built(model, &log);
        REQUIRE(log.size() == 2);
        CHECK(log[0].causes == expected[0]);
        CHECK(log[1].causes == expected[1]);
    }
}

TEST_CASE("A field under a great many hashes names only some of them when an image is built")
{
    std::vector<std::string> files(40, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde"));
    files[0][16] = '\xFF';
    const std::string image = ffsVolume(files, 0x1000);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex volume = model.index(0, 0, model.index(0, 0));
    const UModelIndex firstFile = model.index(0, 0, volume);
    const UModelIndex lastFile = model.index(39, 0, volume);
    // Those of one item count once
    for (int i = 0; i < 40; i++)
        addHash(model, firstFile, 0, 0x1000, IntegrityResults::Valid);
    addHash(model, lastFile, 0x10, 0x1000, IntegrityResults::Valid);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == image);
    REQUIRE(log.size() == 1);
    REQUIRE(log[0].causes.size() == 2);
    CHECK(log[0].causes[0] == firstFile);
    CHECK(log[0].causes[1] == lastFile);

    for (int i = 0; i < 40; i++)
        addHash(model, model.index(i, 0, volume), 0, 0x1000, IntegrityResults::Valid);
    CHECK(built(model, &log) == image);
    REQUIRE(log.size() == 1);
    CHECK(log[0].result == BuildResults::Kept);
    CHECK(log[0].causes.size() == MAX_FIELD_PROTECTORS);
}

TEST_CASE("A field in unpacked data isn't kept for a hash over the packed bytes when an image is built")
{
    std::string file = ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde");
    file[16] = '\xFF';
    TreeModel model;
    const UModelIndex packed = addItem(model, Types::Padding, 0, "packed");
    model.setCompressed(packed, true);
    model.setUncompressedData(packed, toBytes(file));
    const UModelIndex fileIndex = addBytes(model, Types::File, 4, file, "", packed);
    FILE_RECORD fileRecord = { };
    fileRecord.emptyByte = 0xFF;
    REQUIRE(model.addRecord(fileIndex, fileRecord));
    addHash(model, packed, 0, 0x1000, IntegrityResults::Valid);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == "HHHHpacked");
    REQUIRE(log.size() == 2);
    CHECK(log[0].result == BuildResults::Changed);
    CHECK(log[0].written.empty());
    CHECK(log[1].result == BuildResults::NotPacked);
    CHECK(log[1].causes == std::vector<UModelIndex>(1, fileIndex));
}

TEST_CASE("The bytes of a signature are kept as those it covers when an image is built")
{
    const UINT8 results[] = { IntegrityResults::Valid, IntegrityResults::Invalid };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        ProtectedFile image;
        const UModelIndex root = image.model.index(0, 0);
        // The signature itself lies over the checksum, and what it covers is elsewhere
        addHash(image.model, root, 0x800, 0x100, results[i]);
        SIGNATURE_BLOCK_RECORD blockRecord = { };
        blockRecord.offset = FIRST_FILE;
        blockRecord.size = 0x18;
        blockRecord.group = 7;
        REQUIRE(image.model.addRecord(root, blockRecord));
        const std::string result = built(image.model);
        if (results[i] == IntegrityResults::Valid)
            CHECK(result == image.wrong);
        else
            CHECK(result == image.right);
    }
}

TEST_CASE("The checksums over a field that is kept stay as they are when an image is built")
{
    const std::string inner = ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde")));
    const std::string section = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, withWrongFileChecksum(inner));
    const std::string image = volumeWithSummedFile(crc32Section(section));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UINT32 innerFile = (UINT32)image.find(std::string(16, 'A'));
    addHash(model, model.index(0, 0), innerFile, 0x18, IntegrityResults::Valid);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == image);
    REQUIRE(log.size() == 1);
    CHECK(log[0].result == BuildResults::Kept);
}

// A volume with two files: one whose header checksum is wrong, and one summed over a section with a wrong CRC32
struct BlockedFile {
    BlockedFile()
    {
        std::string section = crc32Section(ffsSection(EFI_SECTION_RAW, "abcde"));
        section[24] = (char)(section[24] + 1);
        const std::string summed = volumeWithSummedFile(section);
        file = summed.substr(FIRST_FILE, 24 + section.size());
        std::vector<std::string> files(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde"));
        files.push_back(file);
        image = withWrongFileChecksum(ffsVolume(files, 0x1000));
        offset = (UINT32)image.find(file);
    }
    std::string file;
    std::string image;
    UINT32 offset; // Of the second file
};

TEST_CASE("An item is copied when a hash keeps its checksum from following a change in it")
{
    const BlockedFile blocked;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(blocked.image)) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    const UModelIndex volume = model.index(0, 0, root);
    addHash(model, root, blocked.offset + 17, 1, IntegrityResults::Valid);
    FfsBuilder builder(&model);
    UByteArray bytes;
    REQUIRE(builder.rebuildAll(root, bytes) == U_SUCCESS);
    const std::string result(bytes.constData(), (size_t)bytes.size());
    // The first file is corrected, and nothing is said about what was wrong in the second one
    CHECK(result.substr(0, FIRST_FILE + 16) == blocked.image.substr(0, FIRST_FILE + 16));
    CHECK(result.substr(FIRST_FILE + 17) == blocked.image.substr(FIRST_FILE + 17));
    CHECK(result[FIRST_FILE + 16] != blocked.image[FIRST_FILE + 16]);
    const std::vector<BuildLogEntry> log = builder.log();
    REQUIRE(log.size() == 2);
    CHECK(log[0].index == model.index(0, 0, volume));
    CHECK(log[0].result == BuildResults::Changed);
    CHECK(log[1].index == model.index(1, 0, volume));
    CHECK(log[1].result == BuildResults::Copied);
    CHECK(log[1].text == UString("Copied, its File data checksum can't follow a change"));
    CHECK(log[1].causes == std::vector<UModelIndex>(1, root));
    CHECK(log[1].written.empty());
    // The fields of the first file and of the volume
    const BuildCounts counts = builder.counts();
    CHECK(counts.same == 4);
    CHECK(counts.changed == 1);
    CHECK(counts.kept == 0);
    CHECK(counts.files == 2);
    CHECK(counts.sections == 0);
}

TEST_CASE("Nothing changes over an item that is copied for a hash when an image is built")
{
    const BlockedFile blocked;
    std::vector<std::string> files(1, blocked.file);
    const std::string inner = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, ffsVolume(files));
    const std::string image = volumeWithSummedFile(crc32Section(inner));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UINT32 offset = (UINT32)image.find(blocked.file);
    addHash(model, model.index(0, 0), offset + 17, 1, IntegrityResults::Valid);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == image);
    REQUIRE(log.size() == 1);
    CHECK(log[0].result == BuildResults::Copied);
}

TEST_CASE("A change that a kept field doesn't cover is made when an image is built")
{
    // The header checksum, which doesn't cover the section, is wrong and under the hash
    BlockedFile blocked;
    blocked.image[blocked.offset + 16] = '\xFF';
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(blocked.image)) == U_SUCCESS);
    addHash(model, model.index(0, 0), blocked.offset + 16, 1, IntegrityResults::Valid);
    std::vector<BuildLogEntry> log;
    const std::string result = built(model, &log);
    REQUIRE(log.size() == 4);
    CHECK(log[1].result == BuildResults::Changed);
    CHECK(log[2].result == BuildResults::Changed);
    CHECK(log[3].result == BuildResults::Kept);
    CHECK(result[blocked.offset + 16] == '\xFF');
    CHECK(result[blocked.offset + 17] != blocked.image[blocked.offset + 17]);
}

TEST_CASE("A file whose tail can't follow its header checksum is copied when an image is built")
{
    // The tail fits the wrong checksum, and 5Ah stands for data that isn't summed in revision 1
    std::string file = fileWithTail();
    file[16] = '\x11';
    file[17] = '\x5A';
    file[file.size() - 2] = '\xEE';
    file[file.size() - 1] = '\xA5';
    std::string image = ffsVolume(std::vector<std::string>(1, file), 0x1000);
    image[0x37] = 1;
    put(image, 0x32, 0, 2);
    const UByteArray header = toBytes(image.substr(0, FIRST_FILE));
    put(image, 0x32, calculateChecksum16(reinterpret_cast<const UINT16*>(header.constData()), FIRST_FILE), 2);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) != image);
    CHECK(log.size() == 2);
    addHash(model, root, FIRST_FILE + (UINT32)file.size() - 2, 2, IntegrityResults::Valid);
    CHECK(built(model, &log) == image);
    REQUIRE(log.size() == 1);
    CHECK(log[0].text == UString("Copied, its File tail can't follow a change"));
}

TEST_CASE("The fields of an item across the cut of split data are looked up at both places when an image is built")
{
    // The file has a wrong header checksum in its first 20 bytes, at 20h, and a wrong tail in the last ones, at 0h
    std::string file = fileWithTail();
    file[16] = '\x11';
    file[file.size() - 1] = '\x22';
    const UINT32 firstSize = 20;
    const UINT32 restSize = (UINT32)file.size() - firstSize;
    const UINT32 firstBase = 0x20;
    const std::string gap(firstBase - restSize, '.');
    const std::string bytes = file.substr(firstSize) + gap + file.substr(0, firstSize);
    // A hash over one of the places at a time, and none
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        const UString name("item");
        const UString none;
        const UModelIndex root =
            model.addItem(0, Types::Image, 0, name, none, none, UByteArray(), toBytes(bytes), UByteArray());
        const UModelIndex rest = model.addItem(0, Types::CpdPartition, 0, name, none, none, UByteArray(),
                                               toBytes(file.substr(firstSize)), UByteArray(), root);
        SPLIT_ITEM_REST_RECORD restRecord = { };
        restRecord.itemBase = firstBase;
        REQUIRE(model.addRecord(rest, restRecord));
        (void)model.addItem(restSize, Types::Padding, 0, name, none, none, UByteArray(), toBytes(gap),
                            UByteArray(), root);
        const UModelIndex split = model.addItem(firstBase, Types::CpdPartition, 0, name, none, none, UByteArray(),
                                                toBytes(file.substr(0, firstSize)), UByteArray(), root);
        SPLIT_ITEM_RECORD splitRecord = { };
        splitRecord.firstSize = firstSize;
        splitRecord.restBase = 0;
        REQUIRE(model.addRecord(split, splitRecord));
        model.setUncompressedData(split, toBytes(file));
        const UModelIndex fileIndex = model.addItem(
            0, Types::File, EFI_FV_FILETYPE_RAW, name, none, none, toBytes(file.substr(0, 24)),
            toBytes(file.substr(24, file.size() - 26)), toBytes(file.substr(file.size() - 2)), split);
        FILE_RECORD fileRecord = { };
        fileRecord.emptyByte = 0xFF;
        REQUIRE(model.addRecord(fileIndex, fileRecord));
        if (i == 0)
            addHash(model, root, 0, restSize, IntegrityResults::Valid);
        else if (i == 1)
            addHash(model, root, firstBase, firstSize, IntegrityResults::Valid);
        std::vector<BuildLogEntry> log;
        (void)built(model, &log);
        // The tail, which lies in the rest, can't follow the header checksum in the first part
        if (i == 0) {
            REQUIRE(log.size() == 1);
            CHECK(log[0].result == BuildResults::Copied);
            continue;
        }
        REQUIRE(log.size() == 2);
        REQUIRE(log[1].written.size() == 1);
        CHECK(log[1].written[0].first == restSize - 2);
        CHECK(log[1].written[0].second == restSize);
        if (i == 1) {
            CHECK(log[0].result == BuildResults::Kept);
            continue;
        }
        REQUIRE(log[0].written.size() == 1);
        CHECK(log[0].written[0].first == firstBase + 16);
        CHECK(log[0].written[0].second == firstBase + 17);
    }
}

TEST_CASE("Items marked for removal are left out when an image is built")
{
    TreeModel model;
    const UModelIndex root = addItem(model, Types::Image, 0, "HHHHabcd");
    const UModelIndex removed = addItem(model, Types::Padding, 4, "1234", root);
    model.setAction(removed, Actions::Remove);
    (void)addItem(model, Types::Padding, 4, "abcd", root);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == "HHHHHHHHabcd");
    CHECK(log.empty());
}

TEST_CASE("An item whose items don't fill it is copied when an image is built, and the log says so")
{
    TreeModel model;
    const UModelIndex root = addItem(model, Types::Image, 0, "HHHHabcd----");
    (void)addItem(model, Types::Padding, 4, "abcd", root);
    std::vector<BuildLogEntry> log;
    CHECK(built(model, &log) == "HHHHHHHHabcd----");
    REQUIRE(log.size() == 1);
    CHECK(log[0].index == root);
    CHECK(log[0].result == BuildResults::Copied);
    CHECK(log[0].text == UString("Copied, its items have 8h bytes of its Ch"));
}

TEST_CASE("A tree as deep as the parser nests items is built")
{
    // Only the innermost item has bytes of its own
    TreeModel model;
    UModelIndex parent;
    UINT32 offset = 0;
    for (size_t left = FFS_PARSER_MAX_NESTING_LEVEL; left > 0; left--) {
        parent = addItem(model, Types::Padding, offset, std::string(4 * left, '?'), parent);
        offset = 4;
    }
    (void)model.addItem(4, Types::Padding, 0, UString("item"), UString(), UString(), UByteArray(), toBytes("leaf"),
                        UByteArray(), parent);
    CHECK(built(model) == std::string(4 * FFS_PARSER_MAX_NESTING_LEVEL, 'H') + "leaf");
}


static ItemReplacement withBody(const UModelIndex & index, const std::string & body)
{
    const ItemReplacement change = { index, toBytes(body), true };
    return change;
}

static ItemReplacement withItem(const UModelIndex & index, const std::string & item)
{
    const ItemReplacement change = { index, toBytes(item), false };
    return change;
}

// The entries of a log about what was built, without those about what was tried and why
static std::vector<BuildLogEntry> withoutDecisions(const std::vector<BuildLogEntry> & log)
{
    std::vector<BuildLogEntry> results;
    for (size_t i = 0; i < log.size(); i++) {
        if (!isDecision(log[i].result))
            results.push_back(log[i]);
    }
    return results;
}

// The image with the changes made, which have to be possible, and the log of what is other than before
static std::string changed(const TreeModel & model, const std::vector<ItemReplacement> & changes,
                           std::vector<BuildLogEntry>* log = NULL)
{
    FfsBuilder builder(&model);
    UByteArray image;
    const ReplaceResult result = builder.replace(model.index(0, 0), changes, image);
    REQUIRE(result.error == ReplaceErrors::None);
    if (log)
        *log = withoutDecisions(builder.log());
    return std::string(image.constData(), (size_t)image.size());
}

static std::string changed(const TreeModel & model, const ItemReplacement & change,
                           std::vector<BuildLogEntry>* log = NULL)
{
    return changed(model, std::vector<ItemReplacement>(1, change), log);
}

// The offsets at which two strings of the same size differ
static std::vector<size_t> differences(const std::string & left, const std::string & right)
{
    REQUIRE(left.size() == right.size());
    std::vector<size_t> offsets;
    for (size_t i = 0; i < left.size(); i++) {
        if (left[i] != right[i])
            offsets.push_back(i);
    }
    return offsets;
}

// A volume with a file summed over a CRC32 section, which holds a raw section with the data, and the file's place
static std::string volumeWithCrc32Section(const std::string & data)
{
    return volumeWithSummedFile(crc32Section(ffsSection(EFI_SECTION_RAW, data)));
}

TEST_CASE("Only the new bytes and the fields over them change when an item is replaced")
{
    const std::string image = volumeWithCrc32Section("abcde");
    const std::string expected = volumeWithCrc32Section("vwxyz");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex file = model.index(0, 0, model.index(0, 0, model.index(0, 0)));
    const UModelIndex crc = model.index(0, 0, file);
    const UModelIndex raw = model.index(0, 0, crc);
    std::vector<BuildLogEntry> log;
    CHECK(changed(model, withBody(raw, "vwxyz"), &log) == expected);
    REQUIRE(log.size() == 3);
    CHECK(log[0].index == raw);
    CHECK(log[0].result == BuildResults::Replaced);
    CHECK(log[0].text == UString("Body replaced"));
    REQUIRE(log[0].written.size() == 1);
    CHECK(log[0].written[0].first == image.find("abcde"));
    CHECK(log[0].written[0].second == image.find("abcde") + 5);
    CHECK(log[1].index == crc);
    CHECK(log[1].causes == std::vector<UModelIndex>(1, raw));
    CHECK(log[2].index == file);
    CHECK(log[2].causes == std::vector<UModelIndex>(1, raw));

    // As a whole, with the header the section had, and with one that states another size
    CHECK(changed(model, withItem(raw, ffsSection(EFI_SECTION_RAW, "vwxyz")), &log) == expected);
    CHECK(log[0].text == UString("Replaced"));
    CHECK(log[0].written[0].first == image.find("abcde") - 4);
    std::string shorter = ffsSection(EFI_SECTION_RAW, "vwxyz");
    shorter[0] = 5;
    CHECK(changed(model, withItem(raw, shorter), &log) == expected);
    REQUIRE(log.size() == 4);
    CHECK(log[1].index == raw);
    CHECK(log[1].text == UString("Section size: 9h, was 5h"));
    CHECK(log[1].causes.empty());
}

TEST_CASE("Putting the old bytes back gives the image as it was")
{
    const std::string image = volumeWithCrc32Section("abcde");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex volume = model.index(0, 0, model.index(0, 0));
    const UModelIndex raw = model.index(0, 0, model.index(0, 0, model.index(0, 0, volume)));
    const std::string other = changed(model, withBody(raw, "vwxyz"));
    CHECK(other != image);
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(toBytes(other)) == U_SUCCESS);
    CHECK(otherParser.getMessages().size() == parser.getMessages().size());
    const UModelIndex otherVolume = otherModel.index(0, 0, otherModel.index(0, 0));
    const UModelIndex otherRaw =
        otherModel.index(0, 0, otherModel.index(0, 0, otherModel.index(0, 0, otherVolume)));
    CHECK(changed(otherModel, withBody(otherRaw, "abcde")) == image);
    // The item as it is changes nothing
    CHECK(changed(model, withBody(raw, "abcde")) == image);
    CHECK(changed(model, withItem(volume, byteString(model.full(volume)))) == image);
}

TEST_CASE("Wrong fields that don't cover a change stay wrong when an item is replaced")
{
    // Both files have a wrong header checksum, and so does the volume. The data of the second file is summed
    const BlockedFile files;
    std::string image = files.image;
    image[files.offset + 16] = '\xFE';
    image[0x32] = '\xFD';
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex volume = model.index(0, 0, model.index(0, 0));
    const UModelIndex first = model.index(0, 0, volume);
    std::vector<BuildLogEntry> log;
    std::string expected = image;
    expected.replace(FIRST_FILE + 24, 5, "vwxyz");
    CHECK(changed(model, withBody(first, "vwxyz"), &log) == expected);
    CHECK(log.size() == 1);

    // A wrong checksum that covers the change becomes right, and the header checksum still isn't touched
    const UModelIndex second = model.index(1, 0, volume);
    const UModelIndex crc = model.index(0, 0, second);
    const std::string result = changed(model, withBody(model.index(0, 0, crc), "vwxyz"), &log);
    REQUIRE(log.size() == 3);
    CHECK(log[1].index == crc);
    CHECK(log[1].causes.empty());
    CHECK(log[2].index == second);
    CHECK(result[files.offset + 16] == '\xFE');
    CHECK(result.substr(0, files.offset) == image.substr(0, files.offset));
    const std::string right = crc32Section(ffsSection(EFI_SECTION_RAW, "vwxyz"));
    CHECK(result.substr(files.offset + 24, right.size()) == right);
}

TEST_CASE("A file that is replaced as a whole gets right checksums")
{
    const std::string image = ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde")));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex file = model.index(0, 0, model.index(0, 0, model.index(0, 0)));
    const std::string right = ffsFile(0x42, EFI_FV_FILETYPE_FREEFORM, "vwxyz");
    std::string wrong = right;
    wrong[16] = '\x11';
    wrong[17] = '\x22';
    wrong[20] = '\x33';
    std::vector<BuildLogEntry> log;
    const std::string result = changed(model, withItem(file, wrong), &log);
    CHECK(result.substr(FIRST_FILE, right.size()) == right);
    CHECK(result.substr(0, FIRST_FILE) == image.substr(0, FIRST_FILE));
    REQUIRE(log.size() == 4);
    CHECK(log[1].text == UString("File size: 1Dh, was 33h"));
    for (size_t i = 1; i < log.size(); i++)
        CHECK(log[i].causes.empty());

    // Nothing is said about checksums that are right from the start
    (void)changed(model, withItem(file, right), &log);
    CHECK(log.size() == 1);
}

TEST_CASE("A checksum of the old item in a new one is wrong from the start, and not for a change")
{
    const std::string image = volumeWithCrc32Section("abcde");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex file = model.index(0, 0, model.index(0, 0, model.index(0, 0)));
    std::string other = byteString(model.full(file));
    other.back() = 'X';
    std::vector<BuildLogEntry> log;
    (void)changed(model, withItem(file, other), &log);
    REQUIRE(log.size() == 2);
    REQUIRE(log[1].written.size() == 1);
    CHECK(log[1].written[0].first == FIRST_FILE + 17); // The data checksum
    CHECK(log[1].causes.empty());
}

TEST_CASE("A field that a change brings about names that change")
{
    // HP's version block states no checksum
    const std::string block = std::string("$SIG0F.0A68PVI") + std::string(14, '\0') + std::string(4, '\xFF');
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(volumeEndingWith(block, 0)) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::HpVersionBlock);
    REQUIRE(index.isValid());
    std::string body = byteString(model.body(index));
    body[body.size() - 1] = '\0';
    std::vector<BuildLogEntry> log;
    (void)changed(model, withBody(index, body), &log);
    size_t found = 0;
    for (size_t i = 0; i < log.size(); i++) {
        if (str(log[i].text).find("HP version block checksum: ") != 0)
            continue;
        found += 1;
        CHECK(log[i].causes == std::vector<UModelIndex>(1, index));
    }
    CHECK(found == 1);
}

TEST_CASE("A checksum that a change writes over gets its right value, whether it was right or wrong")
{
    // The words of the volume add up to 0 with the right checksum
    const std::string block = std::string("$SIG0F.0A68PVI") + std::string(18, '\0');
    std::string right = byteString(volumeEndingWith(block, 0));
    const size_t place = right.size() - sizeof(UINT32);
    UINT32 sum = 0;
    for (size_t offset = 0; offset < right.size(); offset += sizeof(UINT32)) {
        LE_UINT32 word = 0;
        memcpy(&word, right.data() + offset, sizeof(word));
        sum += word;
    }
    put(right, place, 0 - sum, sizeof(UINT32));
    std::string wrong = right;
    wrong[place] ^= 0x11;
    const std::string images[] = { right, wrong };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(images[i])) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::HpVersionBlock);
        REQUIRE(index.isValid());
        std::string body = byteString(model.body(index));
        body[body.size() - 1] ^= 0x5A;
        std::vector<BuildLogEntry> log;
        CHECK(changed(model, withBody(index, body), &log) == right);
        size_t found = 0;
        for (size_t entry = 0; entry < log.size(); entry++) {
            if (str(log[entry].text).find("HP version block checksum: ") != 0)
                continue;
            found += 1;
            CHECK(log[entry].result == BuildResults::Changed);
            CHECK(log[entry].causes == std::vector<UModelIndex>(1, index));
        }
        CHECK(found == 1);
    }
    // The change itself can be what makes a wrong one right
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(wrong)) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::HpVersionBlock);
    const std::string body = right.substr(right.size() - block.size());
    std::vector<BuildLogEntry> log;
    CHECK(changed(model, withBody(index, body), &log) == right);
    size_t rightNow = 0;
    for (size_t entry = 0; entry < log.size(); entry++)
        rightNow += log[entry].index == model.parent(index) && log[entry].result == BuildResults::RightNow;
    CHECK(rightNow == 1);
}

TEST_CASE("A new volume keeps the used space it states, as the tree has the free space of the old one")
{
    const std::string plain =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde")), 0x1000);
    const std::string image = withZeroVector(plain, bodyCrc32(plain), 0x68);
    std::vector<std::string> files(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde"));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, "fghij"));
    const std::string otherPlain = ffsVolume(files, 0x1000);
    const std::string other = withZeroVector(otherPlain, bodyCrc32(otherPlain), 0x88);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex volume = model.index(0, 0, model.index(0, 0));
    VOLUME_USED_SPACE_RECORD usedSpaceRecord = { };
    REQUIRE(model.record(volume, usedSpaceRecord));
    CHECK(changed(model, withItem(volume, other)) == other);
    // The body alone leaves the field as it is, and the CRC32 covers the new body
    CHECK(changed(model, withBody(volume, other.substr(FIRST_FILE)))
          == withZeroVector(otherPlain, bodyCrc32(otherPlain), 0x68));
}

TEST_CASE("A new volume gets a CRC32 when it states one, and the old one had it too")
{
    const std::string plain =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde")), 0x1000);
    const std::string otherPlain =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x42, EFI_FV_FILETYPE_RAW, "fghij")), 0x1000);
    const std::string with = withZeroVector(plain, bodyCrc32(plain), 0x68);
    const std::string without = withZeroVector(plain, 0, 0x68);
    const struct {
        std::string image;
        UINT32 stated;
        UINT32 expected;
    } cases[] = {
        { with, bodyCrc32(otherPlain), bodyCrc32(otherPlain) },
        { with, bodyCrc32(plain), bodyCrc32(otherPlain) },
        { with, 0, 0 },
        // What isn't the CRC32 is other data for the parser as well
        { without, 0, 0 },
        { without, 0x12345678, 0x12345678 },
        { without, bodyCrc32(otherPlain), bodyCrc32(otherPlain) },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(cases[i].image)) == U_SUCCESS);
        const UModelIndex volume = model.index(0, 0, model.index(0, 0));
        CHECK(changed(model, withItem(volume, withZeroVector(otherPlain, cases[i].stated, 0x68)))
              == withZeroVector(otherPlain, cases[i].expected, 0x68));
    }
}

TEST_CASE("A new volume in the place of one cut short gets its length and checksum")
{
    const std::string image = ffsVolume(std::vector<std::string>(), 0x10000).substr(0, 0x8000);
    const std::string right = ffsVolume(std::vector<std::string>(), 0x8000);
    std::string wrong = right;
    put(wrong, 0x20, 0x10000, 8);
    put(wrong, 0x32, 0x1234, 2);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex volume = model.index(0, 0, model.index(0, 0));
    std::vector<BuildLogEntry> log;
    CHECK(changed(model, withItem(volume, wrong), &log) == right);
    CHECK(log.size() == 3);
    // With another body, the header stays as it is
    const std::string body(image.size() - FIRST_FILE, 'x');
    CHECK(changed(model, withBody(volume, body), &log) == image.substr(0, FIRST_FILE) + body);
    CHECK(log.size() == 1);
}

TEST_CASE("A new file without room for the tail its header asks for gets none")
{
    std::string image = ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "")));
    image[0x37] = 1; // The revision, in which large files are files with a tail
    put(image, 0x32, 0, 2);
    const UByteArray header = toBytes(image.substr(0, FIRST_FILE));
    put(image, 0x32, calculateChecksum16(reinterpret_cast<const UINT16*>(header.constData()), FIRST_FILE), 2);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex file = model.index(0, 0, model.index(0, 0, model.index(0, 0)));
    REQUIRE(model.fullSize(file) == 24);
    std::string tailed = byteString(model.full(file));
    tailed[19] = FFS_ATTRIB_LARGE_FILE;
    const std::string result = changed(model, withItem(file, tailed)).substr(FIRST_FILE, 24);
    CHECK(result.substr(20) == tailed.substr(20)); // The size and the state
}

TEST_CASE("The header of the new file tells how its checksums are calculated")
{
    // In version 3, the header of a large file has 8 bytes more, which are data in the old file
    std::string image =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "12345678abcde")));
    const UByteArray version3 = EFI_FIRMWARE_FILE_SYSTEM3_GUID;
    image.replace(16, 16, version3.constData(), 16);
    put(image, 0x32, 0, 2);
    const UByteArray header = toBytes(image.substr(0, FIRST_FILE));
    put(image, 0x32, calculateChecksum16(reinterpret_cast<const UINT16*>(header.constData()), FIRST_FILE), 2);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    REQUIRE(parser.getMessages().empty());
    const UModelIndex file = model.index(0, 0, model.index(0, 0, model.index(0, 0)));
    std::string large = image.substr(FIRST_FILE, 24) + std::string(8, '\xEE') + "vwxyz";
    large[19] = FFS_ATTRIB_LARGE_FILE | FFS_ATTRIB_CHECKSUM;
    const std::string result = changed(model, withItem(file, large));
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(toBytes(result)) == U_SUCCESS);
    CHECK(otherParser.getMessages().empty());
    const UModelIndex otherFile = otherModel.index(0, 0, otherModel.index(0, 0, otherModel.index(0, 0)));
    CHECK(otherModel.headerSize(otherFile) == 32);
    CHECK(byteString(otherModel.body(otherFile)) == "vwxyz");
}

TEST_CASE("Several items are replaced in one build, also next to each other")
{
    std::vector<std::string> files(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde"));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, "fghij"));
    files.push_back(ffsFile(0x43, EFI_FV_FILETYPE_RAW, "klmno"));
    const std::string image = ffsVolume(files);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex volume = model.index(0, 0, model.index(0, 0));
    std::vector<ItemReplacement> changes(1, withBody(model.index(1, 0, volume), "FGHIJ"));
    changes.push_back(withBody(model.index(0, 0, volume), "ABCDE"));
    std::string expected = image;
    expected.replace(image.find("abcde"), 5, "ABCDE");
    expected.replace(image.find("fghij"), 5, "FGHIJ");
    CHECK(changed(model, changes) == expected);
    CHECK(changed(model, std::vector<ItemReplacement>()) == image);
}

TEST_CASE("A change is made and corrected under a hash, as the hash is for the caller to look at")
{
    const std::string image = volumeWithCrc32Section("abcde");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    addHash(model, root, 0, (UINT32)image.size(), IntegrityResults::Valid);
    const UModelIndex file = model.index(0, 0, model.index(0, 0, root));
    const UModelIndex raw = model.index(0, 0, model.index(0, 0, file));
    CHECK(changed(model, withBody(raw, "vwxyz")) == volumeWithCrc32Section("vwxyz"));
}

TEST_CASE("A change in a file whose state isn't valid is made as well")
{
    std::string image = ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "abcde")));
    image[FIRST_FILE + 23] = '\xE0';
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex file = model.index(0, 0, model.index(0, 0, model.index(0, 0)));
    const std::vector<size_t> offsets = differences(image, changed(model, withBody(file, "abXde")));
    CHECK(offsets == std::vector<size_t>(1, FIRST_FILE + 24 + 2));

    // Also when it lies in an item of the file
    TreeModel otherModel;
    std::string header;
    const std::string section = ffsSection(EFI_SECTION_RAW, "abcde");
    std::string bytes = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section);
    bytes[23] = '\xE0';
    const UModelIndex volume = addVolume(otherModel, bytes, header, 0xFF, 2, 2);
    const UModelIndex otherFile = addBytes(otherModel, Types::File, FIRST_FILE, bytes, "", volume);
    const UModelIndex raw = addBytes(otherModel, Types::Section, 24, section, "", otherFile);
    std::string expected = header + bytes;
    expected.replace(expected.find("abcde"), 5, "abXde");
    CHECK(changed(otherModel, withBody(raw, "abXde")) == expected);
}

TEST_CASE("Items in split data are replaced at both of its places")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        addSplitItems(model, i == 1);
        const UModelIndex root = model.index(0, 0);
        // The rest comes first in the second image
        const UModelIndex split = model.index(i, 0, root);
        const UModelIndex rest = model.index(1 - i, 0, root);
        const std::string places[] = { "HHHHHHHHABCDHHHHefgh", "HHHHHHHHefghHHHHABCD" };
        CHECK(changed(model, withBody(model.index(0, 0, split), "ABCD")) == places[i]);
        const std::string others[] = { "HHHHHHHHabcdHHHHEFGH", "HHHHHHHHEFGHHHHHabcd" };
        CHECK(changed(model, withBody(model.index(1, 0, split), "EFGH")) == others[i]);

        // The item with the rest has the same bytes as one in the whole data, so both can't be replaced at once
        std::vector<ItemReplacement> changes(1, withBody(model.index(0, 0, split), "ABCD"));
        changes.push_back(withBody(rest, "RRRRRRRR"));
        FfsBuilder builder(&model);
        UByteArray image;
        CHECK(builder.replace(root, changes, image).error == ReplaceErrors::Overlapping);
        CHECK(image.isEmpty());
        const std::string alone[] = { "HHHHHHHH????RRRRRRRR", "HHHHRRRRRRRRHHHH????" };
        CHECK(changed(model, changes[1]) == alone[i]);
    }
}

TEST_CASE("The item around the rest of split data is built with a change in it")
{
    TreeModel model;
    const UString name("part");
    const UString none;
    const UByteArray first = toBytes("abcd");
    const UByteArray rest = toBytes("efgh");
    const UModelIndex root = model.addItem(0, Types::Image, 0, name, none, none, UByteArray(),
                                           toBytes("HHHHabcdHHHHefgh"), UByteArray());
    const UModelIndex front = addItem(model, Types::Padding, 0, "abcd", root);
    const UModelIndex back = addItem(model, Types::Padding, 8, "efgh", root);
    const UModelIndex split =
        model.addItem(4, Types::CpdPartition, 0, name, none, none, UByteArray(), first, UByteArray(), front);
    SPLIT_ITEM_RECORD splitRecord = { };
    splitRecord.firstSize = 4;
    splitRecord.restBase = 12;
    REQUIRE(model.addRecord(split, splitRecord));
    model.setUncompressedData(split, first + rest);
    const UModelIndex restItem =
        model.addItem(4, Types::CpdPartition, 0, name, none, none, UByteArray(), rest, UByteArray(), back);
    SPLIT_ITEM_REST_RECORD restRecord = { };
    restRecord.itemBase = 4;
    REQUIRE(model.addRecord(restItem, restRecord));
    const UModelIndex item = addItem(model, Types::Padding, 0, "efgh", split);
    model.setUncompressedData(split, toBytes("HHHHefgh"));
    CHECK(changed(model, withBody(item, "EFGH")) == "HHHHHHHHHHHHEFGH");
}

static std::string tianoSectionOf(const std::string & data, const UINT8 algorithm = COMPRESSION_ALGORITHM_TIANO)
{
    return compressedSection(tianoCompress(toBytes(data), algorithm), (UINT32)data.size());
}

// The first raw section with the text, wherever it is
static UModelIndex rawWith(const TreeModel & model, const UModelIndex & index, const std::string & text)
{
    if (model.subtype(index) == EFI_SECTION_RAW && byteString(model.body(index)) == text)
        return index;
    UModelIndex found;
    for (int i = 0; i < model.rowCount(index) && !found.isValid(); i++)
        found = rawWith(model, model.index(i, 0, index), text);
    return found;
}

// A parsed image with its messages
struct Parsed {
    TreeModel model;
    std::vector<std::string> messages;
    explicit Parsed(const std::string & image)
    {
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        const std::vector<Message> found = parser.getMessages();
        for (size_t i = 0; i < found.size(); i++)
            messages.push_back(std::string(messageToUString(&model, found[i]).toLocal8Bit()));
    }
    UModelIndex raw(const std::string & text) const
    {
        const UModelIndex found = rawWith(model, model.index(0, 0), text);
        REQUIRE(found.isValid());
        return found;
    }
};

TEST_CASE("An item in packed data is replaced, and the data is packed into its place")
{
    const std::string inner = volumeWithSummedFile(ffsSection(EFI_SECTION_RAW, "abcdefgh"));
    const std::string inVolume = ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner);
    const std::string packed[] = {
        lzmaSectionOf(inVolume),
        tianoSectionOf(inVolume),
        tianoSectionOf(inVolume, COMPRESSION_ALGORITHM_EFI11),
        zlibSection(inVolume),
        brotliSection(brotliStream(inVolume) + std::string(0x20, '\0'), inVolume.size(), 0x100000),
    };
    for (size_t i = 0; i < sizeof(packed) / sizeof(packed[0]); i++) {
        CAPTURE(i);
        const std::string image = volumeWithSummedFile(packed[i]);
        const Parsed before(image);
        const UModelIndex raw = before.raw("abcdefgh");
        std::vector<BuildLogEntry> log;
        const std::string result = changed(before.model, withBody(raw, "abcdefgx"), &log);
        const Parsed after(result);
        CHECK(after.raw("abcdefgx").isValid());
        CHECK(after.messages == before.messages);

        // The raw section, the file around it, the packed section, and the file around that
        REQUIRE(log.size() == 4);
        CHECK(log[0].index == raw);
        CHECK(log[0].written.empty());
        CHECK(log[1].index == before.model.parent(raw));
        CHECK(log[1].written.empty());
        const UModelIndex section = log[2].index;
        CHECK(log[2].result == BuildResults::Packed);
        CHECK(log[2].text == UString("Packed again"));
        CHECK(log[2].packedSize == before.model.fullSize(section));
        CHECK(log[2].causes == std::vector<UModelIndex>(1, raw));
        const UINT64 start = before.model.base(section) + before.model.headerSize(section);
        CHECK(log[2].written == ByteRanges(1, std::make_pair(start, start + before.model.bodySize(section))));
        CHECK(log[3].index == before.model.parent(section));
        CHECK(log[3].causes == std::vector<UModelIndex>(1, raw));

        // Nothing moved, and only the packed data and the checksum over it changed
        const std::vector<size_t> offsets = differences(image, result);
        const size_t checksum =
            before.model.base(log[3].index) + offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck) + 1;
        for (size_t k = 0; k < offsets.size(); k++)
            CHECK((offsets[k] == checksum || (offsets[k] >= start && offsets[k] < log[2].written[0].second)));
    }
}

TEST_CASE("Unpacked data that comes out as it was keeps its packed bytes when an item is replaced")
{
    // A stream that our packer wouldn't make
    const std::string section = ffsSection(EFI_SECTION_RAW, "abcdefgh");
    std::string packed = lzmaSectionOf(section) + std::string(3, '\0');
    packed[0] = (char)packed.size();
    const std::string image = volumeWithSummedFile(packed);
    const Parsed before(image);
    std::vector<BuildLogEntry> log;
    CHECK(changed(before.model, withBody(before.raw("abcdefgh"), "abcdefgh"), &log) == image);
    CHECK(log.size() == 1);
}

TEST_CASE("Packed data in packed data is packed from the inside out, for several changes at once")
{
    const std::string sections = ffsSection(EFI_SECTION_RAW, "abcdefgh") + ffsSection(EFI_SECTION_RAW, "stuvwxyz");
    std::string inner = tianoSectionOf(sections);
    inner.resize((inner.size() + 3) / 4 * 4);
    inner += tianoSectionOf(ffsSection(EFI_SECTION_RAW, "12345678"));
    inner.resize((inner.size() + 3) / 4 * 4);
    inner += ffsSection(EFI_SECTION_RAW, "The quick brown fox jumps over it");
    const Parsed before(volumeWithSummedFile(lzmaSectionOf(inner)));
    std::vector<ItemReplacement> changes(1, withBody(before.raw("abcdefgh"), "abcdefgg"));
    changes.push_back(withBody(before.raw("stuvwxyz"), "stuvwxyy"));
    changes.push_back(withBody(before.raw("12345678"), "12341234"));
    // This one makes room for the inner streams, which the outer one can't pack
    changes.push_back(withBody(before.raw("The quick brown fox jumps over it"), std::string(33, 'a')));
    std::vector<BuildLogEntry> log;
    const Parsed after(changed(before.model, changes, &log));
    CHECK(after.messages == before.messages);
    CHECK(after.raw("abcdefgg").isValid());
    CHECK(after.raw("stuvwxyy").isValid());
    CHECK(after.raw("12341234").isValid());
    size_t count = 0;
    for (size_t i = 0; i < log.size(); i++)
        count += log[i].result == BuildResults::Packed;
    CHECK(count == 3);
}

TEST_CASE("A Brotli section states more memory when its unpacker needs more")
{
    // The old stream needs little memory and has enough room behind it
    const std::string simple = ffsSection(EFI_SECTION_RAW, std::string(0x4000, 'a'));
    // Parts that are coded in other ways, each with tables of its own
    std::string mixed;
    for (int i = 0; mixed.size() < 0x4000; i++) {
        const int number = i * 7919 % 1009;
        if (mixed.size() % 0x2000 < 0x1000)
            mixed += "Module " + std::to_string(number) + " of the volume, ";
        else
            mixed += std::string(1, (char)(number & 0xFF)) + std::string(1, (char)(number >> 3)) + "\x48\x8B";
    }
    mixed.resize(0x4000);
    const std::string stream = brotliStream(simple) + std::string(0x3000, '\0');
    const UINT64 sizes[] = { 0x8000, 0x100000 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        const Parsed before(volumeWithSummedFile(brotliSection(stream, simple.size(), sizes[i])));
        const UModelIndex raw = before.raw(std::string(0x4000, 'a'));
        CHECK(statedUnpackerMemory(&before.model, before.model.parent(raw)) == sizes[i]);
        CHECK(statedUnpackerMemory(&before.model, raw) == 0);
        const Parsed after(changed(before.model, withBody(raw, mixed)));
        const UModelIndex section = after.model.parent(after.raw(mixed));
        UByteArray unpacked;
        UINT64 needed = 0;
        CHECK(brotliDecompress(after.model.body(section), unpacked, &needed) == U_SUCCESS);
        const UINT64 stated = sizes[i] > needed ? sizes[i] : needed + 0x30000;
        CHECK(statedUnpackerMemory(&after.model, section) == stated);
    }
}

TEST_CASE("Items that can't be replaced are named with the reason")
{
    TreeModel model;
    const UModelIndex root = addItem(model, Types::Image, 0, std::string(24, '?'));
    const UModelIndex plain = addItem(model, Types::Padding, 4, "abcd", root);
    const UModelIndex packed = addItem(model, Types::Padding, 12, "pack", root);
    const UModelIndex removed = addItem(model, Types::Padding, 20, "gone", root);
    const UModelIndex last = addItem(model, Types::Padding, 20, "last", root);
    model.setAction(removed, Actions::Remove);
    model.setCompressed(packed, true);
    model.setUncompressedData(packed, toBytes("HHHHabcd"));
    const UModelIndex unpacked = addItem(model, Types::Padding, 0, "abcd", packed);
    model.setCompressed(unpacked, true);
    const UModelIndex inRemoved = addItem(model, Types::Padding, 0, "gone", removed);
    const struct {
        ItemReplacement first;
        ItemReplacement second;
        UINT8 error;
    } cases[] = {
        { withBody(last, "good"), withBody(UModelIndex(), "good"), ReplaceErrors::NoSuchItem },
        { withBody(last, "good"), withBody(removed, "good"), ReplaceErrors::NoSuchItem },
        { withBody(last, "good"), withBody(inRemoved, "good"), ReplaceErrors::NoSuchItem },
        { withBody(last, "good"), withBody(plain, "long!"), ReplaceErrors::OtherSize },
        { withBody(last, "good"), withItem(plain, "good"), ReplaceErrors::OtherSize },
        { withBody(last, "good"), withItem(last, "goodgood"), ReplaceErrors::Overlapping },
        { withBody(root, std::string(24, 'x')), withBody(plain, "good"), ReplaceErrors::Overlapping },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ItemReplacement both[] = { cases[i].first, cases[i].second };
        const std::vector<ItemReplacement> changes(std::begin(both), std::end(both));
        FfsBuilder builder(&model);
        UByteArray image = toBytes("old");
        const ReplaceResult result = builder.replace(root, changes, image);
        CHECK(result.error == cases[i].error);
        CHECK(result.index == cases[i].second.index);
        CHECK(image.isEmpty());
    }
    // Only sections have data in a compression that can be packed again
    FfsBuilder builder(&model);
    UByteArray image = toBytes("old");
    const ReplaceResult result =
        builder.replace(root, std::vector<ItemReplacement>(1, withBody(unpacked, "good")), image);
    CHECK(result.error == ReplaceErrors::NotPackable);
    CHECK(result.index == packed);
    CHECK(image.isEmpty());
    // The packed item itself is in the image
    CHECK(changed(model, withBody(packed, "PACK")) == "HHHHHHHHabcdHHHHPACKHHHHlast");
}

TEST_CASE("Only items in the one that is built can be replaced")
{
    TreeModel model;
    const UModelIndex image = addItem(model, Types::Image, 0, "????????");
    const UModelIndex root = addItem(model, Types::Padding, 0, "abcd", image);
    const UModelIndex other = addItem(model, Types::Padding, 4, "efgh", image);
    const struct {
        UModelIndex root;
        UModelIndex item;
        UINT8 error;
        const char* result;
    } cases[] = {
        { root, root, ReplaceErrors::None, "HHHHgood" },
        { root, other, ReplaceErrors::NoSuchItem, "" },
        { root, image, ReplaceErrors::NoSuchItem, "" },
        { UModelIndex(), root, ReplaceErrors::NoSuchItem, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        FfsBuilder builder(&model);
        UByteArray result = toBytes("old");
        const std::vector<ItemReplacement> changes(1, withBody(cases[i].item, "good"));
        CHECK(builder.replace(cases[i].root, changes, result).error == cases[i].error);
        CHECK(byteString(result) == cases[i].result);
    }
    FfsBuilder builder(&model);
    UByteArray result;
    const std::vector<ItemReplacement> none;
    CHECK(builder.replace(UModelIndex(), none, result).error == ReplaceErrors::NoSuchItem);
    CHECK(builder.replace(root, none, result).error == ReplaceErrors::None);
    CHECK(byteString(result) == "HHHHabcd");
}

TEST_CASE("An item in one that its items don't fill can't be replaced")
{
    TreeModel model;
    const UModelIndex root = addItem(model, Types::Image, 0, "????????....");
    const UModelIndex item = addItem(model, Types::Padding, 4, "abcd", root);
    FfsBuilder builder(&model);
    UByteArray image;
    const std::vector<ItemReplacement> changes(1, withBody(item, "good"));
    const ReplaceResult result = builder.replace(root, changes, image);
    CHECK(result.error == ReplaceErrors::ItemsDontFill);
    CHECK(result.index == root);
    CHECK(image.isEmpty());
}

TEST_CASE("Items that aren't filled elsewhere don't keep an item from being replaced")
{
    // Split data and a padding with 4 bytes more than the item in them has
    TreeModel model;
    const UModelIndex root = addItem(model, Types::Image, 0, std::string(48, '?'));
    const UModelIndex split = addItem(model, Types::CpdPartition, 4, "split", root);
    SPLIT_ITEM_RECORD splitRecord = { };
    splitRecord.firstSize = 9;
    splitRecord.restBase = 13;
    REQUIRE(model.addRecord(split, splitRecord));
    model.setUncompressedData(split, toBytes("HHHHabcd...."));
    (void)addItem(model, Types::Padding, 0, "abcd", split);
    const UModelIndex rest = addItem(model, Types::CpdPartition, 13, "rest!", root);
    SPLIT_ITEM_REST_RECORD restRecord = { };
    restRecord.itemBase = 4;
    REQUIRE(model.addRecord(rest, restRecord));
    const UModelIndex unfilled = addItem(model, Types::Padding, 22, "HHHHabcd....", root);
    (void)addItem(model, Types::Padding, 4, "abcd", unfilled);
    const UModelIndex last = addItem(model, Types::Padding, 38, "goes here!", root);
    std::vector<BuildLogEntry> log;
    const std::string expected = "HHHHHHHHsplitHHHHrest!HHHHHHHHabcd....HHHH";
    CHECK(changed(model, withBody(last, "is changed"), &log) == expected + "is changed");
    CHECK(log.size() == 1);
}

TEST_CASE("The same builder rebuilds an image as before after it replaced an item")
{
    const std::string right = volumeWithCrc32Section("abcde");
    const std::string image = withWrongFileChecksum(right);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    const UModelIndex file = model.index(0, 0, model.index(0, 0, root));
    FfsBuilder builder(&model);
    UByteArray result;
    const std::vector<ItemReplacement> changes(1, withBody(model.index(0, 0, model.index(0, 0, file)), "vwxyz"));
    CHECK(builder.replace(root, changes, result).error == ReplaceErrors::None);
    CHECK(builder.rebuildAll(root, result) == U_SUCCESS);
    CHECK(byteString(result) == right);
    CHECK(builder.log().size() == 1);
}
}
