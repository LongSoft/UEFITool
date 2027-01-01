/* qualcomm_image_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of Qualcomm's ELF files.
 */

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "../../certificates.h"
#include "../../der.h"
#include "../../parsercontext.h"
#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/parsed_image.h"
#include "../../../tests/unit/qualcomm_images.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_volume.h"
#include "qualcomm_hash_segment.h"
#include "qualcomm_image.h"

namespace {

TEST_SUITE_BEGIN("qualcomm_image");

// Around a file, so that it is neither the whole image nor at its start
static const std::string AROUND(0x100, '\xFF');

static std::string volumeWithFile()
{
    return ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc")), 0x1000);
}

// One that has to lie at a multiple of 1000h
static std::string alignedVolume()
{
    std::string volume = volumeWithFile();
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Attributes), 0xCFEFF, 4);
    sumVolumeHeader(volume);
    return volume;
}

// The items below one, each by its type, name, offset and size
static std::string itemsBelow(const TreeModel & model, const UModelIndex & index)
{
    std::string items;
    const std::vector<UModelIndex> children = childrenOf(model, index);
    for (size_t i = 0; i < children.size(); i++) {
        items += str(itemTypeToUString(model.type(children[i])))
            + ", "
            + str(model.name(children[i]))
            + str(usprintf(": %Xh+%Xh\n", model.offset(children[i]), model.fullSize(children[i])));
    }
    return items;
}

TEST_CASE("An ELF file with a hash segment has an item for each segment with data")
{
    for (int large = 0; large <= 1; large++) {
        CAPTURE(large);
        TestElfFile file = elfFileWith(volumeWithFile(), 0x9FC00000, large != 0);
        TestSegment blank(QualcommSegments::Data, "", 0x9FD00000);
        blank.memorySize = 0x2000;
        file.add(blank);
        file.add(TestSegment(QualcommSegments::Data, std::string(0x20, 'x'), 0x9FE00000));
        const std::vector<size_t> places = file.places();
        const Parsed image(AROUND + file.make() + AROUND);
        const UModelIndex item = firstItem(image.model, Types::QualcommImage);
        REQUIRE(item.isValid());
        CHECK(image.model.base(item) == AROUND.size());
        CHECK(image.model.fullSize(item) == file.make().size());
        std::string expected = str(usprintf("ELF headers, ELF headers: 0h+%Xh\n", (UINT32)file.headersSize()));
        if (places[0] > file.headersSize())
            expected += str(usprintf("Padding, Padding: %Xh+%Xh\n", (UINT32)file.headersSize(),
                                     (UINT32)(places[0] - file.headersSize())));
        expected += str(usprintf("Hash segment, Segment 1: %Xh+80h\nELF segment, Segment 2: %Xh+1000h\n"
                                 "ELF segment, Segment 4: %Xh+20h\n",
                                 (UINT32)places[0], (UINT32)places[1], (UINT32)places[3]));
        CHECK(itemsBelow(image.model, item) == expected);
        CHECK(countItems(image.model, Types::Volume) == 1);
        const std::string info = str(image.model.info(item));
        const char* const className = large != 0 ? "Class: 64-bit\n" : "Class: 32-bit\n";
        CHECK(info.find(className) != std::string::npos);
        CHECK(info.find("Entry point: 80001000h\n") != std::string::npos);
        CHECK(info.find("Segments: 5\n") != std::string::npos);
        CHECK(info.find("Segment 3: no data, 2000h bytes at 9FD00000h\n") != std::string::npos);
        const std::string segmentInfo = str(image.model.info(childrenOf(image.model, item).back()));
        CHECK(segmentInfo.find("Load address: 9FE00000h\n") != std::string::npos);
    }
}

TEST_CASE("A volume in a segment is aligned by its load address")
{
    // A place in the file that is no multiple of the volume's alignment
    const UINT64 place = 0x2010;
    UINT64 address = 0x9FC00000;
    std::string front;
    bool unaligned = false;
    SUBCASE("At its start") { }
    SUBCASE("Behind other data")
    {
        front = std::string(0x1000, 'x');
    }
    SUBCASE("At an odd address")
    {
        address += 0x10;
        unaligned = true;
    }
    SUBCASE("At an address that is no multiple only by the data in front of it")
    {
        front = std::string(0x800, 'x');
        unaligned = true;
    }
    TestElfFile file = elfFileWith(front + alignedVolume(), address);
    file.segments[1].place = place;
    const Parsed image(AROUND + file.make());
    REQUIRE(countItems(image.model, Types::Volume) == 1);
    CHECK((image.messagesWith("Unaligned volume") != 0) == unaligned);
}

TEST_CASE("Outside of a segment a volume is aligned by its place, as before")
{
    const Parsed image(AROUND + elfFileWith("data").make() + AROUND + alignedVolume());
    REQUIRE(countItems(image.model, Types::QualcommImage) == 1);
    CHECK(image.messagesWith("Unaligned volume") == 1);
}

