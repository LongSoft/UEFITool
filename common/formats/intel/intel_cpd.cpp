/* intel_cpd.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of code partition directories (CPD) of the CSE, which also joins partitions split over two boot
 partitions and unpacks the modules of a directory.
 */

#include "intel_cpd.h"

#include <algorithm>
#include <map>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../databases.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_section.h"
#include "intel_cpd_hashes.h"
#include "intel_cse_extension.h"
#include "intel_me_manifest.h"

// CPD partition info
typedef struct CPD_PARTITION_INFO_ {
    CPD_ENTRY ptEntry = { };
    // Where it is. The offset of an entry has 25 bits, but a padding can start behind what they reach, and the
    // length of an entry isn't always the one in the image
    UINT32 offset = 0;
    UINT32 length = 0;
    UINT8 type = 0;
    bool hasMetaData = false;
    UINT32 tableLength = 0;    // As the partition table gives it, which is the unpacked size of a Huffman module
    UByteArray attributes;     // The module attributes extension of its metadata
    UINT8 imageHashResult = 0; // One of IntegrityResults for an unpacked module with an image hash
    UModelIndex index;
    friend bool operator<(const struct CPD_PARTITION_INFO_ & lhs, const struct CPD_PARTITION_INFO_ & rhs)
    {
        return lhs.offset < rhs.offset;
    }
} CPD_PARTITION_INFO;

// The two parts of a split partition belong together when the directory in the first one says so: its entries go
// past the first part and end where both do, up to the padding to a page. Their lengths are real, as none is
// Huffman compressed, and only code lies across the cut
static bool isSplitCpd(const UByteArray & bothParts, const UINT32 firstPartSize)
{
    const ByteReader reader(bothParts);
    CPD_REV1_HEADER header;
    std::vector<CPD_ENTRY> entries;
    if (!reader.read(0, header))
        return false;
    const UINT32 headerSize =
        header.HeaderVersion == CPD_HEADER_VERSION_1 ? sizeof(CPD_REV1_HEADER) : sizeof(CPD_REV2_HEADER);
    if (headerSize + (UINT64)header.NumEntries * sizeof(CPD_ENTRY) > firstPartSize
        || !reader.readArray(headerSize, header.NumEntries, entries))
        return false;

    UINT64 end = 0;
    for (size_t i = 0; i < entries.size(); i++) {
        const UINT64 entryEnd = (UINT64)entries[i].Offset.Offset + entries[i].Length;
        UString name =
            uFromLatin1(reinterpret_cast<const char*>(entries[i].EntryName), sizeof(entries[i].EntryName));
        const bool isCut = entries[i].Offset.Offset < firstPartSize && entryEnd > firstPartSize;
        if (entries[i].Offset.HuffmanCompressed || (isCut && (name.endsWith(".man") || name.endsWith(".met"))))
            return false;
        end = std::max(end, entryEnd);
    }
    const UINT64 size = (UINT64)bothParts.size();
    return end > firstPartSize && end <= size && size - end < 0x1000;
}

// Gives the item of the entry that a split partition is cut in the whole of its data, and adds an item for the
// rest to the second part. The whole is shown once, below the item that has its start
static void addSplitItemRest(ParserContext & context, const UModelIndex & index, const UByteArray & whole,
                             const UModelIndex & secondPart)
{
    TreeModel* model = context.model;
    const UINT32 firstSize = model->bodySize(index);
    const UINT32 restSize = (UINT32)whole.size() - firstSize;
    const UINT32 itemBase = model->base(index);
    const UINT32 restBase = model->base(secondPart) + model->headerSize(secondPart);
    ItemInfo info;
    info.size("Whole size", (UINT32)whole.size());
    info.phrases(
        "Split",
        usprintf("%Xh bytes at base %Xh, %Xh bytes at base %Xh", firstSize, itemBase, restSize, restBase));
    model->addInfo(index, info.below());
    model->setUncompressedData(index, whole);
    SPLIT_ITEM_RECORD splitRecord = { };
    splitRecord.firstSize = firstSize;
    splitRecord.restBase = restBase;
    model->addRecord(index, splitRecord);
    context.msgInfo(
        CpdMessages::PartitionSplit,
        usprintf("Partition is split over two boot partitions, %Xh of its %Xh bytes are in the second part at "
                 "base %Xh. Its whole contents are shown here",
                 restSize, (UINT32)whole.size(), restBase),
        index);

    const UModelIndex restIndex = model->addItem(
        model->headerSize(secondPart), Types::CpdPartition, Subtypes::CodeCpdPartition, model->name(index),
        UString(), info.toString() + usprintf("The whole contents are shown at base %Xh", itemBase), UByteArray(),
        whole.mid((int)firstSize), UByteArray(), secondPart);
    SPLIT_ITEM_REST_RECORD restRecord = { };
    restRecord.itemBase = itemBase;
    model->addRecord(restIndex, restRecord);
}

