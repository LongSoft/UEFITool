/* intel_cpd_hashes_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the hashes a CSE partition holds of itself, its modules and their metadata.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "intel_cpd.h"
#include "intel_cpd_hashes.h"
#include "intel_cse_extension.h"
#include "intel_fpt.h"
#include "intel_me_manifest.h"

namespace {

TEST_SUITE_BEGIN("intel_cpd_hashes");

// Where the parts of hashedPartition are. Data lies between the table and the manifest
const size_t PARTITION_CHECKSUM = offsetof(CPD_REV2_HEADER, Checksum);
const size_t MANIFEST = 0x80;
const size_t PACKAGE_INFO = MANIFEST + sizeof(CPD_MANIFEST_HEADER);
const size_t METADATA = 0x700;
const size_t SECOND_METADATA = 0x780;
const size_t MODULE = 0x800;
const size_t MODULE_SIZE = 0x123;
const size_t PARTITION_LENGTH = 0xC00;
const size_t FILE_SIZE = 0x1000;

struct PartitionOptions {
    size_t hashSize = SHA256_HASH_SIZE;
    UINT8 compression = CPD_EXT_MODULE_COMPRESSION_TYPE_UNCOMPRESSED;
    UINT8 encryption = 0;
    std::string module = std::string(MODULE_SIZE, 'm');
    std::string moduleHash;           // That of the module when empty
    UINT32 length = PARTITION_LENGTH; // As the manifest gives it
    size_t hashedEnd = PARTITION_LENGTH;
    bool zeroedChecksum = false;
    UINT8 headerVersion = CPD_HEADER_VERSION_2;
    std::string moreExtensions; // At the end of the manifest
    std::string secondHash;     // Of the module, in a second metadata entry for it
};

static size_t tableHeaderSize(const PartitionOptions & options)
{
    return options.headerVersion == CPD_HEADER_VERSION_2 ? sizeof(CPD_REV2_HEADER) : sizeof(CPD_REV1_HEADER);
}

static size_t tableEnd(const PartitionOptions & options)
{
    const size_t entries = options.secondHash.empty() ? 3 : 4;
    return tableHeaderSize(options) + entries * sizeof(CPD_ENTRY);
}

// The extended package info, which has SHA-384 hashes, has a fixed part of its own
static size_t packageEntryOffset(const PartitionOptions & options)
{
    if (options.hashSize == SHA384_HASH_SIZE)
        return PACKAGE_INFO + sizeof(CPD_EXT_SIGNED_PACKAGE_INFO_V2);
    return PACKAGE_INFO + sizeof(CPD_EXT_SIGNED_PACKAGE_INFO);
}

static size_t partitionManifestOffset(const PartitionOptions & options)
{
    return packageEntryOffset(options) + CpdExtSignedPkgMetadataHashOffset + options.hashSize;
}

static size_t manifestEnd(const PartitionOptions & options)
{
    return partitionManifestOffset(options)
        + sizeof(CPD_EXT_IFWI_PARTITION_MANIFEST)
        + options.moreExtensions.size();
}

// The module attributes extension, which is all there is in the metadata of the module
static std::string moduleMetadata(const PartitionOptions & options, const std::string & moduleHash)
{
    std::string metadata(sizeof(CPD_EXT_MODULE_ATTRIBUTES), '\0');
    put(metadata, offsetof(CPD_EXT_MODULE_ATTRIBUTES, ExtensionType), CPD_EXT_TYPE_MODULE_ATTRIBUTES, 4);
    put(metadata, offsetof(CPD_EXT_MODULE_ATTRIBUTES, ExtensionLength), metadata.size() + moduleHash.size(), 4);
    put(metadata, offsetof(CPD_EXT_MODULE_ATTRIBUTES, CompressionType), options.compression, 1);
    put(metadata, offsetof(CPD_EXT_MODULE_ATTRIBUTES, Encryption), options.encryption, 1);
    put(metadata, offsetof(CPD_EXT_MODULE_ATTRIBUTES, UncompressedSize), options.module.size(), 4);
    put(metadata, offsetof(CPD_EXT_MODULE_ATTRIBUTES, CompressedSize), options.module.size(), 4);
    return metadata + moduleHash;
}

// Puts the partition hash into the manifest: over everything in front of it and everything behind it up to an end
static void putPartitionHash(std::string & file, const PartitionOptions & options)
{
    std::string hashed = file.substr(0, MANIFEST);
    if (options.zeroedChecksum)
        hashed.replace(PARTITION_CHECKSUM, 4, std::string(4, '\0'));
    const size_t behind = manifestEnd(options);
    hashed += file.substr(behind, options.hashedEnd - behind);
    const size_t place =
        partitionManifestOffset(options) + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, CompletePartitionHash);
    file.replace(place, options.hashSize, reversedHash(hashed, options.hashSize));
}

// A file that holds one CSE partition of a manifest, the metadata of a module and the module itself. The manifest
// lists the hash of the metadata and that of the partition, and the metadata holds that of the module
static std::string hashedPartition(const PartitionOptions & options)
{
    const std::string moduleHash =
        options.moduleHash.empty() ? reversedHash(options.module, options.hashSize) : options.moduleHash;
    const std::string metadata = moduleMetadata(options, moduleHash);
    const std::string second = moduleMetadata(options, options.secondHash);
    const char* const names[] = { "TEST.man", "kernel.met", "kernel", "kernel.met" };
    const size_t offsets[] = { MANIFEST, METADATA, MODULE, SECOND_METADATA };
    const size_t sizes[] = { manifestEnd(options) - MANIFEST, metadata.size(), options.module.size(),
                             second.size() };
    const size_t entries = options.secondHash.empty() ? 3 : 4;
    const size_t headerSize = tableHeaderSize(options);

    std::string file(FILE_SIZE, '\xFF');
    file.replace(0, METADATA, std::string(METADATA, '\0'));
    file.replace(0x00, 4, "$CPD");
    put(file, offsetof(CPD_REV2_HEADER, NumEntries), entries, 4);
    put(file, offsetof(CPD_REV2_HEADER, HeaderVersion), options.headerVersion, 1);
    put(file, offsetof(CPD_REV2_HEADER, EntryVersion), 1, 1);
    put(file, offsetof(CPD_REV2_HEADER, HeaderLength), headerSize, 1);
    file.replace(offsetof(CPD_REV2_HEADER, ShortName), 4, "TEST");
    for (size_t i = 0; i < entries; i++) {
        const size_t entry = headerSize + sizeof(CPD_ENTRY) * i;
        file.replace(entry, std::string(names[i]).size(), names[i]);
        put(file, entry + offsetof(CPD_ENTRY, Offset), offsets[i], 4);
        put(file, entry + offsetof(CPD_ENTRY, Length), sizes[i], 4);
    }
    const UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const UINT8*>(file.data()), (UINT32)tableEnd(options));
    if (options.headerVersion == CPD_HEADER_VERSION_2)
        put(file, PARTITION_CHECKSUM, crc, 4);
    file.replace(tableEnd(options), 4, "gap!");
    file.replace(METADATA, metadata.size(), metadata);
    if (!options.secondHash.empty())
        file.replace(SECOND_METADATA, second.size(), second);
    file.replace(MODULE, options.module.size(), options.module);

    put(file, MANIFEST + offsetof(CPD_MANIFEST_HEADER, HeaderLength), sizeof(CPD_MANIFEST_HEADER) / 4, 4);
    put(file, MANIFEST + offsetof(CPD_MANIFEST_HEADER, Size), sizes[0] / 4, 4);
    put(file, MANIFEST + offsetof(CPD_MANIFEST_HEADER, HeaderId), ME_MANIFEST_HEADER_ID, 4);
    const bool isLongHash = options.hashSize == SHA384_HASH_SIZE;
    const UINT32 packageType =
        isLongHash ? CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT : CPD_EXT_TYPE_SIGNED_PACKAGE_INFO;
    put(file, PACKAGE_INFO, packageType, 4);
    put(file, PACKAGE_INFO + offsetof(CPD_EXT_SIGNED_PACKAGE_INFO, ExtensionLength),
        partitionManifestOffset(options) - PACKAGE_INFO, 4);
    const size_t packageEntry = packageEntryOffset(options);
    file.replace(packageEntry, 6, "kernel");
    if (!isLongHash)
        put(file, packageEntry + offsetof(CPD_EXT_SIGNED_PACKAGE_INFO_MODULE, HashSize), options.hashSize, 2);
    put(file, packageEntry + offsetof(CPD_EXT_SIGNED_PACKAGE_INFO_MODULE, MetadataSize), metadata.size(), 4);
    file.replace(packageEntry + CpdExtSignedPkgMetadataHashOffset, options.hashSize,
                 reversedHash(metadata, options.hashSize));

    const size_t info = partitionManifestOffset(options);
    put(file, info + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, ExtensionType),
        CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 4);
    put(file, info + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, ExtensionLength),
        sizeof(CPD_EXT_IFWI_PARTITION_MANIFEST), 4);
    file.replace(info + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, PartitionName), 4, "TEST");
    put(file, info + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, CompletePartitionLength), options.length, 4);
    put(file, info + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, HashSize), options.hashSize << 8, 4);
    file.replace(info + sizeof(CPD_EXT_IFWI_PARTITION_MANIFEST), options.moreExtensions.size(),
                 options.moreExtensions);
    putPartitionHash(file, options);
    return file;
}

// What the parser makes of such a file
struct ParsedPartition {
    TreeModel model;
    FfsParser parser;
    UModelIndex table, manifest, metadata, module;
    UModelIndex packageEntry, partitionInfo, attributes; // The items that hold the hashes

    explicit ParsedPartition(const std::string & file) : parser(&model)
    {
        const UByteArray image = toBytes(file);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const std::vector<UModelIndex> items = childrenOf(model, model.index(0, 0));
        for (size_t i = 0; i < items.size(); i++) {
            if (model.type(items[i]) == Types::CpdStore)
                table = items[i];
            else if (model.type(items[i]) != Types::CpdPartition)
                continue;
            else if (model.subtype(items[i]) == Subtypes::ManifestCpdPartition)
                manifest = items[i];
            else if (model.subtype(items[i]) == Subtypes::MetadataCpdPartition)
                metadata = items[i];
            else
                module = items[i];
        }
        REQUIRE(model.rowCount(manifest) >= 2);
        packageEntry = model.index(0, 0, model.index(0, 0, manifest));
        partitionInfo = model.index(1, 0, manifest);
        attributes = model.index(0, 0, metadata);
        REQUIRE(packageEntry.isValid());
        REQUIRE(attributes.isValid());
        REQUIRE(module.isValid());
    }

    bool infoHas(const UModelIndex & index, const std::string & text) const
    {
        return (str(model.info(index)) + "\n").find("\n" + text) != std::string::npos;
    }
    // Whether the item has the records of one hash, over these ranges of the image and no others
    bool hasHash(const UModelIndex & index, const UINT8 mechanism, const UINT16 algorithm, const UINT8 result,
                 const std::vector<std::pair<size_t, size_t>> & ranges) const
    {
        const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, index);
        if (parts.size() != ranges.size())
            return false;
        for (size_t i = 0; i < parts.size(); i++) {
            const bool sameHash = parts[i].mechanism == mechanism
                && parts[i].algorithm == algorithm
                && parts[i].group == parts[0].group;
            const bool sameRange =
                parts[i].offset == ranges[i].first && (size_t)parts[i].offset + parts[i].size == ranges[i].second;
            if (!sameHash || !sameRange || parts[i].result != result)
                return false;
        }
        return true;
    }
    bool covered(const UModelIndex & index, const UINT8 result) const
    {
        return model.coverage(index) == ItemCoverage::Full && model.coverageResult(index) == result;
    }
};

typedef std::vector<std::pair<size_t, size_t>> Ranges;

static Ranges ranges(const size_t firstStart, const size_t firstEnd, const size_t secondStart = 0,
                     const size_t secondEnd = 0)
{
    Ranges result(1, std::make_pair(firstStart, firstEnd));
    if (secondEnd != 0)
        result.push_back(std::make_pair(secondStart, secondEnd));
    return result;
}

TEST_CASE("A CSE partition's hashes of itself, its metadata and its module are verified")
{
    const size_t sizes[] = { SHA256_HASH_SIZE, SHA384_HASH_SIZE };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        PartitionOptions options;
        options.hashSize = sizes[i];
        const UINT16 algorithm = i == 0 ? TCG_HASH_ALGORITHM_ID_SHA256 : TCG_HASH_ALGORITHM_ID_SHA384;
        const ParsedPartition partition(hashedPartition(options));
        CHECK(partition.parser.getMessages().empty());

        const size_t metadataSize = sizeof(CPD_EXT_MODULE_ATTRIBUTES) + sizes[i];
        CHECK(partition.infoHas(partition.metadata, "Hash in the manifest: valid\n"));
        CHECK(partition.hasHash(partition.packageEntry, IntegrityMechanisms::MeModuleHash, algorithm,
                                IntegrityResults::Valid, ranges(METADATA, METADATA + metadataSize)));
        CHECK(partition.infoHas(partition.module, "Image hash: valid\n"));
        CHECK(partition.hasHash(partition.attributes, IntegrityMechanisms::MeModuleHash, algorithm,
                                IntegrityResults::Valid, ranges(MODULE, MODULE + MODULE_SIZE)));
        CHECK(partition.infoHas(partition.partitionInfo, "Hash of partition data: valid\n"));
        CHECK(partition.hasHash(partition.partitionInfo, IntegrityMechanisms::MePartitionHash, algorithm,
                                IntegrityResults::Valid,
                                ranges(0, MANIFEST, manifestEnd(options), PARTITION_LENGTH)));

        // The table is covered as well, and the manifest only by its signature, which can't be verified here
        CHECK(partition.covered(partition.table, IntegrityResults::Valid));
        CHECK(partition.covered(partition.model.index(2, 0, partition.table), IntegrityResults::Valid));
        CHECK(partition.covered(partition.metadata, IntegrityResults::Valid));
        CHECK(partition.covered(partition.module, IntegrityResults::Valid));
        CHECK(partition.covered(partition.manifest, IntegrityResults::NotVerified));
    }
}

TEST_CASE("A changed module of a CSE partition gets a message, and the partition hash is invalid too")
{
    PartitionOptions options;
    std::string file = hashedPartition(options);
    file[MODULE + 5] = 'x';
    const ParsedPartition partition(file);
    const std::vector<Message> messages = partition.parser.getMessages();
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].number == CpdMessages::StoredModuleHashInvalid);
    CHECK(messages[0].index == partition.module);

    const std::string changed = file.substr(MODULE, MODULE_SIZE);
    const std::string stored = reversedHash(options.module, SHA256_HASH_SIZE);
    const std::string computed = reversedHash(changed, SHA256_HASH_SIZE);
    ItemInfo expected;
    expected.hash("Image hash", std::string(stored.rbegin(), stored.rend()),
                  std::string(computed.rbegin(), computed.rend()));
    CHECK(partition.infoHas(partition.module, str(expected.toString())));
    CHECK(partition.hasHash(partition.attributes, IntegrityMechanisms::MeModuleHash, TCG_HASH_ALGORITHM_ID_SHA256,
                            IntegrityResults::Invalid, ranges(MODULE, MODULE + MODULE_SIZE)));
    CHECK(partition.infoHas(partition.metadata, "Hash in the manifest: valid\n"));
    CHECK(partition.infoHas(partition.partitionInfo, "Hash of partition data: invalid\n"));
    CHECK(partition.hasHash(partition.partitionInfo, IntegrityMechanisms::MePartitionHash,
                            TCG_HASH_ALGORITHM_ID_SHA256, IntegrityResults::Invalid,
                            ranges(0, MANIFEST, manifestEnd(options), PARTITION_LENGTH)));
}

TEST_CASE("Changed metadata of a CSE partition gets a message")
{
    std::string file = hashedPartition(PartitionOptions());
    file[METADATA + offsetof(CPD_EXT_MODULE_ATTRIBUTES, GlobalModuleId)] = 'x';
    const ParsedPartition partition(file);
    const std::vector<Message> messages = partition.parser.getMessages();
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].number == CpdMessages::MetadataHashInvalid);
    CHECK(messages[0].index == partition.metadata);
    CHECK(partition.infoHas(partition.metadata, "Hash in the manifest: invalid\n"));
    CHECK(partition.covered(partition.metadata, IntegrityResults::Invalid));
    CHECK(partition.infoHas(partition.module, "Image hash: valid\n"));
    CHECK(partition.infoHas(partition.partitionInfo, "Hash of partition data: invalid\n"));
}

TEST_CASE("A CSE partition hash that matches no known range is not verified when all its modules are valid")
{
    // A byte of the table, one between it and the manifest, and one behind the module
    const size_t changes[] = { PARTITION_CHECKSUM - 1, tableEnd(PartitionOptions()), PARTITION_LENGTH - 1 };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string file = hashedPartition(PartitionOptions());
        file[changes[i]] ^= 1;
        const ParsedPartition partition(file);
        CHECK_FALSE(partition.infoHas(partition.partitionInfo, "Hash of partition data: valid"));
        CHECK(partition.infoHas(partition.partitionInfo,
                                "Hash of partition data: not verified, no known range matches\n"));
        CHECK(partition.hasHash(partition.partitionInfo, IntegrityMechanisms::MePartitionHash,
                                TCG_HASH_ALGORITHM_ID_SHA256, IntegrityResults::NotVerified,
                                ranges(0, MANIFEST, manifestEnd(PartitionOptions()), PARTITION_LENGTH)));
        CHECK(partition.covered(partition.module, IntegrityResults::NotVerified));
        // The table has a checksum of its own
        CHECK(partition.parser.getMessages().size() == (size_t)(i == 0));
        CHECK((messagePosition(partition.parser, CpdMessages::ChecksumInvalid) == 0) == (i == 0));
    }
}

TEST_CASE("A CSE partition hash can end with the last item, and leave out the checksum of the table")
{
    PartitionOptions options;
    options.hashedEnd = MODULE + MODULE_SIZE;
    const ParsedPartition shorter(hashedPartition(options));
    CHECK(shorter.infoHas(shorter.partitionInfo, "Hash of partition data: valid\n"));
    CHECK(shorter.hasHash(shorter.partitionInfo, IntegrityMechanisms::MePartitionHash,
                          TCG_HASH_ALGORITHM_ID_SHA256, IntegrityResults::Valid,
                          ranges(0, MANIFEST, manifestEnd(options), options.hashedEnd)));

    options.zeroedChecksum = true;
    const ParsedPartition zeroed(hashedPartition(options));
    CHECK(zeroed.infoHas(zeroed.partitionInfo, "Hash of partition data: valid\n"));
    Ranges expected = ranges(0, PARTITION_CHECKSUM, PARTITION_CHECKSUM + 4, MANIFEST);
    expected.push_back(std::make_pair(manifestEnd(options), options.hashedEnd));
    CHECK(zeroed.hasHash(zeroed.partitionInfo, IntegrityMechanisms::MePartitionHash, TCG_HASH_ALGORITHM_ID_SHA256,
                         IntegrityResults::Valid, expected));
    CHECK(zeroed.model.coverage(zeroed.table) == ItemCoverage::Partial);

    // A length past the end of the partition, or one that ends before the manifest does, is no range
    const UINT32 lengths[] = { FILE_SIZE + 1, MANIFEST, 0xFFFFFFFF };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        options.length = lengths[i];
        options.zeroedChecksum = false;
        std::string file = hashedPartition(options);
        const ParsedPartition partition(file);
        CHECK(partition.infoHas(partition.partitionInfo, "Hash of partition data: valid\n"));

        // The record of a hash that can't be verified has the bytes up to the last item then
        file[tableEnd(options)] ^= 1;
        const ParsedPartition changed(file);
        CHECK(changed.hasHash(changed.partitionInfo, IntegrityMechanisms::MePartitionHash,
                              TCG_HASH_ALGORITHM_ID_SHA256, IntegrityResults::NotVerified,
                              ranges(0, MANIFEST, manifestEnd(options), options.hashedEnd)));
    }
}

TEST_CASE("A directory of version 1 has no checksum that its CSE partition hash could leave out")
{
    PartitionOptions options;
    options.headerVersion = CPD_HEADER_VERSION_1;
    const ParsedPartition valid(hashedPartition(options));
    CHECK(valid.infoHas(valid.partitionInfo, "Hash of partition data: valid\n"));

    // The same bytes are the start of the name of its first entry
    options.zeroedChecksum = true;
    options.hashedEnd = MODULE + MODULE_SIZE;
    const ParsedPartition zeroed(hashedPartition(options));
    CHECK(zeroed.infoHas(zeroed.partitionInfo, "Hash of partition data: not verified, no known range matches\n"));
}

TEST_CASE("A CSE partition hash of a size no known algorithm has gets no result")
{
    const PartitionOptions options;
    std::string file = hashedPartition(options);
    const size_t field = partitionManifestOffset(options) + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, HashSize);
    put(file, field, SHA1_HASH_SIZE << 8, 4);
    const ParsedPartition partition(file);
    CHECK_FALSE(partition.infoHas(partition.partitionInfo, "Hash of partition data"));
    CHECK(integrityOf(partition.model, partition.partitionInfo).empty());
}

TEST_CASE("Many CSE partition hashes are verified up to the limit of bytes to hash")
{
    // Each of them is compared with the whole file and twice with the data up to the last item, and bytes of 16
    // times the size of the file may be hashed
    PartitionOptions options;
    options.length = FILE_SIZE;
    const std::string single = hashedPartition(options);
    const std::string extension =
        single.substr(partitionManifestOffset(options), sizeof(CPD_EXT_IFWI_PARTITION_MANIFEST));
    for (int i = 0; i < 10; i++)
        options.moreExtensions += extension;
    options.hashedEnd = MODULE; // Matches nothing
    const ParsedPartition partition(hashedPartition(options));
    const int last = partition.model.rowCount(partition.manifest) - 1;
    REQUIRE(last == 11);
    CHECK(partition.infoHas(partition.model.index(last - 5, 0, partition.manifest),
                            "Hash of partition data: not verified, no known range matches\n"));
    const UModelIndex beyond = partition.model.index(last, 0, partition.manifest);
    ItemInfo expected; // Too long for one line
    expected.notVerified("Hash of partition data", "there is too much to hash");
    CHECK(partition.infoHas(beyond, str(expected.toString())));
    CHECK(integrityOf(partition.model, beyond).size() == 2);
}

TEST_CASE("A CSE partition hash of zeros is not set")
{
    const PartitionOptions options;
    std::string file = hashedPartition(options);
    file.replace(partitionManifestOffset(options)
                     + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, CompletePartitionHash),
                 SHA256_HASH_SIZE, std::string(SHA256_HASH_SIZE, '\0'));
    const ParsedPartition partition(file);
    CHECK(partition.infoHas(partition.partitionInfo, "Hash of partition data: not set\n"));
    CHECK(integrityOf(partition.model, partition.partitionInfo).empty());
    CHECK(partition.model.coverage(partition.table) == ItemCoverage::None);
    CHECK(partition.covered(partition.module, IntegrityResults::Valid));
}

TEST_CASE("A module of a CSE partition that can't be compared with its hash is not verified")
{
    PartitionOptions encrypted;
    encrypted.encryption = 1;
    encrypted.moduleHash = reversedHash("the plain data", SHA256_HASH_SIZE);
    PartitionOptions erased;
    erased.module = std::string(MODULE_SIZE, '\xFF');
    erased.moduleHash = encrypted.moduleHash;
    PartitionOptions packed;
    packed.compression = 3; // Of no known kind
    packed.moduleHash = encrypted.moduleHash;
    const struct {
        PartitionOptions options;
        const char* line;
    } cases[] = { { encrypted, "Image hash: not verified, the module is encrypted\n" },
                  { erased, "Image hash: not verified, the module is erased\n" },
                  { packed, "Image hash: not verified, the module isn't unpacked\n" } };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        const ParsedPartition partition(hashedPartition(cases[i].options));
        CHECK(partition.infoHas(partition.module, cases[i].line));
        CHECK(partition.hasHash(partition.attributes, IntegrityMechanisms::MeModuleHash,
                                TCG_HASH_ALGORITHM_ID_SHA256, IntegrityResults::NotVerified,
                                ranges(MODULE, MODULE + MODULE_SIZE)));
        CHECK(partition.infoHas(partition.partitionInfo, "Hash of partition data: valid\n"));
        CHECK(partition.parser.getMessages().empty());
    }

    // The hash of a module of the other kind of encryption is that of the module as it is
    encrypted.encryption = 2;
    encrypted.moduleHash.clear();
    const ParsedPartition partition(hashedPartition(encrypted));
    CHECK(partition.infoHas(partition.module, "Image hash: valid\n"));
}

TEST_CASE("The image hash of an unpacked module of a CSE partition covers its packed bytes")
{
    PartitionOptions options;
    options.compression = CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA;
    options.module = cseModule();
    options.moduleHash = reversedHash(unpackedCseModule(), SHA256_HASH_SIZE);
    const ParsedPartition valid(hashedPartition(options));
    CHECK(valid.infoHas(valid.module, "Image hash: valid for the uncompressed data\n"));
    CHECK(valid.hasHash(valid.attributes, IntegrityMechanisms::MeModuleHash, TCG_HASH_ALGORITHM_ID_SHA256,
                        IntegrityResults::Valid, ranges(MODULE, MODULE + options.module.size())));

    options.moduleHash = reversedHash("other data", SHA256_HASH_SIZE);
    const ParsedPartition invalid(hashedPartition(options));
    CHECK(hasMessage(invalid.parser, "Module matches its image hash neither compressed nor uncompressed"));
    CHECK(invalid.hasHash(invalid.attributes, IntegrityMechanisms::MeModuleHash, TCG_HASH_ALGORITHM_ID_SHA256,
                          IntegrityResults::Invalid, ranges(MODULE, MODULE + options.module.size())));
}

TEST_CASE("Metadata a CSE manifest lists twice is valid when one of the hashes is its own")
{
    // The Partition Info extension lists modules as well. In Apollo Lake images it has no partition hash, and its
    // hashes of the metadata differ from those of the package info
    const PartitionOptions options;
    std::string file = hashedPartition(options);
    const size_t info = partitionManifestOffset(options);
    const size_t packageEntry = packageEntryOffset(options);
    std::string extension(sizeof(CPD_EXT_PARTITION_INFO) + sizeof(CPD_EXT_PARTITION_INFO_MODULE), '\0');
    REQUIRE(info + extension.size() <= METADATA);
    put(extension, offsetof(CPD_EXT_PARTITION_INFO, ExtensionType), CPD_EXT_TYPE_PARTITION_INFO, 4);
    put(extension, offsetof(CPD_EXT_PARTITION_INFO, ExtensionLength), extension.size(), 4);
    extension.replace(sizeof(CPD_EXT_PARTITION_INFO), 6, "kernel");
    const size_t listed = sizeof(CPD_EXT_PARTITION_INFO) + offsetof(CPD_EXT_PARTITION_INFO_MODULE, MetadataHash);
    extension.replace(listed, SHA256_HASH_SIZE, std::string(SHA256_HASH_SIZE, 'h'));
    file.replace(info, extension.size(), extension);
    put(file, sizeof(CPD_REV2_HEADER) + offsetof(CPD_ENTRY, Length), info + extension.size() - MANIFEST, 4);
    putCpdChecksum(file);

    const ParsedPartition first(file);
    CHECK(first.infoHas(first.metadata, "Hash in the manifest: valid\n"));
    CHECK(first.infoHas(first.partitionInfo, "Hash of partition data: not set\n"));
    CHECK(integrityOf(first.model, first.packageEntry).size() == 1);
    CHECK(integrityOf(first.model, first.model.index(0, 0, first.partitionInfo)).empty());

    // The other way round, the entry with the right hash has the record
    file.replace(info + listed, SHA256_HASH_SIZE,
                 file.substr(packageEntry + CpdExtSignedPkgMetadataHashOffset, SHA256_HASH_SIZE));
    file[packageEntry + CpdExtSignedPkgMetadataHashOffset] ^= 1;
    const ParsedPartition second(file);
    CHECK(second.infoHas(second.metadata, "Hash in the manifest: valid\n"));
    CHECK(integrityOf(second.model, second.packageEntry).empty());
    CHECK(integrityOf(second.model, second.model.index(0, 0, second.partitionInfo)).size() == 1);

    // Metadata the manifest doesn't list says so, as the hash of its module then rests on nothing
    file.replace(packageEntry, 6, "driver");
    file.replace(info + sizeof(CPD_EXT_PARTITION_INFO), 6, "server");
    const ParsedPartition unlisted(file);
    CHECK(unlisted.infoHas(unlisted.metadata, "Hash in the manifest: none\n"));
    CHECK(unlisted.infoHas(unlisted.module, "Image hash: valid\n"));
    CHECK(unlisted.parser.getMessages().empty());

    // A manifest without any list of metadata has nothing to say about it
    static const UINT32 UNKNOWN_EXTENSION = 0x7FFF;
    put(file, PACKAGE_INFO, UNKNOWN_EXTENSION, 4);
    put(file, info, UNKNOWN_EXTENSION, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
    const UModelIndex metadata = model.parent(model.findByBase((UINT32)METADATA));
    REQUIRE(model.subtype(metadata) == Subtypes::MetadataCpdPartition);
    CHECK(str(model.info(metadata)).find("Hash in the manifest") == std::string::npos);
}

TEST_CASE("A module of a CSE partition with two metadata entries is verified once, against the last one")
{
    // The hash in the first entry is another one, which the module isn't compared with
    PartitionOptions options;
    options.moduleHash = reversedHash("other data", SHA256_HASH_SIZE);
    options.secondHash = reversedHash(options.module, SHA256_HASH_SIZE);
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const ParsedPartition partition(hashedPartition(options));
        const std::string info = str(partition.model.info(partition.module));
        const size_t line = info.find("\nImage hash: valid");
        CHECK(line != std::string::npos);
        CHECK(info.find("\nImage hash: ", line + 1) == std::string::npos);
        size_t records = 0;
        const std::vector<UModelIndex> items = childrenOf(partition.model, partition.model.index(0, 0));
        for (size_t k = 0; k < items.size(); k++) {
            if (partition.model.subtype(items[k]) != Subtypes::MetadataCpdPartition)
                continue;
            const size_t count = integrityOf(partition.model, partition.model.index(0, 0, items[k])).size();
            records += count;
            if (i == 0)
                CHECK((count == 1) == (partition.model.base(items[k]) == SECOND_METADATA));
        }
        CHECK(records == 1);
        // Two entries with the same bytes don't make two records either
        options.moduleHash = options.secondHash;
    }
}

TEST_CASE("The hashes of a CSE partition in decompressed data are verified, but not recorded")
{
    TreeModel model;
    ParserContext context(&model);
    // The length in the manifest is longer than the data, and what the image has at the same place is other data
    PartitionOptions options;
    options.length = FILE_SIZE + 0x100;
    options.hashedEnd = MODULE + MODULE_SIZE;
    const UByteArray file = toBytes(hashedPartition(options));
    const UByteArray packed = toBytes(std::string(4 * FILE_SIZE, 'p'));
    context.reset(packed);
    const UModelIndex section = model.addItem(0, Types::Section, 0, UString("section"), UString(), UString(),
                                              UByteArray(), packed, UByteArray());
    model.setUncompressedData(section, file);
    model.setCompressed(section, true);
    const UModelIndex unpacked = model.addItem(0, Types::MePartition, 0, UString("unpacked"), UString(), UString(),
                                               UByteArray(), file, UByteArray(), section);
    model.setCompressed(unpacked, true);
    UModelIndex table;
    CHECK(parseCpdRegion(context, file, 0, unpacked, table) == U_SUCCESS);
    const UModelIndex extension = itemNamed(model, UString("IFWI Partition Manifest"));
    REQUIRE(extension.isValid());
    CHECK(str(model.info(extension)).find("\nHash of partition data: valid") != std::string::npos);
    CHECK(integrityOf(model, extension).empty());
    CHECK(context.messageCount() == 0);
}

TEST_CASE("Reading the rest of a CSE partition from the image counts as hashing it")
{
    TreeModel model;
    ParserContext context(&model);
    const UByteArray file = toBytes(hashedPartition(PartitionOptions()));
    context.reset(file);
    const UModelIndex area = model.addItem(0, Types::Padding, Subtypes::DataPadding, UString("area"), UString(),
                                           UString(), UByteArray(), file, UByteArray());
    const UINT64 budget = context.hashingBudget;
    UModelIndex table;
    CHECK(parseCpdRegion(context, file.left(MODULE + MODULE_SIZE), 0, area, table) == U_SUCCESS);
    const UModelIndex extension = itemNamed(model, UString("IFWI Partition Manifest"));
    REQUIRE(extension.isValid());
    CHECK(str(model.info(extension)).find("\nHash of partition data: valid") != std::string::npos);
    CHECK(budget - context.hashingBudget == 2 * PARTITION_LENGTH);
}

TEST_CASE("Metadata a CSE manifest lists by its full name is verified as well")
{
    const PartitionOptions options;
    std::string file = hashedPartition(options);
    file.replace(packageEntryOffset(options), 10, "kernel.met");
    const ParsedPartition partition(file);
    CHECK(partition.infoHas(partition.metadata, "Hash in the manifest: valid\n"));
    CHECK(integrityOf(partition.model, partition.packageEntry).size() == 1);
}

TEST_CASE("The hash of a CSE partition covers another partition that starts inside of it")
{
    // FTPR at 1000h holds DLMP from 1A00h on, whose data is part of both
    const PartitionOptions options;
    std::string ftpr = hashedPartition(options);
    const size_t inner = 0xA00;
    const size_t innerSize = 0x200;
    ftpr.replace(inner, innerSize, codePartition("DLMP", 2, CPD_EXT_TYPE_PARTITION_INFO, innerSize, innerSize));
    putPartitionHash(ftpr, options);
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file.replace(0x1000, ftpr.size(), ftpr);
    put(file, 0x14, 2, 4);
    file.replace(0x50, sizeof(FPT_HEADER_ENTRY), std::string(sizeof(FPT_HEADER_ENTRY), '\0'));
    file.replace(0x50, 4, "DLMP");
    put(file, 0x58, 0x1000 + inner, 4);
    put(file, 0x5C, innerSize, 4);
    std::string header = file.substr(0x10, 0x20);
    putChecksum8(header, 0xB);
    file.replace(0x10, header.size(), header);

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
    REQUIRE(countItems(model, Types::FptPartition) == 2);
    const UModelIndex extension = itemNamed(model, UString("IFWI Partition Manifest"));
    REQUIRE(extension.isValid());
    CHECK(str(model.info(extension)).find("\nHash of partition data: valid") != std::string::npos);
    const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, extension);
    REQUIRE(parts.size() == 2);
    CHECK(parts[1].offset == 0x1000 + manifestEnd(options));
    CHECK(parts[1].offset + parts[1].size == 0x1000 + PARTITION_LENGTH);
}

TEST_CASE("The hash of a CSE partition that brute-force search finds covers data behind its last item")
{
    const PartitionOptions options;
    const std::string file = hashedPartition(options);
    const size_t offset = 0x123;
    // The second one is cut short behind its last item, and the third one has a changed byte in front of the
    // manifest
    const size_t sizes[] = { file.size(), MODULE + MODULE_SIZE + 0x10, file.size() };
    const char* const results[] = { "valid\n", "not verified, its end wasn't found\n",
                                    "not verified, no known range matches\n" };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string data = std::string(offset, 'x') + file.substr(0, sizes[i]);
        if (i == 2)
            data[offset + tableEnd(options)] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        parser.setBruteForce(true);
        (void)parser.parse(toBytes(ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_RAW, data) })));
        const UModelIndex extension = itemNamed(model, UString("IFWI Partition Manifest"));
        REQUIRE(extension.isValid());
        const std::string info = str(model.info(extension)) + "\n";
        CHECK(info.find(std::string("\nHash of partition data: ") + results[i]) != std::string::npos);
        const UINT32 start = model.base(itemNamed(model, UString("CPD partition table")));
        const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, extension);
        REQUIRE(parts.size() == 2);
        CHECK(parts[0].offset == start);
        const size_t end = i == 0 ? PARTITION_LENGTH : MODULE + MODULE_SIZE;
        CHECK(parts[1].offset + parts[1].size == start + end);
    }
}

TEST_CASE("The hashes of a CSE partition split over two boot partitions cover bytes in both")
{
    // The cut goes through the module. The second part comes first in the image, at 1000h, and the first at 2000h
    PartitionOptions options;
    options.module = std::string(0x1234, 'm');
    options.length = 0x1C00;
    options.hashedEnd = MODULE + 0x1234;
    const size_t cut = 0x1000;
    std::string whole = hashedPartition(options);
    whole.resize(0x2000, '\xFF');
    options.hashedEnd = options.length;
    putPartitionHash(whole, options);
    const std::string image = splitBootPartition(whole.substr(cut), splitSecondPart)
        + splitBootPartition(whole.substr(0, cut), splitFirstPart);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex attributes = itemNamed(model, UString("Module Attributes"));
    const UModelIndex partitionInfo = itemNamed(model, UString("IFWI Partition Manifest"));
    REQUIRE(attributes.isValid());
    REQUIRE(partitionInfo.isValid());
    const size_t firstBase = 0x1000 + 0x1000 + 0x1000;
    const size_t secondBase = 0x1000;

    const std::vector<INTEGRITY_RECORD> module = integrityOf(model, attributes);
    REQUIRE(module.size() == 2);
    CHECK(module[0].result == IntegrityResults::Valid);
    CHECK(module[0].group == module[1].group);
    CHECK(module[0].offset == firstBase + MODULE);
    CHECK(module[0].size == cut - MODULE);
    CHECK(module[1].offset == secondBase);
    CHECK(module[1].size == MODULE + 0x1234 - cut);

    const std::vector<INTEGRITY_RECORD> partition = integrityOf(model, partitionInfo);
    REQUIRE(partition.size() == 3);
    CHECK(partition[0].result == IntegrityResults::Valid);
    CHECK(partition[0].offset == firstBase);
    CHECK(partition[0].size == MANIFEST);
    CHECK(partition[1].offset == firstBase + manifestEnd(options));
    CHECK(partition[1].size == cut - manifestEnd(options));
    CHECK(partition[2].offset == secondBase);
    CHECK(partition[2].size == 0x1C00 - cut);

    // A length past both parts doesn't lead to the bytes behind the first one
    options.length = 0x2800;
    options.hashedEnd = MODULE + 0x1234;
    std::string longer = hashedPartition(options);
    longer.resize(0x2000, '\xFF');
    const std::string more = splitBootPartition(longer.substr(cut), splitSecondPart)
        + splitBootPartition(longer.substr(0, cut), splitFirstPart)
        + std::string(0x2000, '\xFF');
    TreeModel longerModel;
    FfsParser longerParser(&longerModel);
    REQUIRE(longerParser.parse(toBytes(more)) == U_SUCCESS);
    const UModelIndex longerInfo = itemNamed(longerModel, UString("IFWI Partition Manifest"));
    REQUIRE(longerInfo.isValid());
    CHECK(str(longerModel.info(longerInfo)).find("\nHash of partition data: valid") != std::string::npos);
}

// A partition whose module is the one with the default files, and whose System Info has this hash of them
static std::string defaultFilesPartition(PartitionOptions options, const std::string & hash)
{
    std::string systemInfo(CpdExtSystemInfoSizeWithoutHash + hash.size(), '\0');
    put(systemInfo, 0, CPD_EXT_TYPE_SYSTEM_INFO, 4);
    put(systemInfo, 4, systemInfo.size(), 4);
    systemInfo.replace(CpdExtSystemInfoHashOffset, hash.size(), hash);
    options.moreExtensions = systemInfo;
    std::string file = hashedPartition(options);
    // The names of the module and its metadata, in the table and in the manifest
    for (size_t at = file.find("kernel"); at != std::string::npos; at = file.find("kernel", at)) {
        const std::string rest = file.substr(at + 6, 4);
        const std::string name = rest == ".met" ? "intl.cfg.met" : "intl.cfg";
        file.replace(at, name.size(), name);
    }
    return file;
}

TEST_CASE("The default files hash in the manifest of a CSE partition covers the module with these files")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const size_t hashSize = i < 2 ? SHA256_HASH_SIZE : SHA384_HASH_SIZE;
        const bool isValid = i % 2 == 0;
        const PartitionOptions options;
        std::string file = defaultFilesPartition(options, reversedHash(options.module, hashSize));
        if (!isValid)
            file[MODULE] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(file)) == U_SUCCESS);
        const UModelIndex extension = itemNamed(model, UString("System Info"));
        const UModelIndex table = itemNamed(model, UString("intl.cfg"));
        REQUIRE(extension.isValid());
        REQUIRE(table.isValid());
        const std::vector<INTEGRITY_RECORD> covered = integrityOf(model, extension);
        REQUIRE(covered.size() == 1);
        CHECK(covered[0].offset == MODULE);
        CHECK(covered[0].size == MODULE_SIZE);
        CHECK(covered[0].result == integrityResultOf(isValid));
        CHECK(hasMessage(parser, "Module doesn't match the default files hash in the manifest") == !isValid);
    }
}

// A part of a directory, by its name
typedef std::pair<std::string, std::string> Part;

// A boot partition with one directory of these parts, which start at 200h of it and follow each other
static std::string bootPartition(const std::vector<Part> & parts)
{
    const size_t headerSize = sizeof(CPD_REV1_HEADER);
    std::string directory(0x200, '\0');
    directory.replace(0, 4, "$CPD");
    put(directory, offsetof(CPD_REV1_HEADER, NumEntries), parts.size(), 4);
    put(directory, offsetof(CPD_REV1_HEADER, HeaderVersion), CPD_HEADER_VERSION_1, 1);
    put(directory, offsetof(CPD_REV1_HEADER, EntryVersion), 1, 1);
    put(directory, offsetof(CPD_REV1_HEADER, HeaderLength), headerSize, 1);
    directory.replace(offsetof(CPD_REV1_HEADER, ShortName), 4, "TEST");
    for (size_t i = 0; i < parts.size(); i++) {
        const size_t entry = headerSize + i * sizeof(CPD_ENTRY);
        directory.replace(entry, parts[i].first.size(), parts[i].first);
        put(directory, entry + offsetof(CPD_ENTRY, Offset), directory.size(), 4);
        put(directory, entry + offsetof(CPD_ENTRY, Length), parts[i].second.size(), 4);
        directory += parts[i].second;
    }
    directory.resize(0x1000, '\xFF');
    putCpdChecksum(directory);
    return splitBootPartition(directory, 0);
}

static std::string sha256Of(const std::string & data)
{
    const std::string reversed = reversedHash(data, SHA256_HASH_SIZE);
    return std::string(reversed.rbegin(), reversed.rend());
}

static std::string bootPolicy(const std::string & ibbl, const std::string & ibb, const std::string & obb)
{
    std::string policy(sizeof(CPD_EXT_BOOT_POLICY), '\0');
    put(policy, offsetof(CPD_EXT_BOOT_POLICY, ExtensionType), CPD_EXT_TYPE_BOOT_POLICY, 4);
    put(policy, offsetof(CPD_EXT_BOOT_POLICY, ExtensionLength), policy.size(), 4);
    put(policy, offsetof(CPD_EXT_BOOT_POLICY, IbblHashAlgorithm), CPD_EXT_BOOT_POLICY_SHA256, 4);
    put(policy, offsetof(CPD_EXT_BOOT_POLICY, IbbHashAlgorithm), CPD_EXT_BOOT_POLICY_SHA256, 4);
    put(policy, offsetof(CPD_EXT_BOOT_POLICY, ObbHashAlgorithm), CPD_EXT_BOOT_POLICY_SHA256, 4);
    policy.replace(offsetof(CPD_EXT_BOOT_POLICY, IbblHash), SHA256_HASH_SIZE, sha256Of(ibbl));
    policy.replace(offsetof(CPD_EXT_BOOT_POLICY, IbbHash), SHA256_HASH_SIZE, sha256Of(ibb));
    policy.replace(offsetof(CPD_EXT_BOOT_POLICY, ObbHash), SHA256_HASH_SIZE, sha256Of(obb));
    return policy;
}

// The entry of the directory has the same name, and comes first
static UModelIndex moduleNamed(const TreeModel & model, const char* name, const UModelIndex & parent)
{
    if (parent.isValid() && model.type(parent) == Types::CpdPartition && model.name(parent) == UString(name))
        return parent;
    UModelIndex found;
    for (int row = 0; row < model.rowCount(parent) && !found.isValid(); row++)
        found = moduleNamed(model, name, model.index(row, 0, parent));
    return found;
}

TEST_CASE("A default files hash of zeros is not set, and that of an erased module is not verified")
{
    PartitionOptions erased;
    erased.module = std::string(MODULE_SIZE, '\xFF');
    const std::string other = reversedHash("other files", SHA256_HASH_SIZE);
    const struct {
        PartitionOptions options;
        std::string hash;
        const char* line;
        size_t records;
    } cases[] = {
        { PartitionOptions(), std::string(SHA256_HASH_SIZE, '\0'), "Default files hash: not set", 0 },
        { erased, other, "Default files hash: not verified, the module is erased", 1 },
    };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(defaultFilesPartition(cases[i].options, cases[i].hash))) == U_SUCCESS);
        CHECK_FALSE(hasMessage(parser, "Module doesn't match the default files hash in the manifest"));
        const UModelIndex extension = itemNamed(model, UString("System Info"));
        REQUIRE(extension.isValid());
        const std::vector<INTEGRITY_RECORD> covered = integrityOf(model, extension);
        REQUIRE(covered.size() == cases[i].records);
        if (!covered.empty())
            CHECK(covered[0].result == IntegrityResults::NotVerified);
        const UModelIndex module = moduleNamed(model, "intl.cfg", UModelIndex());
        REQUIRE(module.isValid());
        CHECK(str(model.info(module)).find(cases[i].line) != std::string::npos);
    }
}

TEST_CASE("Default files that are too much to hash are not verified")
{
    TreeModel model;
    ParserContext context(&model);
    const PartitionOptions options;
    const UByteArray file =
        toBytes(defaultFilesPartition(options, reversedHash(options.module, SHA256_HASH_SIZE)));
    context.reset(file);
    const UModelIndex area = model.addItem(0, Types::Padding, Subtypes::DataPadding, UString("area"), UString(),
                                           UString(), UByteArray(), file, UByteArray());
    UModelIndex table;
    REQUIRE(parseCpdRegion(context, file, 0, area, table) == U_SUCCESS);
    const UModelIndex extension = itemNamed(model, UString("System Info"));
    REQUIRE(extension.isValid());
    // A large one that no manifest has the hash of, and a small one behind it
    const std::string bodies[] = { std::string(0x1000, 'l'), options.module };
    std::vector<UModelIndex> modules;
    for (size_t i = 0; i < 2; i++)
        modules.push_back(model.addItem(0, Types::CpdPartition, Subtypes::CodeCpdPartition, UString("intl.cfg"),
                                        UString(), UString(), UByteArray(), toBytes(bodies[i]), UByteArray(),
                                        area));
    context.itemsToVerify[ItemLists::CseDefaultFilesHashes] = { extension };
    context.itemsToVerify[ItemLists::CseDefaultFiles] = modules;
    context.hashingBudget = 0x1000;
    verifyCseDefaultFiles(context);
    CHECK(str(model.info(modules[0])) == "\nDefault files hash: not verified, there is too much to hash");
    CHECK(str(model.info(modules[1])) == "\nDefault files hash: valid");
}

TEST_CASE("The hashes of a CSE boot policy cover the modules with the BIOS")
{
    const std::string ibbl(0x100, 'l');
    const std::string ibb(0x180, 'b');
    const std::string align(0x40, 'a');
    const std::string obb(0x200, 'o');
    const std::string storage(0x80, 's');
    const std::string first(0x280, 'f');
    const struct {
        const char* description;
        bool hasTwo; // Partitions with an OBB
        std::string hashed;
        std::string ibbl;
        size_t coveredParts; // Of the OBB hash
        const char* obbResult;
    } cases[] = {
        { "all modules of the partition", false, align + obb + storage, ibbl, 3, "valid" },
        { "the modules up to the OBB", false, align + obb, ibbl, 2, "valid" },
        { "both partitions, the second one first", true, align + obb + storage + first, ibbl, 4, "valid" },
        { "both partitions, the first one first", true, first + align + obb, ibbl, 3, "valid" },
        { "changed variables", false, align + obb + std::string(0x80, 'v'), ibbl, 1, "not verified" },
        { "another IBBL", false, align + obb, std::string(0x100, 'x'), 2, "valid" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].description);
        std::vector<Part> policyParts;
        policyParts.push_back(Part("BPM.met", bootPolicy(ibbl, ibb, cases[i].hashed)));
        policyParts.push_back(Part("IBBL", cases[i].ibbl));
        policyParts.push_back(Part("IBB", ibb));
        std::vector<Part> obbParts;
        obbParts.push_back(Part("ALIGN", align));
        obbParts.push_back(Part("OBB", obb));
        obbParts.push_back(Part("NvStorage", storage));
        std::string image = bootPartition(policyParts);
        if (cases[i].hasTwo)
            image += bootPartition(std::vector<Part>(1, Part("OBB", first)));
        image += bootPartition(obbParts);

        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(image)).empty());
        const bool isIbblValid = cases[i].ibbl == ibbl;
        const UModelIndex ibblModule = moduleNamed(model, "IBBL", UModelIndex());
        const UModelIndex ibbModule = moduleNamed(model, "IBB", UModelIndex());
        const UModelIndex obbModule = moduleNamed(model, "OBB", UModelIndex());
        REQUIRE(ibblModule.isValid());
        REQUIRE(ibbModule.isValid());
        REQUIRE(obbModule.isValid());
        const std::string ibblLine = isIbblValid ? "\nBoot policy hash: valid" : "\nBoot policy hash: invalid";
        CHECK(str(model.info(ibblModule)).find(ibblLine) != std::string::npos);
        CHECK(str(model.info(ibbModule)).find("\nBoot policy hash: valid") != std::string::npos);
        CHECK(str(model.info(obbModule)).find(std::string("\nBoot policy hash: ") + cases[i].obbResult)
              != std::string::npos);
        CHECK(hasMessage(parser, "Module doesn't match its hash in the CSE boot policy") == !isIbblValid);

        const std::vector<INTEGRITY_RECORD> covered = integrityOf(model, itemNamed(model, UString("Boot Policy")));
        REQUIRE(covered.size() == 2 + cases[i].coveredParts);
        CHECK(covered[0].offset == model.base(ibblModule));
        CHECK(covered[0].size == ibbl.size());
        CHECK(covered[0].result == integrityResultOf(isIbblValid));
        CHECK(covered[1].offset == model.base(ibbModule));
        CHECK(covered[1].size == ibb.size());
        std::string hashed;
        for (size_t j = 2; j < covered.size(); j++) {
            CHECK(covered[j].group == covered[2].group);
            hashed += image.substr(covered[j].offset, covered[j].size);
        }
        const bool isObbValid = std::string(cases[i].obbResult) == "valid";
        CHECK((hashed == cases[i].hashed) == isObbValid);
        const UINT8 obbResult = isObbValid ? IntegrityResults::Valid : IntegrityResults::NotVerified;
        CHECK(covered[2].result == obbResult);
    }
}

// Each policy makes the parser try many combinations of the four partitions with an OBB, and none has its hash
TEST_CASE("CSE boot policies that are too much to hash aren't verified, and not called invalid")
{
    const std::string ibbl(0x100, 'l');
    std::string policies;
    for (int i = 0; i < MAX_VERIFIED_ITEMS; i++)
        policies += bootPolicy(ibbl, std::string(), std::string());
    std::vector<Part> policyParts;
    policyParts.push_back(Part("BPM.met", policies));
    policyParts.push_back(Part("IBBL", ibbl));
    std::string image = bootPartition(policyParts);
    for (int i = 0; i < 4; i++)
        image += bootPartition(std::vector<Part>(1, Part("OBB", std::string(0xE00, (char)('a' + i)))));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const UModelIndex module = moduleNamed(model, "IBBL", UModelIndex());
    REQUIRE(module.isValid());
    const std::string info = str(model.info(module));
    CHECK(info.find("\nBoot policy hash: valid") != std::string::npos);
    CHECK(info.find("\nBoot policy hash: not verified, there is too much to hash") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "Module doesn't match its hash in the CSE boot policy"));
}

TEST_SUITE_END();

}