TEST_CASE("An ELF file in a segment is parsed too")
{
    const std::string inner = elfFileWith(alignedVolume(), 0x80400000).make();
    TestElfFile file = elfFileWith("data");
    file.add(TestSegment(QualcommSegments::NestedElf, inner, 0x14000010));
    const Parsed image(AROUND + file.make());
    REQUIRE(countItems(image.model, Types::QualcommImage) == 2);
    const UModelIndex outer = firstItem(image.model, Types::QualcommImage);
    const UModelIndex nested = image.model.index(0, 0, childrenOf(image.model, outer).back());
    CHECK(image.model.type(nested) == Types::QualcommImage);
    // The address of the inner segment counts
    CHECK(countItems(image.model, Types::Volume) == 1);
    CHECK(image.messagesWith("Unaligned volume") == 0);
}

TEST_CASE("ELF files behind each other are items of their own, also a first one without hashes")
{
    TestElfFile first;
    first.hasHeadersSegment = false;
    first.add(TestSegment(QualcommSegments::Data, std::string(0x40, 'x'), 0x1000));
    const Parsed image(first.make() + elfFileWith("one").make() + elfFileWith("two").make() + AROUND);
    const std::vector<UModelIndex> items = childrenOf(image.model, image.model.index(0, 0));
    REQUIRE(items.size() == 4);
    for (size_t i = 0; i < 3; i++)
        CHECK(image.model.type(items[i]) == Types::QualcommImage);
    CHECK(image.model.type(items[3]) == Types::Padding);
    CHECK(countItems(image.model, Types::QualcommHashSegment) == 2);
}

TEST_CASE("What follows an ELF file in front of an item found before keeps its place")
{
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>());
    const std::string file = elfFileWith("one").make();
    const std::string volume = volumeWithFile();
    bytes.replace(0x1000, file.size(), file);
    bytes.replace(0x8000, volume.size(), volume);
    const Parsed image(bytes);
    const UModelIndex elf = firstItem(image.model, Types::QualcommImage);
    const UModelIndex behind = firstItem(image.model, Types::Volume);
    REQUIRE(elf.isValid());
    REQUIRE(behind.isValid());
    REQUIRE(image.model.parent(behind) == image.model.parent(elf));
    CHECK(behind.row() == elf.row() + 2); // With a padding between them
}

TEST_CASE("An ELF file that isn't Qualcomm's stays a padding, and what is in it is found")
{
    TestElfFile other;
    other.hasHeadersSegment = false;
    other.add(TestSegment(QualcommSegments::Data, volumeWithFile(), 0x1000));
    std::string image;
    int count = 0;
    SUBCASE("Alone")
    {
        image = other.make() + AROUND;
    }
    SUBCASE("In front of another one")
    {
        image = other.make() + other.make() + AROUND;
    }
    SUBCASE("With other data between it and one of Qualcomm's")
    {
        image = other.make() + AROUND + elfFileWith("data").make();
        count = 1;
    }
    const Parsed parsed(image);
    CHECK(countItems(parsed.model, Types::QualcommImage) == count);
    CHECK(countItems(parsed.model, Types::Volume) >= 1);
}

// Each hash of the image's segments as its result, and the place it covers from the start of the image
static std::string segmentHashes(const Parsed & image)
{
    const UModelIndex item = firstItem(image.model, Types::QualcommImage);
    const std::vector<INTEGRITY_RECORD> records = integrityOf(
        image.model, firstItem(image.model, Types::QualcommHashSegment), IntegrityMechanisms::QualcommSegmentHash);
    std::string text;
    for (size_t i = 0; i < records.size(); i++)
        text += str(integrityResultToUString(records[i].result))
            + str(usprintf(" %Xh+%Xh\n", (UINT32)records[i].offset - image.model.base(item),
                           (UINT32)records[i].size));
    return text;
}

static TestHashSegment uefiHashes(const UINT32 version = QUALCOMM_HASH_VERSION_7)
{
    static const UINT32 UEFI = 9;
    TestHashSegment hashes(version);
    hashes.commonMetadata = std::string(0x18, '\0');
    put(hashes.commonMetadata, offsetof(QUALCOMM_METADATA, SoftwareId), UEFI, sizeof(UINT32));
    return hashes;
}