// Adds the unpacked data of a compressed module to its item, and checks the image hash its metadata holds. Huffman
// modules of newer partitions have no metadata. Returns false for a module left as it is, such as an encrypted one
static bool unpackCpdModule(ParserContext & context, const UModelIndex & index, CPD_PARTITION_INFO & partition,
                            const CPD_MANIFEST_HEADER & manifest)
{
    TreeModel* model = context.model;
    const UByteArray module = model->body(index);
    CPD_EXT_MODULE_ATTRIBUTES attributes = { };
    if (!ByteReader(partition.attributes).read(0, attributes) && partition.ptEntry.Offset.HuffmanCompressed) {
        attributes.CompressionType = CPD_EXT_MODULE_COMPRESSION_TYPE_HUFFMAN;
        attributes.UncompressedSize = partition.tableLength;
    }
    if (attributes.Encryption != 0 || isUniformByte(module, ERASED_BYTE)) // Encrypted or erased
        return false;

    // The size counts before, as data that fail can take the time for all of it. A page of a Huffman module can
    // have very few bytes, but a module that is too small for the table of its pages can't be unpacked
    UINT64 statedSize = 0;
    if (attributes.CompressionType == CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA)
        statedSize = statedDecompressedSize(module, EFI_CUSTOMIZED_COMPRESSION);
    else if ((UINT64)attributes.UncompressedSize / CSE_HUFFMAN_PAGE_SIZE * sizeof(UINT32) <= (UINT64)module.size())
        statedSize = attributes.UncompressedSize;
    const bool isPacked = attributes.CompressionType == CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA
        || attributes.CompressionType == CPD_EXT_MODULE_COMPRESSION_TYPE_HUFFMAN;
    if (isPacked && !context.mayUnpack(index, statedSize))
        return false;

    ItemInfo info;
    UByteArray unpacked;
    USTATUS result = U_SUCCESS;
    if (attributes.CompressionType == CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA) {
        UINT32 dictionarySize = 0;
        result = cseLzmaDecompress(module, dictionarySize, unpacked);
        model->setPacking(index, COMPRESSION_ALGORITHM_LZMA);
        info.text("Compression algorithm", compressionTypeToUString(COMPRESSION_ALGORITHM_LZMA));
        info.hex("LZMA dictionary size", dictionarySize);
    }
    else if (attributes.CompressionType == CPD_EXT_MODULE_COMPRESSION_TYPE_HUFFMAN
             && manifest.HeaderId == ME_MANIFEST_HEADER_ID) {
        // ME 11, SPS 4 and ME 14.5 use one set of codes, all other versions the one that came with ME 12
        const bool me11Codes = manifest.VersionMajor == 11
            || manifest.VersionMajor == 4
            || (manifest.VersionMajor == 14 && manifest.VersionMinor == 5);
        result = cseHuffmanDecompress(module, attributes.UncompressedSize, me11Codes, unpacked);
        model->setPacking(index, COMPRESSION_ALGORITHM_HUFFMAN);
        info.text("Compression algorithm", compressionTypeToUString(COMPRESSION_ALGORITHM_HUFFMAN));
    }
    else {
        return false;
    }
    if (result) {
        context.msgError(CpdMessages::ModuleUnpackFailed,
                         UString("Decompression failed with error ") + errorCodeToUString(result), index);
        return false;
    }
    if (unpacked.isEmpty()) {
        context.msgError(CpdMessages::ModuleDataEmpty, UString("Decompressed data is empty"), index);
        return false;
    }
    const UINT32 unpackedSize = (UINT32)unpacked.size();
    if (attributes.UncompressedSize != unpackedSize) {
        context.msgError(CpdMessages::ModuleSizeDiffers,
                         usprintf("Decompressed size stored in metadata %Xh (%u) differs from actual %Xh (%u)",
                                  attributes.UncompressedSize, attributes.UncompressedSize, unpackedSize,
                                  unpackedSize),
                         index);
    }

    UByteArray stored = partition.attributes.mid(CpdExtModuleImageHashOffset);
    std::reverse(stored.begin(), stored.end());
    model->addInfo(index, info.below());
    const bool valid = addUnpackedMeModule(context, index, unpacked, stored);
    partition.imageHashResult = integrityResultOf(valid);
    return true;
}

// Adds the unpacked data of a module to its item, and checks the image hash, given in hash order. It covers the
// packed or the unpacked data, and no field tells which. Returns false when it matches neither
bool addUnpackedMeModule(ParserContext & context, const UModelIndex & index, const UByteArray & unpacked,
                         const UByteArray & hash)
{
    TreeModel* model = context.model;
    bool valid = true;
    ItemInfo info;
    info.size("Uncompressed size", (UINT32)unpacked.size());
    if (hash.size() == SHA256_HASH_SIZE || hash.size() == SHA384_HASH_SIZE) {
        const UByteArray module = model->body(index);
        UByteArray packedHash(hash.size(), '\x00');
        UByteArray unpackedHash(hash.size(), '\x00');
        if (hash.size() == SHA256_HASH_SIZE) {
            sha256(module.constData(), module.size(), packedHash.data());
            sha256(unpacked.constData(), unpacked.size(), unpackedHash.data());
        }
        else {
            sha384(module.constData(), module.size(), packedHash.data());
            sha384(unpacked.constData(), unpacked.size(), unpackedHash.data());
        }
        valid = hash == unpackedHash || hash == packedHash;
        if (hash == unpackedHash)
            info.text("Image hash", UString("valid for the uncompressed data"));
        else if (hash == packedHash)
            info.text("Image hash", UString("valid for the compressed data"));
        else
            info.result("Image hash", false);
        info.text("  Stored hash", UString(hash.toHex().constData()));
        if (!valid) {
            info.text("  Hash of the uncompressed data", UString(unpackedHash.toHex().constData()));
            info.text("  Hash of the compressed data", UString(packedHash.toHex().constData()));
            context.msgError(CpdMessages::ModuleHashInvalid,
                             UString("Module matches its image hash neither compressed nor uncompressed"), index);
        }
    }
    model->addInfo(index, info.below());

    model->setUncompressedData(index, unpacked);
    model->setCompressed(index, true);
    return valid;
}

// How often the size of a partition is read at most for the metadata of its modules
static const UINT32 MAX_METADATA_READS = 8;
// An entry of a table, what it leads to, and the padding behind that
static const size_t MAX_ITEMS_OF_ENTRY = 3;

// The module attributes extension of a metadata entry, which gives the compressed size of its module, or nothing
// when the entry has none. Of several, the last one counts
static UByteArray cpdModuleAttributes(const UByteArray & metadata)
{
    const ByteReader reader(metadata);
    UByteArray attributes;
    UINT32 offset = 0;
    CPD_EXTENTION_HEADER extHeader;
    CPD_EXT_MODULE_ATTRIBUTES attrHeader;
    while (reader.read(offset, extHeader)) {
        if (extHeader.Length == 0 || extHeader.Length > (UINT32)metadata.size() - offset)
            break;
        const bool isAttributes = extHeader.Type == CPD_EXT_TYPE_MODULE_ATTRIBUTES
            && extHeader.Length >= sizeof(CPD_EXT_MODULE_ATTRIBUTES)
            && reader.read(offset, attrHeader);
        if (isAttributes)
            attributes = metadata.mid(offset, extHeader.Length);
        offset += extHeader.Length;
    }
    return attributes;
}

// The same for an entry of a table. The entries of a damaged table can all name the same bytes, so only a few
// times the size of the partition is read for all of them, and the rest have no attributes
static UByteArray attributesOfEntry(const UByteArray & partition, const CPD_ENTRY & entry, UINT64 & budget)
{
    const UINT32 offset = entry.Offset.Offset;
    if (offset >= (UINT32)partition.size())
        return UByteArray();
    const UINT32 size = std::min((UINT32)entry.Length, (UINT32)partition.size() - offset);
    if (size > budget)
        return UByteArray();
    budget -= size;
    return cpdModuleAttributes(partition.mid(offset, size));
}

UINT32 cpdPartitionSize(const UByteArray & region, const UINT64 offset)
{
    const ByteReader reader(region);
    CPD_REV1_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature != CPD_SIGNATURE
        || (header.HeaderVersion != 1 && header.HeaderVersion != 2))
        return 0;

    // The manifest is the first module
    const UINT64 tableHeaderSize = header.HeaderVersion == 2 ? sizeof(CPD_REV2_HEADER) : sizeof(CPD_REV1_HEADER);
    const UINT64 tableSize = tableHeaderSize + (UINT64)header.NumEntries * sizeof(CPD_ENTRY);
    CPD_ENTRY entry;
    if (header.NumEntries == 0
        || !reader.read(offset + tableHeaderSize, entry)
        || !uFromLatin1(reinterpret_cast<const char*>(entry.EntryName), sizeof(entry.EntryName)).endsWith(".man"))
        return 0;
    const UINT64 manifest = offset + entry.Offset.Offset;
    const UINT64 manifestEnd = manifest + entry.Length;
    CPD_MANIFEST_HEADER manifestHeader;
    if (!reader.read(manifest, manifestHeader) || manifestHeader.HeaderId != ME_MANIFEST_HEADER_ID)
        return 0;

    UINT32 size = 0;
    UINT64 position = manifest + (UINT64)manifestHeader.HeaderLength * sizeof(UINT32);
    CPD_EXTENTION_HEADER extension;
    while (size == 0 && position + sizeof(extension) <= manifestEnd && reader.read(position, extension)) {
        CPD_EXT_PARTITION_INFO partitionInfo;
        CPD_EXT_IFWI_PARTITION_MANIFEST partitionManifest;
        if (extension.Type == CPD_EXT_TYPE_PARTITION_INFO && reader.read(position, partitionInfo))
            size = partitionInfo.PartitionLength;
        else if (extension.Type == CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST
                 && reader.read(position, partitionManifest))
            size = partitionManifest.CompletePartitionLength;
        if (extension.Length < sizeof(extension))
            break;
        position += extension.Length;
    }

    // A partition holds its whole table and manifest
    if (size < tableSize || offset + size < manifestEnd || offset + size > (UINT64)region.size())
        return 0;
    return size;
}

static UString cpdEntryName(const CPD_ENTRY & entry)
{
    return uFromLatin1(reinterpret_cast<const char*>(entry.EntryName), sizeof(entry.EntryName));
}

// The lengths of modules in the flash by name, which their metadata gives. The table has others for packed modules
static std::map<UString, UINT32> cpdModuleLengths(const UByteArray & partition,
                                                  const std::vector<CPD_ENTRY> & entries)
{
    std::map<UString, UINT32> lengths;
    UINT64 budget = (UINT64)partition.size() * MAX_METADATA_READS;
    for (size_t i = 0; i < entries.size(); i++) {
        UString name = cpdEntryName(entries[i]);
        if (!name.endsWith(".met") || entries[i].Offset.Offset >= (UINT32)partition.size())
            continue;
        const UByteArray attributes = attributesOfEntry(partition, entries[i], budget);
        CPD_EXT_MODULE_ATTRIBUTES header;
        if (!ByteReader(attributes).read(0, header))
            continue;
        name.chop(4);
        lengths[name] = header.CompressedSize;
    }
    return lengths;
}