TEST_CASE("The hashes of all segments with data are verified")
{
    for (int isShort = 0; isShort <= 1; isShort++) {
        CAPTURE(isShort);
        TestElfFile file = elfFileWith(volumeWithFile());
        TestSegment blank(QualcommSegments::Data, "");
        blank.memorySize = 0x2000;
        file.add(blank);
        file.add(TestSegment(QualcommSegments::Data, std::string(0x20, 'x')));
        const std::string elf = hashedElfFile(file, uefiHashes(), isShort != 0);
        const Parsed image(AROUND + elf + AROUND);
        const size_t hashSize = isShort != 0 ? SHA256_HASH_SIZE : SHA384_HASH_SIZE;
        file.segments[0].data.resize(sizeof(QUALCOMM_HASH_HEADER_7) + 0x18 + file.count() * hashSize);
        const std::vector<size_t> places = file.places();
        CHECK(segmentHashes(image)
              == str(usprintf("valid 0h+%Xh\nvalid %Xh+1000h\nvalid %Xh+20h\n", (UINT32)file.headersSize(),
                              (UINT32)places[1], (UINT32)places[3])));
        CHECK(image.messagesWith("QCOM") == 0);
        CHECK(image.messagesWith("Hash of segment") == 0);
        const UModelIndex item = firstItem(image.model, Types::QualcommImage);
        CHECK(str(image.model.text(item)) == "UEFI");
        const std::string info = str(image.model.info(firstItem(image.model, Types::QualcommHashSegment)));
        CHECK(info.find("Version: 7\n") != std::string::npos);
        const char* const algorithm = isShort != 0 ? "Hash algorithm: SHA-256\n" : "Hash algorithm: SHA-384\n";
        CHECK(info.find(algorithm) != std::string::npos);
        CHECK(info.find("Software ID: 9h (UEFI)\n") != std::string::npos);
        const std::vector<UModelIndex> children = childrenOf(image.model, item);
        CHECK(str(image.model.info(children.front())).find("Hash: valid") != std::string::npos);
        CHECK(str(image.model.info(children.back())).find("Hash: valid") != std::string::npos);
    }
}

TEST_CASE("A changed segment has a wrong hash, and the others stay valid")
{
    std::string elf = hashedElfFile(elfFileWith(volumeWithFile()), uefiHashes());
    elf.back() = (char)(elf.back() ^ 1);
    const Parsed image(AROUND + elf);
    CHECK(image.messagesWith("Hash of segment 2 is invalid") == 1);
    CHECK(image.messagesWith("Hash of segment") == 1);
    const std::string hashes = segmentHashes(image);
    CHECK(hashes.find("valid 0h+") == 0);
    CHECK(hashes.find("\ninvalid ") != std::string::npos);
    const UModelIndex item = firstItem(image.model, Types::QualcommImage);
    const std::string info = str(image.model.info(childrenOf(image.model, item).back()));
    CHECK(info.find("Hash: invalid\n") != std::string::npos);
    CHECK(info.find("Stored hash: ") != std::string::npos);
    CHECK(info.find("Computed hash: ") != std::string::npos);
}

TEST_CASE("Each of several overlapping segments has a hash of its own")
{
    TestElfFile file = elfFileWith(volumeWithFile());
    const UINT64 place = 0x2000;
    TestSegment whole(QualcommSegments::Data, std::string(0x60, 'a'), 0x1000);
    whole.place = place;
    file.add(whole);
    TestSegment part(QualcommSegments::Data, std::string(0x50, 'a'), 0x1020);
    part.place = place + 0x20;
    file.add(part);
    std::string elf = hashedElfFile(file, uefiHashes());
    elf[(size_t)place] = 'b'; // Only in the first of the two
    const Parsed image(AROUND + elf);
    const std::string hashes = segmentHashes(image);
    CHECK(hashes.find("invalid 2000h+60h\nvalid 2020h+50h\n") != std::string::npos);
    CHECK(image.messagesWith("Hash of segment 3 is invalid") == 1);
    CHECK(image.messagesWith("Hash of segment 4 is invalid") == 0);
    const UModelIndex item = firstItem(image.model, Types::QualcommImage);
    const std::string info = str(image.model.info(childrenOf(image.model, item).back()));
    CHECK(info.find("Hash of segment 3: invalid\n") != std::string::npos);
    CHECK(info.find("Hash of segment 4: valid") != std::string::npos);
}

TEST_CASE("The segments of an image are hashed as long as the budget for all hashes lasts")
{
    TestElfFile file = elfFileWith(volumeWithFile());
    file.add(TestSegment(QualcommSegments::Data, std::string(0x20, 'x')));
    const std::string elf = hashedElfFile(file, uefiHashes());
    const UINT64 needed = file.headersSize() + 0x1000 + 0x20;
    for (UINT32 missing = 0; missing < 2; missing++) {
        CAPTURE(missing);
        TreeModel model;
        ParserContext context(&model);
        context.hashingBudget = needed - missing;
        REQUIRE(parseQualcommImage(context, toBytes(elf), 0, UModelIndex()) == U_SUCCESS);
        const std::vector<INTEGRITY_RECORD> records = integrityOf(
            model, firstItem(model, Types::QualcommHashSegment), IntegrityMechanisms::QualcommSegmentHash);
        REQUIRE(records.size() == 3);
        CHECK(records[1].result == IntegrityResults::Valid);
        CHECK((records[2].result == IntegrityResults::Valid) == (missing == 0));
        CHECK((records[2].result == IntegrityResults::NotVerified) == (missing == 1));
        const UModelIndex last = childrenOf(model, firstItem(model, Types::QualcommImage)).back();
        const std::string line = "Hash: not verified, there is too much to hash";
        CHECK((str(model.info(last)).find(line) != std::string::npos) == (missing == 1));
        // What can't be hashed as a whole takes nothing
        CHECK(context.hashingBudget == missing * 0x1F);
    }
}

TEST_CASE("Only the first hash segment has the hashes, and another one is a segment without any")
{
    TestElfFile file = elfFileWith(volumeWithFile());
    file.add(TestSegment(QualcommSegments::Hashes, std::string(0x400, '3')));
    const Parsed image(AROUND + hashedElfFile(file, uefiHashes()));
    CHECK(countItems(image.model, Types::QualcommHashSegment) == 1);
    CHECK(image.messagesWith("Hash of segment") == 0);
    const UModelIndex item = firstItem(image.model, Types::QualcommImage);
    const UModelIndex second = childrenOf(image.model, item).back();
    CHECK(image.model.type(second) == Types::ElfSegment);
    CHECK(image.model.records(second, RecordKinds::Integrity).empty());
    CHECK(image.model.records(second, RecordKinds::StoredHash).empty());
    const std::string info = str(image.model.info(second));
    CHECK(info.find("Hash: not verified, the file has another segment with hashes") != std::string::npos);
    CHECK(info.find("Version: ") == std::string::npos);
    CHECK(image.messagesWith("Segment 3 is a second one with hashes, and no hash covers it") == 1);
}

TEST_CASE("A hash segment without a table that fits says so, and nothing is verified")
{
    const Parsed image(AROUND + elfFileWith(volumeWithFile()).make());
    CHECK(segmentHashes(image).empty());
    CHECK(image.messagesWith("Hash of segment") == 0);
    CHECK(str(image.model.info(firstItem(image.model, Types::QualcommHashSegment))).find("Hashes: not verified, ")
          != std::string::npos);
    CHECK(str(image.model.text(firstItem(image.model, Types::QualcommImage))).empty());
}

TEST_CASE("The hash of a segment protects the volume in it")
{
    const Parsed image(AROUND + hashedElfFile(elfFileWith(volumeWithFile()), uefiHashes()) + AROUND);
    const UModelIndex volume = firstItem(image.model, Types::Volume);
    CHECK(image.model.coverage(volume) == ItemCoverage::Full);
    CHECK(image.model.coverageResult(volume) == IntegrityResults::Valid);
    // Each recorded place in the table holds the hash of what it covers
    const std::string stored =
        storedHashes(image.model, firstItem(image.model, Types::QualcommHashSegment), image.bytes);
    CAPTURE(stored);
    CHECK(stored.find("SHA-384 at 40h over ") == 0);
    CHECK(std::count(stored.begin(), stored.end(), '\n') == 2);
    CHECK(stored.find("wrong") == std::string::npos);
}

TEST_CASE("The info of a hash segment shows what is set in the metadata, and no serial number")
{
    TestHashSegment hashes = uefiHashes();
    hashes.vendorMetadata = std::string(sizeof(QUALCOMM_METADATA_7), '\0');
    const std::string elf = hashedElfFile(elfFileWith(volumeWithFile()), hashes);
    const Parsed blank(AROUND + elf);
    const std::string blankInfo = str(blank.model.info(firstItem(blank.model, Types::QualcommHashSegment)));
    CHECK(blankInfo.find("Anti-rollback version: 0\n") != std::string::npos);
    CHECK(blankInfo.find("Vendor ID") == std::string::npos);
    CHECK(blankInfo.find("Product ID") == std::string::npos);
    CHECK(blankInfo.find("Serial numbers") == std::string::npos);

    put(hashes.vendorMetadata, offsetof(QUALCOMM_METADATA_7, VendorId), 0x51, sizeof(UINT32));
    put(hashes.vendorMetadata, offsetof(QUALCOMM_METADATA_7, ProductId), 0x622B, sizeof(UINT32));
    put(hashes.vendorMetadata, offsetof(QUALCOMM_METADATA_7, SerialNumbers), 0x11223344, sizeof(UINT32));
    const Parsed image(AROUND + hashedElfFile(elfFileWith(volumeWithFile()), hashes));
    const std::string info = str(image.model.info(firstItem(image.model, Types::QualcommHashSegment)));
    CHECK(info.find("Vendor ID: 51h\n") != std::string::npos);
    CHECK(info.find("Product ID: 622Bh\n") != std::string::npos);
    CHECK(info.find("Serial numbers: 1, not shown\n") != std::string::npos);
    CHECK(info.find("11223344") == std::string::npos);
    CHECK(info.find("287454020") == std::string::npos);
}

static std::string hashSegmentInfo(const Parsed & image)
{
    return str(image.model.info(firstItem(image.model, Types::QualcommHashSegment)));
}

static std::vector<INTEGRITY_RECORD> signatureRecords(const Parsed & image)
{
    return integrityOf(image.model, firstItem(image.model, Types::QualcommHashSegment),
                       IntegrityMechanisms::QualcommSignature);
}