UINT64 cpdContentsEnd(const UByteArray & partition)
{
    const ByteReader reader(partition);
    const UINT64 partitionEnd = reader.size();
    CPD_REV1_HEADER header;
    if (!reader.read(0, header)
        || (header.HeaderVersion != CPD_HEADER_VERSION_1 && header.HeaderVersion != CPD_HEADER_VERSION_2))
        return partitionEnd;
    UINT64 headerSize = sizeof(CPD_REV1_HEADER);
    if (header.HeaderVersion == CPD_HEADER_VERSION_2)
        headerSize = sizeof(CPD_REV2_HEADER);
    std::vector<CPD_ENTRY> entries;
    if (!reader.readArray(headerSize, header.NumEntries, entries))
        return partitionEnd;

    const std::map<UString, UINT32> lengths = cpdModuleLengths(partition, entries);
    UINT64 end = headerSize + (UINT64)entries.size() * sizeof(CPD_ENTRY);
    end = std::max(end, (UINT64)cpdPartitionSize(partition, 0));
    for (size_t i = 0; i < entries.size(); i++) {
        const CPD_ENTRY & entry = entries[i];
        if (entry.Offset.Offset == 0 || entry.Length == 0)
            continue;
        const std::map<UString, UINT32>::const_iterator length = lengths.find(cpdEntryName(entry));
        if (length != lengths.end())
            end = std::max(end, (UINT64)entry.Offset.Offset + length->second);
        else if (entry.Offset.HuffmanCompressed)
            return partitionEnd; // The length in the table is the one of the unpacked module
        else
            end = std::max(end, (UINT64)entry.Offset.Offset + entry.Length);
    }
    return std::min(end, partitionEnd);
}

static bool isVersionInformation(const CPD_VERSION_INFORMATION & version)
{
    return version.FormatVersion == CPD_VERSION_FORMAT
        && version.Size == sizeof(version)
        && version.EntryType == CPD_VERSION_ENTRY_TYPE
        && version.EntrySize == sizeof(version) - offsetof(CPD_VERSION_INFORMATION, EntryType);
}

// Adds the bytes between two entries as the version information they are, or returns false
static bool addVersionInformation(ParserContext & context, const UINT32 localOffset, const UByteArray & data,
                                  const UModelIndex & parent)
{
    CPD_VERSION_INFORMATION version;
    if (data.size() != sizeof(version) || !ByteReader(data).read(0, version) || !isVersionInformation(version))
        return false;
    const UByteArray covered =
        withZeroedField(data, offsetof(CPD_VERSION_INFORMATION, Checksum), sizeof(version.Checksum));
    const UINT32 checksum =
        (UINT32)crc32(0, reinterpret_cast<const Bytef*>(covered.constData()), (uInt)covered.size());
    ItemInfo info;
    info.text("Version",
              usprintf("%u.%u.%u.%u", (UINT16)version.VersionMajor, (UINT16)version.VersionMinor,
                       (UINT16)version.VersionBugfix, (UINT16)version.VersionBuild));
    info.number("Security version number", version.SecurityVersion);
    info.hex("Instance ID", version.InstanceId);
    info.checksum("Checksum", version.Checksum, checksum, 8);
    const UModelIndex index =
        context.model->addItem(localOffset, Types::CpdVersion, 0, UString("Version information"), UString(),
                               info.toString(), UByteArray(), data, UByteArray(), parent);
    if (version.Checksum != checksum)
        context.msgError(CpdMessages::VersionChecksumInvalid,
                         UString("Checksum of the CPD version information is invalid"), index);
    return true;
}

// Version 2 headers keep a CRC32 of the header and the entries with the checksum zeroed, version 1 headers a
// checksum8 of the same bytes. Some version 1 directories cover the header alone, so that checksum is valid too.
// Returns whether it is valid
static bool addCpdChecksum(ItemInfo & info, const UByteArray & table, const UINT8 headerVersion)
{
    const ByteReader reader(table);
    if (headerVersion == CPD_HEADER_VERSION_2) {
        CPD_REV2_HEADER header;
        if (!reader.read(0, header))
            return false;
        const UByteArray covered =
            withZeroedField(table, offsetof(CPD_REV2_HEADER, Checksum), sizeof(header.Checksum));
        const UINT8* bytes = reinterpret_cast<const UINT8*>(covered.constData());
        return info.checksum("Checksum", header.Checksum, (UINT32)crc32(0, bytes, (UINT32)covered.size()), 8);
    }

    CPD_REV1_HEADER header;
    if (!reader.read(0, header))
        return false;
    const UByteArray covered =
        withZeroedField(table, offsetof(CPD_REV1_HEADER, HeaderChecksum), sizeof(header.HeaderChecksum));
    const UINT8* bytes = reinterpret_cast<const UINT8*>(covered.constData());
    UINT8 computed = calculateChecksum8(bytes, (UINT32)covered.size());
    const UINT8 headerAlone = calculateChecksum8(bytes, sizeof(CPD_REV1_HEADER));
    if (header.HeaderChecksum == headerAlone)
        computed = headerAlone;
    return info.checksum("Checksum", header.HeaderChecksum, computed, 2);
}