TEST_CASE("The info of a signed image tells who signed it and how")
{
    const Parsed image(AROUND + TestSignedImage(QUALCOMM_HASH_VERSION_8).make());
    const std::string info = hashSegmentInfo(image);
    CAPTURE(info);
    CHECK(info.find("Vendor's signature: valid\n") != std::string::npos);
    CHECK(info.find("Vendor's certificates: valid\n") != std::string::npos);
    CHECK(info.find("Vendor's signer: Test Vendor Signer\n") != std::string::npos);
    CHECK(info.find("Vendor's scheme: ECDSA P-384 with SHA-384\n") != std::string::npos);
    CHECK(info.find("Vendor's root certificate hash: ") != std::string::npos);
    CHECK(info.find("Qualcomm's signature: valid\n") != std::string::npos);
    CHECK(info.find("Qualcomm's signer: Test Chip Signer\n") != std::string::npos);
    CHECK(image.messagesWith("QCOM") == 0);
    CHECK(image.messagesWith("ignature") == 0);

    const Parsed old(AROUND + TestSignedImage(QUALCOMM_HASH_VERSION_3).make());
    const std::string oldInfo = hashSegmentInfo(old);
    CHECK(oldInfo.find("Vendor's scheme: RSA PKCS#1 with IDs, SHA-256\n") != std::string::npos);
    CHECK(oldInfo.find("Qualcomm's") == std::string::npos);
    CHECK(str(old.model.text(firstItem(old.model, Types::QualcommImage))) == "UEFI");

    const Parsed pss(AROUND + TestSignedImage(QUALCOMM_HASH_VERSION_5).make());
    CHECK(hashSegmentInfo(pss).find("Vendor's scheme: RSA PSS with SHA-256\n") != std::string::npos);
}

TEST_CASE("The info says when the root certificate isn't in the file")
{
    TestSignedImage test(QUALCOMM_HASH_VERSION_8);
    std::string & certificates = test.hashes.vendorCertificates;
    const std::vector<Certificate> chain = readCertificates(toBytes(certificates));
    REQUIRE(chain.size() == 3);
    const size_t rootSize = (size_t)chain[2].bytes.size();
    certificates.replace((size_t)(chain[0].bytes.size() + chain[1].bytes.size()), rootSize,
                         std::string(rootSize, '\xFF'));
    const std::string info = hashSegmentInfo(Parsed(AROUND + test.make()));
    CHECK(info.find("Vendor's certificates: valid\n") != std::string::npos);
    CHECK(info.find("Vendor's root certificate: not in the file\n") != std::string::npos);
    CHECK(info.find("Vendor's last certificate hash: ") != std::string::npos);
    CHECK(info.find("Vendor's root certificate hash") == std::string::npos);
    CHECK(info.find("Qualcomm's root certificate hash: ") != std::string::npos);
}

TEST_CASE("The hashes of the root certificates are kept for the builder")
{
    const Parsed image(AROUND + TestSignedImage(QUALCOMM_HASH_VERSION_8).make());
    const UModelIndex segment = firstItem(image.model, Types::QualcommHashSegment);
    const std::vector<ItemRecord> records = image.model.records(segment, RecordKinds::RootCertificate);
    REQUIRE(records.size() == 2);
    const std::string info = hashSegmentInfo(image);
    const UINT8 signers[] = { CertificateSigners::Vendor, CertificateSigners::Qualcomm };
    for (size_t i = 0; i < records.size(); i++) {
        CAPTURE(i);
        ROOT_CERTIFICATE_RECORD root = { };
        REQUIRE(ByteReader(records[i].data).read(0, root));
        CHECK(root.signer == signers[i]);
        CHECK(root.algorithm == TCG_HASH_ALGORITHM_ID_SHA384);
        const std::string hash = str(hexBytes(std::string(reinterpret_cast<const char*>(root.hash), 0x30)));
        CHECK(info.find("root certificate hash: " + hash.substr(0, 0x20)) != std::string::npos);
    }

    const Parsed old(AROUND + TestSignedImage(QUALCOMM_HASH_VERSION_3).make());
    const UModelIndex oldSegment = firstItem(old.model, Types::QualcommHashSegment);
    CHECK(old.model.records(oldSegment, RecordKinds::RootCertificate).size() == 1);
}

TEST_CASE("Certificates with a key of a kind that isn't known aren't verified")
{
    TestSignedImage test(QUALCOMM_HASH_VERSION_8);
    const std::string curve = bytesOfHex("2B81040022");
    std::string & certificates = test.hashes.vendorCertificates;
    const std::vector<Certificate> chain = readCertificates(toBytes(certificates));
    REQUIRE(chain.size() == 3);
    // The key of the root signs the certificate in front of it, and none is behind it
    const size_t place = certificates.find(curve, (size_t)(chain[0].bytes.size() + chain[1].bytes.size()));
    REQUIRE(place != std::string::npos);
    certificates[place + curve.size() - 1] = '\x23';
    const Parsed image(AROUND + test.make());
    const std::string info = hashSegmentInfo(image);
    CHECK(info.find("Vendor's signature: valid\n") != std::string::npos);
    CHECK(info.find("Vendor's certificates: not verified\n  the kind of a key isn't known\n")
          != std::string::npos);
    CHECK(info.find("Qualcomm's certificates: valid\n") != std::string::npos);
    CHECK(image.messagesWith("don't lead to its root") == 0);
}

TEST_CASE("A signer without a common name goes by its organization, and one without any name has no line")
{
    const std::string organization = "Vendor's signer: Test Vendor Signer\n";
    const struct {
        char type; // Of what stands in place of the common name
        const char* line;
    } cases[] = { { '\x0A', organization.c_str() }, { '\x06', "" } }; // An organization, a country
    TestSignedImage test(QUALCOMM_HASH_VERSION_7);
    const std::string commonName("\x06\x03\x55\x04\x03", 5);
    std::string & certificates = test.hashes.vendorCertificates;
    const size_t subject = certificates.find("Test Vendor Signer");
    REQUIRE(subject != std::string::npos);
    const size_t place = certificates.rfind(commonName, subject);
    REQUIRE(place != std::string::npos);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        certificates[place + commonName.size() - 1] = cases[i].type;
        const std::string info = hashSegmentInfo(Parsed(AROUND + test.make()));
        CHECK(info.find("Vendor's signature: valid\n") != std::string::npos);
        CHECK(info.find(cases[i].line) != std::string::npos);
        const bool hasLine = info.find("Vendor's signer") != std::string::npos;
        CHECK(hasLine == (cases[i].line[0] != '\0'));
    }
}

// An element of DER with another text in the place of this one, and with the lengths that follow from it
static std::string withOtherText(const UByteArray & der, const DerElement & element, const std::string & text,
                                 const std::string & other)
{
    const UByteArray bytes = derValueOf(der, element);
    const std::string value(bytes.constData(), (size_t)bytes.size());
    if (value == text)
        return derElement(element.tag, other);
    if (element.tag != DER_TAG_SEQUENCE && element.tag != DER_TAG_SET)
        return derElement(element.tag, value);
    std::string changed;
    DerChildren children = derChildrenOf(der, element);
    DerElement child;
    while (readNextDer(children, child))
        changed += withOtherText(der, child, text, other);
    return derElement(element.tag, changed);
}

TEST_CASE("A signer's name that doesn't fit on the line of its label is below it")
{
    TestSignedImage test(QUALCOMM_HASH_VERSION_7);
    const std::string certificates = test.hashes.vendorCertificates;
    const UByteArray der = toBytes(certificates);
    DerElement first;
    REQUIRE(readDerElement(der, 0, (UINT32)der.size(), first));
    // "Vendor's signer: " has 17 characters
    for (size_t size = 43; size <= 44; size++) {
        CAPTURE(size);
        const std::string name(size, 'N');
        test.hashes.vendorCertificates =
            withOtherText(der, first, "Test Vendor Signer", name) + certificates.substr(first.end);
        const std::string info = hashSegmentInfo(Parsed(AROUND + test.make()));
        CAPTURE(info);
        const std::string between = size == 43 ? " " : "\n  ";
        CHECK(info.find("\nVendor's signer:" + between + name + "\nVendor's scheme: ") != std::string::npos);
    }
}

TEST_CASE("Wrong signatures and certificates have a message each")
{
    TestSignedImage test(QUALCOMM_HASH_VERSION_8);
    test.hashes.qualcommMetadata.back() ^= 1;
    const size_t name = test.hashes.vendorCertificates.find("Test Vendor Signer");
    REQUIRE(name != std::string::npos);
    test.hashes.vendorCertificates[name] = 'B';
    const Parsed image(AROUND + test.make());
    CHECK(image.messagesWith("Qualcomm's signature of the hashes is invalid") == 1);
    CHECK(image.messagesWith("Vendor's signature of the hashes is invalid") == 0);
    CHECK(image.messagesWith("Certificates of the vendor's signature don't lead to its root") == 1);
    CHECK(image.messagesWith("Certificates of Qualcomm's signature don't lead to its root") == 0);
    const std::vector<INTEGRITY_RECORD> records = signatureRecords(image);
    REQUIRE_FALSE(records.empty());
    for (size_t i = 0; i < records.size(); i++)
        CHECK(records[i].result == IntegrityResults::Invalid); // One for the signature, one for the certificates
}

TEST_CASE("A signature that can't be verified is invalid when a certificate behind the first one is wrong")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        TestSignedImage test(QUALCOMM_HASH_VERSION_8);
        test.hashes.otherSignature = std::string(0x68, 's'); // Nothing is verified next to a third one
        // The last byte of a certificate belongs to what the next one signed it with
        std::string & certificates = test.hashes.vendorCertificates;
        const std::vector<Certificate> chain = readCertificates(toBytes(certificates));
        REQUIRE(chain.size() == 3);
        if (i == 1)
            certificates[(size_t)(chain[0].bytes.size() + chain[1].bytes.size()) - 1] ^= 1;
        const Parsed image(AROUND + test.make());
        CHECK(hashSegmentInfo(image).find("Vendor's signature: not verified") != std::string::npos);
        const std::vector<INTEGRITY_RECORD> records = signatureRecords(image);
        REQUIRE_FALSE(records.empty());
        const UINT8 expected = i == 1 ? IntegrityResults::Invalid : IntegrityResults::NotVerified;
        CHECK(records[0].result == expected);
        CHECK((image.messagesWith("don't lead to its root") != 0) == (i == 1));
    }
}