USTATUS parseCpdRegion(ParserContext & context, const UByteArray & region, const UINT32 localOffset,
                       const UModelIndex & parent, UModelIndex & index, const UINT32 firstPartSize,
                       const UModelIndex & secondPart)
{
    TreeModel* model = context.model;
    // Populate partition table header
    const ByteReader reader(region);
    CPD_REV1_HEADER cpdHeader;
    if (!reader.read(0, cpdHeader)) {
        context.msgError(CpdMessages::TooSmallForRev1Header,
                         UString("CPD too small to fit rev1 partition table header"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check header version to be known
    UINT32 ptHeaderSize = 0;
    if (cpdHeader.HeaderVersion == CPD_HEADER_VERSION_2) {
        if (!reader.fits(0, sizeof(CPD_REV2_HEADER))) {
            context.msgError(CpdMessages::TooSmallForRev2Header,
                             UString("CPD too small to fit rev2 partition table header"), parent);
            return U_INVALID_ME_PARTITION_TABLE;
        }

        ptHeaderSize = sizeof(CPD_REV2_HEADER);
    }
    else if (cpdHeader.HeaderVersion == CPD_HEADER_VERSION_1) {
        ptHeaderSize = sizeof(CPD_REV1_HEADER);
    }
    else {
        context.msgWarning(CpdMessages::HeaderVersionUnknown,
                           usprintf("Unknown CPD partition table header version %u", cpdHeader.HeaderVersion),
                           parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check directory size again
    std::vector<CPD_ENTRY> cpdEntries;
    if (!reader.readArray(ptHeaderSize, cpdHeader.NumEntries, cpdEntries)) {
        context.msgError(CpdMessages::TooSmallForTable, UString("CPD too small to fit the whole partition table"),
                         parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }
    UINT32 ptBodySize = cpdHeader.NumEntries * sizeof(CPD_ENTRY);
    UINT32 ptSize = ptHeaderSize + ptBodySize;

    UByteArray header = region.left(ptHeaderSize);
    UByteArray body = region.mid(ptHeaderSize, ptBodySize);
    UString name = usprintf("CPD partition table");
    ItemInfo storeInfo;
    storeInfo.number("Number of entries", cpdHeader.NumEntries);
    storeInfo.number("Header version", cpdHeader.HeaderVersion);
    storeInfo.number("Entry version", cpdHeader.EntryVersion);
    const bool isChecksumValid = addCpdChecksum(storeInfo, region.left(ptSize), cpdHeader.HeaderVersion);
    index = model->addItem(localOffset, Types::CpdStore, 0, name, UString(), storeInfo.lines(), header, body,
                           UByteArray(), parent);
    if (!isChecksumValid)
        context.msgError(CpdMessages::ChecksumInvalid, UString("CPD partition table checksum is invalid"), index);

    // Add partition table entries
    std::vector<CPD_PARTITION_INFO> partitions;
    UINT32 offset = ptHeaderSize;
    if (!context.hasRoomForItems(cpdEntries.size() * MAX_ITEMS_OF_ENTRY, index))
        cpdEntries.clear();
    for (size_t i = 0; i < cpdEntries.size(); i++) {
        const CPD_ENTRY & cpdEntry = cpdEntries[i];
        UByteArray entry(reinterpret_cast<const char*>(&cpdEntry), sizeof(CPD_ENTRY));
        name = uFromLatin1(reinterpret_cast<const char*>(cpdEntry.EntryName), sizeof(cpdEntry.EntryName));
        ItemInfo entryInfo;
        entryInfo.hex("Entry offset", cpdEntry.Offset.Offset);
        entryInfo.hex("Entry length", cpdEntry.Length);
        entryInfo.yesNo("Huffman compressed", cpdEntry.Offset.HuffmanCompressed);
        UModelIndex entryIndex = model->addItem(offset, Types::CpdEntry, 0, name, UString(), entryInfo.lines(),
                                                UByteArray(), entry, UByteArray(), index);

        // Adjust offset
        offset += sizeof(CPD_ENTRY);

        if (cpdEntry.Offset.Offset != 0 && cpdEntry.Length != 0) {
            // Add to partitions vector
            CPD_PARTITION_INFO partition;
            partition.type = Types::CpdPartition;
            partition.ptEntry = cpdEntry;
            partition.offset = cpdEntry.Offset.Offset;
            partition.length = cpdEntry.Length;
            partition.tableLength = cpdEntry.Length;
            partition.index = entryIndex;
            partition.hasMetaData = false;
            partitions.push_back(partition);
        }
    }

    // Sort partitions by offset, equal ones in table order
    std::stable_sort(partitions.begin(), partitions.end());

    // The version in the manifest tells the codes of Huffman modules. The header stays zeroed without a manifest
    CPD_MANIFEST_HEADER manifest = { };
    if (!partitions.empty()
        && uFromLatin1(reinterpret_cast<const char*>(partitions[0].ptEntry.EntryName),
                       sizeof(partitions[0].ptEntry.EntryName))
               .endsWith(".man"))
        (void)reader.read(partitions[0].offset, manifest);

    // The lengths of Huffman compressed partitions are those of their unpacked data, so the metadata entries that
    // follow the manifest give the ones in the image. Code partitions are looked up by name, the first one in
    // offset order after the manifest wins
    std::map<UString, size_t> partitionsByName;
    for (size_t j = 1; j < partitions.size(); j++) {
        const UString partitionName = uFromLatin1(reinterpret_cast<const char*>(partitions[j].ptEntry.EntryName),
                                                  sizeof(partitions[j].ptEntry.EntryName));
        partitionsByName.insert(std::make_pair(partitionName, j));
    }
    UINT64 metadataBudget = (UINT64)region.size() * MAX_METADATA_READS;
    UINT32 i = 1; // manifest is index 0, .met partitions start at index 1
    while (i < partitions.size()) {
        name = uFromLatin1(reinterpret_cast<const char*>(partitions[i].ptEntry.EntryName),
                           sizeof(partitions[i].ptEntry.EntryName));

        // Check if the current entry is metadata entry
        if (!name.endsWith(".met")) {
            // No need to parse further, all metadata partitions are parsed
            break;
        }
        if ((UINT64)region.size() <= partitions[i].offset) {
            break;
        }

        // Without a module attributes extension, the length of the module stays unknown
        const UByteArray attributes = attributesOfEntry(region, partitions[i].ptEntry, metadataBudget);
        CPD_EXT_MODULE_ATTRIBUTES attrHeader;
        UINT32 length = UINT32_MAX;
        if (ByteReader(attributes).read(0, attrHeader))
            length = attrHeader.CompressedSize;

        // Find the corresponding code partition by its name without the .met suffix
        name.chop(4);
        std::map<UString, size_t>::const_iterator found = partitionsByName.find(name);
        if (found != partitionsByName.end()) {
            const size_t j = found->second;
            // Found it, update its Length if needed
            const bool isKnown = length != UINT32_MAX;
            if (partitions[j].ptEntry.Offset.HuffmanCompressed) {
                if (isKnown)
                    partitions[j].length = length;
            }
            else if (isKnown && partitions[j].length != length) {
                context.msgError(
                    CpdMessages::SizeDiffersFromMetadata,
                    usprintf("Partition size mismatch between partition table (%Xh) and partition metadata "
                             "(%Xh)",
                             partitions[j].length, length),
                    partitions[j].index);
                partitions[j].length = length; // Believe metadata
            }
            partitions[j].hasMetaData = isKnown;
            partitions[j].attributes = attributes;
        }
        else if (!attributes.isEmpty()) {
            // Metadata without the attributes of a module, such as that of a boot policy, belongs to none
            context.msgWarning(CpdMessages::MetadataWithoutCode, UString("CPD metadata without a code partition"),
                               partitions[i].index);
        }

        // Check the next partition
        i++;
    }

    // Sort partitions by offset, equal ones in table order, then keep the ones that fit into the region and don't
    // intersect the previous one, with paddings between them. A single pass keeps tables with many invalid
    // entries from taking quadratic time
    std::stable_sort(partitions.begin(), partitions.end());
    std::vector<CPD_PARTITION_INFO> consistent;
    for (size_t i = 0; i < partitions.size(); i++) {
        CPD_PARTITION_INFO & partition = partitions[i];

        // Check intersection with the partition table header
        if (partition.offset < ptSize) {
            context.msgError(CpdMessages::PartitionOverlapsTable,
                             UString("CPD partition has intersection with CPD partition table, skipped"),
                             partition.index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.offset + (UINT64)partition.length > (UINT64)region.size()) {
            if ((UINT64)partition.offset >= (UINT64)region.size()) {
                context.msgError(CpdMessages::PartitionOutsideImage,
                                 UString("CPD partition is located outside of the opened image, skipped"),
                                 partition.index);
                continue;
            }
            if (!partition.hasMetaData && partition.ptEntry.Offset.HuffmanCompressed) {
                context.msgInfo(CpdMessages::CompressedWithoutMetadata,
                                usprintf("CPD partition is compressed and has no metadata, so only its unpacked "
                                         "length %Xh is known, which doesn't fit into its region",
                                         (UINT32)partition.length),
                                partition.index);
            }
            else {
                context.msgError(CpdMessages::PartitionTooBig,
                                 UString("CPD partition can't fit into its region, truncated"), partition.index);
            }
            partition.length = (UINT32)region.size() - (UINT32)partition.offset;
        }

        // Check for intersection with the previous partition
        UINT32 previousPartitionEnd = ptSize;
        if (!consistent.empty())
            previousPartitionEnd = consistent.back().offset + consistent.back().length;
        if (partition.offset < previousPartitionEnd) {
            // A compressed partition without metadata has no known length, it ends where this one starts. Every
            // such partition does, so this is no news worth a message
            CPD_PARTITION_INFO & previous = consistent.back();
            if (!previous.hasMetaData && previous.ptEntry.Offset.HuffmanCompressed) {
                previous.length = (UINT32)partition.offset - (UINT32)previous.offset;
            }
            // Check if the partition is located inside the previous one
            else if (partition.offset + partition.length <= previousPartitionEnd) {
                // An entry for the very same bytes is a second name for them, which the table shows
                if (partition.offset != previous.offset || partition.length != previous.length)
                    context.msgWarning(CpdMessages::PartitionInsideAnother,
                                       UString("CPD partition is located inside another CPD partition, skipped"),
                                       partition.index);
                continue;
            }
            else {
                context.msgError(CpdMessages::PartitionsOverlap,
                                 UString("CPD partition intersects with previous one, skipped"), partition.index);
                continue;
            }
        }
        // Check for padding between the previous partition and this one
        else if (partition.offset > previousPartitionEnd) {
            CPD_PARTITION_INFO padding = { };
            padding.offset = previousPartitionEnd;
            padding.length = partition.offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    CPD_PARTITION_INFO padding = { };
    if (partitions.empty()) {
        padding.offset = ptSize;
        padding.length = ptSize < (UINT32)region.size() ? (UINT32)region.size() - ptSize : 0;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }
    // Check for padding after the last partition
    if ((UINT64)partitions.back().offset + (UINT64)partitions.back().length < (UINT64)region.size()) {
        padding.offset = partitions.back().offset + partitions.back().length;
        padding.length = (UINT32)region.size() - padding.offset;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }

    // A padding across the cut of a split partition becomes one in each part
    for (size_t i = 0; i < partitions.size(); i++) {
        const UINT32 start = partitions[i].offset;
        const UINT32 length = partitions[i].length;
        if (partitions[i].type == Types::Padding
            && start < firstPartSize
            && (UINT64)start + length > firstPartSize) {
            partitions[i].length = firstPartSize - start;
            padding.offset = firstPartSize;
            padding.length = length - partitions[i].length;
            padding.type = Types::Padding;
            partitions.insert(partitions.begin() + i + 1, padding);
            break;
        }
    }

    // Partition map is consistent
    CpdItems directory;
    directory.base = model->base(index);
    directory.firstPartSize = firstPartSize;
    if (secondPart.isValid())
        directory.restBase = model->base(secondPart) + model->headerSize(secondPart);
    for (size_t i = 0; i < partitions.size(); i++) {
        // The items behind the cut of a split partition go into its second part
        const UINT32 start = partitions[i].offset;
        const bool inSecondPart = start >= firstPartSize;
        const UModelIndex & partParent = inSecondPart ? secondPart : parent;
        const UINT32 partOffset = inSecondPart ? start - firstPartSize : localOffset + start;
        const UByteArray partition = region.mid(start, partitions[i].length);
        if (partitions[i].type == Types::Padding) {
            if (!addVersionInformation(context, partOffset, partition, partParent))
                addPadding(model, partOffset, partition, partParent);
            continue;
        }
        if (partitions[i].type != Types::CpdPartition) {
            context.msgWarning(CpdMessages::PartitionTypeUnknown, UString("CPD partition of unknown type found"),
                               parent);
            return U_INVALID_ME_PARTITION_TABLE;
        }

        name = uFromLatin1(reinterpret_cast<const char*>(partitions[i].ptEntry.EntryName),
                           sizeof(partitions[i].ptEntry.EntryName));
        CpdItem item;
        item.name = name;
        item.offset = start;
        item.size = (UINT32)partition.size();
        item.attributes = partitions[i].attributes;
        ItemInfo info;
        info.yesNo("Huffman compressed", partitions[i].ptEntry.Offset.HuffmanCompressed);
        // It's a manifest
        if (name.endsWith(".man")) {
            // The header length check is done in 64 bits, as it can overflow a 32-bit size_t
            CPD_MANIFEST_HEADER manifestHeader = { };
            const bool parsable = !partitions[i].ptEntry.Offset.HuffmanCompressed
                && ByteReader(partition).read(0, manifestHeader)
                && manifestHeader.HeaderId == ME_MANIFEST_HEADER_ID
                && (UINT64)manifestHeader.HeaderLength * sizeof(UINT32) <= (UINT64)partition.size();
            if (parsable) {
                const UByteArray header = partition.left(manifestHeader.HeaderLength * sizeof(UINT32));
                const UByteArray body = partition.mid(manifestHeader.HeaderLength * sizeof(UINT32));
                const UModelIndex partitionIndex =
                    addMeManifest(context, partOffset, Types::CpdPartition, Subtypes::ManifestCpdPartition, name,
                                  header, body, partParent);
                // The extensions follow the header, so the header's size is their local offset
                parseCpdExtensionsArea(context, partitionIndex, (UINT32)header.size());
                item.index = partitionIndex;
            }
            else {
                // A manifest that can't be parsed still needs its bytes in the tree
                const UModelIndex partitionIndex =
                    model->addItem(partOffset, Types::CpdPartition, Subtypes::ManifestCpdPartition, name,
                                   UString(), info.lines(), UByteArray(), partition, UByteArray(), partParent);
                context.msgError(
                    CpdMessages::ManifestUnreadable,
                    UString("CPD manifest partition is compressed or has an invalid header, not parsed"),
                    partitionIndex);
                item.index = partitionIndex;
            }
        }
        // It's a metadata
        else if (name.endsWith(".met")) {
            UByteArray hash(SHA256_HASH_SIZE, '\x00');
            sha256(partition.constData(), partition.size(), hash.data());
            info.text("Metadata hash", UString(hash.toHex().constData()));
            const UModelIndex partitionIndex =
                model->addItem(partOffset, Types::CpdPartition, Subtypes::MetadataCpdPartition, name, UString(),
                               info.lines(), UByteArray(), partition, UByteArray(), partParent);
            parseCpdExtensionsArea(context, partitionIndex, 0);
            item.index = partitionIndex;
        }
        // It's a code
        else {
            UByteArray hash(SHA256_HASH_SIZE, '\x00');
            sha256(partition.constData(), partition.size(), hash.data());
            info.text("Hash", UString(hash.toHex().constData()));

            // Key files, such as oem.key, are a manifest with a key manifest extension
            const UString leakedKey = leakedKeyLookup(cpdManifestPublicKeyPem(partition));
            if (!leakedKey.isEmpty())
                info.phrases("Signing key is leaked", leakedKey);

            // An entry across the cut of a split partition has its bytes up to there as body
            const bool isCut = !inSecondPart && (UINT64)start + partitions[i].length > firstPartSize;
            const UByteArray body = isCut ? partition.left(firstPartSize - start) : partition;
            const UModelIndex codeIndex =
                model->addItem(partOffset, Types::CpdPartition, Subtypes::CodeCpdPartition, name, UString(),
                               info.lines(), UByteArray(), body, UByteArray(), partParent);
            if (isCut)
                addSplitItemRest(context, codeIndex, partition, secondPart);
            else
                verifyKeyFile(context, codeIndex);
            if (!leakedKey.isEmpty()) {
                context.msgWarning(CpdMessages::ManifestKeyLeaked,
                                   UString("CPD manifest is signed with a leaked key (")
                                       + leakedKey
                                       + UString("), anyone can sign a modified one"),
                                   codeIndex);
            }

            // Some modules, like the oem.key of a Bring Up partition, are a CPD of their own with its manifest
            UINT32 codeSignature = 0;
            const bool isDirectory =
                ByteReader(partition).read(0, codeSignature) && codeSignature == CPD_SIGNATURE;
            if (isDirectory && !context.nestedTooDeep(codeIndex)) {
                UModelIndex nestedIndex;
                parseCpdRegion(context, partition, 0, codeIndex, nestedIndex);
            }
            else if (!isDirectory && (isCut || !unpackCpdModule(context, codeIndex, partitions[i], manifest))) {
                (void)parseRawArea(context, codeIndex);
            }
            item.index = codeIndex;
            item.imageHashResult = partitions[i].imageHashResult;
        }
        directory.items.push_back(item);
    }
    verifyCpdHashes(context, region, directory);

    return U_SUCCESS;
}

// Parses the two parts of a split partition as one when the directory in the part with it says they belong
// together, and returns whether they do. Only the call with parse set parses them, so they are parsed once
static bool parseSplitPartition(ParserContext & context, const SplitPartitionPart & listedFirst,
                                const SplitPartitionPart & listedSecond, const bool parse)
{
    TreeModel* model = context.model;
    const SplitPartitionPart & first = listedFirst.isFirst ? listedFirst : listedSecond;
    const SplitPartitionPart & second = listedFirst.isFirst ? listedSecond : listedFirst;
    const UByteArray bothParts = model->body(first.index) + model->body(second.index);
    const UINT32 firstPartSize = model->bodySize(first.index);
    if (!isSplitCpd(bothParts, firstPartSize))
        return false;
    if (parse) {
        UModelIndex cpdIndex;
        parseCpdRegion(context, bothParts, 0, first.index, cpdIndex, firstPartSize, second.index);
    }
    return true;
}

// Joins the parts of each partition that is split over two boot partitions, once all of them are in the tree: the
// second part can come first in the image. Parts that don't make a whole are parsed on their own
void parseSplitPartitions(ParserContext & context, const std::vector<SplitPartitionPart> & parts)
{
    TreeModel* model = context.model;
    std::map<UINT32, std::vector<size_t>> partsByType;
    for (size_t i = 0; i < parts.size(); i++)
        partsByType[parts[i].type].push_back(i);

    for (size_t i = 0; i < parts.size(); i++) {
        const std::vector<size_t> & sameType = partsByType[parts[i].type];
        const bool isPair = sameType.size() == 2 && parts[sameType[0]].isFirst != parts[sameType[1]].isFirst;
        if (isPair && parseSplitPartition(context, parts[sameType[0]], parts[sameType[1]], i == sameType[0]))
            continue;
        if (parts[i].isFirst) {
            UModelIndex cpdIndex;
            parseCpdRegion(context, model->body(parts[i].index), 0, parts[i].index, cpdIndex);
        }
        else {
            (void)parseRawArea(context, parts[i].index);
        }
    }
}

USTATUS parseCpdFile(ParserContext & context, const UByteArray & file, const UINT32 localOffset,
                     const UModelIndex & parent, UModelIndex & index)
{
    TreeModel* model = context.model;
    // Only a table of a known version that fits in the file, as parseCpdRegion takes it, makes the file one
    const ByteReader reader(file);
    CPD_REV1_HEADER cpdHeader;
    if (!reader.read(0, cpdHeader) || cpdHeader.Signature != CPD_SIGNATURE)
        return U_INVALID_ME_PARTITION_TABLE;
    UINT32 ptHeaderSize = 0;
    if (cpdHeader.HeaderVersion == CPD_HEADER_VERSION_1)
        ptHeaderSize = sizeof(CPD_REV1_HEADER);
    else if (cpdHeader.HeaderVersion == CPD_HEADER_VERSION_2)
        ptHeaderSize = sizeof(CPD_REV2_HEADER);
    else
        return U_INVALID_ME_PARTITION_TABLE;
    if (!reader.fits(0, ptHeaderSize + (UINT64)cpdHeader.NumEntries * sizeof(CPD_ENTRY)))
        return U_INVALID_ME_PARTITION_TABLE;

    // The partition is named as its CPD, and the CPD's items go into it, as in a partition of a table
    const UString name = visibleAsciiOrHex(cpdHeader.ShortName, sizeof(cpdHeader.ShortName));
    index = model->addItem(localOffset, Types::MePartition, Subtypes::CodeFptPartition, name, UString(), UString(),
                           UByteArray(), file, UByteArray(), parent);
    UModelIndex cpdIndex;
    return parseCpdRegion(context, file, 0, index, cpdIndex);
}