TEST_CASE("A signature covers the header, the metadata of its signer and the table")
{
    const TestSignedImage test(QUALCOMM_HASH_VERSION_8);
    const Parsed image(AROUND + test.make());
    const UModelIndex segment = firstItem(image.model, Types::QualcommHashSegment);
    const UINT32 base = image.model.base(segment);
    const TestHashSegment & hashes = test.hashes;
    const UINT32 start = (UINT32)(sizeof(QUALCOMM_HASH_HEADER_8) + hashes.commonMetadata.size());
    const UINT32 vendors = start + (UINT32)hashes.qualcommMetadata.size();
    const UINT32 table = vendors + (UINT32)hashes.vendorMetadata.size();
    const UINT32 tableEnd = table + (UINT32)hashes.table.size();
    std::string covered;
    const std::vector<INTEGRITY_RECORD> records = signatureRecords(image);
    for (size_t i = 0; i < records.size(); i++) {
        CHECK(records[i].result == IntegrityResults::Valid);
        covered += str(usprintf("%Xh+%Xh\n", (UINT32)records[i].offset - base, (UINT32)records[i].size));
    }
    CHECK(covered
          == str(usprintf("0h+%Xh\n%Xh+%Xh\n0h+%Xh\n%Xh+%Xh\n", start, vendors, tableEnd - vendors, vendors, table,
                          tableEnd - table)));
}

TEST_CASE("Only so many images are verified, as signatures take time")
{
    const std::string signedImage = TestSignedImage(QUALCOMM_HASH_VERSION_7).make();
    std::string images;
    for (int i = 0; i <= MAX_VERIFIED_QUALCOMM_IMAGES; i++)
        images += signedImage;
    const Parsed image(AROUND + images);
    const std::vector<UModelIndex> items =
        childrenOf(image.model, firstItem(image.model, Types::QualcommImage).parent());
    int valid = 0;
    int skipped = 0;
    for (size_t i = 0; i < items.size(); i++) {
        const UModelIndex segment = firstItem(image.model, Types::QualcommHashSegment, items[i]);
        if (image.model.type(items[i]) != Types::QualcommImage || !segment.isValid())
            continue;
        const std::string info = str(image.model.info(segment));
        if (info.find("Vendor's signature: valid\n") != std::string::npos)
            valid++;
        if (info.find("Vendor's signature: not verified, there are too many images\n") != std::string::npos)
            skipped++;
    }
    CHECK(valid == MAX_VERIFIED_QUALCOMM_IMAGES);
    CHECK(skipped == 1);
}

TEST_CASE("A signature is verified only for an opened image, not where a search tries what its data is")
{
    const UByteArray signedImage = toBytes(TestSignedImage(QUALCOMM_HASH_VERSION_7).make());
    for (int isOpened = 0; isOpened < 2; isOpened++) {
        CAPTURE(isOpened);
        TreeModel model;
        ParserContext context(&model);
        if (isOpened)
            context.reset(signedImage);
        REQUIRE(parseQualcommImage(context, signedImage, 0, UModelIndex()) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::QualcommHashSegment)));
        CHECK((info.find("Vendor's signature: valid\n") != std::string::npos) == (isOpened == 1));
        CHECK((info.find("Vendor's signature: not verified") != std::string::npos) == (isOpened == 0));
    }
}

TEST_CASE("An image without a signature says so")
{
    const Parsed image(AROUND + hashedElfFile(elfFileWith(volumeWithFile()), uefiHashes()));
    CHECK(hashSegmentInfo(image).find("Vendor's signature: none\n") != std::string::npos);
    CHECK(signatureRecords(image).empty());
}

TEST_CASE("A software ID without a known name is shown as its number")
{
    TestHashSegment hashes = uefiHashes();
    put(hashes.commonMetadata, offsetof(QUALCOMM_METADATA, SoftwareId), 0x1234, sizeof(UINT32));
    const Parsed image(AROUND + hashedElfFile(elfFileWith(volumeWithFile()), hashes));
    CHECK(str(image.model.text(firstItem(image.model, Types::QualcommImage))).empty());
    CHECK(str(image.model.info(firstItem(image.model, Types::QualcommHashSegment))).find("Software ID: 1234h\n")
          != std::string::npos);
}

TEST_CASE("Overlapping segments are one item, and segments can lie in any order")
{
    TestElfFile file = elfFileWith("front");
    const UINT64 place = 0x400;
    TestSegment last(QualcommSegments::Data, std::string(0x40, 'c'), 0x3000);
    last.place = place + 0x100;
    file.add(last);
    TestSegment whole(QualcommSegments::Data, std::string(0x60, 'a'), 0x1000);
    whole.place = place;
    file.add(whole);
    TestSegment part(QualcommSegments::Data, std::string(0x50, 'a'), 0x1020);
    part.place = place + 0x20;
    file.add(part);
    TestSegment same = whole;
    SUBCASE("Two of them") { }
    SUBCASE("Three of them")
    {
        file.add(same);
    }
    const bool three = file.segments.size() == 6;
    const Parsed image(AROUND + file.make());
    const std::string items = itemsBelow(image.model, firstItem(image.model, Types::QualcommImage));
    CAPTURE(items);
    const std::string name = three ? "Segments 4, 5 and 6" : "Segments 4 and 5";
    CHECK(items.find("ELF segment, " + name + ": 400h+70h\n") != std::string::npos);
    CHECK(items.find("ELF segment, Segment 3: 500h+40h\n") != std::string::npos);
}

TEST_CASE("A volume in overlapping segments counts from their address only where they agree on it")
{
    TestElfFile file = elfFileWith(alignedVolume(), 0x80000000);
    file.segments[1].place = 0x410;
    TestSegment other(QualcommSegments::Data, "FV", 0x80000020);
    other.place = 0x430;
    size_t mappings = 1;
    SUBCASE("The same address for the same byte") { }
    SUBCASE("Another one")
    {
        other.address = 0x90000000;
        mappings = 0;
    }
    other.data = alignedVolume().substr(0x20, 2);
    file.add(other);
    const Parsed image(AROUND + file.make());
    const UModelIndex segment = firstItem(image.model, Types::ElfSegment);
    REQUIRE(segment.isValid());
    CHECK(mappingsOf(image.model, segment).size() == mappings);
    CHECK(image.messagesWith("Unaligned volume") == 1 - mappings);
}

TEST_CASE("An empty segment can point behind the end")
{
    TestElfFile file = elfFileWith("data");
    TestSegment empty(QualcommSegments::Data, "", 0x1000);
    empty.place = 0x100000;
    file.add(empty);
    const Parsed image(AROUND + file.make() + AROUND);
    const UModelIndex item = firstItem(image.model, Types::QualcommImage);
    REQUIRE(item.isValid());
    CHECK(image.model.fullSize(item) == file.make().size());
}

TEST_CASE("A volume in a file cut short is found as before")
{
    TestElfFile file = elfFileWith(volumeWithFile());
    file.add(TestSegment(QualcommSegments::Data, std::string(0x100, 'x')));
    const std::string whole = file.make();
    const Parsed image(AROUND + whole.substr(0, whole.size() - 1));
    CHECK(countItems(image.model, Types::QualcommImage) == 0);
    CHECK(countItems(image.model, Types::Volume) == 1);
    CHECK(image.messagesWith("overlaps the end of data") == 0);
}

TEST_CASE("Segments that hold the file many times over make it none")
{
    TestElfFile file = elfFileWith(std::string(0x1000, 'x'));
    const TestSegment again(QualcommSegments::Data, std::string(0x1000, 'x'));
    int count = 1;
    size_t copies = 2;
    SUBCASE("A few times") { }
    SUBCASE("Many times")
    {
        copies = 8;
        count = 0;
    }
    for (size_t i = 0; i < copies; i++) {
        file.add(again);
        file.segments.back().place = 0x1000;
    }
    file.segments[1].place = 0x1000;
    const Parsed image(AROUND + file.make() + volumeWithFile());
    CHECK(countItems(image.model, Types::QualcommImage) == count);
}

TEST_CASE("A header that no real file has makes it none")
{
    std::string file = elfFileWith("data").make();
    const size_t entry = sizeof(ELF64_HEADER);
    SUBCASE("Big-endian numbers")
    {
        file[offsetof(ELF_IDENTIFIER, Encoding)] = 2;
    }
    SUBCASE("An unknown class")
    {
        file[offsetof(ELF_IDENTIFIER, Class)] = 3;
    }
    SUBCASE("Segments of another size")
    {
        put(file, offsetof(ELF64_HEADER, SegmentSize), 0x20, 2);
    }
    SUBCASE("No segments")
    {
        put(file, offsetof(ELF64_HEADER, SegmentCount), 0, 2);
    }
    SUBCASE("Too many segments")
    {
        put(file, offsetof(ELF64_HEADER, SegmentCount), MAX_ELF_SEGMENTS + 1, 2);
    }
    SUBCASE("A list of segments behind the end")
    {
        put(file, offsetof(ELF64_HEADER, SegmentsOffset), 0xFFFFFFFFFFFFFFF0ULL, 8);
    }
    SUBCASE("A segment whose end is past 64 bits")
    {
        put(file, entry + 2 * sizeof(ELF64_SEGMENT) + offsetof(ELF64_SEGMENT, Offset), 0xFFFFFFFFFFFFFFF0ULL, 8);
    }
    SUBCASE("A segment that starts in the headers")
    {
        put(file, entry + 2 * sizeof(ELF64_SEGMENT) + offsetof(ELF64_SEGMENT, Offset), 0x10, 8);
    }
    const Parsed image(AROUND + file + AROUND + volumeWithFile());
    CHECK(countItems(image.model, Types::QualcommImage) == 0);
}

TEST_CASE("A file cut at any byte is none, and nothing is read behind its end")
{
    for (int large = 0; large <= 1; large++) {
        const std::string whole = elfFileWith("data", 0x1000, large != 0).make();
        for (size_t size = 0; size < whole.size(); size++) {
            ElfFile file;
            CAPTURE(size);
            const UByteArray part = toBytes(whole.substr(0, size));
            CHECK_FALSE(readElfFile(ByteReader(part), 0, file));
        }
    }
}

TEST_SUITE_END();

}
